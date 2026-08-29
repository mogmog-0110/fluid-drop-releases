#pragma once
// fluidtetris: HUD へ渡す文字列の組み立て（実装は HudBridge.cpp）。
//
// bridge は signal-only、状態の持ち主は C++ という原則に従い、ここは
// 「確定した状態を文字列にするだけ」。送り先 (CEF か、ブラウザの window か) は
// 呼ぶ側が決める。そのおかげでこのファイルは windows.h も CEF も引かない。

#include <string>

#include "GameState.hpp"

namespace ft
{
// ウィンドウタイトル更新（score/best/lv/yaruki + REMIX/COMBO/RESULT バッジ）。
std::string titleText(const GameState& gs);

// 10Hz で HUD へ渡す JS 一行。window.hud.update({...}) を組み立てて返す。
// 相文字列・次の次ピース・チュートリアル段・パッド種別は gs から導く。
std::string hudScript(const GameState& gs);
} // namespace ft
