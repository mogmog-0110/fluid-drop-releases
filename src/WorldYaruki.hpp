#pragma once
// fluidtetris: world-yaruki "wave" update (see WorldYaruki.cpp).
//
// 世界やる気は「誰にも制御できない世界の周期」。cycleFrames を位相に固体→硬ゼリー
// →柔ゼリー→液状→回復のループを描く。凍結/溶解のヒステリシス遷移、溶解開始時の
// 占有クリア、再凍結トリガ（crystallizePending）、相変化 SE までをここで完結させる。
// gs のみを読み書きする純粋なゲーム層ロジック（GPU/描画には触れない）。

#include "GameState.hpp"

namespace ft
{
// 世界やる気の波を 1 フレーム進める。状態（Playing/Tutorial/Result）に応じて
// worldYaruki / cycleFrames / simFrozen / meltSettleFrames / crystallizePending /
// frozenOcc / terrainOcc を更新し、溶解・水化の瞬間に SE を鳴らす。
void updateWave(GameState& gs);

// 相転移イベントの進行（警告 → 発火）。発火フレームのみ true（= 変換カーネル発火。
// タイトルバー更新は HWND を持つ呼び出し側が行う）。
bool updateEventProgress(GameState& gs);

// 演出タイマー群の減算（フラッシュ/T スピン/冷却/発光/ボーナス/整定）+ レベルアップ SE。
void updateEffectTimers(GameState& gs);
} // namespace ft
