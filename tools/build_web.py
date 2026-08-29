#!/usr/bin/env python3
"""web (WebGPU) 版をビルドする。

    python tools/build_web.py [--selftest] [--out <dir>]

emsdk と emscripten の場所は環境変数を先に見て、無ければ既知の場所を順に試す。
機械が変わってもそのまま動くようにするため、絶対パスは直値で書かない。
WGSL は tools/embed_wgsl.py でヘッダにしてから C++ に取り込む。
"""
import argparse
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

EMSDK_CANDIDATES = ["E:/emsdk", "D:/emsdk", os.path.expanduser("~/emsdk"), "/opt/emsdk"]
ENGINE_CANDIDATES = ["E:/user/MitiruEngine", "D:/MitiruEngineDev/MitiruEngine",
                     os.path.expanduser("~/MitiruEngine")]


def find_dir(env_name, candidates, marker):
    from_env = os.environ.get(env_name)
    if from_env and os.path.isdir(os.path.join(from_env, marker)):
        return from_env
    for c in candidates:
        if os.path.isdir(os.path.join(c, marker)):
            return c
    return None


def find_empp(emsdk):
    base = os.path.join(emsdk, "upstream", "emscripten")
    for name in ("em++.exe", "em++.bat", "em++"):
        p = os.path.join(base, name)
        if os.path.isfile(p):
            return p
    return shutil.which("em++")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--selftest", action="store_true",
                    help="ゲームではなく物理の疎通テストを作る")
    ap.add_argument("--out", default=os.path.join(ROOT, "build_web"))
    ap.add_argument("--debug", action="store_true")
    args = ap.parse_args()

    emsdk = find_dir("EMSDK", EMSDK_CANDIDATES, "upstream")
    if emsdk is None:
        print("emsdk が見つからない。EMSDK を設定するか候補の場所へ置く", file=sys.stderr)
        return 1
    empp = find_empp(emsdk)
    if empp is None:
        print(f"em++ が見つからない ({emsdk})", file=sys.stderr)
        return 1
    engine = find_dir("MITIRU_ENGINE_ROOT", ENGINE_CANDIDATES, "include")
    if engine is None:
        print("MitiruEngine が見つからない。MITIRU_ENGINE_ROOT を設定する", file=sys.stderr)
        return 1

    os.makedirs(args.out, exist_ok=True)
    inc = os.path.join(ROOT, "src", "web", "WgslSources.inc")
    wgsl = [os.path.join(ROOT, "src", "web", n) for n in
            ("wgsl_common.wgsl", "wgsl_kernels.wgsl", "wgsl_g2p2g.wgsl",
             "wgsl_render.wgsl", "wgsl_composite.wgsl")]
    subprocess.run([sys.executable, os.path.join(ROOT, "tools", "embed_wgsl.py"), inc] + wgsl,
                   check=True)

    gpu = [os.path.join(ROOT, "src", "web", "SimGpuWeb.cpp"),
           os.path.join(ROOT, "src", "SimSetup.cpp")]
    game = [os.path.join(ROOT, "src", n + ".cpp") for n in
            ("GameStep", "FlowControl", "PieceControl", "LineClear", "TutorialDirector",
             "WorldYaruki", "SplatBuilder", "TetrisAi", "Tetromino", "PieceSpawn",
             "Settings", "HudBridge", "ChiptuneAudio", "PadMapping")]
    if args.selftest:
        sources = [os.path.join(ROOT, "src", "web", "SimSelfTest.cpp")] + gpu
        target = os.path.join(args.out, "selftest.html")
    else:
        sources = ([os.path.join(ROOT, "src", "web", n) for n in
                    ("WebMain.cpp", "WebAudio.cpp", "SimGpuWeb_Render.cpp",
                     "SettingsStoreWeb.cpp")] + gpu + game)
        target = os.path.join(args.out, "fluiddrop.js")

    cmd = [empp, "--use-port=emdawnwebgpu", "-std=c++20",
           "-O0" if args.debug else "-O2",
           "-I", os.path.join(ROOT, "src"),
           "-I", os.path.join(ROOT, "src", "web"),
           "-I", os.path.join(engine, "include"),
           "-sALLOW_MEMORY_GROWTH=1"] + sources + ["-o", target]
    if not args.selftest:
        cmd += [
                "-sEXPORTED_FUNCTIONS=['_main','_ft_web_audio_render']",
                "-sEXPORTED_RUNTIME_METHODS=['HEAPU8','HEAPU32','HEAPF32']"]
    print(" ".join(cmd))
    r = subprocess.run(cmd)
    if r.returncode != 0:
        return r.returncode
    if not args.selftest:
        subprocess.run([sys.executable, os.path.join(ROOT, "tools", "compose_web_shell.py"),
                        args.out], check=True)
    print(f"できた: {target}")
    print("  確認: python tools/shot_web.py " + os.path.abspath(args.out) +
          " index.html shot.png 12")
    return 0


if __name__ == "__main__":
    sys.exit(main())
