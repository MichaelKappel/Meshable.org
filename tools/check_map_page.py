"""Make a map file on the website's /maps page in a real browser and read it back.

    python tools/check_map_page.py [--pictures DIR] [--fixture]

The map service is played by an invented town (backend/tests/map_town.js), so
nothing leaves this computer. Checked: nothing is asked of the service before
the visitor wants the map; it is asked only for what the page says, never more
than four at once; the file can be read by this program, which knows the format
only from its specification; trouble and a stop leave no file behind. And the
tool for memory cards: a continent onto one, and from that onto another. And the
page /files: routes and a map from this computer, with nothing asked or sent.
--fixture also writes firmware/tests/town_map.hpp, a few tiles of that town as
the page made them, for the device's own tests and pictures. Needs Playwright
with Chromium, and Node.
"""

import argparse
import base64
import gzip
import json
import math
import re
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

from site_browser import application, visit

ROOT = Path(__file__).resolve().parents[1]
SERVICE = "https://tiles.openfreemap.org/"
FIXTURE = ROOT / "firmware/tests/town_map.hpp"
TOWN = """
const {town} = require(process.argv[1]);
require('node:readline').createInterface({input: process.stdin}).on('line', l =>
  console.log(town(...JSON.parse(l)).toString('base64')));
"""


