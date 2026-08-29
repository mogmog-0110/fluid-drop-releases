#pragma once
// 1 フレーム分のゲーム更新。

// ウィンドウにも GPU API にも触れない。前フレームの readback を読み、転送先へ
// 書き、「この 1 フレームで GPU に何を頼むか」を StepPlan で返す。ホストが
// それをバックエンドの呼び出しへ翻訳する。DirectX と WebGPU で共有する層。

#include <cstdint>
#include <string>

#include <mitiru/module/ModuleApi.hpp>

#include "FlowControl.hpp"
#include "GameState.hpp"
#include "SimTypes.hpp"

namespace ft
{

/// GPU への転送先。init 後ずっと同じ番地を指す。
struct StepUpload
{
	CpuParticle* piece = nullptr;
	std::uint32_t* count = nullptr;
	std::uint32_t* clearMask = nullptr;
	CpuParticle* part = nullptr;
	float* splatPt = nullptr;
};

/// 前フレームの readback。
///
/// 粒子は消去判定にしか要らず、10 フレームに 1 度しか読まない。しかも「読むか」の
/// 条件は、このフレームのフロー更新とピース操作を通したあとの状態で決まる。
/// そのためホストが先に判断することはできず、必要になった時点で取りに行く。
struct StepReadback
{
	const std::int32_t* grid = nullptr;
	/// 粒子を取りに行く。取れなければ nullptr を返す。null なら消去判定を飛ばす
	const CpuParticle* (*acquireParticles)(void* ctx) = nullptr;
	void (*releaseParticles)(void* ctx) = nullptr;
	void* ctx = nullptr;
};

struct StepConfig
{
	StartFlags start{};
	bool demo = false;
	bool replayMode = false;
	std::string bestPath;
	std::string optPath;
};

/// この 1 フレームで GPU に頼むこと。
struct StepPlan
{
	bool quit = false;              ///< フロー state machine が終了を要求した
	bool reset = false;
	std::uint32_t pieceAppend = 0;  ///< 0 = 追記なし
	bool clearKernel = false;
	bool transformKernel = false;
	bool compact = false;
	std::uint32_t compactCount = 0; ///< compact のときの残り粒子数（0 もありうる）
	std::uint32_t splatPtCount = 0;
	float mouseX = 0.0f, mouseY = 0.0f, mouseVx = 0.0f, mouseVy = 0.0f;
	float timeF = 0.0f;
	float flash = 0.0f, shakeX = 0.0f, shakeY = 0.0f;
	bool shotRequested = false;     ///< P の押下エッジ
};

StepPlan stepGame(GameState& gs, mitiru::module::InputSnapshot& snap, const StepReadback& rb,
                  const StepUpload& up, const StepConfig& cfg);

} // namespace ft
