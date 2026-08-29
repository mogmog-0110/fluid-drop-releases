// fluidtetris: HUD へ渡す文字列の組み立て（宣言は HudBridge.hpp）。
#include "HudBridge.hpp"

#include <algorithm>
#include <cstdio>

#include "SimTypes.hpp"

namespace ft
{
std::string titleText(const GameState& gs)
{
	char buf[240];
	std::snprintf(buf, sizeof(buf),
		"FLUID DROP  score=%lld  best=%lld  lv=%d  yaruki=%d%%%s%s%s",
		gs.score, gs.bestScore, gs.curLevel, gs.avgYaruki,
		gs.remixBonusFrames > 0 ? "  REMIX x3!" : "",
		gs.combo > 1 ? "  COMBO!" : "",
		gs.gstate == GState::Result ? "  ** RESULT **" : "");
	return buf;
}

namespace
{
std::string hudUpdateCall(const GameState& gs, int cyc, const char* phase, int next2,
                          const char* gst, int tutSeg, const char* padKind)
{
	char js[1024];
	std::snprintf(js, sizeof(js),
		"window.hud&&window.hud.update({score:%lld,lv:%d,yaruki:%d,cyc:%d,"
		"phase:'%s',next:%d,next2:%d,hold:%d,remix:%d,combo:%d,"
		"lines:%d,pieces:%d,time:%d,danger:%d,"
		"gstate:'%s',best:%lld,newrec:%d,stack:%d,pad:'%s',tut:%d,"
		"optsel:%d,optbgm:%d,optse:%d,optshake:%d,optret:%d,tspin:%d,tsel:%d,asel:%d,"
		"chain:%d});",
		gs.score, gs.curLevel, gs.avgYaruki, cyc, phase, gs.nextType, next2, gs.holdType,
		gs.remixBonusFrames > 0 ? 1 : 0, gs.combo,
		static_cast<int>(gs.totalLines), gs.piecesPlaced, gs.playFrames / 60,
		gs.dangerHold >= 6 ? 1 : 0,
		gst, gs.bestScore, gs.newRecord ? 1 : 0,
		std::clamp(gs.stackTop * 100 / static_cast<int>(kGameOverY), 0, 100),
		padKind, tutSeg,
		gs.optSel, static_cast<int>(gs.optBgm * 100), static_cast<int>(gs.optSe * 100),
		gs.optShake ? 1 : 0,
		gs.optReturn == GState::Paused ? 1 : 0, gs.tspinPop > 0 ? 1 : 0,
		gs.titleSel, gs.askSel,
		gs.chainPop > 0 ? gs.chainShow : 0);
	return js;
}
} // namespace

std::string hudScript(const GameState& gs)
{
	const int t = gs.cycleFrames % 4800;
	// 相は物性の帯から導出（カチカチ / 硬ゼリー / 柔ゼリー / 液体）
	const char* phase = gs.simFrozen ? "frozen"
		: (gs.worldYaruki >= 0.40f) ? "jhard"
		: (gs.worldYaruki >= 0.22f) ? "jsoft" : "liquid";
	// 次の次（bag を覗くだけ。乱数は消費しない = リプレイ決定論を保つ。
	// 袋の境界では次の撹拌まで不明なので -1 = 非表示）
	const int next2 = (gs.bagIdx < 7) ? gs.bag[gs.bagIdx] : -1;
	const char* gst = gs.gstate == GState::Title ? "title"
		: gs.gstate == GState::Ask ? "ask"
		: gs.gstate == GState::Controls ? "ctrl"
		: gs.gstate == GState::Tutorial ? "tut"
		: gs.gstate == GState::Paused ? "pause"
		: gs.gstate == GState::Result ? "result"
		: gs.gstate == GState::Options ? "opt" : "play";
	// チュートリアルの説明セグメント: tutFrames ベースの安定ステージ。
	// 各ステージはホールド + 次への早送りを含む（早送り中にキャプションが
	// パッと切り替わって読めない問題を防ぐ）。タイムラインの t と対応
	int tutSeg = 0;
	if (gs.gstate == GState::Tutorial)
	{
		tutSeg = (gs.tutFrames < 300)  ? 0  // イントロ
		       : (gs.tutFrames < 900)  ? 1  // カチカチ＝普通のテトリス
		       : (gs.tutFrames < 1500) ? 2  // 硬ゼリー
		       : (gs.tutFrames < 2040) ? 3  // 柔ゼリー
		       : (gs.tutFrames < 2580) ? 4  // 液体
		       : (gs.tutFrames < 3180) ? 5  // ひえて鉄になる
		       : (gs.tutFrames < 4200) ? 6  // 鉄の上でテトリス（下の鉄も崩れる）
		       : 7;                       // しめ（波を読んで連鎖をねらう）
	}
	// パッド表記: XInput が見えるなら Xbox 系（XInput は MS 系しか拾わない）、
	// SDL のみなら PS 系（DS4/DS5）とみなす
	const char* padKind = gs.padXi ? "xbox" : gs.padSdlOn ? "ps" : "none";
	return hudUpdateCall(gs, t, phase, next2, gst, tutSeg, padKind);
}
} // namespace ft
