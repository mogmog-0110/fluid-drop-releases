#pragma once
// fluidtetris: 消去判定（再結晶化 / 凍結ライン消し / ゼリーライン消し / 色そろえ）。
// 実装は LineClear.cpp。粒子 readback を走査して占有マップを作り、GPU への反映は
// io（mapped pointer への書き込み）と戻り値 ClearActions（カーネル発火要求）で行う。

#include <cstdint>
#include <string>

#include "GameState.hpp"
#include "SimTypes.hpp"

namespace ft
{
// 消去判定の入出力（粒子 readback + GPU アップロードの書き込み先）
struct ClearIo
{
	const CpuParticle* particles = nullptr; // 粒子 readback（partRB の map）
	CpuParticle* partUpPtr = nullptr;       // コンパクション書き戻し先（partUp の map）
	std::uint32_t* countUpPtr = nullptr;    // 粒子数アップロード（countUp の map）
	std::uint32_t* clearMaskPtr = nullptr;  // 消去マスク（clearMaskUp の map）
};

// 戻り値: コマンド記録側への GPU アクション要求
struct ClearActions
{
	bool compactPending = false;   // 粒子バッファ詰め直し（partUp 全書き換え）
	std::uint32_t compactCount = 0;
};

// 消去判定の 1 ティック（呼び出し条件は main 側: 10 フレームごと or 再結晶要求時）。
// clearPending = 今フレーム消去カーネルが発火する（発光頂点）ならコンパクション抑制。
ClearActions updateLineClear(GameState& gs, const ClearIo& io, bool clearPending,
                             const std::string& bestPath, bool replayMode);
} // namespace ft
