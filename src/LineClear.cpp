// fluidtetris: 消去判定（宣言は LineClear.hpp）。
// 旧 main の最深ネストブロックを 走査 → 再結晶化 → ビン → ライン/色そろえ →
// 配点 → コンパクション の関数列へ分割。走査バッファは OccupancyMaps に集約。
#include "LineClear.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "ChiptuneAudio.hpp"
#include "Debug.hpp"
#include "FlowControl.hpp"
#include "HudBridge.hpp"

namespace ft
{
namespace
{
// 走査バッファ（呼び出し間で容量を保持し、使用前に assign で初期化する）
struct OccupancyMaps
{
	std::vector<std::uint16_t> occCnt; // セルごとの粒子数
	std::vector<float> rowAgit;        // 行ごとの速さの総和（試作の「落ち着き」判定）
	std::vector<std::uint8_t> colCnt;  // セル × 5 系統（4 色 + 灰）の粒子数
	std::vector<std::int8_t> cellMat;  // セルのビン（-1=空 / 0=水 / 1=固体系）
	// 再結晶化
	std::vector<std::int8_t> gcCol;    // [gx*gyMax+gy]: -1=空 / 4=灰
	// 凍結ライン消し
	std::vector<std::uint8_t> rowFull; // 0=非ライン / 1=新規行 / 2=混在行（半額）
	std::vector<std::uint16_t> rowTerr;
	std::vector<std::uint8_t> rowClear;
	std::vector<int> shiftAt;          // 行 y より下で消えた行数
	std::vector<std::uint8_t> occNext, terNext;
	// ゼリーライン消し
	std::vector<std::uint8_t> jFull, jGray;
	// 色そろえ（連結成分）
	std::vector<std::int8_t> cellCol;  // セル色 = セル内の支配色
	std::vector<std::uint8_t> seen;
	std::vector<std::uint32_t> st2, mem2;
};

// 粒子 readback を走査してセルごとの粒子数・色系統を集計する
void scanParticles(const ClearIo& io, OccupancyMaps& m, int n, int& enabledCount,
                   double& agitation)
{
	m.occCnt.assign(static_cast<std::size_t>(kGridX) * kGridY, 0);
	m.colCnt.assign(static_cast<std::size_t>(kGridX) * kGridY * 5, 0);
	m.rowAgit.assign(kGridY, 0.0f);
	for (int i = 0; i < n; ++i)
	{
		const auto& q = io.particles[i];
		if (q.enabled == 0.0f) { continue; }
		++enabledCount;
		agitation += std::abs(q.dx) + std::abs(q.dy); // ふつふつ度（鎮静の計測）
		const int cx2 = static_cast<int>(q.px), cy2 = static_cast<int>(q.py);
		if (cx2 < 0 || cy2 < 0 || cx2 >= static_cast<int>(kGridX) ||
		    cy2 >= static_cast<int>(kGridY)) { continue; }
		const std::size_t ci = static_cast<std::size_t>(cy2) * kGridX + cx2;
		++m.occCnt[ci];
		m.rowAgit[static_cast<std::size_t>(cy2)] += std::abs(q.dx) + std::abs(q.dy);
		// 系統 0-3 = ミノ種 % 4 の 4 色 / 4 = 灰（pad=7。再結晶で固まったブロック）
		const int kind =
			(q.pad >= 6.5f) ? 4 : (static_cast<int>(q.pad) & 3);
		auto& cc8 = m.colCnt[ci * 5 + kind];
		if (cc8 < 255) { ++cc8; }
	}
}

// ── 再結晶化: ゲームグリッド（6×6 ブロック）単位 + 灰色化 ──
// ブロック整列 + 列充填（天面より下の空洞を埋める）で、流れた skyline を
// 保ちつつ全行が完成可能な地形にする（細セル単位の吸着だとミノで埋められ
// ない 1〜5 セル幅の窪みが残り、ライン消しが成立しない）。
// 色 = 一律に灰。一度溶けた物質は色を失い、消しても半額 —
// 新鮮なミノ（色付き・フル価値）との対比が一目で読める経済にする

// フィールドの床とブロック段数。再結晶の 3 段はどれもこの寸法で回る
struct CrystalGrid
{
	int fldY0 = static_cast<int>(kGuardianSize) + 1;
	int gyMax = (static_cast<int>(kGridY) - 1 - (static_cast<int>(kGuardianSize) + 1)) / kBlock;

