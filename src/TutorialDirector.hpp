#pragma once
// fluidtetris: tutorial timeline director (see TutorialDirector.cpp).
//
// チュートリアル中は実入力を遮断し、tutFrames を時計にした絶対タイムラインで
// 自動プレイを実演する。Phase A: AI が凍結帯で本物のテトリスを打つ。Phase B:
// 溶解→ゼリー→液体→再結晶のタイムラプス（cycleFrames を台本どおりセット）。
// Phase C: 鉄の上でテトリスを実演。終了時はゲームをリセットしてタイトルへ戻す。
// gs と InputSnapshot のみを操作する（AI は src/TetrisAi に委譲）。

#include <mitiru/module/ModuleApi.hpp>

#include "GameState.hpp"

namespace ft
{
// gs.gstate == Tutorial のとき、配置ディレクタを 1 フレーム進める。
// 実キー入力（snap）を台本に基づく合成入力で上書きし、AI 実演を駆動する。
// 終了フレーム到達時は resetGame して Title へ戻す。
// gstate が Tutorial でなければ何もしない。
void updateTutorial(GameState& gs, mitiru::module::InputSnapshot& snap);

// デモ録画モード: AI を実時間(1x)で打たせ続け(top-out 防止)、波で相を自然進行させる。
// cycleFrames を上書きしない = タイムラプスなし。gstate==Playing で毎フレーム呼ぶ。
void updateDemo(GameState& gs, mitiru::module::InputSnapshot& snap);
} // namespace ft
