// fluidtetris: 1 フレーム分のゲーム更新（宣言は GameStep.hpp）。
#include "GameStep.hpp"

#include <algorithm>

#include "ChiptuneAudio.hpp"
#include "LineClear.hpp"
#include "PieceControl.hpp"
#include "SplatBuilder.hpp"
#include "TutorialDirector.hpp"
#include "WorldYaruki.hpp"

namespace ft
{
namespace
{
// 消去判定を回すフレームか。条件はこのフレームのフロー更新とピース操作を
// 通したあとの状態で決まるので、ホスト側では先に判断できない
bool needsParticleReadback(const GameState& gs)
{
	return (gs.gstate == GState::Playing || gs.gstate == GState::Tutorial) &&
	       gs.fxFrames == 0 && gs.eventCooldown == 0 && gs.lastCount > 0 &&
	       ((gs.totalFrames % 10) == 3 || gs.crystallizePending);
}
} // namespace

StepPlan stepGame(GameState& gs, mitiru::module::InputSnapshot& snap, const StepReadback& rb,
                  const StepUpload& up, const StepConfig& cfg)
{
	StepPlan plan;
	if (updateFlow(gs, snap, cfg.replayMode, cfg.optPath, cfg.start))
	{
		plan.quit = true;
		return plan;
	}
	updateTutorial(gs, snap);
	if (cfg.demo && gs.gstate == GState::Playing) { updateDemo(gs, snap); }
	++gs.totalFrames;
	g_seTraceFrame = gs.totalFrames; // SE 発火に現在フレームを刻む（トレース用）
	if (gs.gstate == GState::Playing) { ++gs.playFrames; }

	// マウス: フィールドは中央配置なのでオフセットを引いてセル座標へ変換する
	const float curX = snap.mouseX - kFieldOffX, curY = snap.mouseY - kFieldOffY;
	plan.mouseX = curX / kFieldW * kGridX;
	plan.mouseY = (1.0f - curY / kFieldH) * kGridY;
	plan.mouseVx = (plan.mouseX - gs.prevMx) * 60.0f;
	plan.mouseVy = (plan.mouseY - gs.prevMy) * 60.0f;
	gs.prevMx = plan.mouseX; gs.prevMy = plan.mouseY;

	updateWave(gs);
	updatePiece(gs, snap, PieceIo{rb.grid, up.piece, up.count}, cfg.bestPath, cfg.replayMode);

	plan.transformKernel = updateEventProgress(gs);
	updateEffectTimers(gs);

	if (gs.fxFrames > 0)
	{
		--gs.fxFrames;
		if (gs.fxFrames == 11) { plan.clearKernel = true; } // 発光の頂点で実消去
	}
	if (needsParticleReadback(gs) && rb.acquireParticles != nullptr)
	{
		if (const CpuParticle* particles = rb.acquireParticles(rb.ctx))
		{
			const ClearIo cio{particles, up.part, up.count, up.clearMask};
			const ClearActions act =
				updateLineClear(gs, cio, plan.clearKernel, cfg.bestPath, cfg.replayMode);
			if (act.compactPending)
			{
				plan.compact = true;
				plan.compactCount = act.compactCount;
				gs.lastCount = static_cast<int>(act.compactCount);
			}
			if (rb.releaseParticles != nullptr) { rb.releaseParticles(rb.ctx); }
		}
	}

	plan.splatPtCount = buildSplatPoints(gs, up.splatPt);
	plan.timeF = static_cast<float>(gs.totalFrames) / 60.0f;

	if (gs.doReset)
	{
		gs.doReset = false;
		plan.reset = true;
		gs.lastCount = 0;
		gs.pendingSpawn = 0;
	}
	else if (gs.pendingSpawn > 0)
	{
		plan.pieceAppend = gs.pendingSpawn;
	}

	// 画面ゆれは乱数を消費する。描画を出すかどうかで消費が変わると決定論が割れる
	// ので、分岐の前にここで必ず引く。
	const float clearFlash = (gs.fxFrames > 0 && gs.fxFrames <= 11) ? gs.fxFrames / 11.0f : 0.0f;
	plan.flash = std::max(clearFlash, gs.eventFlashFrames / 8.0f);
	const bool shakeOn = gs.optShake && plan.flash > 0;
	plan.shakeX = shakeOn ? static_cast<float>(static_cast<int>(nextRand(gs) % 7) - 3) : 0.0f;
	plan.shakeY = shakeOn ? static_cast<float>(static_cast<int>(nextRand(gs) % 7) - 3) : 0.0f;

	const bool downP = snap.keysDown['P'] != 0;
	plan.shotRequested = downP && !gs.hP;
	gs.hP = downP;
	return plan;
}
} // namespace ft
