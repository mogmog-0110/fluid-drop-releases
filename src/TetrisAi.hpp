#pragma once
// fluidtetris: El-Tetris style AI brain (see TetrisAi.cpp).
//
// frozenOcc からブロック盤面を作り、全 (回転 × 列) を試して El-Tetris 系の
// 評価関数（高さ・消去ライン・穴・凹凸）で最善手を選ぶ。チュートリアルのお手本に
// 使う共通頭脳。gs.frozenOcc を読み、gs.aiTargetRot/Col へ書く。難易度 1 の
// ぶれ付与で nextRand(gs) を消費するため、リプレイ決定論は呼び出し順に依存する。

#include "GameState.hpp"

namespace ft
{
// 最善手を計算して gs.aiTargetRot / gs.aiTargetCol にセットする。
// frozenOcc の現盤面が前提（凍結相でのみ意味を持つ）。
void aiPlan(GameState& gs, int type);
} // namespace ft
