"""WebGPU 有効の headless Chrome でページを開き、待ってから撮る。

    python tools/shot_web.py <ディレクトリ> <ページ> <出力.png> [待つ秒数] [手順]

手順はセミコロン区切りで "key:<code>,<待ち>" か "<x>,<y>,<待ち>"。

**ディレクトリは絶対パスで渡すこと。** 相対パスだと、シェルの作業ディレクトリが
変わった瞬間に配信元が空になり、ページ全体が 404 に化ける。それでも
location.href は指定した URL のままなので、原因が見えにくい。

つなぐ target は URL で選ぶ。type=="page" の先頭を取ると別のタブを撮ることがある。

キャッシュは毎回切る。同じ URL を撮り直すと、ビルドし直した wasm ではなく
前の描画が出てくる（実測で 2 回だまされた）。プロファイルも実行ごとに捨てる。
"""
import base64, functools, http.server, json, os, subprocess, sys, tempfile, threading, time
import urllib.request
import websocket

CHROME = r"C:\Program Files\Google\Chrome\Application\chrome.exe"
PORT, DBG = 8263, 9234


def main():
    root, page, out = sys.argv[1], sys.argv[2], sys.argv[3]
    wait = float(sys.argv[4]) if len(sys.argv) > 4 else 15.0
    steps = sys.argv[5] if len(sys.argv) > 5 else ""

    handler = functools.partial(http.server.SimpleHTTPRequestHandler, directory=root)
    httpd = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), handler)
    httpd.log_message = lambda *a: None
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    proc = subprocess.Popen([
        CHROME, "--headless=new", "--enable-unsafe-webgpu", "--hide-scrollbars",
        "--window-size=1000,900", f"--remote-debugging-port={DBG}",
        "--remote-allow-origins=*", "--no-first-run",
        "--incognito",
        "--user-data-dir=" + os.path.join(tempfile.gettempdir(), "shotweb_profile"),
        f"http://127.0.0.1:{PORT}/{page}",
    ], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        ws_url = None
        for _ in range(60):
            try:
                tabs = json.loads(urllib.request.urlopen(f"http://127.0.0.1:{DBG}/json").read())
                # ページの target は複数出ることがある（favicon の 404 など）。
                # URL で選ばないと、別のタブを撮ってしまう
                ws_url = next(t for t in tabs
                              if t["type"] == "page" and page in t.get("url", ""))["webSocketDebuggerUrl"]
                break
            except Exception:
                time.sleep(0.5)
        ws = websocket.create_connection(ws_url, timeout=180)
        n, console = [0], []

        def send(method, **params):
            n[0] += 1
            ws.send(json.dumps({"id": n[0], "method": method, "params": params}))
            while True:
                m = json.loads(ws.recv())
                if m.get("method") == "Runtime.consoleAPICalled":
                    console.append(m["params"]["type"] + ": " + " ".join(
                        str(a.get("value", a.get("description", "")))
                        for a in m["params"].get("args", [])))
                elif m.get("method") == "Log.entryAdded":
                    e = m["params"]["entry"]
                    console.append(e["level"] + ": " + e.get("text", ""))
                if m.get("id") == n[0]:
                    return m.get("result", {})

        send("Runtime.enable"); send("Log.enable")
        send("Network.enable")
        send("Network.setCacheDisabled", cacheDisabled=True)
        send("Page.enable")
        send("Page.reload", ignoreCache=True)
        time.sleep(wait)
        # 手順は "key:<code>,<待ち>" か "<x>,<y>,<待ち>"
        KEYS = {"Enter": (13, "Enter"), "Space": (32, "Space"),
                "ArrowLeft": (37, "ArrowLeft"), "ArrowRight": (39, "ArrowRight"),
                "ArrowUp": (38, "ArrowUp"), "ArrowDown": (40, "ArrowDown"),
                "KeyX": (88, "KeyX"), "KeyZ": (90, "KeyZ"), "KeyC": (67, "KeyC")}
        for step in (steps.split(";") if steps else []):
            if step.startswith("key:"):
                name, pause = step[4:].split(",")
                code, dom = KEYS[name]
                # 押しっぱなしを 120ms 保つ。keyDown と keyUp を続けて撃つと
                # 60fps のループが一度も「押されている」状態を観測しない
                send("Input.dispatchKeyEvent", type="keyDown", windowsVirtualKeyCode=code,
                     nativeVirtualKeyCode=code, code=dom, key=dom)
                time.sleep(0.12)
                send("Input.dispatchKeyEvent", type="keyUp", windowsVirtualKeyCode=code,
                     nativeVirtualKeyCode=code, code=dom, key=dom)
                time.sleep(float(pause))
            elif step.startswith("scroll:"):
                y, pause = step[7:].split(",")
                send("Runtime.evaluate", expression=f"scrollTo(0,{float(y)})")
                time.sleep(float(pause))
            else:
                x, y, pause = step.split(",")
                for kind in ("mousePressed", "mouseReleased"):
                    send("Input.dispatchMouseEvent", type=kind, x=float(x), y=float(y),
                         button="left", clickCount=1,
                         buttons=1 if kind == "mousePressed" else 0)
                time.sleep(float(pause))
        shot = send("Page.captureScreenshot", format="png")
        open(out, "wb").write(base64.b64decode(shot["data"]))
        print("撮った:", out)
        for line in console[-25:]:
            print("  " + line)
        return 0
    finally:
        proc.terminate(); httpd.shutdown()


if __name__ == "__main__":
    sys.exit(main())
