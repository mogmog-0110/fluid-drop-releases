#!/usr/bin/env python3
"""wgsl_*.wgsl を C++ の生文字列ヘッダにまとめる。

    python tools/embed_wgsl.py <出力.inc> <common.wgsl> <kernels.wgsl> [...]

WGSL をテキストのまま置いておくと、配布時に取りこぼす。かといって C++ の中に
直接書くと編集のたびに WGSL の構文検査 (tools/wgsl_check.py) へ渡しづらい。
別ファイルのまま書いて、ビルド時にここで埋め込む。

kernels ファイルは `//!kernel <名前>` で区切られている。名前は
kWgsl<キャメルケース> という定数名になる。
"""
import io
import re
import sys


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


def cpp_name(kernel):
    return "kWgsl" + kernel[0].upper() + kernel[1:]


def main():
    out_path, common_path = sys.argv[1], sys.argv[2]
    parts = [("common", io.open(common_path, encoding="utf-8").read())]
    for p in sys.argv[3:]:
        parts += split_kernels(io.open(p, encoding="utf-8").read())

    lines = ["// tools/embed_wgsl.py が生成する。直接編集しない。",
             "// 元は src/web/wgsl_*.wgsl。", ""]
    for name, body in parts:
        if ')wgsl"' in body:
            raise SystemExit(f"{name}: 生文字列の終端と同じ並びが本文にある")
        lines.append(f'constexpr const char* {cpp_name(name)} = R"wgsl(')
        lines.append(body.rstrip())
        lines.append(')wgsl";')
        lines.append("")
    io.open(out_path, "w", encoding="utf-8", newline="\n").write("\n".join(lines))
    print(f"{out_path}: {len(parts)} 本を埋め込んだ")
    return 0


if __name__ == "__main__":
    sys.exit(main())
