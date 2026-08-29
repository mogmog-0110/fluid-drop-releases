#!/usr/bin/env python3
"""web 版をローカルで配る。

    python tools/serve_web.py

止めるまで居座る。表示された URL をブラウザで開く。

file:// で直接開くことはできない。WebGPU は secure context でしか
navigator.gpu が生えず、ブラウザによっては file:// をそこに含めないため。
localhost なら確実に入る。
"""
import functools
import http.server
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 8080


def main():
    out = os.path.join(ROOT, "build_web")
    if not os.path.isfile(os.path.join(out, "index.html")):
        print("build_web/index.html が無い。先に python tools/build_web.py", file=sys.stderr)
        return 1
    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=out)
    httpd = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), handler)
    print(f"http://127.0.0.1:{PORT}/  （Ctrl+C で止める）")
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        print()
    return 0


if __name__ == "__main__":
    sys.exit(main())
