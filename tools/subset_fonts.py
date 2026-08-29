#!/usr/bin/env python3
"""web 版のフォントを、実際に出る文字だけに絞る。

    python tools/subset_fonts.py <出力ディレクトリ>

M PLUS Rounded 1c は 1 本 3.5 MB ある。ゲームが出す文字はたかだか数百なので、
そのまま配ると読み込みのほとんどがフォント待ちになる。HUD の HTML と JS、
それに C++ 側が組み立てる文字列から使う文字を集めて詰め直す。

集め漏れると豆腐（□）になる。**新しい文言を足したらここも見直すこと。**
"""
import io
import os
import re
import sys

from fontTools import subset

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# 文言を持っているファイル。C++ 側は HUD へ渡す語（相の名前など）を作る
SOURCES = ["assets/hud.html", "assets/hud.js", "src/HudBridge.cpp"]

# 文字を集めきれない分の保険。数字と記号、よく出るかなは常に入れる
ALWAYS = ("0123456789.,:/%×+-()（）「」、。・ →←↑↓▶♪"
          "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
          "abcdefghijklmnopqrstuvwxyz"
          "あいうえおかきくけこさしすせそたちつてとなにぬねのはひふへほまみむめもやゆよらりるれろわをん"
          "がぎぐげござじずぜぞだぢづでどばびぶべぼぱぴぷぺぽっゃゅょー"
          "アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワヲン"
          "ガギグゲゴザジズゼゾダヂヅデドバビブベボパピプペポッャュョ")


def collect():
    chars = set(ALWAYS)
    for rel in SOURCES:
        p = os.path.join(ROOT, rel)
        if not os.path.isfile(p):
            continue
        text = io.open(p, encoding="utf-8").read()
        # HTML のタグと JS のコードも混ざるが、余分な英数字が入るだけで害はない
        chars.update(re.findall(r"[^\x00-\x1f]", text))
    return "".join(sorted(chars))


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build_web", "fonts")
    os.makedirs(out_dir, exist_ok=True)
    text = collect()
    total_before = total_after = 0
    for name in ("MPLUSRounded1c-Black.ttf", "MPLUSRounded1c-Bold.ttf", "promptfont.ttf"):
        src = os.path.join(ROOT, "assets", "fonts", name)
        dst = os.path.join(out_dir, name)
        args = [src, f"--output-file={dst}", f"--text={text}",
                "--layout-features=*", "--no-hinting", "--desubroutinize"]
        subset.main(args)
        before, after = os.path.getsize(src), os.path.getsize(dst)
        total_before += before
        total_after += after
        print(f"  {name}: {before // 1024} KB -> {after // 1024} KB")
    print(f"合計 {total_before // 1024} KB -> {total_after // 1024} KB "
          f"（{len(text)} 文字を残した）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
