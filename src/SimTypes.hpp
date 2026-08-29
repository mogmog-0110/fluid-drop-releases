#pragma once
// fluidtetris: simulation/game constants and POD layout structs (header-only).
#include <cstdint>

constexpr int kW = 960, kH = 720;          // 4:3 ウィンドウ
constexpr int kFieldW = 370, kFieldH = 700; // テトリスフィールドの描画領域（セル正方形を維持）
// フィールドは中央配置（本家型レイアウト: 左=HOLD/SCORE 右=NEXT/WAVE は HTML が描く）。
// 注意: PS_COMP 内の px オフセットと hud.html のフレーム座標に同じ値がハードコードされている
constexpr int kFieldOffX = 295, kFieldOffY = 10;

// DispatchSizes（sim.js と同値）
constexpr std::uint32_t kParticleDispatchSize = 64;
constexpr std::uint32_t kGridDispatchSize = 8;
constexpr std::uint32_t kBukkitSize = 6;
constexpr std::uint32_t kBukkitHaloSize = 1;
constexpr std::uint32_t kGuardianSize = 3;

constexpr std::uint32_t kGridX = 72, kGridY = 136; // 縦 20 ブロック段（本家同様）
constexpr std::uint32_t kMaxParticles = 65536;
constexpr std::uint32_t kMaxIterations = 8;    // cbuffer リングの確保数
// 落下ピース/静的ブロック/発光のスプラット点群の最大数
constexpr std::uint32_t kSplatPtMax = 16384;

// ── ゲーム層の定数 ──
constexpr int kBlock = 6;                       // 1 ブロック = 6 シミュセル
constexpr int kFieldX0 = 6;                     // フィールド左端（セル）
constexpr int kCols = 10;                       // ブロック列数（6×10=60 セル使用）
constexpr int kGyMax = (kGridY - 1 - (static_cast<int>(kGuardianSize) + 1)) / kBlock; // ブロック段数
constexpr float kSpawnTopY = 128.0f;            // ピース出現高さ（セル）
constexpr float kGameOverY = 124.0f;            // 危険ライン = 床(4) + 20 段 × 6 セル
constexpr std::uint32_t kPieceMaxParticles = 4 * kBlock * kBlock * 4; // 1ピース最大粒子数
constexpr float kSimRate = 60.0f;              // dt = 1/60
constexpr std::uint32_t kFixedPointMul = 10000000u; // 10^7（公式は 10 進固定小数点）

constexpr std::uint32_t kBukkitCountX = (kGridX + kBukkitSize - 1) / kBukkitSize;
constexpr std::uint32_t kBukkitCountY = (kGridY + kBukkitSize - 1) / kBukkitSize;
constexpr std::uint32_t kBukkitCount = kBukkitCountX * kBukkitCountY;

// SimConstants（sim.js の BufferFactory と同フィールド。レイアウトは自前）
struct SimConstants
{
	std::uint32_t gridSizeX, gridSizeY; float deltaTime; float mouseActivation;
	float mousePosX, mousePosY, mouseVelX, mouseVelY;
	float mouseFunction; float elasticityRatio; float gravityStrength; float liquidRelaxation;
	float elasticRelaxation; float liquidViscosity; std::uint32_t fixedPointMultiplier;
	std::uint32_t useGridVolumeForLiquid;
	std::uint32_t particlesPerCellAxis; float frictionAngle; float plasticity; float mouseRadius;
	std::uint32_t shapeCount; std::uint32_t simFrame; std::uint32_t bukkitCount;
	std::uint32_t bukkitCountX;
	std::uint32_t bukkitCountY; std::uint32_t iteration; std::uint32_t iterationCount;
	float borderFriction;
	float worldYaruki; // 世界共通のやる気 0-1（ゲーム層拡張。全粒子が共有）
	float meltSettle;  // 溶解開始直後の整定 1→0（凍結中に溜まった重なり解放の暴発を抑える）
	float pad[34]; // 256B align
};

// SimShape（shapeFactory と同フィールド）
struct SimShape
{
	float posX, posY, halfX, halfY;
	float radius, rotation, functionality, shapeType;
	float emitMaterial, emissionRate, emissionSpeed, padding;
};

// Particle（particle.inc。color は描画側で材質から生成するため省略 → 80B）
struct CpuParticle
{
	float px, py, dx, dy;
	float f00, f01, f10, f11; // F 列優先 (m[c][r])
	float d00, d01, d10, d11; // D
	float liquidDensity, mass, material, volume;
	float lambda, logJp, enabled, pad;
};
