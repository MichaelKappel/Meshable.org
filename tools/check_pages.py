"""Open every public page in a real browser, wide, as on a phone, and as on a small phone.

    python tools/check_pages.py [--pictures DIR] [--only /install,/docs]

Fails when a page is wider than its window, a script or the content policy
reports an error, a file does not load, text is too small to read or a button
too small to hit. --pictures keeps a picture of every page, to look at after a
change. Needs Playwright with Chromium; the site runs on this computer only.
"""

import argparse
import os
import runpy
import shutil
import sys
from pathlib import Path
from threading import Thread
from wsgiref.simple_server import WSGIRequestHandler, make_server

ROOT = Path(__file__).resolve().parents[1]
SIZES = (("wide", 1200, 900), ("phone", 390, 844), ("small", 320, 640))
# What the page itself can say about its size and its words.
LOOK = """() => {
  const seen = e => { const r = e.getBoundingClientRect(), s = getComputedStyle(e);
    return r.width > 0 && r.height > 0 && s.visibility !== 'hidden' && s.display !== 'none'; };
  const out = {wide: document.documentElement.scrollWidth - window.innerWidth, tiny: [], small: [], broken: []};
  const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
  const looked = new Set();
  while (walker.nextNode()) {
    const e = walker.currentNode.parentElement;
    if (!walker.currentNode.data.trim() || looked.has(e) || !seen(e)) continue;
    looked.add(e);
    if (parseFloat(getComputedStyle(e).fontSize) < 10.8) out.tiny.push(e.textContent.trim().slice(0, 40));
  }
  for (const e of document.querySelectorAll('button, input:not([type=hidden]), select, a.action, a.secondary'))
    if (seen(e) && e.type !== 'checkbox' && e.type !== 'radio' && e.getBoundingClientRect().height < 24)
      out.small.push((e.textContent || e.name || e.id).trim().slice(0, 40));
  for (const e of document.images) if (e.complete && !e.naturalWidth) out.broken.push(e.src);
  return out;
}"""


PICTURES = """() => Promise.all([...document.images].map(i => {
  i.loading = 'eager'; return i.decode().catch(() => {}); }))"""


class Quiet(WSGIRequestHandler):
    def log_message(self, *_):
        pass


def problems(page, url, look):
    """What is wrong with one page at the current window size."""
    found = []
    heard = [("pageerror", lambda e: found.append(f"script error: {e}")),
             ("console", lambda m: found.append(f"console: {m.text}") if m.type == "error" else None),
             ("requestfailed", lambda r: found.append(f"not loaded: {r.url}"))]
    for name, handler in heard:
        page.on(name, handler)
    try:
        answer = page.goto(url)
        if answer.status != 200:
            found.append(f"answers {answer.status}")
        # Pictures further down load when they come into view.
        page.evaluate(PICTURES)
        seen = page.evaluate(look)
        if seen["wide"] > 0:
            found.append(f"{seen['wide']} pixels wider than the window")
        found += [f"text too small: {t!r}" for t in seen["tiny"][:3]]
        found += [f"hard to hit: {t!r}" for t in seen["small"][:3]]
        found += [f"broken picture: {t}" for t in seen["broken"]]
    finally:
        for name, handler in heard:
            page.remove_listener(name, handler)
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--pictures", type=Path, help="directory for a picture of every page")
    parser.add_argument("--only", help="paths, separated by commas")
    args = parser.parse_args(argv)
    from playwright.sync_api import sync_playwright

    application = runpy.run_path(str(ROOT / "backend/passenger_wsgi.py"))["application"]
    from app.interfaces.http import PAGE_ROUTES

    routes = args.only.split(",") if args.only else sorted(PAGE_ROUTES)
    if args.pictures:
        args.pictures.mkdir(parents=True, exist_ok=True)
    bad = 0
    with make_server("127.0.0.1", 0, application, handler_class=Quiet) as server, sync_playwright() as p:
        Thread(target=server.serve_forever, daemon=True).start()
        executable = os.environ.get("CHROMIUM_PATH") or shutil.which("chromium") or shutil.which("google-chrome")
        browser = p.chromium.launch(**({"executable_path": executable} if executable else {}))
        try:
            for tag, width, height in SIZES:
                page = browser.new_page(viewport={"width": width, "height": height})
                for route in routes:
                    for problem in problems(page, f"http://127.0.0.1:{server.server_port}{route}", LOOK):
                        print(f"{route} ({tag}): {problem}", flush=True)
                        bad += 1
                    if args.pictures:
                        name = route.strip("/").replace("/", "-") or "home"
                        page.screenshot(path=args.pictures / f"{name}-{tag}.png", full_page=True)
                page.close()
        finally:
            browser.close()
            server.shutdown()
    print(f"{len(routes)} pages at {len(SIZES)} sizes: " + (f"{bad} problems" if bad else "nothing wrong"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
