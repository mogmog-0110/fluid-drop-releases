#pragma once
// fluidtetris: pure tetromino data + stateless cell function (see Tetromino.cpp).
// 状態を持たない: 形状テーブル・SRS ウォールキック表・回転後セル計算のみ。
namespace ft
{
// テトロミノ定義: SRS 準拠の固定ボックス内座標（行 0 = ボックス最上段、y は下向き）。
// 正規化しない = 回転中心がボックスに固定され、壁蹴りが本家挙動になる
extern const int kPieces[7][4][2];

// SRS ウォールキックのオフセット表（x 右+, y 上+、ブロック単位）。
// 行 = 遷移 0→R, R→0, R→2, 2→R, 2→L, L→2, L→0, 0→L
extern const int kKickJLSTZ[8][5][2];
extern const int kKickI[8][5][2];

// 回転後のブロック座標（SRS: ボックス内で回す。正規化しない）。
void pieceCells(int type, int rot, int outX[4], int outY[4]);
} // namespace ft
