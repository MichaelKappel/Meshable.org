"""Optional real Chromium smoke test; requires existing Playwright and Chromium.
Run from any cwd: python tools/check_browser.py. No production dependency.
"""
from pathlib import Path
import sys
import hashlib
import os
import shutil
from threading import Thread
from wsgiref.simple_server import make_server

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'backend'))
import runpy
application = runpy.run_path(str(Path(__file__).resolve().parents[1] / "backend/passenger_wsgi.py"))["application"]
from playwright.sync_api import sync_playwright


def until(page, script, arg=None, seconds=15):
    """Polls the page. Playwright's own wait re-evaluates its text inside the
    page, which our content policy blocks unless the first look succeeds."""
    for _ in range(seconds * 20):
        if page.evaluate(script, arg):
            return
        page.wait_for_timeout(50)
    raise AssertionError('Not reached: ' + script)


with make_server('127.0.0.1', 0, application) as server:
    worker = Thread(target=server.serve_forever, daemon=True)
    worker.start()
    try:
        with sync_playwright() as p:
            executable = os.environ.get('CHROMIUM_PATH') or shutil.which('chromium') or shutil.which('google-chrome')
            browser = p.chromium.launch(**({'executable_path': executable} if executable else {}))
            try:
                for width in (1200, 390):
                    page = browser.new_page(viewport={'width': width, 'height': 900})
                    errors = []
                    page.on('pageerror', lambda error: errors.append(str(error)))
                    for route in ('/', '/tour', '/deployment'):
                        page.goto(f'http://127.0.0.1:{server.server_port}' + route)
                        assert page.locator('meta[name=meshable-project-version]').get_attribute('content')
                        assert page.evaluate('document.documentElement.scrollWidth <= window.innerWidth')
                    page.goto(f'http://127.0.0.1:{server.server_port}/tools/deployment-check')
                    # Browser transport verification with synthetic bytes (not valid ZIPs;
                    # archive semantics are separately checked in the panel preflight).
                    prefix = 'Meshable-v0.1.192-'
                    transport = {prefix+'Part-1-of-2.zip':b'first',prefix+'Part-2-of-2.zip':b'second',prefix+'Combined-File-Manifest.tsv':b'fixture manifest'}
                    checksums = ''.join(f'{hashlib.sha256(data).hexdigest()}  {name}\n' for name,data in transport.items()).encode()
                    def selected(name, data):
                        return {'name':name,'mimeType':'application/octet-stream','buffer':data}
                    page.locator('#pair-checksums').set_input_files(selected('SHA256SUMS.txt',checksums))
                    page.locator('#pair-archives').set_input_files([selected('renamed (2).zip',b'second'),selected('renamed (1).zip',b'first')])
                    page.locator('#pair-manifest').set_input_files(selected('Combined-File-Manifest.tsv',b'fixture manifest'))
                    page.click('#pair-verify')
                    until(page, 'document.getElementById("pair-result").textContent.includes("both distinct ZIPs")')
                    assert 'update-preflight 0.1.192' in page.locator('#pair-result').inner_text()
                    assert page.evaluate('document.documentElement.scrollWidth <= window.innerWidth')
                    page.click('#pair-clear')
                    assert 'Not verified' in page.locator('#pair-result').inner_text()
                    manifest = Path(__file__).resolve().parents[1] / 'backend/DEPLOYMENT-ID.txt'
                    page.locator('#expected-file').set_input_files(str(manifest))
                    until(page, 'document.getElementById("expected-identity").value.length > 0')
                    page.click('#use-running-identity')
                    page.click('#compare-identities')
                    until(page, 'document.getElementById("identity-result").textContent.includes("agree")')
                    page.click('#clear-identities')
                    assert page.locator('#expected-identity').input_value() == ''
                    assert page.evaluate('document.documentElement.scrollWidth <= window.innerWidth')
                    page.goto(f'http://127.0.0.1:{server.server_port}/learn')
                    lesson = page.locator('#lesson-draft')
                    assert lesson.locator('[data-progress]').inner_text() == 'Step 1 of 4'
                    lesson.locator('[data-next]').click()
                    assert lesson.locator('[data-progress]').inner_text() == 'Step 2 of 4'
                    assert lesson.locator('[data-stage="1"]').is_visible()
                    assert page.locator('#lesson-inbox [data-progress]').inner_text() == 'Step 1 of 4'
                    lesson.locator('[data-reset]').click()
                    assert lesson.locator('[data-progress]').inner_text() == 'Step 1 of 4'
                    correction = page.locator('#lesson-edit-queued')
                    assert correction.locator('[data-progress]').inner_text() == 'Step 1 of 4'
                    correction.locator('[data-next]').click()
                    assert 'Keep queued (safe)' in correction.locator('[data-stage="1"]').inner_text()
                    correction.locator('[data-next]').click()
                    assert 'Correct this' in correction.locator('[data-stage="2"]').inner_text()
                    correction.locator('[data-reset]').click()
                    assert correction.locator('[data-progress]').inner_text() == 'Step 1 of 4'
                    page.goto(f'http://127.0.0.1:{server.server_port}/tour')
                    assert page.locator('.screen-capture').count() == 6
                    page.locator('details summary').first.click()
                    assert page.locator('details pre').first.is_visible()
                    page.goto(f'http://127.0.0.1:{server.server_port}/install')
                    # No release on this server: the practice checks count up and stay locked.
                    # (The real installer runs end to end in tools/check_installer.py.)
                    count = lambda: page.locator('#prep-progress').evaluate('(el) => el.value')
                    assert count() == 1  # this page is already for one device
                    page.locator('#release-status').get_by_text('No published Meshable firmware').wait_for(state='attached')
                    assert page.locator('#firmware-version').is_disabled()
                    assert page.locator('input[type=file]').count() == 0
                    for box in page.locator('details').all():
                        box.evaluate('(el) => { el.open = true; }')
                    for item in ('variant', 'backup', 'recovery', 'cable'):
                        page.check('#' + item)
                    assert count() == 5
                    page.check('#risk')
                    assert count() == 6
                    assert page.get_by_role('button', name='Connect & install').is_disabled()
                    assert 'Installation remains locked' in page.locator('#prep-status').inner_text()
                    page.uncheck('#variant')
                    assert count() == 1 and not page.locator('#backup').is_checked()
                    assert page.evaluate('document.documentElement.scrollWidth <= window.innerWidth')
                    page.get_by_role('link', name='Advanced: verify a local firmware file (optional)').click()
                    page.locator('#firmware-file').set_input_files({'name':'fixture.bin','mimeType':'application/octet-stream','buffer':b'abc'})
                    expected = 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'
                    until(page, '(hash) => document.getElementById("computed-sha256").textContent === hash', expected)
                    page.fill('#expected-sha256', expected)
                    assert 'Checksum matches' in page.locator('#file-status').inner_text()
                    assert page.locator('button').count() == 0
                    assert not errors, errors
                    page.goto(f'http://127.0.0.1:{server.server_port}/docs')
                    assert page.locator('#manual-search').is_visible()
                    for query in ('inbox', 'backup', 'SDK'):
                        page.fill('#manual-query', query)
                        assert page.locator('#manual-results').inner_text() == '1 of 7 chapters'
                    page.fill('#manual-query', 'no-such-topic')
                    assert page.locator('#manual-empty').is_visible()
                    page.fill('#manual-query', '')
                    assert page.locator('#manual-results').inner_text() == '7 of 7 chapters'
                    page.locator('#manual-chapters').get_by_role('link', name='Simulator: messages and networks', exact=True).click()
                    assert page.get_by_role('heading', name='Simulator: messages and networks', exact=True).is_visible()
                    # v0.1.246: the device chapter plays the device's chimes on a press.
                    page.goto(f'http://127.0.0.1:{server.server_port}/docs/device')
                    page.evaluate('''() => { window.played = []; const start = AudioBufferSourceNode.prototype.start;
                        AudioBufferSourceNode.prototype.start = function () { window.played.push(this.buffer.length); return start.call(this); }; }''')
                    chimes = page.locator('#sound-player button')
                    assert chimes.count() == 5 and chimes.first.is_visible()
                    for button in chimes.all():
                        button.click()
                    assert page.evaluate('window.played') == [5760, 7680, 6400, 2880, 14080]
                    page.locator('#sound-volume').fill('0')
                    assert page.locator('#sound-volume-text').inner_text() == 'off'
                    chimes.first.click()
                    assert page.evaluate('window.played.length') == 5
                    for route in ('/', '/docs/device', '/docs/storage', '/devices', '/support', '/terms', '/privacy'):
                        page.goto(f'http://127.0.0.1:{server.server_port}' + route)
                        assert page.evaluate('document.documentElement.scrollWidth <= window.innerWidth')
                    page.goto(f'http://127.0.0.1:{server.server_port}/status')
                    assert page.locator('#cap-release').is_visible()
                    assert 'Locked' in page.locator('#cap-release').inner_text()
                    page.goto(f'http://127.0.0.1:{server.server_port}/support')
                    assert page.locator('#report-controls').is_visible()
                    assert page.locator('#report-generate').is_disabled()
                    requests = []
                    page.on('request', lambda request: requests.append(request.url))
                    for field in ('env', 'steps', 'expected', 'actual'):
                        page.fill('#report-' + field, 'synthetic ' + field)
                    page.check('#report-review')
                    page.click('#report-generate')
                    assert 'synthetic steps' in page.locator('#report-output').input_value()
                    page.fill('#report-actual', 'changed')
                    assert not page.locator('#report-review').is_checked()
                    assert page.locator('#report-output').input_value() == ''
                    page.click('#report-clear')
                    assert page.locator('#report-env').input_value() == ''
                    assert not requests, requests
                    assert page.evaluate('document.documentElement.scrollWidth <= window.innerWidth')
                    assert not errors, errors
                    page.close()
                print('Chromium installer, manual and support checks passed at desktop and mobile widths.')
            finally:
                browser.close()
    finally:
        server.shutdown()
        worker.join()

# The installer end to end: real page, real esptool-js, simulated ESP32-S3.
import check_installer
with sync_playwright() as p:
    print(f'{check_installer.run(p)} installer scenarios passed.')
