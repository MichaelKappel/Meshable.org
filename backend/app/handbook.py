"""Deterministic, script-free offline guide assembled from the canonical public pages."""
from base64 import b64encode
from hashlib import sha256
from html import escape
import re
from urllib.parse import urlsplit

ORIGIN = 'https://meshable.org'
CSS = '''*{box-sizing:border-box}html{scroll-behavior:auto}body{font:16px/1.65 system-ui,sans-serif;background:#f2f5f4;color:#162b2b;margin:0}main{max-width:960px;margin:auto;padding:clamp(16px,4vw,48px)}a{color:#075c50;overflow-wrap:anywhere}a:focus-visible{outline:3px solid #a45f00;outline-offset:3px}h1,h2,h3,h4,h5{line-height:1.25;overflow-wrap:anywhere}h1{font-size:clamp(2rem,5vw,3.4rem);margin:.3em 0}h2{font-size:1.75rem}h3{font-size:1.3rem}p,li{max-width:85ch}header,.guide-part,.contents{background:white;border:1px solid #cddbd7;border-radius:12px;padding:clamp(16px,3vw,32px);margin:0 0 20px}.notice{border-left:4px solid #a45f00;background:#fff8e8;padding:12px 16px}.action,.secondary{display:inline-block;padding:.3rem .8rem .3rem 0}.eyebrow{font-size:.78rem;letter-spacing:.08em;text-transform:uppercase;font-weight:700;color:#38635c}.identity{font-family:monospace;overflow-wrap:anywhere;font-size:.85rem}.contents ul{padding-left:1.5em}.chapter-topic-list{margin-top:.25em}.manual-nav>h3:first-child,.manual-nav>ul,.chapter-next,.lesson-controls,.pager-bottom,.pager-top{display:none}.manual-nav .on-page{background:#e9f1ee;padding:10px 18px;border-radius:8px}.panel{margin-bottom:1em}.screen-capture,pre{white-space:pre-wrap;overflow-wrap:anywhere;background:#12262a;color:#e0f5e8;border-radius:8px;padding:14px;font:14px/1.5 ui-monospace,monospace}code{overflow-wrap:anywhere}table{border-collapse:collapse;width:100%;font-size:.9rem;table-layout:fixed;overflow-wrap:anywhere}td,th{padding:8px;border:1px solid #cddbd7;text-align:left;vertical-align:top}details{border:1px solid #cddbd7;padding:8px 12px;margin:.6em 0}summary{cursor:pointer;font-weight:600}.back{display:block;margin-top:1em}.skip{position:absolute;left:-9999px}.skip:focus{position:static}footer{font-size:.9rem;color:#38635c}button{display:none}@media print{body{background:white;font-size:11pt}main{max-width:none;padding:0}.guide-part{border:0;border-radius:0;padding:0;break-before:page}.contents,header{border:0;padding:0}pre,.screen-capture{background:white;color:black;border:1px solid #aaa}h2,h3,h4{break-after:avoid}a{color:black}details:not([open])>*:not(summary){display:block}.back,.skip{display:none}}'''
STYLE_HASH = b64encode(sha256(CSS.encode('utf-8')).digest()).decode('ascii')
POLICY = ("default-src 'none'; style-src 'sha256-" + STYLE_HASH +
          "'; script-src 'none'; connect-src 'none'; object-src 'none'; base-uri 'none'; form-action 'none'")


def parts(chapters):
    return tuple(('/docs/' + slug, 'chapter-' + slug, title) for slug, title, _ in chapters) + (
        ('/tour', 'tour', 'Recorded interface tour'),
        ('/learn', 'practice', 'Guided practice'),
        ('/devices', 'compatibility', 'Device compatibility'),
        ('/status', 'status', 'Feature maturity and project status'),
        ('/build-readiness', 'build-readiness', 'Native build readiness and integration review'),
        ('/recovery', 'recovery', 'Recovery guidance'),
        ('/disclaimer', 'safety', 'Safety and disclaimer'),
    )


