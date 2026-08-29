#!/usr/bin/env python3
"""決定論リプレイを回して、最終状態が期待どおりかを見る。

    python tools/check_replay.py <exe のあるディレクトリ>

リファクタのあとは必ずこれを通すこと。**demo が本体**で、smoke と mech は
入口の確認にすぎない。smoke と mech は 1 ラインも消さないので、消去まわりを
壊しても素通りする（実際に一度それで気づかず壊した）。demo は AI が 90 秒
自動で打ち、30 回消して 23 万点を取るところまで通す。

初回は expected.json が無いので、そのときの結果を基準として書き出す。
以後はそれと突き合わせる。基準を更新したいときは expected.json を消す。
"""
import io
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

# (名前, 台本, 追加引数)
CASES = [
    ("smoke", "scripts/smoke.txt", []),
    ("mech", "scripts/mech_test.txt", []),
    ("demo", "scripts/demo_long.txt", ["--demo"]),
]

DONE = re.compile(r"replay done: frames=(\d+) score=(-?\d+) pieces=(\d+) yaruki=(-?\d+) "
                  r"particles=(\d+) state=(\w+)")


def run_case(exe_dir, name, script, extra):
    mtrr = os.path.join(exe_dir, name + ".mtrr")
    ref = os.path.join(exe_dir, "base.mtrr")
    if not os.path.isfile(ref):
        raise SystemExit(f"参照 .mtrr がない: {ref}\n"
                         "  一度 --record で作る: fluidtetris.exe --minimized --record base.mtrr")
    subprocess.run([sys.executable, os.path.join(ROOT, "make_replay.py"),
                    os.path.join(ROOT, script), mtrr, "--ref", ref],
                   check=True, stdout=subprocess.DEVNULL)
    out = subprocess.run([os.path.join(exe_dir, "fluidtetris.exe"), "--minimized",
                          "--replay", name + ".mtrr"] + extra,
                         cwd=exe_dir, capture_output=True, text=True, errors="replace").stdout
    m = DONE.search(out)
    if m is None:
        raise SystemExit(f"{name}: replay done の行が出ない\n{out[-500:]}")
    keys = ("frames", "score", "pieces", "yaruki", "particles", "state")
    return dict(zip(keys, m.groups()))


def main():
    exe_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "build_v21/out/fluidtetris")
    got = {name: run_case(exe_dir, name, script, extra) for name, script, extra in CASES}

    path = os.path.join(ROOT, "scripts", "expected.json")
    if not os.path.isfile(path):
        io.open(path, "w", encoding="utf-8", newline="\n").write(
            json.dumps(got, indent=2, ensure_ascii=False) + "\n")
        print(f"基準を書き出した: {path}")
        for name, v in got.items():
            print(f"  {name}: {v}")
        return 0

    want = json.loads(io.open(path, encoding="utf-8").read())
    bad = 0
    for name in want:
        if got.get(name) != want[name]:
            bad += 1
            print(f"[{name}] 不一致")
            print(f"  期待: {want[name]}")
            print(f"  実際: {got.get(name)}")
        else:
            print(f"[{name}] 一致 {got[name]}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
