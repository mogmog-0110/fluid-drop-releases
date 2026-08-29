"""WGSL をブラウザの WebGPU に食わせて、コンパイルの診断だけを取る。

    python tools/wgsl_check.py src/web/wgsl_common.wgsl src/web/wgsl_*.wgsl

kernels.wgsl は `//!kernel <名前>` の行で区切られている。各断片の前に common を
連結して shader module を作り、getCompilationInfo() のエラーを表示する。
実行までは行かない。書いた側から構文と型を潰すための道具。
"""
import base64
import functools
import http.server
import json
import os
import subprocess
import sys
import tempfile
import time
import urllib.request

import threading

import websocket

CHROME = r"C:\Program Files\Google\Chrome\Application\chrome.exe"
PORT = 9232


def split_kernels(text):
    out, name, buf = [], None, []
    for line in text.splitlines(True):
        if line.startswith("//!kernel "):
            if name:
                out.append((name, "".join(buf)))
            name, buf = line.split(None, 1)[1].strip(), []
        else:
            buf.append(line)
    if name:
        out.append((name, "".join(buf)))
    return out


def main():
    common = open(sys.argv[1], encoding="utf-8").read()
    kernels = []
    for path in sys.argv[2:]:
        kernels += split_kernels(open(path, encoding="utf-8").read())
    payload = [{"name": n, "code": common + "\n" + b} for n, b in kernels]

    # WebGPU は secure context でしか出てこない。about:blank では navigator.gpu が
    # 生えないので、localhost で 1 枚だけ配る。
    root = os.path.dirname(os.path.abspath(sys.argv[0]))
    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=root)
    httpd = http.server.ThreadingHTTPServer(("127.0.0.1", 8261), handler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()

    profile = os.path.join(tempfile.gettempdir(), "wgsl_check_profile")
    proc = subprocess.Popen([
        CHROME, "--headless=new", "--enable-unsafe-webgpu",
        f"--remote-debugging-port={PORT}", "--remote-allow-origins=*",
        "--no-first-run", "--user-data-dir=" + profile,
        "http://127.0.0.1:8261/wgsl_check_blank.html",
    ], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        ws_url = None
        for _ in range(60):
            try:
                tabs = json.loads(urllib.request.urlopen(f"http://127.0.0.1:{PORT}/json").read())
                ws_url = next(t for t in tabs if t["type"] == "page")["webSocketDebuggerUrl"]
                break
            except Exception:
                time.sleep(0.5)
        if ws_url is None:
            print("Chrome につながりません", file=sys.stderr)
            return 2
        ws = websocket.create_connection(ws_url, timeout=120)
        n = [0]

        def send(method, **params):
            n[0] += 1
            ws.send(json.dumps({"id": n[0], "method": method, "params": params}))
            while True:
                msg = json.loads(ws.recv())
                if msg.get("id") == n[0]:
                    if "error" in msg:
                        raise RuntimeError(msg["error"])
                    return msg.get("result", {})

        send("Runtime.enable")
        b64 = base64.b64encode(json.dumps(payload).encode()).decode()
        js = """
        (async () => {
          if (!navigator.gpu) { return JSON.stringify([{name: 'WebGPU', msgs: ['navigator.gpu が無い']}]); }
          const list = JSON.parse(new TextDecoder().decode(
            Uint8Array.from(atob("%s"), c => c.charCodeAt(0))));
          const adapter = await navigator.gpu.requestAdapter();
          const device = await adapter.requestDevice();
          const out = [];
          for (const k of list) {
            device.pushErrorScope('validation');
            const mod = device.createShaderModule({code: k.code});
            const info = await mod.getCompilationInfo();
            await device.popErrorScope();
            const msgs = info.messages
              .filter(m => m.type !== 'info')
              .map(m => `${m.type} ${m.lineNum}:${m.linePos} ${m.message}`);
            out.push({name: k.name, msgs});
          }
          return JSON.stringify(out);
        })()
        """ % b64
        r = send("Runtime.evaluate", expression=js, awaitPromise=True, returnByValue=True)
        res = r.get("result", {})
        val = res.get("value")
        if not isinstance(val, str):
            print("実行に失敗:", json.dumps(r)[:800])
            return 2
        results = json.loads(val)
        bad = 0
        for k in results:
            if k["msgs"]:
                bad += 1
                print(f"[{k['name']}]")
                for m in k["msgs"][:6]:
                    print("   " + m.replace("\n", "\n   "))
            else:
                print(f"[{k['name']}] OK")
        return 1 if bad else 0
    finally:
        proc.terminate()
        httpd.shutdown()


if __name__ == "__main__":
    sys.exit(main())
