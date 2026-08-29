#pragma once
// SimConstants リングの充填。

// バックエンドに依らないので DirectX 版と WebGPU 版で共有する。
// 1 フレームぶんで kMaxIterations + 2 枠を埋める。前半が g2p2g の反復ごと、
// 次の 1 枠が emission 用、最後の 1 枠が相転移用。

#include <cstdint>

#include "SimTypes.hpp"

namespace ft
{
struct GameState;

/// ring は kMaxIterations + 2 要素。mx/my/mvx/mvy はセル座標のマウス位置と速度。
void fillSimConstantsRing(SimConstants* ring, const GameState& gs, std::uint32_t simFrame,
                          float mx, float my, float mvx, float mvy);
} // namespace ft
