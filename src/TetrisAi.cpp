// fluidtetris: El-Tetris 方式の AI（宣言は TetrisAi.hpp）。
#include "TetrisAi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "SimTypes.hpp"
#include "Tetromino.hpp"

namespace ft
{
namespace
{
// frozenOcc を 6×6 ブロックへ畳み、中心セルで代表する
bool aiCellFilled(const GameState& gs, int gx, int gy)
{
	if (gx < 0 || gx >= kCols || gy < 0 || gy >= kGyMax) { return gy < 0; }
	const int cx = kFieldX0 + gx * kBlock + kBlock / 2;
	const int cy = (static_cast<int>(kGuardianSize) + 1) + gy * kBlock + kBlock / 2;
	return gs.frozenOcc[static_cast<std::size_t>(cy) * kGridX + cx] != 0;
}

void aiShape(int type, int rot, int dx[4], int dyb[4])
{
	int bx[4], by[4];
	pieceCells(type, rot, bx, by);
	int maxBy = 0;
	for (int i = 0; i < 4; ++i) { maxBy = std::max(maxBy, by[i]); }
	for (int i = 0; i < 4; ++i) { dx[i] = bx[i]; dyb[i] = maxBy - by[i]; }
}
} // namespace

void aiPlan(GameState& gs, int type)
{
	int h[kCols];
	for (int c = 0; c < kCols; ++c)
	{
		h[c] = 0;
		for (int g = kGyMax - 1; g >= 0; --g)
		{
			if (aiCellFilled(gs, c, g)) { h[c] = g + 1; break; }
		}
	}
	const int rots = (type == 1) ? 1 : 4;
	double aiBestScore = -1e18;
	int bestRot = 0, bestCol = 3;
	for (int rot = 0; rot < rots; ++rot)
	{
		int dx[4], dyb[4];
		aiShape(type, rot, dx, dyb);
		int maxDx = 0, maxDyb = 0;
		for (int i = 0; i < 4; ++i)
		{
			maxDx = std::max(maxDx, dx[i]);
			maxDyb = std::max(maxDyb, dyb[i]);
		}
		for (int col = -2; col + maxDx < kCols; ++col)
		{
			bool valid = true;
			for (int i = 0; i < 4; ++i)
			{
				if (col + dx[i] < 0) { valid = false; break; }
			}
			if (!valid) { continue; }
			// 各列の底セルが現在の高さに乗る最大の gy を着地行とする
			int baseGy = 0;
			for (int i = 0; i < 4; ++i)
			{
				baseGy = std::max(baseGy, h[col + dx[i]] - dyb[i]);
			}
			if (baseGy + maxDyb >= kGyMax) { continue; } // 天井超え = 不可
			static std::uint8_t bd[kCols][kGyMax];
			for (int c = 0; c < kCols; ++c)
			{
				for (int g = 0; g < kGyMax; ++g) { bd[c][g] = aiCellFilled(gs, c, g) ? 1 : 0; }
			}
			for (int i = 0; i < 4; ++i) { bd[col + dx[i]][baseGy + dyb[i]] = 1; }
			int lines = 0;
			for (int g = 0; g < kGyMax; ++g)
			{
				bool full = true;
				for (int c = 0; c < kCols; ++c) { if (!bd[c][g]) { full = false; break; } }
				if (full) { ++lines; }
			}
			// ライン消去後の形で高さ、穴、凹凸を評価する
			int nh[kCols];
			for (int c = 0; c < kCols; ++c)
			{
				nh[c] = 0;
				for (int g = kGyMax - 1; g >= 0; --g)
				{
					if (bd[c][g]) { nh[c] = g + 1; break; }
				}
			}
			int aggH = 0, holes = 0, bump = 0;
			for (int c = 0; c < kCols; ++c)
			{
				aggH += nh[c];
				for (int g = 0; g < nh[c]; ++g) { if (!bd[c][g]) { ++holes; } }
				if (c > 0) { bump += std::abs(nh[c] - nh[c - 1]); }
			}
			double aiScore = -0.510066 * aggH + 0.760666 * lines
			             - 0.35663 * holes - 0.184483 * bump;
			if (gs.aiDifficulty <= 1) { aiScore += (static_cast<int>(nextRand(gs) % 100) - 50) * 0.02; }
			if (aiScore > aiBestScore)
			{
				aiBestScore = aiScore; bestRot = rot; bestCol = col;
			}
		}
	}
	gs.aiTargetRot = bestRot;
	gs.aiTargetCol = bestCol;
}
} // namespace ft