	[[nodiscard]] std::size_t at(int gx, int gy) const
	{
		return static_cast<std::size_t>(gx) * gyMax + gy;
	}
};

// 1) ブロックごとの占有判定。1/3 未満しか埋まっていないブロックは飛沫 → 蒸発
void markCrystalBlocks(OccupancyMaps& m, const CrystalGrid& g)
{
	m.gcCol.assign(static_cast<std::size_t>(kCols) * g.gyMax, -1);
	for (int gx = 0; gx < kCols; ++gx)
	{
		for (int gy = 0; gy < g.gyMax; ++gy)
		{
			const int fx0 = kFieldX0 + gx * kBlock;
			const int fy0 = g.fldY0 + gy * kBlock;
			int occ = 0;
			for (int dy = 0; dy < kBlock; ++dy)
			{
				for (int dx = 0; dx < kBlock; ++dx)
				{
					const std::size_t ci =
						static_cast<std::size_t>(fy0 + dy) * kGridX
						+ static_cast<std::size_t>(fx0 + dx);
					if (m.occCnt[ci] >= 3) { ++occ; }
				}
			}
			if (occ < kBlock * kBlock / 3) { continue; }
			m.gcCol[g.at(gx, gy)] = 4; // 灰
		}
	}
}

// 2) 列充填: 天面より下の空洞（ミノでは埋められない洞窟）を埋める
void fillCrystalColumns(OccupancyMaps& m, const CrystalGrid& g)
{
	for (int gx = 0; gx < kCols; ++gx)
	{
		int carry = -1;
		for (int gy = g.gyMax - 1; gy >= 0; --gy)
		{
			auto& c = m.gcCol[g.at(gx, gy)];
			if (c >= 0) { carry = c; }
			else if (carry >= 0) { c = static_cast<std::int8_t>(carry); }
		}
	}
}

// 3) 粒子へ展開（セルごと 2×2 正格子）+ 占有帳簿。戻り値は書いた粒子数
std::uint32_t emitCrystalParticles(GameState& gs, const ClearIo& io, const OccupancyMaps& m,
                                   const CrystalGrid& g, int& cells)
{
	std::uint32_t w = 0;
	for (int gx = 0; gx < kCols; ++gx)
	{
		for (int gy = 0; gy < g.gyMax; ++gy)
		{
			if (m.gcCol[g.at(gx, gy)] < 0) { continue; }
			++cells;
			for (int dy = 0; dy < kBlock; ++dy)
			{
				for (int dx = 0; dx < kBlock; ++dx)
				{
					const int cx2 = kFieldX0 + gx * kBlock + dx;
					const int cy2 = g.fldY0 + gy * kBlock + dy;
					const std::size_t ci =
						static_cast<std::size_t>(cy2) * kGridX
						+ static_cast<std::size_t>(cx2);
					// 予算が尽きたら占有も立てない。粒子を伴わない占有は、
					// 何も描かれていない場所に当たり判定だけ残す
					if (w + 4 > kMaxParticles) { continue; }
					for (int s = 0; s < 4; ++s)
					{
						CpuParticle p = {};
						p.px = cx2 + 0.25f + (s % 2) * 0.5f;
						p.py = cy2 + 0.25f + (s / 2) * 0.5f;
						p.f00 = p.f11 = 1.0f;
						p.liquidDensity = 1.0f;
						p.mass = 0.25f;
						p.material = 1.0f;
						p.volume = 0.25f;
						p.lambda = 1.0f;
						p.logJp = 1.0f;
						p.enabled = 1.0f;
						p.pad = 7.0f; // 灰（種別 0-6 の外 = 半額）
						io.partUpPtr[w++] = p;
					}
					gs.frozenOcc[ci] = 1;
					gs.terrainOcc[ci] = 1; // 固まったブロック = そのままでは消えない
					if (gs.glowCells.size() < 4000)
					{
						gs.glowCells.push_back(static_cast<std::uint32_t>(ci));
					}
				}
			}
		}
	}
	return w;
}

bool tryCrystallize(GameState& gs, const ClearIo& io, OccupancyMaps& m, ClearActions& act)
{
	if (!gs.crystallizePending || gs.pendingSpawn != 0) { return false; }
	gs.crystallizePending = false;
	std::fill(gs.frozenOcc.begin(), gs.frozenOcc.end(), std::uint8_t{0});
	gs.glowCells.clear();

	const CrystalGrid g;
	markCrystalBlocks(m, g);
	fillCrystalColumns(m, g);
	int cells = 0; // 結晶化したゲームセル（6×6 ブロック）数
	const std::uint32_t w = emitCrystalParticles(gs, io, m, g, cells);

	act.compactPending = true; // 既存のコンパクション経路で全書き換え
	act.compactCount = w;
	io.countUpPtr[0] = w;
	gs.crystalGlowFrames = 12;
	gs.remixBonusFrames = 180; // 再結晶コンボ窓: 3 秒間は消去得点 ×3
	gs.eventFlashFrames = 8;
	seFire(kSeClear); // 上昇アルペジオ = 結晶化の音
	dbglog("metric crystallize: frame=%d cells=%d particles=%u\n",
	            gs.totalFrames, cells, w);
	return true;
}

void buildCellBins(GameState& gs, OccupancyMaps& m)
{
	const std::int8_t worldBin = (gs.worldYaruki >= 0.20f) ? 1 : 0;
	m.cellMat.assign(static_cast<std::size_t>(kGridX) * kGridY, -1);
	gs.stackTop = 0;
	gs.lastWaterCells = 0;
	for (std::size_t ci = 0; ci < m.cellMat.size(); ++ci)
	{
		if (m.occCnt[ci] < 2) { continue; }
		m.cellMat[ci] = worldBin;
		if (worldBin == 0) { ++gs.lastWaterCells; }
		gs.stackTop = std::max(gs.stackTop, static_cast<int>(ci / kGridX));
	}
}

// ゲームオーバー: 堆積が危険ラインを超え続けたら。
// 凍結相 = 5 検出（静止しているので即確定）/
// 溶解相 = 30 検出 ≈ 5 秒持続（崩落時の壁ジェットでは死なない — 実測）
// 危険予知は持続検出（≈1 秒）で点灯 — 溶解中の波しぶきが一瞬
// 高い行に触れただけでは鳴らさない
void checkStackGameOver(GameState& gs, const std::string& bestPath, bool replayMode)
{
	const int prevDanger = gs.dangerHold;
	gs.dangerHold = (gs.stackTop >= static_cast<int>(kGameOverY) - 18)
		? std::min(gs.dangerHold + 1, 99) : 0;
	// 危険域に入った瞬間とその後は一定間隔で警告音を鳴らす
	if (gs.gstate == GState::Playing && gs.dangerHold >= 6 &&
	    (prevDanger < 6 || (gs.dangerHold % 45) == 6))
	{
		seFire(kSeDanger);
	}
	if (gs.gstate == GState::Playing)
	{
		gs.gameOverTimer = (gs.stackTop >= static_cast<int>(kGameOverY))
			? gs.gameOverTimer + 1 : 0;
		if (gs.gameOverTimer >= (gs.simFrozen ? 5 : 30))
		{
			enterResult(gs, bestPath, replayMode);
			seFire(kSeOver);
			gs.eventFlashFrames = 12;
			dbglog("metric gameover: frame=%d path=stacktop stackTop=%d "
			            "frozen=%d\n", gs.totalFrames, gs.stackTop, gs.simFrozen ? 1 : 0);
		}
	}
}

// イベント警告: 変換対象セルを発光予告（発火前 40 フレーム）
void buildEventGlow(GameState& gs, OccupancyMaps& m)
{
	if (gs.eventWarnFrames <= 0 || gs.eventWarnFrames > 40) { return; }
	gs.glowCells.clear();
	for (std::uint32_t ci = 0;
	     ci < static_cast<std::uint32_t>(m.cellMat.size()); ++ci)
	{
		if (m.cellMat[ci] == gs.eventFrom &&
		    static_cast<float>(ci / kGridX) < gs.eventYMax)
		{
			gs.glowCells.push_back(ci);
			if (gs.glowCells.size() >= 4000) { break; }
		}
	}
}

// 凍結帯 = 本家のライン消し（色不問。全幅が埋まった段が消え、上が落ちる）。
// 全 60 セル埋まった行（frozenOcc 基準）が 6 行以上連続 = 1 段完成。
// 灰（テレイン）の扱い:
//   全面灰の行 = 消えない（埋める余地がない = 上から崩すしかない）
//   灰+新規の混在行 = 隙間を埋めれば消せる。ただし半額
//   消えたラインの直下の灰の段 = 消した厚みまで一緒に崩れる
// 幅いっぱいまで埋まった行に印を付ける。1=新規行 / 2=灰の混在行（半額）/ 0=非ライン
void markFullRows(const GameState& gs, OccupancyMaps& m)
{
	m.rowFull.assign(kGridY, 0); // 0=非ライン / 1=新規行 / 2=混在行（半額）
	m.rowTerr.assign(kGridY, 0);
	for (std::uint32_t y = kGuardianSize + 1; y + 1 < kGridY; ++y)
	{
		int cnt = 0, terr = 0;
		for (int x = kFieldX0; x < kFieldX0 + kCols * kBlock; ++x)
		{
			const std::uint32_t ci = y * kGridX + static_cast<std::uint32_t>(x);
			cnt += gs.frozenOcc[ci];
			terr += gs.terrainOcc[ci] ? 1 : 0;
		}
		if (cnt == kCols * kBlock)
		{
			m.rowFull[y] = (terr == 0) ? 1
				: (terr < kCols * kBlock) ? 2 : 0;
		}
		m.rowTerr[y] = static_cast<std::uint16_t>(terr);
	}
}

// 埋まった行を帯にまとめる。1 ブロック段ぶんの厚み（6 行）が揃った帯だけ消える。
// 戻り値は消える行数
int markClearBands(OccupancyMaps& m)
{
	m.rowClear.assign(kGridY, 0);
	int clearedRows = 0;
	for (std::uint32_t y = 0; y < kGridY;)
	{
		if (!m.rowFull[y]) { ++y; continue; }
		std::uint32_t yEnd = y;
		while (yEnd < kGridY && m.rowFull[yEnd]) { ++yEnd; }
		if (yEnd - y >= kBlock) // 1 ブロック段ぶんの厚み
		{
			for (std::uint32_t yy = y; yy < yEnd; ++yy)
			{
				// 1=新規行（全額）/ 3=混在行（半額）
				m.rowClear[yy] = (m.rowFull[yy] == 1) ? 1 : 3;
			}
			clearedRows += static_cast<int>(yEnd - y);
		}
		y = yEnd;
	}
	return clearedRows;
}

// 灰の崩落。消した帯の直下に接する灰の行が、消した厚みと同じ深さまで一緒に崩れる
// （rowClear=2）。全面が灰の行はこの崩落だけが消える道になっている。戻り値は崩れた行数
int markGrayCollapse(OccupancyMaps& m, int clearedRows)
{
	int grayRowsCleared = 0;
	if (clearedRows > 0)
	{
		for (std::uint32_t y = 0; y < kGridY;)
		{
			if (m.rowClear[y] != 1 && m.rowClear[y] != 3) { ++y; continue; }
			std::uint32_t yEnd = y;
			while (yEnd < kGridY &&
			       (m.rowClear[yEnd] == 1 || m.rowClear[yEnd] == 3)) { ++yEnd; }
			const int depth = static_cast<int>(yEnd - y);
			int d = 0;
			for (int yy = static_cast<int>(y) - 1;
			     yy > static_cast<int>(kGuardianSize) && d < depth &&
			     m.rowTerr[yy] > 0 && !m.rowClear[yy]; --yy, ++d)
			{
				m.rowClear[yy] = 2;
				++grayRowsCleared;
			}
			y = yEnd;
		}
	}
	return grayRowsCleared;
}

// 消える行より上を段ぶん下へずらすための、行ごとの下げ幅を作る
void buildShiftTable(OccupancyMaps& m)
{
	m.shiftAt.assign(kGridY, 0);
	int acc = 0;
	for (std::uint32_t y = 0; y < kGridY; ++y)
	{
		m.shiftAt[y] = acc;
		if (m.rowClear[y]) { ++acc; }
	}
}

// 消える行の粒子を捨て、残りを下げて書き戻す。戻り値は残った粒子数。
// removed / removedLow は得点用（混在行と崩落した灰は半額）
std::uint32_t compactFrozenParticles(const ClearIo& io, const OccupancyMaps& m, int n,
                                     int& removed, int& removedLow)
{
	std::uint32_t w = 0;
	for (int i = 0; i < n; ++i)
	{
		const auto& q = io.particles[i];
		if (q.enabled == 0.0f) { continue; }
		const int cy2 = std::clamp(static_cast<int>(q.py), 0,
		                           static_cast<int>(kGridY) - 1);
		if (m.rowClear[cy2])
		{
			++removed;
			removedLow += (m.rowClear[cy2] != 1) ? 1 : 0;
			continue;
		}
		if (w < kMaxParticles)
		{
			CpuParticle p = q;
			p.py -= static_cast<float>(m.shiftAt[cy2]);
			io.partUpPtr[w++] = p;
		}
	}
	return w;
}

// 占有帳簿も粒子と同じシフトで作り直す
void shiftOccupancy(GameState& gs, OccupancyMaps& m)
{
	m.occNext.assign(gs.frozenOcc.size(), 0);
	m.terNext.assign(gs.terrainOcc.size(), 0);
	for (std::uint32_t y = 0; y < kGridY; ++y)
	{
		if (m.rowClear[y]) { continue; }
		const std::uint32_t ty = y - static_cast<std::uint32_t>(m.shiftAt[y]);
		for (std::uint32_t x = 0; x < kGridX; ++x)
		{
			m.occNext[ty * kGridX + x] = gs.frozenOcc[y * kGridX + x];
			m.terNext[ty * kGridX + x] = gs.terrainOcc[y * kGridX + x];
		}
	}
	gs.frozenOcc = m.occNext;
	gs.terrainOcc = m.terNext;
}

// 凍結相の消去の配点。混在行と崩落した灰は半額。連鎖段数を倍率に掛ける
void scoreFrozenClear(GameState& gs, int lines, int removed, int removedLow)
{
	gs.combo = (gs.totalFrames - gs.lastClearFrame < 120) ? std::min(gs.combo + 1, 5) : 1;
	// 連鎖: 短窓（≤40F）で消去が続いたら段数を伸ばす（settle が誘発する連続消去）
	gs.chainCount = (gs.totalFrames - gs.lastClearFrame <= 40) ? (gs.chainCount + 1) : 1;
	if (gs.chainCount >= 2) { gs.chainPop = 50; gs.chainShow = gs.chainCount; }
	gs.lastClearFrame = gs.totalFrames;
	gs.score += static_cast<long long>(removed - removedLow) * lines * gs.combo * gs.chainCount;
	gs.score += static_cast<long long>(removedLow) * lines * gs.combo * gs.chainCount / 2;
	gs.pendingTspin = false;
	gs.totalLines += lines;
	++gs.totalClears;
	gs.eventFlashFrames = 10;
	g_clearKind.store(std::min(lines, 4));
	seFire(lines >= 4 ? (kSeClear | kSeFanfare) : kSeClear);
}

// 凍結相のライン消し。凍結世界は物理が止まっているので、古典どおり
// 行を消して上を下げる（シフトが「落下」を担う）
void clearFrozenLines(GameState& gs, const ClearIo& io, OccupancyMaps& m, int n,
                      ClearActions& act)
{
	if (!gs.simFrozen || gs.pendingSpawn != 0) { return; }
	markFullRows(gs, m);
	const int clearedRows = markClearBands(m);
	const int grayRowsCleared = markGrayCollapse(m, clearedRows);
	if (clearedRows == 0) { return; }

	buildShiftTable(m);
	int removed = 0, removedLow = 0;
	const std::uint32_t w = compactFrozenParticles(io, m, n, removed, removedLow);
	shiftOccupancy(gs, m);

	act.compactPending = true;
	act.compactCount = w;
	io.countUpPtr[0] = w;
	const int lines = clearedRows / kBlock;
	scoreFrozenClear(gs, lines, removed, removedLow);
	dbglog("metric line: frame=%d lines=%d rows=%d particles=%d "
	            "combo=%d score=%lld low=%d grayRows=%d\n",
	            gs.totalFrames, lines, clearedRows, removed, gs.combo, gs.score,
	            removedLow, grayRowsCleared);
}

// 揃った行に印を付ける。ゼリーは揺れて縁のセルが痩せるので、1 粒でも占有と
// みなし、60 セル中 58 で「揃った」扱いにする。全面が灰の行は埋める余地が
// ないので消えない。混在行は半額で消せる
void markJellyRows(const OccupancyMaps& m, std::vector<std::uint8_t>& jFull,
                   std::vector<std::uint8_t>& jGray)
{
	jFull.assign(kGridY, 0); // 0=非ライン / 1=色付き行 / 2=混在行（半額）
	jGray.assign(kGridY, 0);
	for (std::uint32_t y = kGuardianSize + 1; y + 1 < kGridY; ++y)
	{
		int cnt = 0, gray = 0;
		for (int x = kFieldX0; x < kFieldX0 + kCols * kBlock; ++x)
		{
			const std::size_t ci =
				static_cast<std::size_t>(y) * kGridX + static_cast<std::size_t>(x);
			if (m.occCnt[ci] < 1) { continue; }
			++cnt;
			int best = 0, bestN = -1;
			for (int c2 = 0; c2 < 5; ++c2)
			{
				if (m.colCnt[ci * 5 + c2] > bestN)
				{
					bestN = m.colCnt[ci * 5 + c2];
					best = c2;
				}
			}
			gray += (best == 4) ? 1 : 0;
		}
		if (cnt >= kCols * kBlock - 2)
		{
			jFull[y] = (gray == 0) ? 1 : (gray < cnt) ? 2 : 0;
		}
		jGray[y] = (gray > 0) ? 1 : 0;
	}
}

// 1 行ぶんのセルを消去マスクへ。1 粒のセルも消す（取り残すと浮遊カスになる）
void maskJellyRow(const ClearIo& io, const OccupancyMaps& m, std::uint32_t y, int& bucket)
{
	for (int x = kFieldX0; x < kFieldX0 + kCols * kBlock; ++x)
	{
		const std::uint32_t ci = y * kGridX + static_cast<std::uint32_t>(x);
		if (m.occCnt[ci] >= 1 && io.clearMaskPtr[ci] == 0)
		{
			io.clearMaskPtr[ci] = 2u;
			bucket += m.occCnt[ci];
		}
	}
}

// 硬いゼリー帯のライン消し: 形が保たれている間は本家の「横が揃ったら消える」を
// 維持する。占有ビン（occCnt≥1）で全幅 60 セル × 5 行連続を判定し clearMask で
// 消す（物理が生きているので上のゼリーは自然に落ちて着地する）。
// 灰の扱い: 全面灰の行は消えない / 混在行は埋めれば消える（半額）/
// 消えたラインの直下の灰の段は一緒に崩れる。
// 下降側の硬ゼリーフェーズ（cyc 1500-3000）限定: 回復上昇中は
// 液体期に平らになったプールが完成ライン扱いになってしまうため
void clearJellyLines(GameState& gs, const ClearIo& io, OccupancyMaps& m, int cycT,
                     int& jellyCleared, int& grayCleared, int& jellyLines)
{
	if (gs.simFrozen || gs.worldYaruki < 0.40f || gs.pendingSpawn != 0 ||
	    cycT < 1500 || cycT >= 3000) { return; }
	markJellyRows(m, m.jFull, m.jGray);

	int jRows = 0;
	for (std::uint32_t y = 0; y < kGridY;)
	{
		if (!m.jFull[y]) { ++y; continue; }
		std::uint32_t yEnd = y;
		while (yEnd < kGridY && m.jFull[yEnd]) { ++yEnd; }
		if (yEnd - y >= kBlock - 1) // 揺れ許容: 5 行連続から成立
		{
			for (std::uint32_t yy = y; yy < yEnd; ++yy)
			{
				// 混在行は半額バケツへ
				maskJellyRow(io, m, yy, m.jFull[yy] == 2 ? grayCleared : jellyCleared);
			}
			jRows += static_cast<int>(yEnd - y);
			// 直下の灰の崩落（消した厚みと同じ深さまで）
			const int depth = static_cast<int>(yEnd - y);
			int d = 0;
			for (int yy = static_cast<int>(y) - 1;
			     yy > static_cast<int>(kGuardianSize) && d < depth &&
			     m.jGray[yy]; --yy, ++d)
			{
				maskJellyRow(io, m, static_cast<std::uint32_t>(yy), grayCleared);
			}
		}
		y = yEnd;
	}
	jellyLines = jRows / kBlock;
}

// 色そろえ消去（砂テトリス式）: 柔らかいゼリー帯以降（cyc ≥3000）。
// 同色のセルが連結して左右の壁を橋渡ししたら、その色の連結成分が
// 消える（水 <20% は cellMat 側で消去なしに落ちる）。
// 灰（一度溶けて固まったもの）は色そろえの対象外 — 消す手段はライン崩落のみ
// セルの色 = そのセル内で最も多い系統。灰が優勢なセルは連結に参加させない
// （壁役の分断帯として働かせる）
void buildCellColors(OccupancyMaps& m)
{
	m.cellCol.assign(static_cast<std::size_t>(kGridX) * kGridY, -1);
	for (std::size_t ci = 0; ci < m.cellCol.size(); ++ci)
	{
		if (m.cellMat[ci] != 1) { continue; }
		int best = -1, bestN = 0;
		for (int c2 = 0; c2 < 5; ++c2) // 4 色 + 灰
		{
			if (m.colCnt[ci * 5 + c2] > bestN)
			{
				bestN = m.colCnt[ci * 5 + c2];
				best = c2;
			}
		}
		m.cellCol[ci] = (best == 4) ? std::int8_t{-1} : static_cast<std::int8_t>(best);
	}
}

// start から同色 4 近傍の連結成分を辿る。m.mem2 に成分のセルが入り、
// 左右の到達範囲を minX / maxX で返す
void floodColorComponent(OccupancyMaps& m, std::uint32_t start, int& minX, int& maxX)
{
	const std::int8_t c2 = m.cellCol[start];
	m.st2.clear();
	m.mem2.clear();
	m.st2.push_back(start);
	m.seen[start] = 1;
	minX = kGridX;
	maxX = -1;
	while (!m.st2.empty())
	{
		const std::uint32_t ci = m.st2.back();
		m.st2.pop_back();
		m.mem2.push_back(ci);
		const int x = static_cast<int>(ci % kGridX);
		const int y = static_cast<int>(ci / kGridX);
		minX = std::min(minX, x);
		maxX = std::max(maxX, x);
		const int nx[4] = {x - 1, x + 1, x, x};
		const int ny[4] = {y, y, y - 1, y + 1};
		for (int k = 0; k < 4; ++k)
		{
			if (nx[k] < 0 || ny[k] < 0 || nx[k] >= static_cast<int>(kGridX) ||
			    ny[k] >= static_cast<int>(kGridY)) { continue; }
			const std::uint32_t cj =
				static_cast<std::uint32_t>(ny[k]) * kGridX + nx[k];
			if (!m.seen[cj] && m.cellCol[cj] == c2)
			{
				m.seen[cj] = 1;
				m.st2.push_back(cj);
			}
		}
	}
}

void clearColorMatch(GameState& gs, const ClearIo& io, OccupancyMaps& m, int cycT,
                     int& colorCleared)
{
	if (gs.simFrozen || cycT < 3000) { return; }
	buildCellColors(m);
	// 同色連結成分が壁から壁まで橋渡ししたら消える
	m.seen.assign(m.cellCol.size(), 0);
	for (std::uint32_t start = 0; start < m.cellCol.size(); ++start)
	{
		if (m.cellCol[start] < 0 || m.seen[start]) { continue; }
		int minX = 0, maxX = 0;
		floodColorComponent(m, start, minX, maxX);
		if (minX > static_cast<int>(kGuardianSize) + 3 ||
		    maxX < static_cast<int>(kGridX - kGuardianSize - 4) ||
		    m.mem2.size() < 60) { continue; }
		for (const auto ci : m.mem2)
		{
			if (io.clearMaskPtr[ci] == 0)
			{
				io.clearMaskPtr[ci] = 2u; // 発光予告 + 粒子消去
				colorCleared += m.occCnt[ci];
			}
		}
	}
}

// ── 試作（--proto）: ルールを 1 つに削る ──
// 横一列の充填率がしきい値を超え、かつその行が落ち着いていたら消える。
// 相による切り替えも色そろえも再結晶もない。攻略法だけが物性で変わる。
//
// 「落ち着いていたら」の条件が要る理由: 液体は自分で水平になるので、量さえ
// あればプレイヤーが何もしなくても行が埋まる。このリポジトリは以前それを
// 踏んでいて、clearJellyLines を特定の位相へ閉じ込めることで避けていた
// （「液体期に平らになったプールが完成ライン扱いになってしまうため」）。
// ここでは位相ではなく動きの総量で切る。流れている最中は消えない
void clearDensityRows(GameState& gs, const ClearIo& io, OccupancyMaps& m, int& cleared,
                      int& autoCleared)
{
	if (gs.pendingSpawn != 0) { return; }
	constexpr int kFullPerCell = 4;      // particlesPerCellAxis^2
	constexpr int kFieldCells = kCols * kBlock;
	constexpr float kCalmPerParticle = 0.30f; // これを超えて動いていたら流動中
	const int needed =
		static_cast<int>(gs.protoFill * static_cast<float>(kFieldCells * kFullPerCell));

	m.rowFull.assign(kGridY, 0);
	for (std::uint32_t y = kGuardianSize + 1; y + 1 < kGridY; ++y)
	{
		int sum = 0;
		for (int x = kFieldX0; x < kFieldX0 + kFieldCells; ++x)
		{
			sum += m.occCnt[y * kGridX + static_cast<std::uint32_t>(x)];
		}
		if (sum < needed) { continue; }
		if (m.rowAgit[y] > kCalmPerParticle * static_cast<float>(sum)) { continue; }
		m.rowFull[y] = 1;
	}
	// 1 ブロック段ぶんの厚みが揃った帯だけ消す（1 行だけの偶然では消えない）
	for (std::uint32_t y = 0; y < kGridY;)
	{
		if (!m.rowFull[y]) { ++y; continue; }
		std::uint32_t yEnd = y;
		while (yEnd < kGridY && m.rowFull[yEnd]) { ++yEnd; }
		if (yEnd - y >= kBlock)
		{
			for (std::uint32_t yy = y; yy < yEnd; ++yy)
			{
				for (int x = kFieldX0; x < kFieldX0 + kFieldCells; ++x)
				{
					const std::uint32_t ci = yy * kGridX + static_cast<std::uint32_t>(x);
					if (io.clearMaskPtr[ci] != 0) { continue; }
					io.clearMaskPtr[ci] = 2u;
					cleared += m.occCnt[ci];
				}
			}
			// 直前の着地から遠いなら、プレイヤーの一手ではなく勝手に消えたもの。
			// これが多いなら密度ルールは成立していない
			if (gs.totalFrames - gs.lastLockFrame > 90) { ++autoCleared; }
		}
		y = yEnd;
	}
}

// 配点 + 発光予告 + 帳簿掃除（消去が成立したときだけ呼ばれる側で分岐）
void applyClearScore(GameState& gs, const ClearIo& io, int colorCleared, int grayCleared,
                     int jellyCleared, int jellyLines)
{
	if (colorCleared + grayCleared + jellyCleared <= 0) { return; }
	gs.fxFrames = 22; // 発光（11f 予告）→ 実消去 → フラッシュ減衰
	gs.glowCells.clear();
	for (std::uint32_t ci = 0; ci < static_cast<std::uint32_t>(kGridX) * kGridY; ++ci)
	{
		if (io.clearMaskPtr[ci] != 0)
		{
			gs.glowCells.push_back(ci);
			// 凍結中の占有帳簿からも消す（消えた粒子が透明な壁になる対策）
			gs.frozenOcc[ci] = 0;
		}
	}
	gs.combo = (gs.totalFrames - gs.lastClearFrame < 120) ? std::min(gs.combo + 1, 5) : 1;
	// 連鎖: 液体相は残りが流れ落ちて新しい色つながりができ、短窓で連続消去＝連鎖
	gs.chainCount = (gs.totalFrames - gs.lastClearFrame <= 40) ? (gs.chainCount + 1) : 1;
	if (gs.chainCount >= 2) { gs.chainPop = 50; gs.chainShow = gs.chainCount; }
	gs.lastClearFrame = gs.totalFrames;
	// 配点: スライムの色そろえ = remix 倍率 / ゼリーのライン = ライン単価 /
	// 崩落した灰 = ライン単価の半額。連鎖段数を倍率に掛ける
	const int remixMult = (gs.remixBonusFrames > 0) ? 3 : 1;
	const int jl = std::max(jellyLines, 1);
	gs.score += static_cast<long long>(colorCleared) * gs.combo * remixMult * gs.chainCount;
	gs.score += static_cast<long long>(jellyCleared) * jl * gs.combo * gs.chainCount;
	gs.score += static_cast<long long>(grayCleared) * jl * gs.combo * gs.chainCount / 2;
	gs.totalLines += jl;
	++gs.totalClears;
	g_clearKind.store(std::min(jl, 4));
	seFire(jl >= 4 ? (kSeClear | kSeFanfare) : kSeClear);
	// 成立性メトリクス: 消去ペース・堆積高さを記録（ゲームバランス判断用）
	dbglog("metric clear: frame=%d pieces=%d clears=%d color=%d "
	            "jelly=%d jlines=%d gray=%d combo=%d remix=%d score=%lld "
	            "stackTop=%d\n",
	            gs.totalFrames, gs.piecesPlaced, gs.totalClears, colorCleared,
	            jellyCleared, jellyLines, grayCleared, gs.combo, remixMult,
	            gs.score, gs.stackTop);
}

// コンパクション: 無効粒子が溜まったら詰め直し（容量保護）
void maybeCompact(GameState& gs, const ClearIo& io, bool clearPending, int n,
                  int enabledCount, ClearActions& act)
{
	if (clearPending || gs.pendingSpawn != 0 ||
	    gs.lastCount <= static_cast<int>(kMaxParticles) - 4096 ||
	    enabledCount >= gs.lastCount) { return; }
	std::uint32_t w = 0;
	for (int i = 0; i < n; ++i)
	{
		if (io.particles[i].enabled != 0.0f) { io.partUpPtr[w++] = io.particles[i]; }
	}
	act.compactPending = true;
	act.compactCount = w;
	io.countUpPtr[0] = w;
}
} // namespace

ClearActions updateLineClear(GameState& gs, const ClearIo& io, bool clearPending,
                             const std::string& bestPath, bool replayMode)
{
	ClearActions act;
	static OccupancyMaps m; // 走査バッファ（容量を呼び出し間で保持）
	const int n = std::min(gs.lastCount, static_cast<int>(kMaxParticles));
	int enabledCount = 0;
	double agitation = 0.0; // ふつふつ度: 平均変位量（鎮静の効き具合の計測）
	scanParticles(io, m, n, enabledCount, agitation);
	gs.avgYaruki = static_cast<int>(gs.worldYaruki * 100.0f);
	// 再結晶ティックは消去判定を飛ばす（次回から通常）
	if (tryCrystallize(gs, io, m, act)) { return act; }
	buildCellBins(gs, m);
	checkStackGameOver(gs, bestPath, replayMode);
	buildEventGlow(gs, m);
	if ((gs.totalFrames % 600) == 3) // 10 秒ごとに堆積ペースを記録
	{
		dbglog("metric height: frame=%d pieces=%d stackTop=%d/%d "
		            "particles=%d clears=%d agitation=%.4f yaruki=%d\n",
		            gs.totalFrames, gs.piecesPlaced, gs.stackTop,
		            static_cast<int>(kGameOverY), enabledCount, gs.totalClears,
		            enabledCount > 0 ? agitation / enabledCount : 0.0,
		            gs.avgYaruki);
	}
	// 消去ルールは相で切り替える:
	//   凍結帯 = 本家のライン消し（色不問。全幅が埋まった段が消え、上が落ちる）
	//   溶解中 = 色そろえ（同色が壁-壁につながったら消える）
	//   水（<20%）= 消去手段なし
	std::memset(io.clearMaskPtr, 0, 4ull * kGridX * kGridY);
	int colorCleared = 0; // 色そろえ（得点対象）
	int grayCleared = 0;  // 灰の連結消去（半額）
	if (gs.protoMode)
	{
		int autoCleared = 0;
		clearDensityRows(gs, io, m, colorCleared, autoCleared);
		if (colorCleared > 0)
		{
			dbglog("metric proto: frame=%d cells=%d auto=%d pieces=%d\n",
			       gs.totalFrames, colorCleared, autoCleared, gs.piecesPlaced);
		}
		applyClearScore(gs, io, colorCleared, 0, 0, 0);
		maybeCompact(gs, io, clearPending, n, enabledCount, act);
		return act;
	}
	clearFrozenLines(gs, io, m, n, act);
	int jellyCleared = 0; // ゼリーライン（色付き行）の粒子数
	int jellyLines = 0;
	const int cycT = gs.cycleFrames % 4800;
	clearJellyLines(gs, io, m, cycT, jellyCleared, grayCleared, jellyLines);
	clearColorMatch(gs, io, m, cycT, colorCleared);
	applyClearScore(gs, io, colorCleared, grayCleared, jellyCleared, jellyLines);
	maybeCompact(gs, io, clearPending, n, enabledCount, act);
	return act;
}
} // namespace ft
