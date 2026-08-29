// fluidtetris の落下ピース操作と着地処理の実装。
#include "PieceControl.hpp"

#include "Keys.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "ChiptuneAudio.hpp"
#include "Debug.hpp"
#include "FlowControl.hpp"
#include "HudBridge.hpp"
#include "PieceSpawn.hpp"
#include "Tetromino.hpp"

namespace ft
{
namespace
{
// 1 フレームの更新中だけ有効なピース形状と占有判定の文脈。
struct PieceCtx
{
	GameState& gs;
	const std::int32_t* gi; // 前フレームの格子 readback（null = 未取得）
	int bx[4], by[4];       // 現在の回転状態のブロック座標

	void refreshCells() { pieceCells(gs.pieceType, gs.pieceRot, bx, by); }

	// 凍結中はセル帳簿、溶解中は粒子の平均質量で占有を判定する。
	bool occupied(int x0, int y0, int x1, int y1) const
	{
		if (y0 < static_cast<int>(kGuardianSize) + 1) { return true; } // 床
		float sum = 0; int cnt = 0;
		for (int y = std::max(y0, 0); y < std::min(y1, static_cast<int>(kGridY)); ++y)
		{
			for (int x = std::max(x0, 0); x < std::min(x1, static_cast<int>(kGridX)); ++x)
			{
				if (gs.frozenOcc[static_cast<std::size_t>(y) * kGridX + x]) { return true; }
				if (!gs.simFrozen && gi)
				{
					sum += gi[(static_cast<std::size_t>(y) * kGridX + x) * 4 + 2] /
					       static_cast<float>(kFixedPointMul);
				}
				++cnt;
			}
		}
		return !gs.simFrozen && gi && cnt > 0 && (sum / cnt) > 0.35f;
	}

	void blockRect(int i, float yBase, int col, int* x0, int* y0, int* x1, int* y1) const
	{
		*x0 = kFieldX0 + (col + bx[i]) * kBlock;
		*x1 = *x0 + kBlock;
		*y1 = static_cast<int>(yBase) - by[i] * kBlock;
		*y0 = *y1 - kBlock;
	}

	// 溶解相の落下では直下 1 セル帯を接地判定に使う。
	bool collides(float yBase, int col) const
	{
		for (int i = 0; i < 4; ++i)
		{
			int x0, y0, x1, y1;
			blockRect(i, yBase, col, &x0, &y0, &x1, &y1);
			if (occupied(x0, y0 - 1, x1, y0)) { return true; } // 直下 1 セル
		}
		return false;
	}

