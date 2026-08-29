// fluidtetris: SimConstants リングの充填（宣言は SimSetup.hpp）。
#include "SimSetup.hpp"

#include <cstring>

#include "GameState.hpp"

namespace ft
{
void fillSimConstantsRing(SimConstants* ring, const GameState& gs, std::uint32_t simFrame,
                          float mx, float my, float mvx, float mvy)
{
	for (std::uint32_t i = 0; i <= kMaxIterations; ++i)
	{
		auto& c = ring[i];
		std::memset(&c, 0, sizeof(SimConstants));
		c.gridSizeX = kGridX; c.gridSizeY = kGridY;
		c.deltaTime = 1.0f / kSimRate;
		c.mouseActivation = 0.0f; // マウスの流体干渉なし（クリックでゼリーを
		                          // 壊せるのはゲーム外の操作なので閉じる）
		c.mousePosX = mx; c.mousePosY = my;
		c.mouseVelX = mvx; c.mouseVelY = mvy;
		c.mouseFunction = 2.0f;
		c.elasticityRatio = 1.0f;
		c.gravityStrength = 2.5f;
		c.liquidRelaxation = 1.5f;
		c.elasticRelaxation = 1.5f;
		c.liquidViscosity = 0.01f;
		c.fixedPointMultiplier = kFixedPointMul;
		c.useGridVolumeForLiquid = 1;
		c.particlesPerCellAxis = 2;
		c.frictionAngle = 30.0f;
		c.plasticity = 0.9f;
		c.mouseRadius = 10.0f;
		c.shapeCount = 0; // 統一システム: コライダー shape は不使用
		c.simFrame = simFrame;
		c.bukkitCount = kBukkitCount;
		c.bukkitCountX = kBukkitCountX;
		c.bukkitCountY = kBukkitCountY;
		c.iteration = (i < kMaxIterations) ? i : 0u; // 最終スロット = emission 用
		c.iterationCount = kMaxIterations; // 公式既定 5 → 8（反復数 = 硬さ。満タンのカチカチ感）
		c.borderFriction = 0.5f;
		c.worldYaruki = gs.worldYaruki; // 世界共通のやる気（CPU 側で減衰・回復を管理）
		c.meltSettle = gs.meltSettleFrames / 50.0f;
	}
	{
		// 相転移/ブースト用スロット: mouse フィールドを間借りしてパラメータを渡す
		auto& c = ring[kMaxIterations + 1];
		std::memcpy(&c, &ring[kMaxIterations], sizeof(SimConstants));
		c.mousePosX = static_cast<float>(gs.eventFrom);
		c.mousePosY = static_cast<float>(gs.eventTo);
		c.mouseVelX = gs.eventYMax;
		c.mouseVelY = 0.35f; // コーヒー 1 杯ぶんの全体やる気回復量
		c.mouseActivation = 0.0f; // 変換カーネルはマウス機能を使わない
	}
}
} // namespace ft
