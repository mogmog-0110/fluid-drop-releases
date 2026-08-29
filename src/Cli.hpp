#pragma once
// コマンドライン引数。

// 中身はすべてテスト・収録・自動再生のためのもので、遊ぶだけなら 1 つも要らない。
// 引数なしで起動できることを崩さないこと。

#include <string>

#include "FlowControl.hpp"

namespace ft
{
struct Options
{
	StartFlags start{};     ///< 起動直後にどの画面へ入るか（テスト用）
	bool demo = false;      ///< AI の実時間オートプレイ（録画用）
	bool selfTest = false;  ///< 状態の不変条件を確かめて終わる
	bool minimized = false; ///< 最小化起動。自動テストが画面を奪わない

	// 試作（--proto）。ルールを 1 つに削って遊び味を測る
	bool proto = false;
	float protoFill = 0.90f; ///< --proto-fill: 消える充填率
	float protoSoft = 0.30f; ///< --proto-soft: 固定する物性（高いほど硬い）
	bool skipEmit = false;  ///< カーネルを個別に止める（切り分け用）
	bool skipBukkit = false;
	bool skipG2p2g = false;

	// 決定論リプレイ。--record で入力と状態を .mtrr へ、--replay で再生する。
	// 再生中は実キーボードとマウスを完全に無視し、フォーカスも奪わない。
	// 乱数の種は固定なので、同じ入力なら同じ絵が出る
	std::string recordPath;
	std::string replayPath;
	std::string capturePath;    ///< 全フレームを <dir>/f_%05d.png へ（トレーラー収録）
	std::string audioTracePath; ///< 毎フレームの音声制御値と SE 発火（オフライン合成用）

	int shotAtFrames[8] = {0};  ///< 指定フレームでスクショ
	int shotAtCount = 0;

	[[nodiscard]] bool replayMode() const { return !replayPath.empty(); }
	[[nodiscard]] bool recording() const { return !recordPath.empty(); }
};

Options parseArgs(int argc, char** argv);

/// resetGame が一過性の状態を残さないかを確かめる。GPU もウィンドウも作らない。
bool runSelfTest();
} // namespace ft
