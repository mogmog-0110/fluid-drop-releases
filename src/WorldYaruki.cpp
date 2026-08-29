// fluidtetris: 世界やる気の「波」の更新（宣言は WorldYaruki.hpp）。
#include "WorldYaruki.hpp"

#include <algorithm>

#include "ChiptuneAudio.hpp"
#include "Debug.hpp"

namespace ft
{
void updateWave(GameState& gs)
{
	// ── 世界やる気の波 ──
	// 凍結帯 36 秒（1.0 → 0.45）→ 溶解 14 秒（→ 0.15）→ 自然回復 10 秒（→ 1.0）。
	// プレイヤーに回復手段は無く、波を読んで立ち回る
	const float prevW = gs.worldYaruki;
	if (gs.protoMode)
	{
		// 試作では時間変化を止め、物性だけを評価対象にする。
		gs.worldYaruki = gs.protoSoft;
		gs.simFrozen = false;
		return;
	}
	if (gs.gstate == GState::Result)
	{
		gs.worldYaruki = std::max(gs.worldYaruki - 1.0f / 300.0f, 0.0f); // 終局は沈むだけ
	}
	else if (gs.gstate == GState::Playing || gs.gstate == GState::Tutorial)
	{                                   // タイトル/ポーズ中は波が止まる
		// 通常プレイだけ周期を進める。チュートリアルは入力処理側が
		// cycleFrames を台本どおり設定済み
		if (gs.gstate == GState::Playing) { ++gs.cycleFrames; }
		// 固体、硬いゼリー、柔らかいゼリー、液状の順に循環する。
		// 硬いゼリーを長く保ち、固体と液状を短いアクセントにする。
		// 固体 → 硬いゼリー → 柔らかいゼリー → 液状 → 固体 の 1 周。
		// 硬ゼリーが一番長く、カチカチと液状がその両端のアクセントになる
		const int t = gs.cycleFrames % 4800; // 周期 80 秒
		if (t < 1500) // カチカチ帯（鉄）25 秒
		{
			gs.worldYaruki = 1.0f - 0.55f * (t / 1500.0f);
		}
		else if (t < 3000) // ★硬いゼリー帯 30 秒: 前半は硬さ平坦
		{                  //   （強減衰帯をキープ = ずっとカチカチに近い）
			const int u = t - 1500;
			gs.worldYaruki = (u < 1200) ? 0.445f
			                         : 0.445f - 0.025f * ((u - 1200) / 300.0f);
		}
		else if (t < 3900) // ★柔らかいゼリー帯 15 秒: 形は保つが揺れて垂れる
		{
			gs.worldYaruki = 0.42f - 0.11f * ((t - 3000) / 900.0f);
		}
		else if (t < 4200) // 液状化 5 秒（崩壊の見せ場）
		{
			gs.worldYaruki = 0.31f - 0.16f * ((t - 3900) / 300.0f);
		}
		else // 回復 5 秒（55% で再結晶 ≈ t=4341）
		{
			gs.worldYaruki = 0.15f + 0.85f * ((t - 4200) / 300.0f);
		}
	}
	// 55％以上で凍結し、45％未満で溶解するヒステリシスにより境界の明滅を防ぐ。
	// タイトルは凍結扱いとし、リザルトだけ溶解を演出する。
	const bool nowFrozen =
		(gs.simFrozen ? gs.worldYaruki >= 0.45f : gs.worldYaruki >= 0.55f) &&
		gs.gstate != GState::Result;
	if (gs.simFrozen && !nowFrozen)
	{
		// 溶解時は占有状態を物理側へ引き継ぐため、凍結側の占有を消去する。
		std::fill(gs.frozenOcc.begin(), gs.frozenOcc.end(), std::uint8_t{0});
		std::fill(gs.terrainOcc.begin(), gs.terrainOcc.end(), std::uint8_t{0});
		gs.meltSettleFrames = 50; // 整定: 重なり解放の暴発（浮き上がり）防止
		seFire(kSeMelt);
	}
	else if (!gs.simFrozen && nowFrozen)
	{
		// 再凍結時はグリッドへ再結晶化する。形は整列するが、色は流動後の状態を保つ。
		gs.crystallizePending = true;
	}
	gs.simFrozen = nowFrozen;
	if (prevW >= 0.20f && gs.worldYaruki < 0.20f) { seFire(kSeMelt); } // 水化
}

bool updateEventProgress(GameState& gs)
{
	if (gs.eventWarnFrames <= 0) { return false; }
	--gs.eventWarnFrames;
	if (gs.eventWarnFrames != 0) { return false; }
	// 変換カーネルは今フレームのコマンド記録でディスパッチする。
	gs.eventFlashFrames = 8;
	gs.eventCooldown = 120; // 変換後 2 秒は消去判定を止め、流動の見せ場を作る
	gs.glowCells.clear();
	dbglog("metric event: frame=%d pieces=%d %s (%d->%d yMax=%.0f)\n",
	            gs.totalFrames, gs.piecesPlaced, gs.eventName,
	            gs.eventFrom, gs.eventTo, gs.eventYMax);
	return true;
}

void updateEffectTimers(GameState& gs)
{
	if (gs.eventFlashFrames > 0) { --gs.eventFlashFrames; }
	if (gs.tspinPop > 0) { --gs.tspinPop; }
	const int lvNow = static_cast<int>(gs.totalLines / 5);
	if (lvNow > gs.curLevel && gs.gstate == GState::Playing)
	{
		gs.curLevel = lvNow;
		seFire(kSeLevelUp);
	}
	if (gs.eventCooldown > 0) { --gs.eventCooldown; }
	if (gs.crystalGlowFrames > 0) { --gs.crystalGlowFrames; }
	if (gs.remixBonusFrames > 0) { --gs.remixBonusFrames; }
	if (gs.meltSettleFrames > 0) { --gs.meltSettleFrames; }
	if (gs.chainPop > 0) { --gs.chainPop; }
}
} // namespace ft
