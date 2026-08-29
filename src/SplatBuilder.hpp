#pragma once
// fluidtetris: スプラット点群の構築（落下ピース + 消去/相転移発光 + 着地パフ）。
// 実装は SplatBuilder.cpp。CPU で splatPtBuf（mapped pointer）へ
// float4（xy=セル z=材質 4=発光 w=ミノ色）を書き込み、点数を返す。

#include <cstdint>

#include "GameState.hpp"

namespace ft
{
// 1 フレーム分の点群を out（float4 × kSplatPtMax）へ構築して点数を返す。
// 着地パフのタイマー減算（puffFrames）もここで進める。
std::uint32_t buildSplatPoints(GameState& gs, float* out);
} // namespace ft
