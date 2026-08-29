# FLUID DROP 配布 zip 作成ツール
#
# ビルド出力ディレクトリ（exe + CEF ランタイム + assets が POST_BUILD で揃った状態)
# から実行に必要なファイルだけを梱包する。
#
#   python tools/make_dist.py --build-dir <engine>/build-release/examples/fluidtetris \
#                             --version 1.0.2
#
# 出力: dist/FluidDrop-v<version>-win64.zip（トップレベルフォルダ入り）
import argparse
import fnmatch
import shutil
import zipfile
from pathlib import Path

# 実行に必要なもの（ビルド出力ディレクトリ基準）
INCLUDE = [
    "MitiruCefHelper.exe",
    "libcef.dll", "chrome_elf.dll", "libEGL.dll", "libGLESv2.dll",
    "d3dcompiler_47.dll", "dxcompiler.dll", "dxil.dll",
    "vk_swiftshader.dll", "vk_swiftshader_icd.json", "vulkan-1.dll",
    "icudtl.dat", "snapshot_blob.bin", "v8_context_snapshot.bin",
    "chrome_100_percent.pak", "chrome_200_percent.pak", "resources.pak",
    "SDL2.dll",
]
INCLUDE_DIRS = ["locales", "assets"]
# 入れてはいけないもの（開発残骸・ビルド中間物）
EXCLUDE_PATTERNS = ["*.lib", "*.pdb", "*.exp", "cef.log", "debug.log",
                    "cef_cache_*", "CMakeFiles", "cmake_install.cmake",
                    "fluidtetris_best.txt", "fluidtetris_opt.txt",
                    "_codex_log*.txt"]

README_TXT = """FLUID DROP v{version}
=================================
とけて、かたまる。盤面の物性が変わる落ちものパズル。

起動     : FluidDrop.exe（インストール不要）
動作環境 : Windows 10/11 64bit / DirectX 12 対応 GPU
パッド   : Xbox 系 / DualShock・DualSense 対応

そうさ:
  ←→      いどう
  ↑ / X    みぎ回転
  Z        ひだり回転
  C        ホールド
  ↓        ソフト落下
  SPACE    ハード落下
  ESC      ポーズ / もどる
  P        スクリーンショット（evidence/ に保存）

配布元   : https://github.com/mogmog-0110/Fluid-Drop
ライセンス: THIRD_PARTY_NOTICES.md を参照
"""


def excluded(name: str) -> bool:
    return any(fnmatch.fnmatch(name, pat) for pat in EXCLUDE_PATTERNS)


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build-dir", required=True, help="fluidtetris のビルド出力ディレクトリ")
    ap.add_argument("--version", required=True, help="例: 1.0.0")
    ap.add_argument("--out-dir", default=None, help="既定: <repo>/dist")
    args = ap.parse_args()

    build = Path(args.build_dir)
    repo = Path(__file__).resolve().parent.parent
    out_dir = Path(args.out_dir) if args.out_dir else repo / "dist"
    top = f"FluidDrop-v{args.version}-win64"
    stage = out_dir / top

    exe = build / "fluidtetris.exe"
    if not exe.exists():
        raise SystemExit(f"not found: {exe}（先にビルドすること）")

    if stage.exists():
        shutil.rmtree(stage)
    stage.mkdir(parents=True)

    # 本体（配布名へリネーム。アセット解決は exe 隣基準なので名前変更は安全）
    shutil.copy2(exe, stage / "FluidDrop.exe")
    for name in INCLUDE:
        src = build / name
        if not src.exists():
            raise SystemExit(f"missing runtime file: {src}")
        shutil.copy2(src, stage / name)
    for d in INCLUDE_DIRS:
        shutil.copytree(build / d, stage / d,
                        ignore=shutil.ignore_patterns(*EXCLUDE_PATTERNS))

    (stage / "README.txt").write_text(README_TXT.format(version=args.version),
                                      encoding="utf-8")
    shutil.copy2(repo / "THIRD_PARTY_NOTICES.md", stage / "THIRD_PARTY_NOTICES.md")

    # 検査: 除外パターンの混入ゼロを保証
    leaks = [p for p in stage.rglob("*") if excluded(p.name)]
    if leaks:
        raise SystemExit(f"leak: {leaks}")

    zip_path = out_dir / f"{top}.zip"
    if zip_path.exists():
        zip_path.unlink()
    with zipfile.ZipFile(zip_path, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as z:
        for p in sorted(stage.rglob("*")):
            if p.is_file():
                z.write(p, p.relative_to(out_dir).as_posix())

    n = sum(1 for p in stage.rglob("*") if p.is_file())
    mb = zip_path.stat().st_size / (1024 * 1024)
    print(f"OK: {zip_path}  ({n} files, {mb:.1f} MB)")


if __name__ == "__main__":
    main()
