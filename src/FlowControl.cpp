// fluidtetris: game-flow state machine + reset (declarations in FlowControl.hpp).
#include "FlowControl.hpp"

#include "Keys.hpp"

#include <algorithm>

#include "ChiptuneAudio.hpp"
#include "HudBridge.hpp"
#include "PieceSpawn.hpp"
#include "Settings.hpp"
#include "SimTypes.hpp"

namespace ft
{
namespace
{
// オプションの永続化（リプレイ中は書き込まない = 決定論を汚さない）
void saveOpt(const GameState& gs, bool replayMode, const std::string& optPath)
{
	if (replayMode) { return; }
	ft::saveOptions(optPath, gs.optBgm, gs.optSe, gs.optShake, gs.aiDifficulty);
}
} // namespace

void resetGame(GameState& gs)
{
	gs.doReset = true;
	gs.piecesPlaced = 0;
	gs.score = 0;
	gs.combo = 0;
	gs.totalLines = 0;
	gs.curLevel = 0;
	gs.pendingTspin = false;
	gs.tspinPop = 0;
	gs.tutHold = false;
	gs.newRecord = false;
	gs.nextEventAt = 1 << 30;
	gs.eventWarnFrames = 0;
	gs.eventFlashFrames = 0;
	gs.glowCells.clear();
	gs.gameOverTimer = 0;
	gs.dangerHold = 0;
	gs.meltSettleFrames = 0;
	gs.worldYaruki = 1.0f;
	gs.cycleFrames = 0;
	gs.avgYaruki = 100;
	gs.holdType = -1;
	gs.holdUsed = false;
	gs.bagIdx = 7;
	gs.dasDir = 0;
	gs.dasTimer = 0;
	gs.playFrames = 0;
	gs.simFrozen = true;
	gs.crystallizePending = false;
	gs.crystalGlowFrames = 0;
	gs.remixBonusFrames = 0;
	gs.chainCount = 0;
	gs.chainPop = 0;
	gs.chainShow = 0;
	// 遷移キーを押しっぱなしのまま開始しても誤爆させない
	gs.hSp = true;
	gs.hX = true;
	gs.hZ = true;
	std::fill(gs.frozenOcc.begin(), gs.frozenOcc.end(), std::uint8_t{0});
	std::fill(gs.terrainOcc.begin(), gs.terrainOcc.end(), std::uint8_t{0});
	spawnPiece(gs);
}

namespace
{
// このフレームに押されているメニュー操作。エッジは gs のフラグと突き合わせて取る
struct MenuKeys
{
	bool start, back, tut, pause, left, right, up, down, options;
};

MenuKeys readMenuKeys(const mitiru::module::InputSnapshot& snap)
{
	// すすむ = SPACE / X / Enter、もどる = Z、ポーズ = Enter、
	// チュートリアル = C、オプションを開く = O
	return MenuKeys{
		(snap.keysDown[ft::key::Space] | snap.keysDown['X'] |
		 snap.keysDown[ft::key::Return]) != 0,
		snap.keysDown['Z'] != 0,
		snap.keysDown['C'] != 0,
		snap.keysDown[ft::key::Return] != 0,
		snap.keysDown[ft::key::Left] != 0,
		snap.keysDown[ft::key::Right] != 0,
		snap.keysDown[ft::key::Up] != 0,
		snap.keysDown[ft::key::Down] != 0,
		snap.keysDown['O'] != 0,
	};
}

// テスト用の起動フラグを入力として注ぎ込む。SPACE をパルスさせてエッジを作る
void injectStartFlags(GameState& gs, mitiru::module::InputSnapshot& snap, const StartFlags& sf)
{
	if (sf.tutorial && gs.gstate == GState::Title)
	{
		snap.keysDown[ft::key::Space] = (gs.totalFrames % 2 == 0) ? 1 : 0;
	}
	if (sf.tutorial && gs.gstate == GState::Ask)
	{
		gs.askSel = 1; // あそびかたを みる
		snap.keysDown[ft::key::Space] = (gs.totalFrames % 2 == 0) ? 1 : 0;
	}
	if (sf.opt && gs.gstate == GState::Title)
	{
		gs.titleSel = 1;
		snap.keysDown[ft::key::Space] = (gs.totalFrames % 2 == 0) ? 1 : 0;
	}
	// Title→Ask→Controls→本編 を順に突破（SP をパルスさせてエッジを作る）
	if (sf.play && (gs.gstate == GState::Title || gs.gstate == GState::Ask ||
	                gs.gstate == GState::Controls))
	{
		snap.keysDown[ft::key::Space] = (gs.totalFrames % 2 == 0) ? 1 : 0;
	}
	if (sf.ask && gs.gstate == GState::Title)
	{
		snap.keysDown[ft::key::Space] = (gs.totalFrames % 2 == 0) ? 1 : 0;
	}
	if (sf.ctrl && (gs.gstate == GState::Title || gs.gstate == GState::Ask))
	{
		snap.keysDown[ft::key::Space] = (gs.totalFrames % 2 == 0) ? 1 : 0;
	}
}

// ESC。プレイ中はポーズ、画面の途中なら 1 段戻る。戻り先が無ければ終了を返す
bool handleEscape(GameState& gs, const mitiru::module::InputSnapshot& snap, bool replayMode,
                  const std::string& optPath)
{

	const bool dEsc = snap.keysDown[ft::key::Escape] != 0;
	if (dEsc && !gs.hEsc)
	{
		if (gs.gstate == GState::Playing && !replayMode)
		{
		gs.gstate = GState::Paused;
		}
		else if (gs.gstate == GState::Tutorial)
		{
		resetGame(gs);
		gs.gstate = GState::Ask;
		}
		else if (gs.gstate == GState::Controls)
		{
		gs.gstate = GState::Ask; // 操作説明 → 確認へ戻る
		}
		else if (gs.gstate == GState::Ask)
		{
		gs.gstate = GState::Title; // 確認 → タイトルへ戻る
		}
		else if (gs.gstate == GState::Options)
		{
		saveOpt(gs, replayMode, optPath);
		gs.gstate = gs.optReturn; // オプションを閉じる
		}
		else
		{
		gs.hEsc = dEsc;
		return true; // タイトル / ポーズ / リザルト / リプレイ = 終了
		}
	}
	gs.hEsc = dEsc;
	return false;
}

// ↑↓ の項目移動と、オプション画面の値調整
void updateMenuSelection(GameState& gs, const MenuKeys& k, bool replayMode,
                         const std::string& optPath)
{
	// O はポーズからオプションを開くショートカット（タイトルはメニューで選ぶ）
	if (gs.gstate == GState::Paused && k.options && !gs.hOpt)
	{
		gs.optReturn = gs.gstate; gs.gstate = GState::Options;
	}
	gs.hOpt = k.options;
	// 矢印（↑↓）で項目を移動: Title / Ask / Options 共通
	if (k.up && !gs.hOptU)
	{
		if (gs.gstate == GState::Title) { gs.titleSel = (gs.titleSel + 1) & 1; }
		else if (gs.gstate == GState::Ask) { gs.askSel = (gs.askSel + 1) & 1; }
		else if (gs.gstate == GState::Options) { gs.optSel = (gs.optSel + 2) % 3; }
	}
	if (k.down && !gs.hOptD)
	{
		if (gs.gstate == GState::Title) { gs.titleSel = (gs.titleSel + 1) & 1; }
		else if (gs.gstate == GState::Ask) { gs.askSel = (gs.askSel + 1) & 1; }
		else if (gs.gstate == GState::Options) { gs.optSel = (gs.optSel + 1) % 3; }
	}
	gs.hOptU = k.up; gs.hOptD = k.down;
	// オプションの値調整（←→ で変更 / Z・ESC で閉じる）
	if (gs.gstate == GState::Options)
	{
		const float adj = (k.right ? 1.0f : 0.0f) - (k.left ? 1.0f : 0.0f);
		if (gs.optSel == 0) { gs.optBgm = std::clamp(gs.optBgm + adj * 0.02f, 0.0f, 1.0f); }
		else if (gs.optSel == 1) { gs.optSe = std::clamp(gs.optSe + adj * 0.02f, 0.0f, 1.0f); }
		else if (gs.optSel == 2 && ((k.left && !gs.hDiffL) || (k.right && !gs.hDiffR)))
		{ gs.optShake = !gs.optShake; }
		if (k.back && !gs.hBack) { saveOpt(gs, replayMode, optPath); gs.gstate = gs.optReturn; }
	}
}

// 画面遷移。↑↓ で選び、決定で進み、もどるで戻る
void updateScreenTransition(GameState& gs, const MenuKeys& k)
{
	if (gs.gstate == GState::Title)
	{
		if (k.start && !gs.hStart)
		{
		if (gs.titleSel == 0) { gs.askSel = 0; gs.gstate = GState::Ask; } // はじめる
		else { gs.optReturn = GState::Title; gs.gstate = GState::Options; } // オプション
		}
	}
	else if (gs.gstate == GState::Ask)
	{
		if (k.start && !gs.hStart)
		{
		if (gs.askSel == 0) // すぐ はじめる → 操作説明へ
		{
			gs.gstate = GState::Controls;
		}
		else // あそびかたを みる → チュートリアル
		{
			resetGame(gs);
			gs.cycleFrames = 200;   // カチカチを長めに残し AI が積む時間を作る
			gs.tutFrames = 0;
			gs.aiPlanSeq = -1;      // 1 個目から AI が思考
			gs.gstate = GState::Tutorial;
		}
		}
		else if (k.back && !gs.hBack) { gs.gstate = GState::Title; }
	}
	else if (gs.gstate == GState::Controls)
	{
		if (k.start && !gs.hStart)
		{
		resetGame(gs);
		gs.gstate = GState::Playing;
		}
		else if (k.back && !gs.hBack) { gs.gstate = GState::Ask; }
	}
	else if (gs.gstate == GState::Tutorial)
	{
		if (k.back && !gs.hBack)
		{
		resetGame(gs);
		gs.gstate = GState::Ask;
		}
	}
	else if (gs.gstate == GState::Paused)
	{
		if (k.start && !gs.hStart) { gs.gstate = GState::Playing; } // 再開
		else if (k.back && !gs.hBack)
		{
		resetGame(gs);
		gs.gstate = GState::Title;
		}
	}
	else if (gs.gstate == GState::Playing)
	{
		if (k.pause && !gs.hPse) { gs.gstate = GState::Paused; }
	}
	else if (k.start && !gs.hStart && gs.gstate == GState::Result)
	{
		resetGame(gs);
		gs.gstate = GState::Playing;
	}
	else if (k.back && !gs.hBack && gs.gstate == GState::Result)
	{
		resetGame(gs);
		gs.gstate = GState::Title;
	}
}
} // namespace

bool updateFlow(GameState& gs, mitiru::module::InputSnapshot& snap,
                bool replayMode, const std::string& optPath, const StartFlags& sf)
{
	injectStartFlags(gs, snap, sf);
	if (handleEscape(gs, snap, replayMode, optPath)) { return true; }
	const MenuKeys k = readMenuKeys(snap);
	gs.hDiffL = k.left;
	gs.hDiffR = k.right;
	updateMenuSelection(gs, k, replayMode, optPath);
	updateScreenTransition(gs, k);
	gs.hStart = k.start;
	gs.hBack = k.back;
	gs.hTut = k.tut;
	gs.hPse = k.pause;
	return false;
}

void enterResult(GameState& gs, const std::string& bestPath, bool replayMode)
{
	gs.gstate = GState::Result;
	gs.newRecord = gs.score > gs.bestScore;
	if (gs.newRecord)
	{
		seFire(kSeFanfare);
		gs.bestScore = gs.score;
		if (!replayMode) { saveBestScore(bestPath, gs.bestScore); }
	}
}
} // namespace ft
