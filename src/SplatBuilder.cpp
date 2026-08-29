// fluidtetris: スプラット点群の構築を実装する。
// 粒子と同じセル当たり2×2点で敷き、密度差をトゥーン陰影のドット模様として表す。
#include "SplatBuilder.hpp"

#include <cmath>
#include <cstddef>

#include "Tetromino.hpp"

namespace ft
{
namespace
{
// 粒子と同じ密度と描画経路を使い、subYで滑らかな沈下を表す。
std::uint32_t buildPiecePoints(const GameState& gs, float* out, std::uint32_t n)
{
	if ((gs.gstate != GState::Playing && gs.gstate != GState::Tutorial) ||
	    gs.pendingSpawn != 0) { return n; }
	int bx[4], by[4];
	pieceCells(gs.pieceType, gs.pieceRot, bx, by);
	const float subY = gs.pieceY - std::floor(gs.pieceY);
	for (int i = 0; i < 4; ++i)
	{
		const int cx0 = kFieldX0 + (gs.pieceCol + bx[i]) * kBlock;
		const int cyTop = static_cast<int>(gs.pieceY) - by[i] * kBlock;
		for (int cy2 = cyTop - kBlock; cy2 < cyTop; ++cy2)
		{
			for (int cx2 = cx0; cx2 < cx0 + kBlock; ++cx2)
			{
				for (int s = 0; s < 4 && n < kSplatPtMax; ++s)
				{
					float* o = out + static_cast<std::size_t>(n) * 4;
					o[0] = cx2 + 0.25f + (s % 2) * 0.5f;
					o[1] = cy2 + 0.25f + (s / 2) * 0.5f + subY;
					o[2] = 1.0f; // 材質（弾性）
					o[3] = static_cast<float>(gs.pieceType); // ミノ色
					++n;
				}
			}
		}
	}
	return n;
}

// 消去予告、相転移予告、再結晶の発光を構築する。
std::uint32_t buildGlowPoints(const GameState& gs, float* out, std::uint32_t n)
{
	if (gs.fxFrames <= 11 && (gs.eventWarnFrames <= 0 || gs.eventWarnFrames > 40) &&
	    gs.crystalGlowFrames <= 0) { return n; }
	for (const auto ci : gs.glowCells)
	{
		if (n >= kSplatPtMax) { break; }
		float* o = out + static_cast<std::size_t>(n) * 4;
		o[0] = static_cast<float>(ci % kGridX) + 0.5f;
		o[1] = static_cast<float>(ci / kGridX) + 0.5f;
		o[2] = 4.0f;
		o[3] = 0.0f;
		++n;
	}
	return n;
}

// 着地時の白い粒を底辺から横へ散らし、わずかに舞い上げる。
std::uint32_t buildPuffPoints(GameState& gs, float* out, std::uint32_t n)
{
	if (gs.puffFrames <= 0) { return n; }
	--gs.puffFrames;
	const float spread = (8 - gs.puffFrames) * 0.35f;
	for (int x = gs.puffX0; x < gs.puffX1 && n < kSplatPtMax; x += 2)
	{
		float* o = out + static_cast<std::size_t>(n) * 4;
		const float side = ((x / 2) & 1) ? 1.0f : -1.0f;
		o[0] = static_cast<float>(x) + 0.5f + side * spread * 0.7f;
		o[1] = gs.puffY - 0.2f + spread * 0.25f;
		o[2] = 4.0f;
		o[3] = 0.0f;
		++n;
	}
	return n;
}
} // namespace

std::uint32_t buildSplatPoints(GameState& gs, float* out)
{
	std::uint32_t n = 0;
	n = buildPiecePoints(gs, out, n);
	n = buildGlowPoints(gs, out, n);
	n = buildPuffPoints(gs, out, n);
	return n;
}
} // namespace ft
