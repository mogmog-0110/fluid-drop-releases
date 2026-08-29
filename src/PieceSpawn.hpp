#pragma once
// fluidtetris: piece supply helpers — 7-bag draw, next roll, spawn (see PieceSpawn.cpp).
//
// gs と決定論 RNG（nextRand）だけを使うピース供給ロジック。落下中ピースの
// 衝突/移動/ロック/粒子化は main() に残す（後続フェーズ）。ここは「次に何を出すか」
// と「出現位置へのリセット」のみを担う純粋なゲーム層関数。

#include "GameState.hpp"

namespace ft
{
// 7-bag から 1 種引く。袋が空なら 7 種を Fisher-Yates で撹拌して補充する。
// 撹拌は nextRand(gs) を消費するため、リプレイ決定論を保つには順序が重要。
int drawFromBag(GameState& gs);

// 次ピースを 1 個ロール（先読み。スポーン時に消費して再ロール）。
void rollNext(GameState& gs);

// 現在の next を現役へ昇格し、出現位置・回転・ロック状態をリセットして
// 次ピースを再ロールする。spawnSeq を 1 進める。
void spawnPiece(GameState& gs);
} // namespace ft
