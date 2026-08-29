#pragma once
// キー添字の定数。

// InputSnapshot の keysDown[] は Windows 仮想キーコードで添字を引く。この番号は
// .mtrr の記録形式そのもの (make_replay.py も同じ値を書く) なので、windows.h の
// 有無に関わらず同じでなければならない。必要な分だけここに置き、ゲーム層が
// windows.h を引かずに済むようにする。

namespace ft::key
{
inline constexpr int LButton = 0x01;
inline constexpr int RButton = 0x02;
inline constexpr int Return = 0x0D;
inline constexpr int Escape = 0x1B;
inline constexpr int Space = 0x20;
inline constexpr int Left = 0x25;
inline constexpr int Up = 0x26;
inline constexpr int Right = 0x27;
inline constexpr int Down = 0x28;
} // namespace ft::key
