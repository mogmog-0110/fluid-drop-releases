#pragma once
// fluidtetris: game-flow state machine + reset (see FlowControl.cpp).
//
// タイトル → 確認 → 操作説明 → プレイ → リザルト / ポーズ / オプションの遷移、
// ESC ハンドリング、テスト用フラグ（--play/--tutorial/...）の入力注入を担う。
// gs と InputSnapshot のみを操作するゲーム層ロジック。GPU/描画には触れない。

#include <string>

#include <mitiru/module/ModuleApi.hpp>

#include "GameState.hpp"

namespace ft
{
// 起動直後のテスト用フラグ（コマンドライン --tutorial / --opt / --play / --ask / --ctrl）。
struct StartFlags
{
	bool tutorial = false;
	bool opt = false;
	bool play = false;
	bool ask = false;
	bool ctrl = false;
};

// ゲームのリセット（タイトルへ / もう一回 で共用）。盤面占有・スコア・波・ホールド
// 等を初期化し、新ピースをスポーンしてタイトルバーを更新する。GPU バッファの
// ゼロ化は gs.doReset を立ててコマンド記録側に委ねる。
void resetGame(GameState& gs);

// ゲームフロー状態機械を 1 フレーム進める。テスト用フラグの入力注入 → ESC 処理
// → 画面遷移（決定/もどる/ポーズ/オプション値調整）の順に処理する。
// 戻り値 true = 終了要求（タイトル/ポーズ/リザルト/リプレイで ESC が押された）。
bool updateFlow(GameState& gs, mitiru::module::InputSnapshot& snap,
                bool replayMode, const std::string& optPath, const StartFlags& sf);

// リザルトへ遷移（ベスト更新の判定と永続化もここで行う。リプレイ中は書き込まない）。
void enterResult(GameState& gs, const std::string& bestPath, bool replayMode);
} // namespace ft
