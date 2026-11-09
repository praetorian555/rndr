#!/usr/bin/env python3
"""
Run web_platform_test, or another test page, in a headless Chromium browser and report its checks.

The web backend needs a page, which Node does not have, so the test is a page of its own: web-platform-test.html drives
the backend with synthetic DOM events and reports each check to /log. This serves the build's bin directory, opens the
page once per device pixel ratio in a browser with a fresh profile, and exits 1 if a check failed or the page never
finished.

    builder build web_platform_test --platform=web --build-dir=build/builder
    python test/web/run-web-platform-test.py build/builder/web-wasm64-debug/bin

Another page that reports the same way, with PASS and FAIL lines and a last DONE line to /log, runs with --page.
web_bake_test is one: it reads the baked shader layouts back from the GPU, and the device pixel ratio does not matter to
it.

    builder build web_bake_test --platform=web --build-dir=build/builder
    python test/web/run-web-platform-test.py build/builder/web-wasm64-debug/bin --page web_bake_test.html --scales 1

The browser is Edge or Chrome where they install by default, or RNDR_TEST_BROWSER.
"""

import argparse
import http.server
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import threading
import urllib.parse

DEFAULT_PAGE = 'web_platform_test.html'
TIMEOUT_SECONDS = 90


def find_browser():
    candidates = [os.environ.get('RNDR_TEST_BROWSER', '')]
    if sys.platform == 'win32':
        for root in (os.environ.get('ProgramFiles(x86)', ''), os.environ.get('ProgramFiles', ''), os.environ.get('LOCALAPPDATA', '')):
            candidates.append(os.path.join(root, 'Microsoft', 'Edge', 'Application', 'msedge.exe'))
            candidates.append(os.path.join(root, 'Google', 'Chrome', 'Application', 'chrome.exe'))
    elif sys.platform == 'darwin':
        candidates.append('/Applications/Google Chrome.app/Contents/MacOS/Google Chrome')
        candidates.append('/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge')
    for name in ('google-chrome', 'chromium', 'chromium-browser', 'microsoft-edge'):
        candidates.append(shutil.which(name) or '')
    return next((path for path in candidates if path and os.path.isfile(path)), None)


def run_page(bin_dir, page, browser, scale):
    """Open the page at one device pixel ratio. @return (lines, finished)."""
    lines = []
    done = threading.Event()

    class Handler(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *args, **kwargs):
            super().__init__(*args, directory=bin_dir, **kwargs)

        def end_headers(self):
            # A stale script from an earlier run would test the old build.
            self.send_header('Cache-Control', 'no-store')
            super().end_headers()

        def do_GET(self):
            if self.path.startswith('/log?'):
                text = urllib.parse.unquote(self.path[len('/log?'):])
                lines.append(text)
                if text.startswith('DONE'):
                    done.set()
                self.send_response(204)
                self.end_headers()
                return
            super().do_GET()

        def log_message(self, *args):
            pass

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    profile = tempfile.mkdtemp(prefix='rndr-web-test-')
    url = f'http://127.0.0.1:{server.server_address[1]}/{page}?report'
    # --headless=new ticks requestAnimationFrame in real time; --virtual-time-budget would not tick it at all.
    command = [browser, '--headless=new', '--user-data-dir=' + profile, '--force-device-scale-factor=' + scale, '--no-first-run',
               '--no-default-browser-check', url]
    process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=sys.platform != 'win32')
    finished = done.wait(TIMEOUT_SECONDS)
    stop_browser(process, profile)
    server.shutdown()
    shutil.rmtree(profile, ignore_errors=True)
    return lines, finished


def stop_browser(process, profile):
    """The browser forks helpers that outlive the process started, so stop every process using the profile."""
    if sys.platform == 'win32':
        script = ("Get-CimInstance Win32_Process | Where-Object { $_.CommandLine -like '*" + profile.replace("'", "''") +
                  "*' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }")
        subprocess.run(['powershell', '-NoProfile', '-Command', script], check=False)
        process.kill()
    else:
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
    process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('bin_dir', help='the build\'s bin directory, holding the page and its .js and .wasm')
    parser.add_argument('--page', default=DEFAULT_PAGE, help=f'the page to open in bin_dir (default {DEFAULT_PAGE})')
    parser.add_argument('--scales', default='1,2', help='device pixel ratios to run at, comma separated (default 1,2)')
    parser.add_argument('--verbose', action='store_true', help='print every check, not only the failures')
    arguments = parser.parse_args()

    bin_dir = os.path.abspath(arguments.bin_dir)
    page_path = os.path.join(bin_dir, arguments.page)
    if not os.path.isfile(page_path):
        print(f'error: {page_path} does not exist; build its target for the web first', file=sys.stderr)
        return 2
    browser = find_browser()
    if browser is None:
        print('error: no Edge or Chrome found; set RNDR_TEST_BROWSER to a Chromium browser', file=sys.stderr)
        return 2

    failures = 0
    for scale in arguments.scales.split(','):
        lines, finished = run_page(bin_dir, arguments.page, browser, scale)
        for line in lines:
            if arguments.verbose or not line.startswith('PASS'):
                print(f'[{scale}x] {line}')
        if not finished:
            print(f'[{scale}x] FAIL the page did not finish within {TIMEOUT_SECONDS} s')
        if not finished or any(line.startswith('FAIL') for line in lines):
            failures += 1
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
