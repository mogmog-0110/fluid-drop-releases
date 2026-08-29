#!/usr/bin/env python3
"""assets/hud.html から web 版のページを組み立てる。

    python tools/compose_web_shell.py <出力ディレクトリ>

Windows 版では HUD は CEF が別レイヤに描き、C++ 側の描画に重ねていた。ブラウザでは
HUD がページそのものになる。canvas を後ろへ敷き、HUD をその上に載せるだけで
同じ画面になる。HTML と CSS は 1 文字も書き換えない。追記だけで済ませる。
"""
import io
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# CEF は 960x720 の面へ透過で描いていたので、body の寸法指定がそのまま効いた。
# ブラウザでは画面の真ん中へ置きたいので、外側にもう 1 枚だけ足す。
EXTRA_CSS = """
/* ── ブラウザ用の追記（CEF では要らなかった分）── */
html { background: #f2f2f0; }
body { position: relative; margin: 0 auto; }
#canvas {
  position: absolute; left: 0; top: 0; width: 960px; height: 720px;
  display: block; z-index: 0;
}
/* HUD は canvas の上。ただしクリックは canvas へ通す（操作はキーと canvas 側） */
body > *:not(#canvas) { z-index: 1; }
#paneL, #paneR, #paneT, #paneB, #frame { pointer-events: none; }
/* タイトルは最初の描画から出しておく。HUD の更新は 6 フレームに 1 回なので、
   既定の display:none のままだと、それまで素の盤面が見えてしまう */
#title { display: flex; }
"""


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build_web")
    assets = os.path.join(ROOT, "assets")
    os.makedirs(out, exist_ok=True)

    html = io.open(os.path.join(assets, "hud.html"), encoding="utf-8").read()
    if "<body>" not in html:
        raise SystemExit("hud.html に <body> が無い")
    html = html.replace(
        "<body>",
        '<body>\n  <canvas id="canvas" width="960" height="720" tabindex="0"></canvas>', 1)
    html = html.replace(
        '<link rel="stylesheet" href="hud.css">',
        '<link rel="stylesheet" href="hud.css">\n<style>' + EXTRA_CSS + "</style>", 1)
    html = html.replace("</body>", '  <script src="fluiddrop.js"></script>\n</body>', 1)
    io.open(os.path.join(out, "index.html"), "w", encoding="utf-8", newline="\n").write(html)

    for name in ("hud.css", "hud.js"):
        shutil.copy2(os.path.join(assets, name), os.path.join(out, name))
    for sub in ("fonts", "img"):
        src = os.path.join(assets, sub)
        if os.path.isdir(src):
            shutil.copytree(src, os.path.join(out, sub), dirs_exist_ok=True)
    print(f"{out}/index.html を作った")
    return 0


if __name__ == "__main__":
    sys.exit(main())
