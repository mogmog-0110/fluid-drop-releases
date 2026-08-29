#pragma once
// fluidtetris: 永続ゲーム/UI 状態の集約（main() のローカル変数を 1 構造体へ畳む）。
//
// DirectX12 オブジェクト・CEF・Win32・リプレイ・per-frame の InputSnapshot・
// 純粋な描画ループカウンタ（simFrame / frameCount / fps 計測）は含めない。
// それらは main() のローカルのまま残す（後続フェーズの対象）。

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "SimTypes.hpp"

namespace ft
{

// ゲームフロー: タイトル → 確認 → 操作説明 → プレイ → リザルト。
enum class GState { Title, Ask, Controls, Tutorial, Playing, Paused, Result, Options };

// 永続的なゲーム/UI 状態。既定値は main() の元ローカル宣言と同一。
struct GameState
{
	// ── ピース状態 ──
	int pieceType = 0;
	int pieceRot = 0;
	int pieceMat = 2;          // 材質: 既定は砂
	int pieceCol = 3;          // SRS ボックスの左列（標準スポーン位置）
	float pieceY = kSpawnTopY; // ピース基準セル Y（ボックス上端）
	int holdType = -1;         // ホールド中のミノ（-1 = 空）
	bool holdUsed = false;     // 1 ピースにつき 1 回
	int lockDelay = 0;         // 接地からのロック遅延（30F。移動/回転でリセット）
	int lockResets = 0;        // リセット上限 24 回
	bool grounded = false;
	bool lastRotate = false;   // 直近の操作が回転か（T スピン判定用）
	int dasDir = 0;            // 押しっぱなし自動移動の方向
	int dasTimer = 0;
	float ghostY = kSpawnTopY; // ゴースト着地位置（ハードドロップ先と共用）
	int spawnSeq = 0;          // 通し番号（色決定に使う）
	std::uint32_t pendingSpawn = 0; // 今フレームで粒子化する粒子数
	// 7-bag 乱数 + 次ピース先読み
	int bag[7] = {0, 0, 0, 0, 0, 0, 0};
	int bagIdx = 7;            // 7-bag 乱数（次の補充で初期化）
	int nextType = 0;
	int nextMat = 2;

	// ── ボード占有 ──
	std::vector<std::uint8_t> frozenOcc =
		std::vector<std::uint8_t>(static_cast<std::size_t>(kGridX) * kGridY, 0);
	// 再結晶で固まったブロック（テレイン）。そのままでは消えない
	std::vector<std::uint8_t> terrainOcc =
		std::vector<std::uint8_t>(static_cast<std::size_t>(kGridX) * kGridY, 0);
	int lastCount = 0;         // 直近の有効粒子数（readback 結果）
	int stackTop = 0;          // 堆積の最高到達セル（計測・危険表示用）
	int dangerHold = 0;        // 危険ライン超え検出の持続数（しぶき誤報のデバウンス）

	// ── 進行（スコア/コンボ/レベル）──
	long long score = 0;
	int combo = 0;
	int lastClearFrame = -10000;
	int totalClears = 0;       // 消去回数（成立性メトリクス）
	long long totalLines = 0;  // 累計消去ライン数（レベル・表示用）
	int curLevel = 0;          // 現在レベル（上がると SE）
	int piecesPlaced = 0;
	long long bestScore = 0;   // ベストスコア（ファイルから読み込む）
	bool newRecord = false;
	bool pendingTspin = false; // 直近ロックが T スピン（次の消去でボーナス）
	int tspinPop = 0;          // T スピン演出の残りフレーム

	// ── 連鎖（カスケード）──
	int chainCount = 0;        // 現在の連鎖段数（短窓で消去が連続すると加算）
	int chainPop = 0;          // 連鎖演出（CHAIN ×N ポップ）の残りフレーム
	int chainShow = 0;         // 演出に出す連鎖段数

	// ── 世界やる気（波）/ 相サイクル ──
	float worldYaruki = 1.0f;  // 世界共通のやる気（全粒子・ピース・音楽が共有）
	int cycleFrames = 0;       // やる気の波の位相
	bool simFrozen = true;     // 固体相 = 時間停止（g2p2g をスキップ）
	int meltSettleFrames = 0;  // 溶解開始直後の整定（残りフレーム）
	bool crystallizePending = false; // 再凍結の瞬間にグリッドへ再結晶化
	int crystalGlowFrames = 0; // 再結晶の発光演出
	int remixBonusFrames = 0;  // 再結晶コンボ: 直後の消去は得点 ×3
	int gameOverTimer = 0;     // 危険ライン超えの継続検出回数
	int avgYaruki = 100;       // フィールド平均やる気（0-100。ゲージ表示用）