	// SRS ボックスを正規化しないため、壁との重なりもここで判定する。
	bool cellsBlocked(const int* cbx, const int* cby, float yBase, int col) const
	{
		for (int i = 0; i < 4; ++i)
		{
			const int bcol = col + cbx[i];
			if (bcol < 0 || bcol >= kCols) { return true; } // 壁
			const int x0 = kFieldX0 + bcol * kBlock;
			const int y1 = static_cast<int>(yBase) - cby[i] * kBlock;
			const int y0 = y1 - kBlock;
			if (y0 < static_cast<int>(kGuardianSize) + 1) { return true; } // 床
			for (int y = std::max(y0, 0);
			     y < std::min(y1, static_cast<int>(kGridY)); ++y)
			{
				for (int x = std::max(x0, 0);
				     x < std::min(x0 + kBlock, static_cast<int>(kGridX)); ++x)
				{
					if (gs.frozenOcc[static_cast<std::size_t>(y) * kGridX + x])
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	bool overlapAt(float yBase, int col) const { return cellsBlocked(bx, by, yBase, col); }

	// 溶解相の押し出しでは、直下の接地プローブではなくピース本体と質量の重なりを判定する。
	bool jellyOverlapAt(float yBase, int col) const
	{
		for (int i = 0; i < 4; ++i)
		{
			int x0, y0, x1, y1;
			blockRect(i, yBase, col, &x0, &y0, &x1, &y1);
			if (occupied(x0, y0, x1, y1)) { return true; }
		}
		return false;
	}

	int maxBy() const
	{
		int m = 0;
		for (int i = 0; i < 4; ++i) { m = std::max(m, by[i] + 1); }
		return m;
	}

	// 接地中の操作ではロック遅延をリセットし、滑り込みとツックを許す。
	void touchLockDelay()
	{
		if (gs.grounded && gs.lockResets < 24)
		{
			gs.lockDelay = 0;
			++gs.lockResets;
		}
	}
};

// DAS は押下から 10 フレーム後に開始し、2 フレームごとに移動する。
void handleMove(PieceCtx& c, bool dL, bool dR)
{
	GameState& gs = c.gs;
	const int dir = (dL ? -1 : 0) + (dR ? 1 : 0);
	bool step = false;
	if (dir != 0)
	{
		if (dir != gs.dasDir) { gs.dasDir = dir; gs.dasTimer = 0; step = true; }
		else
		{
			++gs.dasTimer;
			if (gs.dasTimer >= 10 && ((gs.dasTimer - 10) % 2) == 0) { step = true; }
		}
	}
	else
	{
		gs.dasDir = 0;
		gs.dasTimer = 0;
	}
	if (step && !c.overlapAt(gs.pieceY, gs.pieceCol + dir))
	{
		gs.pieceCol += dir;
		c.touchLockDelay();
		gs.lastRotate = false;
	}
}

// SRS のキック候補を順に試し、最初に収まる位置を採用する。
void tryRotate(PieceCtx& c, int rotDir)
{
	GameState& gs = c.gs;
	const int from = gs.pieceRot;
	const int to = (gs.pieceRot + rotDir + 4) % 4;
	const int row = (rotDir > 0) ? from * 2 : (from * 2 + 7) % 8;
	int tbx[4], tby[4];
	pieceCells(gs.pieceType, to, tbx, tby);
	const auto& kicks = (gs.pieceType == 0) ? kKickI[row] : kKickJLSTZ[row];
	for (int k = 0; k < 5; ++k)
	{
		const int ncol = gs.pieceCol + kicks[k][0];
		const float ny = gs.pieceY + static_cast<float>(kicks[k][1]) * kBlock;
		if (!c.cellsBlocked(tbx, tby, ny, ncol))
		{
			gs.pieceRot = to;
			gs.pieceCol = ncol;
			gs.pieceY = ny;
			c.refreshCells();
			c.touchLockDelay();
			seFire(kSeRotate);
			gs.lastRotate = true;
			return;
		}
	}
}

// ホールドは 1 ピースにつき 1 回に制限する。
void handleHold(PieceCtx& c, bool dHold)
{
	GameState& gs = c.gs;
	if (!dHold || gs.hHold || gs.holdUsed) { return; }
	gs.holdUsed = true;
	const int cur = gs.pieceType;
	if (gs.holdType < 0)
	{
		gs.holdType = cur;
		spawnPiece(gs);
		gs.holdUsed = true; // spawnPiece が false に戻すため再設定
	}
	else
	{
		gs.pieceType = gs.holdType;
		gs.holdType = cur;
		gs.pieceRot = 0;
		gs.pieceCol = 3;
		gs.pieceY = kSpawnTopY;
		gs.lockDelay = 0;
		gs.lockResets = 0;
		gs.grounded = false;
	}
	c.refreshCells();
}

// 小数位置から走査すると表示が振動するため、整数位置へスナップしてからゴーストを求める。
void updateGhost(PieceCtx& c, float floorY)
{
	GameState& gs = c.gs;
	gs.ghostY = std::floor(gs.pieceY);
	if (gs.simFrozen)
	{
		// 実際の着地位置と一致させるため、着地の整定と同じ判定を使う。
		while (gs.ghostY - 1.0f >= floorY && !c.overlapAt(gs.ghostY - 1.0f, gs.pieceCol))
		{
			gs.ghostY -= 1.0f;
		}
	}
	else
	{
		// 直下プローブでは波立った表面を通過するため、ピース本体が質量へ食い込む手前をゴースト位置とする。
		while (gs.ghostY - 1.0f >= floorY &&
		       !c.jellyOverlapAt(gs.ghostY - 1.0f, gs.pieceCol))
		{
			gs.ghostY -= 1.0f;
		}
	}
}

void applyDescent(PieceCtx& c, float fall, float floorY, bool& lock)
{
	GameState& gs = c.gs;
	// 静止指示が本編へ影響しないよう、チュートリアル状態でも限定する。
	if (gs.gstate == GState::Tutorial && gs.tutHold && !lock)
	{
		gs.pieceY = kSpawnTopY;
		gs.grounded = false;
		gs.lockDelay = 0;
	}
	else if (!lock)
	{
		if (gs.simFrozen)
		{
			// 接触手前で停止しないよう、凍結相では残距離を使ってゴースト位置まで降ろす。
			if (gs.pieceY - fall <= gs.ghostY)
			{
				gs.pieceY = gs.ghostY;
				gs.grounded = true;
				++gs.lockDelay; // ロック遅延 30F（移動/回転でリセット、上限 24 回）
				if (gs.lockDelay >= 30 || gs.lockResets >= 24) { lock = true; }
			}
			else
			{
				gs.pieceY -= fall;
				gs.grounded = false;
				gs.lockDelay = 0;
			}
		}
		else
		{
			// 液体はピースを剛に支えないため接触中も沈降を続け、速度を 4 分の 1 に落として連続 6 フレームの接触でロックする。
			const bool touch = c.collides(gs.pieceY, gs.pieceCol);
			gs.pieceY = std::max(gs.pieceY - (touch ? fall * 0.25f : fall), floorY);
			gs.grounded = false;
			if (touch)
			{
				++gs.lockDelay;
				if (gs.lockDelay >= 6) { lock = true; }
			}
			else
			{
				gs.lockDelay = 0;
			}
		}
	}
}

// 小数位置による最大 1 セルの浮きやめり込みを防ぐため、整数位置へスナップしてから支持面へ整定する。
void settleLanding(PieceCtx& c, float floorY)
{
	GameState& gs = c.gs;
	gs.pieceY = std::max(std::floor(gs.pieceY), floorY);
	if (gs.simFrozen) // 溶解相は帳簿が空（素通りする）ため凍結相のみ
	{
		while (c.overlapAt(gs.pieceY, gs.pieceCol) && gs.pieceY < kSpawnTopY)
		{
			gs.pieceY += 1.0f;
		}
		while (gs.pieceY - 1.0f >= floorY && !c.overlapAt(gs.pieceY - 1.0f, gs.pieceCol))
		{
			gs.pieceY -= 1.0f;
		}
	}
	else
	{
		// 列間で行を揃えてゼリー帯のライン判定を成立させるため、6 セル単位のブロック格子へスナップする。
		gs.pieceY = floorY + std::round((gs.pieceY - floorY)
		         / static_cast<float>(kBlock)) * static_cast<float>(kBlock);
		// 質量との重なりがなく、直下に支持面がある位置へ 1 段ずつ整定する。
		while (c.jellyOverlapAt(gs.pieceY, gs.pieceCol) && gs.pieceY < kSpawnTopY)
		{
			gs.pieceY += static_cast<float>(kBlock);
		}
		while (gs.pieceY - kBlock >= floorY &&
		       !c.jellyOverlapAt(gs.pieceY - kBlock, gs.pieceCol))
		{
			gs.pieceY -= static_cast<float>(kBlock);
		}
	}
}

// 粒子の物性は世界やる気で一律に決める。
void emitParticles(PieceCtx& c, const PieceIo& io, float lockVel)
{
	GameState& gs = c.gs;
	std::uint32_t n = 0;
	for (int i = 0; i < 4; ++i)
	{
		int x0, y0, x1, y1;
		c.blockRect(i, gs.pieceY, gs.pieceCol, &x0, &y0, &x1, &y1);
		for (int cy2 = y0; cy2 < y1; ++cy2)
		{
			for (int cx2 = x0; cx2 < x1; ++cx2)
			{
				for (int s = 0; s < 4 && n < kPieceMaxParticles; ++s)
				{
					CpuParticle p = {};
					p.px = cx2 + 0.25f + (s % 2) * 0.5f;
					p.py = cy2 + 0.25f + (s / 2) * 0.5f;
					p.dy = -lockVel;
					p.f00 = p.f11 = 1.0f;
					p.liquidDensity = 1.0f;
					p.mass = 0.25f;
					p.material = 1.0f;
					p.volume = 0.25f;
					p.lambda = 1.0f;
					p.logJp = 1.0f;
					p.enabled = 1.0f;
					p.pad = static_cast<float>(gs.pieceType); // ミノ色
					io.piecePtr[n++] = p;
				}
			}
		}
	}
	// 粒子数の上限を超えるアペンドは GPU フォルトを起こすため拒否する。
	if (gs.lastCount + static_cast<int>(n) > static_cast<int>(kMaxParticles))
	{
		n = static_cast<std::uint32_t>(
			std::max(0, static_cast<int>(kMaxParticles) - gs.lastCount));
	}
	gs.pendingSpawn = n;
	io.countUpPtr[0] = static_cast<std::uint32_t>(gs.lastCount) + n;
}

// T ミノを回転で移動した場合、中心セルの斜め 4 隅のうち 3 隅以上が壁、床、実体なら T スピンとする。
void detectTspin(PieceCtx& c)
{
	GameState& gs = c.gs;
	if (gs.pieceType != 2 || !gs.lastRotate) { return; }
	auto blockFilled = [&](int colb, int byb) -> bool {
		if (colb < 0 || colb >= kCols) { return true; }
		const int y1 = static_cast<int>(gs.pieceY) - byb * kBlock;
		const int y0 = y1 - kBlock;
		if (y0 < static_cast<int>(kGuardianSize) + 1) { return true; }
		const int x0 = kFieldX0 + colb * kBlock;
		for (int y = std::max(y0, 0);
		     y < std::min(y1, static_cast<int>(kGridY)); ++y)
			for (int x = std::max(x0, 0);
			     x < std::min(x0 + kBlock, static_cast<int>(kGridX)); ++x)
				if (gs.frozenOcc[static_cast<std::size_t>(y) * kGridX + x])
					return true;
		return false;
	};
	int ci = -1;
	for (int i = 0; i < 4 && ci < 0; ++i)
	{
		int adj = 0;
		for (int j = 0; j < 4; ++j)
			if (i != j && std::abs(c.bx[i]-c.bx[j]) + std::abs(c.by[i]-c.by[j]) == 1)
				++adj;
		if (adj == 3) { ci = i; }
	}
	if (ci >= 0)
	{
		const int cc = gs.pieceCol + c.bx[ci];
		const int cb = c.by[ci];
		int corners = 0;
		if (blockFilled(cc-1, cb-1)) ++corners;
		if (blockFilled(cc+1, cb-1)) ++corners;
		if (blockFilled(cc-1, cb+1)) ++corners;
		if (blockFilled(cc+1, cb+1)) ++corners;
		if (corners >= 3) { gs.pendingTspin = true; }
	}
}

// 凍結中は格子が更新されないため、占有を別のセル帳簿へ記録する。
void recordFrozenOcc(PieceCtx& c)
{
	GameState& gs = c.gs;
	int minY0 = static_cast<int>(kGridY);
	for (int i = 0; i < 4; ++i)
	{
		int x0, y0, x1, y1;
		c.blockRect(i, gs.pieceY, gs.pieceCol, &x0, &y0, &x1, &y1);
		minY0 = std::min(minY0, y0);
		for (int y = std::max(y0, 0);
		     y < std::min(y1, static_cast<int>(kGridY)); ++y)
		{
			for (int x = std::max(x0, 0);
			     x < std::min(x1, static_cast<int>(kGridX)); ++x)
			{
				gs.frozenOcc[static_cast<std::size_t>(y) * kGridX + x] = 1;
			}
		}
	}
	dbglog("metric lock: frame=%d type=%d col=%d pieceY=%.0f "
	            "bottomCell=%d\n",
	            gs.totalFrames, gs.pieceType, gs.pieceCol, gs.pieceY, minY0);
}

// パフの散布は描画側で行うため、ここではピース底辺の座標だけを記録する。
void recordPuff(PieceCtx& c)
{
	GameState& gs = c.gs;
	int pminY = 1 << 30, pminX = 1 << 30, pmaxX = -(1 << 30);
	for (int i = 0; i < 4; ++i)
	{
		int x0, y0, x1, y1;
		c.blockRect(i, gs.pieceY, gs.pieceCol, &x0, &y0, &x1, &y1);
		pminY = std::min(pminY, y0);
		pminX = std::min(pminX, x0);
		pmaxX = std::max(pmaxX, x1);
	}
	gs.puffFrames = 8;
	gs.puffY = static_cast<float>(pminY);
	gs.puffX0 = pminX;
	gs.puffX1 = pmaxX;
}

// 相転移イベントは 8 ピース目から 6 ピースごとに抽選する。
void rollPhaseEvent(GameState& gs)
{
	if (gs.piecesPlaced < gs.nextEventAt || gs.eventWarnFrames != 0) { return; }
	const std::uint32_t r = nextRand(gs) % 100;
	if (r < 35)
	{
		gs.eventFrom = 1; gs.eventTo = 0; gs.eventYMax = 16.0f;
		gs.eventName = "MELT(bottom)"; // 下 2 段だけ液状化
	}
	else if (r < 60)
	{
		gs.eventFrom = 1; gs.eventTo = 3; gs.eventYMax = 999.0f;
		gs.eventName = "SLIME";        // 全ゼリーがスライム化
	}
	else if (r < 80)
	{
		gs.eventFrom = 1; gs.eventTo = 0; gs.eventYMax = 999.0f;
		gs.eventName = "MELTDOWN";     // 全部溶ける（大量得点チャンス）
	}
	else if (gs.lastWaterCells > 200)
	{
		gs.eventFrom = 0; gs.eventTo = 1; gs.eventYMax = 999.0f;
		gs.eventName = "FREEZE";       // 水がその場の形で固まる
	}
	else
	{
		gs.eventFrom = 1; gs.eventTo = 3; gs.eventYMax = 16.0f;
		gs.eventName = "SLIME(bottom)"; // 水が無いときの代替
	}
	gs.eventWarnFrames = 90;
	gs.nextEventAt = gs.piecesPlaced + 6;
}

void checkLockGameOver(PieceCtx& c, const std::string& bestPath, bool replayMode)
{
	GameState& gs = c.gs;
	// 溶解中は波しぶきによる誤ロックを避けるため、危険ラインでの即時判定をせず継続判定に任せる。
	if (gs.pieceY >= kGameOverY && gs.simFrozen)
	{
		enterResult(gs, bestPath, replayMode);
		seFire(kSeOver);
		gs.eventFlashFrames = 12;
		dbglog("metric gameover: frame=%d path=lock pieceY=%.0f\n",
		            gs.totalFrames, gs.pieceY);
	}
	else
	{
		spawnPiece(gs);
		// 出現位置での重なりを即時にブロックアウトとし、重なったまま再ロックして積み増せないようにする。
		if (gs.gstate != GState::Tutorial &&
		    (gs.simFrozen ? c.overlapAt(gs.pieceY, gs.pieceCol)
		               : c.jellyOverlapAt(gs.pieceY, gs.pieceCol)))
		{
			enterResult(gs, bestPath, replayMode);
			seFire(kSeOver);
			gs.eventFlashFrames = 12;
			dbglog("metric gameover: frame=%d path=blockout\n",
			            gs.totalFrames);
		}
	}
}

void lockPiece(PieceCtx& c, const PieceIo& io, float lockVel, float floorY,
               const std::string& bestPath, bool replayMode)
{
	GameState& gs = c.gs;
	gs.lastLockFrame = gs.totalFrames;
	settleLanding(c, floorY);
	emitParticles(c, io, lockVel);
	if (gs.simFrozen)
	{
		detectTspin(c);
		recordFrozenOcc(c);
	}
	recordPuff(c);
	seFire(kSeLock);
	++gs.piecesPlaced;
	rollPhaseEvent(gs);
	checkLockGameOver(c, bestPath, replayMode);
}
} // namespace

void updatePiece(GameState& gs, const mitiru::module::InputSnapshot& snap, const PieceIo& io,
                 const std::string& bestPath, bool replayMode)
{
	gs.pendingSpawn = 0;
	if (gs.gstate != GState::Playing && gs.gstate != GState::Tutorial) { return; }
	PieceCtx c{gs, io.grid, {}, {}};
	c.refreshCells();
	const bool dL = snap.keysDown[ft::key::Left] != 0;
	const bool dR = snap.keysDown[ft::key::Right] != 0;
	const bool dU = (snap.keysDown[ft::key::Up] | snap.keysDown['X']) != 0;
	const bool dZ = snap.keysDown['Z'] != 0;
	const bool dSp = snap.keysDown[ft::key::Space] != 0;
	const bool dHold = snap.keysDown['C'] != 0;
	handleMove(c, dL, dR);
	// SRS キックを使い、上キーと X は右回転、Z は左回転とする。
	if (dU && !gs.hU) { tryRotate(c, +1); }
	if (dZ && !gs.hZ) { tryRotate(c, -1); }
	handleHold(c, dHold);
	gs.hL = dL; gs.hR2 = dR; gs.hU = dU; gs.hZ = dZ; gs.hHold = dHold;

	// 5 ライン消去ごとにレベルを 1 上げる。
	const bool soft = snap.keysDown[ft::key::Down] != 0;
	const int level = static_cast<int>(gs.totalLines / 5);
	const float baseFall = std::min(16.0f + 7.0f * level, 110.0f);
	const float fall = (soft ? std::max(110.0f, baseFall * 1.5f) : baseFall) / kSimRate;
	// 着地時の跳ねを抑えるため、粒子へ引き継ぐ速度を制限する。
	float lockVel = std::min(fall, 0.25f);
	bool lock = false;
	// ピース最下端が床に乗る高さを下限とする。
	const float floorY = static_cast<float>(kGuardianSize + 1 + c.maxBy() * kBlock);
	updateGhost(c, floorY);
	// 溶解相のハードドロップは本体の重なりで止め、プール内部への粒子の重ね打ちを防ぐ。
	if (dSp && !gs.hSp)
	{
		gs.pieceY = gs.ghostY;
		lock = true;
		lockVel = 0.3f; // ハードドロップの着地スカッシュを抑える
	}
	gs.hSp = dSp;
	applyDescent(c, fall, floorY, lock);
	if (lock) { lockPiece(c, io, lockVel, floorY, bestPath, replayMode); }
}
} // namespace ft
