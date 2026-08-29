#pragma once
// ゲームパッドの割り当て。

// パッドの入力はキー状態へ畳んでから InputSnapshot へ入れる。こうしておくと
// ゲーム層はパッドの存在を知らずに済み、.mtrr の記録形式も変わらない。
// Windows は XInput と SDL、ブラウザは Gamepad API が同じ表を通る。

#include <cstdint>

#include <mitiru/module/ModuleApi.hpp>

#include "GameState.hpp"

namespace ft
{
/// パッド 1 台ぶんの状態。ボタンは mitiru::module::gamepad のビット。
struct PadState
{
	std::uint32_t buttons = 0;
	float leftX = 0.0f;
	float leftY = 0.0f;
};

/// メニュー系の画面か。十字上の意味が変わる（カーソル上 / ハードドロップ）。
bool inMenuNav(const GameState& gs);

/// パッドの状態をキーへ畳む。押されているものだけを立て、既存の押下は消さない
/// （キーボードと OR で並走させるため）。
void applyPad(const PadState& pad, bool menuNav, mitiru::module::InputSnapshot& snap);
} // namespace ft
