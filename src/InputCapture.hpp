#pragma once
// fluidtetris: 実入力のスナップショット構築（キーボード + XInput + SDL パッド + マウス）。
// 実装は InputCapture.cpp。フォーカス時のみ拾い、パッド入力はキー状態へ合成してから
// 記録する = リプレイには合成後の入力が載るので決定論はそのまま。

#include <windows.h>

#include <mitiru/module/ModuleApi.hpp>

#include "GameState.hpp"

namespace ft
{
// snap へ実入力を書き込む（非フォーカス時はマウス座標 -1 のみ）。
// gs はメニュー判定（十字上の役割切替）とパッド種別フラグの更新に使う。
void captureInput(GameState& gs, HWND hwnd, mitiru::module::InputSnapshot& snap);
} // namespace ft