	// ── 相転移イベント（休眠中。モラルショックとして再利用可能）──
	int nextEventAt = 1 << 30; // 次イベント発火のピース数（休眠 = 巨大値）
	int eventWarnFrames = 0;   // 警告（発光予告）→ 0 で発火
	int eventFlashFrames = 0;  // 発火時のフラッシュ
	int eventFrom = -1;        // 変換元 材質
	int eventTo = -1;          // 変換先 材質
	float eventYMax = 999.0f;  // 変換領域の上限（セル。部分溶解用）
	const char* eventName = "";
	int lastWaterCells = 0;    // 直近の水ビンセル数
	int eventCooldown = 0;     // 変換直後の消去抑制（流動の見せ場を確保）

	// ── 状態機械 / メニュー選択 ──
	GState gstate = GState::Title;
	int titleSel = 0;          // タイトルの選択（0=はじめる / 1=オプション）
	int askSel = 0;            // 確認画面の選択（0=すぐはじめる / 1=あそびかた）
	int optSel = 0;            // オプションの選択行
	GState optReturn = GState::Title; // オプションを閉じたときの戻り先
	float optBgm = 0.8f;
	float optSe = 0.9f;
	bool optShake = true;
	int aiDifficulty = 2;      // 1=よわい / 2=ふつう / 3=つよい

	// ── 試作モード（--proto）──
	// ルールを 1 つに削って試す。相による消去ルールの切り替え・色そろえ・
	// 再結晶をすべて止め、「横一列の充填率がしきい値を超えたら消える」だけにする。
	// 物性は波で動かさず固定し、落としたピースは着地した瞬間から潰れて流れる。
	int lastLockFrame = 0;   // 直前にピースが着地したフレーム（試作の計測用）
	bool protoMode = false;
	float protoFill = 0.90f; // 消える充填率
	float protoSoft = 0.30f; // 固定するやる気。高いほど硬い

	// ── チュートリアル / AI ──
	int tutFrames = 0;         // チュートリアルの経過フレーム（台本の時計）
	bool tutHold = false;      // ドロップ瞬間以外はピースを上端で静止
	int aiPlanSeq = -1;        // AI が計画を立てたピースの spawnSeq
	int aiTargetRot = -1;      // AI の目標回転
	int aiTargetCol = 0;       // AI の目標列

	// ── FX / パフ / 発光 ──
	int fxFrames = 0;          // 消去演出（発光→フラッシュ→消滅）
	std::vector<std::uint32_t> glowCells; // 発光セル（消去対象）
	int puffFrames = 0;        // 着地パフ（アニメの土埃）の残りフレーム
	float puffY = 0.0f;
	int puffX0 = 0;
	int puffX1 = 0;

	// ── タイマー ──
	int totalFrames = 0;       // 全体フレーム（リプレイ記録の時計）
	int playFrames = 0;        // プレイ中のみ進む時計（TIME / リザルト表示用）

	// ── 入力エッジ検出（前フレームの押下状態。立ち上がりエッジ判定用）──
	bool hP = false, hL = false, hR2 = false, hU = false, hSp = false;
	bool hStart = false, hBack = false, hTut = false; // フロー遷移キーのエッジ検出
	bool hPse = false, hEsc = false, hDiffL = false, hDiffR = false;
	bool hOpt = false, hOptU = false, hOptD = false;
	bool hX = false, hZ = false, hHold = false;

	// ── 決定論 RNG（線形合同法。リプレイ bit-exact のため固定シード）──
	std::uint32_t rngState = 0x12345u;

	// ── マウス前フレーム位置（速度導出用。セル座標）──
	float prevMx = 0.0f, prevMy = 0.0f;

	// ── 接続パッド種別（HUD のボタン表記切替用）──
	bool padXi = false, padSdlOn = false;

	// ── リセット保留（resetGame が立て、コマンド記録時に GPU バッファをゼロ化）──
	bool doReset = false;
};

// 決定論 RNG を 1 ステップ進める（線形合同法）。リプレイ bit-exact 保証のため
// 元の rnd ラムダと完全同一: state を更新し、上位 24 ビットを返す。
inline std::uint32_t nextRand(GameState& gs)
{
	gs.rngState = gs.rngState * 1664525u + 1013904223u;
	return gs.rngState >> 8;
}

} // namespace ft