def render(page, chapters, version, build, package_match):
    """Use only trusted, explicitly selected canonical HTML fragments; no user content."""
    entries = parts(chapters)
    prefixes = {path: prefix for path, prefix, _ in entries}
    blocks = []
    for path, prefix, title in entries:
        source = page(path)
        content = source.split('<!-- MAIN_START -->', 1)[-1] if '<!-- MAIN_START -->' in source else source.split('<main class="wrap" id="main" tabindex="-1">', 1)[1]
        content = content.split('</main>', 1)[0].replace('<!-- MAIN_END -->', '')
        content = re.sub(r'<script\b[^>]*>.*?</script>', '', content, flags=re.S | re.I)
        # Pictures and sounds need the website; their captions and words stay.
        content = re.sub(r'<img\b[^>]*>|<button [^>]*data-chime[^>]*>.*?</button>|<label class="sound-volume">.*?</label>', '', content, flags=re.S)
        # All canonical IDs are literal, double-quoted; prefix them to avoid collisions.
        content = re.sub(r'(?<=\s)id="([^"]+)"', lambda m: f'id="{prefix}--{m[1]}"', content)
        def link(match):
            raw = match[1]
            target = urlsplit(raw)
            if target.scheme or target.netloc:
                if target.scheme != 'https' and target.scheme != 'http':
                    raise ValueError('Unexpected handbook link scheme')
                return match[0]
            target_path = target.path or path
            if target_path == '/docs':
                return 'href="#contents"'
            if target_path in prefixes and not target.query:
                fragment = '--' + target.fragment if target.fragment else ''
                return f'href="#{prefixes[target_path]}{fragment}"'
            if not target_path.startswith('/'):
                raise ValueError('Unexpected relative handbook link')
            return 'href="' + ORIGIN + raw + '"'
        content = re.sub(r'(?<=\s)href="([^"]+)"', link, content)
        content = re.sub(r'<(/?)h([1-5])(?=[ >])', lambda m: '<' + m[1] + 'h' + str(int(m[2])+1), content)
        # Printed lessons should show reproduction commands and answers without JS.
        content = content.replace('<details>', '<details open>')
        blocks.append(f'<section class="guide-part" id="{prefix}">{content}<a class="back" href="#contents">↑ Back to contents</a></section>')
    contents = ''.join(f'<li><a href="#{prefix}">{escape(title)}</a></li>' for _, prefix, title in entries)
    state = 'Package identity matches at generation time.' if package_match else 'WARNING: package identity mismatch at generation time; obtain a verified matching copy.'
    return ('<!doctype html><html lang="en"><head><meta charset="utf-8">'
            '<meta name="viewport" content="width=device-width, initial-scale=1">'
            f'<meta name="meshable-project-version" content="{escape(version, quote=True)}">'
            f'<meta name="meshable-build" content="{escape(build, quote=True)}">'
            f'<meta http-equiv="Content-Security-Policy" content="{escape(POLICY, quote=True)}">'
            f'<title>Offline field guide v{escape(version)} | Meshable OS</title><style>{CSS}</style></head>'
            '<body><a class="skip" href="#main">Skip to content</a><main id="main"><header>'
            '<p class="eyebrow">MESHABLE / OFFLINE REFERENCE</p><h1>Meshable OS offline field guide</h1>'
            f'<p><strong>Meshable OS v{escape(version)} · Pre-alpha</strong></p><p class="identity">Build: {escape(build)}</p><p>{state}</p>'
            '<div class="notice"><strong>Read before use</strong><p>This is a saved documentation snapshot, not firmware or a live device interface. Host simulator only; no approved installation, native radio operation or physical recovery. Do not rely on Meshable for emergency communications.</p></div>'
            '<p>Save this HTML file and open it without a connection, or print it using your browser. The chapters, recordings and contents are included. Links to external websites require internet and may show a different version. Check the matching source and <a href="https://meshable.org/deployment">current deployment</a> when online.</p></header>'
            f'<nav class="contents" id="contents" aria-label="Field guide contents"><h2>Contents</h2><ol>{contents}</ol></nav>'
            + ''.join(blocks) + '<footer>Meshable OS · Versioned offline documentation · No scripts, remote assets, device access or telemetry.</footer></main></body></html>')