class Service:
    """Answers for the map service: the town, or trouble."""

    def __init__(self):
        self.node = subprocess.Popen(["node", "-e", TOWN, str(ROOT / "backend/tests/map_town.js")],
                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.asked, self.failing, self.strange, self.referers = [], 0, [], set()
        self.slow, self.blocked = 0, False

    def answer(self, route):
        url = route.request.url
        if self.blocked:
            return route.abort("blockedbyclient")
        self.referers.add(route.request.headers.get("referer", ""))
        if self.failing:
            self.failing -= 1
            return route.fulfill(status=503, headers={"access-control-allow-origin": "*"})
        cors = {"access-control-allow-origin": "*"}
        if url == SERVICE + "planet":
            return route.fulfill(status=200, headers=cors, content_type="application/json",
                                 body=json.dumps({"tiles": [SERVICE + "planet/x_pt/{z}/{x}/{y}.pbf"], "maxzoom": 14}))
        tile = re.fullmatch(re.escape(SERVICE) + r"planet/x_pt/(\d+)/(\d+)/(\d+)\.pbf", url)
        if not tile:
            self.strange.append(url)
            return route.abort()
        zxy = tuple(map(int, tile.groups()))
        self.asked.append(zxy)
        time.sleep(self.slow)
        return route.fulfill(status=200, headers=cors, body=self.tile(zxy))

    def tile(self, zxy):
        self.node.stdin.write(json.dumps(zxy) + "\n")
        self.node.stdin.flush()
        return base64.b64decode(self.node.stdout.readline())


def number(z, x, y):
    """A tile's place on the curve, by the specification."""
    total = (4 ** z - 1) // 3
    s = 1 << z
    while s > 1:
        s //= 2
        rx, ry = x // s % 2, y // s % 2
        total += s * s * ((3 * rx) ^ ry)
        x, y = x % s, y % s
        if not ry:
            if rx:
                x, y = s - 1 - x, s - 1 - y
            x, y = y, x
    return total


def directory(data):
    data = gzip.decompress(data)
    at = 0

    def varint():
        nonlocal at
        v = shift = 0
        while True:
            b = data[at]
            at += 1
            v |= (b & 127) << shift
            shift += 7
            if b < 128:
                return v

    n = varint()
    ids, last = [], 0
    for _ in range(n):
        last += varint()
        ids.append(last)
    runs, sizes = [varint() for _ in range(n)], [varint() for _ in range(n)]
    entries, place = [], 0
    for i in range(n):
        v = varint()
        place = v - 1 if v else place + sizes[i - 1]
        entries.append((ids[i], runs[i], sizes[i], place))
    assert at == len(data)
    return entries


class Archive:
    def __init__(self, raw):
        assert raw[:8] == b"PMTiles\x03"
        self.raw = raw
        self.head = struct.unpack("<11Q", raw[8:96])
        self.packing = tuple(raw[96:100])
        self.zooms = tuple(raw[100:102])
        self.bounds = [v / 1e7 for v in struct.unpack("<4i", raw[102:118])]
        root, size, meta, meta_size, leaves, _, data, data_size = self.head[:8]
        assert root == 127 and size <= 16384 - 127 and data + data_size == len(raw)
        self.about = json.loads(gzip.decompress(raw[meta:meta + meta_size]))
        self.tiles = {}
        self.leaves = 0
        for e in directory(raw[root:root + size]):
            if e[1]:
                inner = [e]
            else:
                inner = directory(raw[leaves + e[3]:leaves + e[3] + e[2]])
                self.leaves += 1
            for first, run, length, place in inner:
                for i in range(run):
                    assert first + i not in self.tiles
                    self.tiles[first + i] = raw[data + place:data + place + length]

    def picture(self, z, x, y):
        """(palette, 256 rows of 256 indexes) of a tile."""
        raw = self.tiles[number(z, x, y)]
        assert raw[:8] == b"\x89PNG\r\n\x1a\n"
        at, parts = 8, {}
        while at < len(raw):
            size, = struct.unpack(">I", raw[at:at + 4])
            name, body = raw[at + 4:at + 8], raw[at + 8:at + 8 + size]
            assert zlib.crc32(name + body) == struct.unpack(">I", raw[at + 8 + size:at + 12 + size])[0]
            parts[name] = body
            at += 12 + size
        assert parts[b"IHDR"] == struct.pack(">IIBBBBB", 256, 256, 8, 3, 0, 0, 0)
        lines = zlib.decompress(parts[b"IDAT"])
        assert len(lines) == 256 * 257 and not any(lines[::257])
        return parts[b"PLTE"], [lines[y * 257 + 1:(y + 1) * 257] for y in range(256)]


FEW = """async ([raw, style]) => {
  const M = MeshableMap, colours = M.palette(style), nearest = M.indexer(colours);
  const a = new M.Archive([-89.17, 44.40, -89.08, 44.46], {name: 'An invented town'});
  const c = document.createElement('canvas'); c.width = c.height = 512;
  const ink = c.getContext('2d', {willReadFrequently: true});
  for (const [z, x, y, tile] of raw) {
    M.drawTile(ink, M.readTile(Uint8Array.from(atob(tile), q => q.charCodeAt(0))), z, style);
    for (const [dx, dy] of [[0, 0], [1, 0], [0, 1], [1, 1]]) {
      const px = ink.getImageData(dx * 256, dy * 256, 256, 256).data, out = new Uint8Array(65536);
      for (let i = 0; i < out.length; ++i) out[i] = nearest(px[4 * i], px[4 * i + 1], px[4 * i + 2]);
      a.add(z + 1, x * 2 + dx, y * 2 + dy, await M.png(out, colours));
    }
  }
  let all = ''; for (const b of M.join(await a.finish())) all += String.fromCharCode(b);
  return btoa(all);
}"""


def write_fixture(page, service):
    """A few tiles around the middle, small enough to keep as text."""
    lon, lat = -89.1234, 44.4321
    out = ["#pragma once\n// Written by tools/check_map_page.py --fixture: tiles of an invented town, drawn by the\n"
           "// website's own code, as base64. Do not edit.\n#include <vector>\nnamespace town_map {\n"
           "struct Text {\n    const char* const* lines;\n    unsigned count;\n};\n"
           "inline std::vector<unsigned char> bytes(const Text& text) {\n"
           "    std::vector<unsigned char> out;\n    unsigned have = 0, bits = 0;\n"
           "    for (unsigned i = 0; i < text.count; ++i)\n        for (const char* t = text.lines[i]; *t && *t != '='; ++t) {\n"
           "        const char c = *t;\n"
           "        const int v = c >= 'a' ? c - 'a' + 26 : c >= 'A' ? c - 'A' : c == '+' ? 62 : c == '/' ? 63 : c - '0' + 52;\n"
           "        bits = bits << 6 | static_cast<unsigned>(v);\n        have += 6;\n"
           "        if (have >= 8) {\n            have -= 8;\n"
           "            out.push_back(static_cast<unsigned char>(bits >> have));\n        }\n    }\n"
           "    return out;\n}\n"]
    for style in ("light", "dark"):
        raw = []
        for z in (11, 13):
            n = 2 ** z
            x = (lon + 180) / 360 * n
            y = (1 - math.asinh(math.tan(math.radians(lat))) / math.pi) / 2 * n
            for dy in (0, 1) if z == 13 else (0,):
                for dx in (0, 1):
                    tile = (z, round(x) - 1 + dx, round(y) - 1 + dy) if z == 13 else (z, round(x) - 1 + dx, int(y))
                    raw.append([*tile, base64.b64encode(service.tile(tile)).decode()])
        data = base64.b64decode(page.evaluate(FEW, [raw, style]))
        Archive(data)
        text = base64.b64encode(data).decode()
        # Cut in two wherever chance spells the beginning of an access key:
        # the packer rightly refuses such text.
        lines = [f'    "{part}"' for i in range(0, len(text), 108)
                 for part in re.split(r"(?i)(?<=ak|as)(?=ia)", text[i:i + 108])]
        out.append(f"inline constexpr const char* {style}_lines[] = {{\n" + ",\n".join(lines) + "};\n"
                   f"inline constexpr Text {style}{{{style}_lines, {len(lines)}}};\n")
    FIXTURE.write_text("".join(out) + "}  // namespace town_map\n")
    print(f"{FIXTURE.relative_to(ROOT)}: {FIXTURE.stat().st_size} bytes")


def until(page, look, seconds=60):
    """The page's own policy allows no evaluated strings, so it is asked again and again."""
    for _ in range(seconds * 20):
        if page.evaluate(look):
            return
        page.wait_for_timeout(50)
    raise SystemExit(f"/maps: never came to this: {look}")


STATUS = "() => document.getElementById('map-status').textContent"


def check(page, service, url, pictures):
    """What is wrong with the page; an empty list when all is well."""
    found = []

    def expect(ok, what):
        if not ok:
            found.append(what)

    page.on("pageerror", lambda e: found.append(f"script error: {e}"))
    page.on("console", lambda m: found.append(f"console: {m.text}")
            if m.type == "error" and "503" not in m.text and "BLOCKED_BY_CLIENT" not in m.text else None)
    status = page.locator("#map-status")
    page.goto(url + "/maps")
    page.wait_for_load_state("networkidle")
    expect(not service.asked and not service.referers, "the map service was asked before the visitor wanted the map")
    page.click("#map-open")
    page.wait_for_selector("#map-tools:not([hidden])")
    page.fill("#map-place", "nowhere")
    page.click("#map-go")
    expect("two numbers" in status.inner_text(), "words are taken for a place")
    page.fill("#map-place", "44.4321, -89.1234")
    page.press("#map-place", "Enter")
    page.select_option("#map-size", "10")
    expect(page.input_value("#map-kind") == "streets", "the device's own kind of map is not the first")
    page.select_option("#map-kind", "pictures")
    page.wait_for_load_state("networkidle")
    page.wait_for_timeout(300)
    expect(page.inner_text("#map-where") == "44.4321, -89.1234", "the middle is not where it was typed")
    if pictures:
        page.screenshot(path=pictures / "map-page.png", full_page=True)
    drawn = page.evaluate("""() => { const c = document.getElementById('map-view'), d = c.getContext('2d')
        .getImageData(0, 0, c.width, c.height).data, n = new Set();
        for (let i = 0; i < d.length; i += 4) n.add(d[i] << 16 | d[i + 1] << 8 | d[i + 2]); return n.size; }""")
    expect(drawn > 100, "the preview shows no map")
    # Moving: the arrow keys, and a hand on the map.
    page.focus("#map-view")
    page.keyboard.press("ArrowRight")
    expect(page.inner_text("#map-where") != "44.4321, -89.1234", "the arrow keys do not move the map")
    page.keyboard.press("ArrowLeft")
    expect(page.inner_text("#map-where") == "44.4321, -89.1234", "back is not where it was")
    plan = int(re.search(r"([\d,]+) pieces", page.inner_text("#map-plan"))[1].replace(",", ""))

    # A stop leaves nothing behind.
    service.slow = 0.1
    page.click("#map-make")
    until(page, "() => document.getElementById('map-progress').value > 0.05")
    page.click("#map-stop")
    until(page, STATUS + ".startsWith('Stopped')")
    expect(page.locator("#map-result").is_hidden(), "a stopped map is offered")

    # The whole thing, with a service that stumbles twice on the way.
    service.asked.clear()
    service.slow, service.failing = 0, 2
    page.click("#map-make")
    page.wait_for_selector("#map-result:not([hidden])", timeout=240000)
    with page.expect_download() as got:
        page.click("#map-save")
    name, raw = got.value.suggested_filename, Path(got.value.path()).read_bytes()
    expect(name == "map_44.43_-89.12_10km.pmtiles", f"the file is called {name}")
    expect(len(service.asked) == plan == len(set(service.asked)),
           f"{len(service.asked)} tiles asked for, {plan} announced")
    expect(not service.strange, f"other addresses asked for: {service.strange[:3]}")
    expect(service.referers == {url + "/"}, f"the service is told {service.referers}")
    a = Archive(raw)
    expect(a.packing == (0, 2, 1, 2) and a.zooms == (7, 16), f"the head says {a.packing} {a.zooms}")
    expect("OpenStreetMap" in a.about["attribution"], "nobody is named as the source")
    expect(len(a.tiles) == a.head[8] and a.leaves == 0, "the head counts other tiles")
    west, south, east, north = a.bounds
    expect(abs((north - south) * 111.32 - 10) < 0.05 and abs((east + west) / 2 + 89.1234) < 1e-4,
           f"the square is {a.bounds}")
    # Every tile of the deepest step is there, and shows the river and its town.
    n = 2 ** 16
    x = int((-89.1234 + 180) / 360 * n)
    y = int((1 - math.asinh(math.tan(math.radians(44.4321))) / math.pi) / 2 * n)
    colours = set()
    for dx in range(-2, 3):
        for dy in range(-2, 5):
            palette, rows = a.picture(16, x + dx, y + dy)
            for row in rows:
                colours.update(palette[3 * i:3 * i + 3].hex() for i in set(row))
    expect({"8fc4e8", "ffffff", "d3ccc0", "f0b429"} <= colours, "the finest tiles lack water, streets or houses")
    if pictures:
        (pictures / name).write_bytes(raw)

    # Streets as the device saves them: the tiles as they came, packed, with the town's name.
    service.asked.clear()
    page.select_option("#map-kind", "streets")
    plan = int(re.search(r"([\d,]+) pieces", page.inner_text("#map-plan"))[1].replace(",", ""))
    page.click("#map-make")
    page.wait_for_selector("#map-result:not([hidden])", timeout=240000)
    with page.expect_download() as got:
        page.click("#map-save")
    name, raw = got.value.suggested_filename, Path(got.value.path()).read_bytes()
    a = Archive(raw)
    expect(name == "Ferrybank.pmtiles", f"the streets are called {name}")
    expect(a.packing == (0, 2, 2, 1) and a.zooms == (8, 14), f"the head of the streets says {a.packing} {a.zooms}")
    expect(len(service.asked) == plan == len(set(service.asked)) and len(a.tiles) <= plan, "other streets were asked for")
    expect({"transportation", "place"} <= {layer["id"] for layer in a.about["vector_layers"]}, "the streets name no layers")
    expect(all(service.tile(zxy) == gzip.decompress(a.tiles[number(*zxy)]) for zxy in service.asked[::7]
               if number(*zxy) in a.tiles), "the streets are not what the service gave")
    if pictures:
        (pictures / name).write_bytes(raw)

    # A service that is gone: said in words, and the page can be used again.
    service.failing = 10 ** 6
    page.evaluate("() => { window.setTimeout = (f => (g, ms) => f(g, Math.min(ms, 5)))(window.setTimeout); }")
    page.click("#map-make")
    until(page, STATUS + ".includes('did not answer')")
    expect(page.locator("#map-result").is_hidden() and page.locator("#map-make").is_enabled(),
           "after a failure the page is stuck")
    # An ad blocker that takes the service for a tracker: the page says what to do.
    service.failing, service.blocked = 0, True
    page.click("#map-make")
    until(page, STATUS + ".includes('allow tiles.openfreemap.org')")
    service.blocked = False
    # Far north the largest square is more than the service gives.
    page.fill("#map-place", "78.2, 15.6")
    page.click("#map-go")
    page.select_option("#map-size", "80")
    expect("Choose a smaller one" in page.inner_text("#map-plan") and page.locator("#map-make").is_disabled(),
           "a square beyond the service's terms is offered")
    return found


# Two memory cards, played by folders of the browser's own private storage.
CARDS = """
window.inserted = 'FIRST';
window.showDirectoryPicker = async () => (await navigator.storage.getDirectory()).getDirectoryHandle(window.inserted, { create: true });
window.onCard = async card => {
  const out = {};
  try {
    const top = await (await navigator.storage.getDirectory()).getDirectoryHandle(card);
    const maps = await (await top.getDirectoryHandle('MESHABLE')).getDirectoryHandle('MAPS');
    for await (const [name, file] of maps.entries()) out[name] = (await file.getFile()).size;
  } catch (e) { out.error = e.name; }
  window.answer = out;
};
"""


def check_cards(context, url, pictures):
    """A continent from the website onto a card, and from that card onto another."""
    found = []

    def expect(ok, what):
        if not ok:
            found.append(what)

    context.add_init_script(CARDS)
    page = context.new_page()
    page.on("pageerror", lambda e: found.append(f"script error: {e}"))
    page.goto(url + "/maps")

    def on_card(card):
        page.evaluate("card => { window.answer = null; window.onCard(card); }", card)
        until(page, "() => window.answer")
        return page.evaluate("() => window.answer")
    says = "() => document.getElementById('card-status').textContent"

    def told(part, step):
        look = f"() => document.getElementById('card-status').textContent.includes({json.dumps(part)})"
        until(page, look)
        expect(page.evaluate(look), f"{step}: {page.evaluate(says)}")
    page.click("#card-pick")
    told("No map on it yet", "a new card")
    page.click('[data-continent="Antarctica"]')
    told("Antarctica is on the card", "a continent")
    size = int(page.get_attribute('[data-continent="Antarctica"]', "data-bytes"))
    expect(on_card("FIRST") == {"Antarctica.pmtiles": size}, f"the first card holds {on_card('FIRST')}")
    page.click('[data-continent="Antarctica"]')
    told("already", "the same again")
    page.click("#card-copy")
    told("put the other one in", "reading")
    page.evaluate("() => { window.inserted = 'SECOND'; }")
    page.click("#card-pick")
    told("1 map written", "the other card")
    expect(on_card("SECOND") == {"Antarctica.pmtiles": size}, f"the second card holds {on_card('SECOND')}")
    if pictures:
        page.locator("#computer").screenshot(path=pictures / "maps-card.png")
        page.locator("#hand").screenshot(path=pictures / "maps-hand.png")
        page.locator("#pass").screenshot(path=pictures / "maps-pass.png")
    page.close()
    return found


def check_files(context, url, pictures):
    """Routes, a map and a damaged file on the page /files, with nothing sent anywhere."""
    found, asked = [], []
    page = context.new_page()
    page.on("pageerror", lambda e: found.append(f"script error: {e}"))
    page.goto(url + "/files")
    page.on("request", lambda r: None if "/favicon" in r.url else asked.append(r.url))

    def route(name, lon):
        steps = "".join(f'<trkpt lat="{41.0 + i / 100:.4f}" lon="{lon + (i % 7) / 100:.4f}">'
                        f"<time>2026-12-{30 if lon < -88 else 29}T{i // 60 + 15}:{i % 60:02}:00Z</time></trkpt>"
                        for i in range(90))
        return {"name": name, "mimeType": "", "buffer":
                f"<gpx><trk><name>{name}</name><trkseg>{steps}</trkseg></trk></gpx>".encode()}
    page.set_input_files("#files-pick", [
        route("Rex.gpx", -89.0), route("Alex.GPX", -87.5),
        {"name": "Broken.pmtiles", "mimeType": "", "buffer": b"no map"}])
    page.set_input_files("#files-pick", ROOT / "backend/continents/north-america.pmtiles")
    until(page, "() => document.getElementById('files-status').textContent.includes('1 map')")
    page.wait_for_timeout(1500)
    colours = """() => { const c = document.getElementById('files-view'), d = c.getContext('2d')
        .getImageData(0, 0, c.width, c.height).data, n = {};
        for (let i = 0; i < d.length; i += 4) { const k = [d[i], d[i + 1], d[i + 2]].join(); n[k] = (n[k] || 0) + 1; }
        return n; }"""
    seen = page.evaluate(colours)
    if seen.get("224,33,138", 0) < 100:
        found.append(f"the newest route is not on the map: {len(seen)} colours")
    if seen.get("28,88,122", 0) < 500:
        found.append("Lake Michigan is not on the map")
    listed = page.locator("#files-routes li").all_text_contents()
    if len(listed) != 2 or "Rex.gpx" not in listed[0] or "90 places" not in listed[0]:
        found.append(f"routes listed: {listed}")
    page.locator("#files-slide").evaluate("e => { e.value = 40; e.dispatchEvent(new Event('input')); }")
    if page.evaluate(colours).get("255,195,74", 0) < 50:
        found.append("the moment on the route is not shown")
    page.locator("#files-routes input").nth(1).check()
    if pictures:
        page.locator("article").screenshot(path=pictures / "files-open.png")
    if asked:
        found.append(f"asked for {asked}")
    page.close()
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n", 1)[0])
    parser.add_argument("--pictures", type=Path, help="directory for a picture of the page and the file")
    parser.add_argument("--fixture", action="store_true", help="also write firmware/tests/town_map.hpp")
    args = parser.parse_args(argv)
    if args.pictures:
        args.pictures.mkdir(parents=True, exist_ok=True)
    service = Service()
    try:
        with visit(application()) as (browser, url):
            page = browser.new_page(viewport={"width": 1100, "height": 900})
            page.route(SERVICE + "**", service.answer)
            found = check(page, service, url, args.pictures)
            found += check_cards(browser.new_context(viewport={"width": 1100, "height": 900}), url, args.pictures)
            found += check_files(browser.new_context(viewport={"width": 1100, "height": 900}), url, args.pictures)
            if args.fixture:
                write_fixture(page, service)
    finally:
        service.node.kill()
    for problem in found:
        print(f"/maps: {problem}")
    print("a map made in the browser: " + (f"{len(found)} problems" if found else "nothing wrong"))
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
