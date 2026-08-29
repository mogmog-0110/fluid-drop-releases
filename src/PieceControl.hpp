#pragma once
// fluidtetris: 落下ピースの操作・着地（DAS/SRS 回転/ホールド/落下/ロック/粒子化）。
// 実装は PieceControl.cpp。占有判定は前フレームの格子 readback + frozenOcc 帳簿で行い、
// GPU には io の書き込み先（mapped pointer）経由でのみ触れる。

#include <cstdint>
#include <string>

#include <mitiru/module/ModuleApi.hpp>

#include "GameState.hpp"
#include "SimTypes.hpp"

namespace ft
{
// ピース更新の入出力（前フレーム格子 readback + GPU アップロードの書き込み先）
struct PieceIo
{
	const std::int32_t* grid = nullptr;  // 格子 readback（null = 未取得）
	CpuParticle* piecePtr = nullptr;     // 着地粒子の書き込み先（pieceUp の map）
	std::uint32_t* countUpPtr = nullptr; // 粒子数アップロード（countUp の map）
};

// 落下ピースの 1 フレーム更新。Playing/Tutorial 以外は pendingSpawn=0 のみ。
// 着地時は粒子化（io へ書き込み）→ T スピン/帳簿 → 相転移抽選 →
// ゲームオーバー判定/次ピーススポーンまで行う。
void updatePiece(GameState& gs, const mitiru::module::InputSnapshot& snap, const PieceIo& io,
                 const std::string& bestPath, bool replayMode);
} // namespace ft
