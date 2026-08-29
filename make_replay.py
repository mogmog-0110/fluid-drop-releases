# fluidtetris 入力スクリプト → .mtrr (mitiru::replay v4) 合成ツール
#
# 用途: 人間のキー入力なしで決定論リプレイを生成する（自動テスト用）。
# InputSnapshot のサイズは参照 .mtrr のヘッダから取得する（struct 定義に依存しない）。
#
# スクリプト形式（テキスト、# 行コメント）:
#   <フレーム> <キー> [押下フレーム数=3]
# キー: L R U D SP RST P ESC GENKI（GENKI = げんきボタン位置への左クリック）
#
# 例:
#   60 SP        # フレーム 60 でハードドロップ
#   120 L 6      # フレーム 120 から 6 フレーム左
#   300 P        # スクショ
#   360 ESC      # 終了
#
# 使い方:
#   python make_replay.py script.txt out.mtrr --ref session01.mtrr

import struct
import sys

VK = {"L": 0x25, "R": 0x27, "U": 0x26, "D": 0x28, "SP": 0x20,
      "RST": 0x52, "P": 0x50, "ESC": 0x1B,
      "X": 0x58, "Z": 0x5A, "C": 0x43}  # 回転 CW / CCW / ホールド


def vk_of(key: str) -> int:
    if key not in VK:
        raise KeyError(f"unknown key token: {key}")  # 無言で無視しない
    return VK[key]
# InputSnapshot 内オフセット: keysDown[256] が先頭 / mouseX,Y = 768,772 /
# mouseButtonsDown[3] = 776（ModuleApi.hpp の宣言順）
OFF_MOUSE_X = 768
OFF_MOUSE_Y = 772
OFF_MBTN = 776
GENKI_X, GENKI_Y = 710.0, 320.0  # げんきボタン中心（ウィンドウ px）

FNV_SEED, FNV_PRIME = 0x811C9DC5, 0x01000193


def fnv1a(data: bytes, h: int = FNV_SEED) -> int:
    for b in data:
        h = ((h ^ b) * FNV_PRIME) & 0xFFFFFFFF
    return h


def main() -> int:
    if len(sys.argv) < 5 or sys.argv[3] != "--ref":
        print("usage: make_replay.py <script.txt> <out.mtrr> --ref <reference.mtrr>")
        return 1
    script_path, out_path, ref_path = sys.argv[1], sys.argv[2], sys.argv[4]

    with open(ref_path, "rb") as f:
        header = f.read(40)
    if header[:4] != b"MTRR":
        print("reference is not a .mtrr file")
        return 1
    version, frame_size = struct.unpack_from("<II", header, 4)
    rng_seed = struct.unpack_from("<Q", header, 16)[0]

    # スクリプト読込 → フレームごとの押下集合
    events = []  # (frame, key, hold)
    last_frame = 0
    with open(script_path, encoding="utf-8") as f:
        for line in f:
            tok = line.split("#")[0].split()
            if not tok:
                continue
            frame, key = int(tok[0]), tok[1].upper()
            hold = int(tok[2]) if len(tok) > 2 else 3
            events.append((frame, key, hold))
            last_frame = max(last_frame, frame + hold)
    total = last_frame + 30  # 末尾に余白

    out = bytearray()
    out += b"MTRR"
    out += struct.pack("<III", version, frame_size, total)
    out += struct.pack("<QQQ", rng_seed, 0, 0)  # recordedAt/reserved は 0 で十分

    for fi in range(total):
        payload = bytearray(frame_size)
        for frame, key, hold in events:
            if not (frame <= fi < frame + hold):
                continue
            if key == "GENKI":
                struct.pack_into("<ff", payload, OFF_MOUSE_X, GENKI_X, GENKI_Y)
                payload[OFF_MBTN] = 1
            else:
                payload[vk_of(key)] = 1  # 未知トークンは即エラー
        rec = struct.pack("<I", fi) + bytes(payload) + struct.pack("<I", 0)
        out += rec + struct.pack("<I", fnv1a(rec))

    with open(out_path, "wb") as f:
        f.write(out)
    print(f"wrote {out_path}: {total} frames, frameSize={frame_size}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
