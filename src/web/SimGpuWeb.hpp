#pragma once
// PB-MPM の WebGPU 資源一式（実装は SimGpuWeb.cpp）。
//
// DirectX 版 (PbmpmGpu) と同じ手順・同じバッファ構成を WebGPU で組む。違うのは
// 読み戻しだけ。DirectX 版は毎フレーム GPU の完了を待って map するが、
// ブラウザには同期の読み戻しが無い。ここでは staging を輪にして回し、
// 手に入った時点の内容を返す。したがって格子と粒子は 1〜2 フレーム古い。
// ゲーム層はもともと「前フレームの格子」で判定しているので破綻はしないが、
// 落下ピースの着地判定はその分だけ遅れる。

#include <cstdint>

#include <webgpu/webgpu_cpp.h>

#include "SimTypes.hpp"

namespace ft
{
// 格子バッファのバイト数（gridSize 参照分の余白込み）
constexpr std::uint64_t kGridBytes = 4ull * 4 * (kGridX + 2) * (kGridY + 2);
// SimConstants リングの 1 枠。WebGPU の uniform オフセット境界が 256B なので合わせる
constexpr std::uint64_t kCbSlotBytes = 256;
static_assert(sizeof(SimConstants) <= kCbSlotBytes, "SimConstants が 1 枠に収まらない");

struct GameState;

class SimGpuWeb
{
public:
	bool init(const wgpu::Device& device);

	/// CPU 側が書き込む転送元。init 後ずっと同じ番地を指す。
	SimShape* shapes() { return m_shapes; }
	CpuParticle* piece() { return m_piece; }
	std::uint32_t* count() { return m_count; }
	std::uint32_t* clearMask() { return m_clearMask; }
	CpuParticle* part() { return m_part; }
	float* splatPt() { return m_splatPt; }

	/// 直近に読めた読み戻し。まだ 1 度も届いていなければ nullptr。
	const std::int32_t* gridData() const { return m_gridReady ? m_gridCpu : nullptr; }
	/// 粒子の読み戻し。GPU が持つ数より少ない分しか手元に無い間は nullptr を返す。
	/// 消去はこの配列を正としてバッファを全書き換えするので、欠けたまま渡すと
	/// 欠けた粒子が永久に消え、占有帳簿だけが残る（当たり判定だけの見えない塊）
	const CpuParticle* particleData() const
	{
		return (m_partReady && m_partValid >= m_particleCount) ? m_partCpu : nullptr;
	}
	int particleCount() const { return m_particleCount; }

	void fillSimConstants(float mx, float my, float mvx, float mvy, const GameState& gs);

	void beginFrame();
	void recordResetCore();
	void recordPieceAppend(int lastCount, std::uint32_t pendingSpawn);
	void recordClearKernel();
	void recordTransformKernel();
	void recordCompaction(std::uint32_t compactCount);
	void recordSim(bool simFrozen);
	void recordEmitAndIndirect();
	void recordBukkitize();
	void recordReadbacks(int lastCount);
	void submitFrame();

	// ── 描画（実装は SimGpuWeb_Render.cpp）──
	bool initRender(wgpu::TextureFormat surfaceFormat);
	/// 描画パス1: スプラット蓄積（メタボール）。色+密度 と 水・ゼリー密度の 2 枚へ
	void recordSplatAccum(int lastCount, std::uint32_t splatPtCount, float timeF,
	                      float worldYaruki);
	/// 描画パス2: しきい値合成 → 砂の粒 → ゴースト枠。すべて surface の 1 パスで描く
	void recordScreen(const wgpu::TextureView& target, const GameState& gs, int lastCount,
	                  std::uint32_t splatPtCount, float timeF, float flash,
	                  float shakeX, float shakeY);

private:
	enum Kernel { KG2p2g, KEmit, KSetInd, KCount, KAllocate, KInsert, KClear, KTransform,
	              KernelCount };
	enum Gfx { GSplatP, GSplatPt, GComp, GGrainP, GGrainPt, GGhostFill, GGhostFrame, GfxCount };

	wgpu::Buffer makeBuffer(std::uint64_t bytes, wgpu::BufferUsage usage);
	wgpu::ComputePipeline makePipeline(const char* body, const wgpu::BindGroupLayout& bgl);
	void createBuffers();
	bool createPipelines();
	void createBindGroups();
	void zeroBuffer(const wgpu::Buffer& b, std::uint64_t bytes);
	void beginCompute();
	void endCompute();
	void pollReadbacks();
	wgpu::RenderPipeline makeGfxPipeline(const char* body, const char* vs, const char* fs,
	                                     const wgpu::BindGroupLayout& bgl, bool additive,
	                                     wgpu::TextureFormat rt0, wgpu::TextureFormat rt1,
	                                     bool triangleList);
	void drawGhost(const wgpu::RenderPassEncoder& pass, const GameState& gs);

	wgpu::Device m_device;
	wgpu::Queue m_queue;
	wgpu::CommandEncoder m_enc;
	wgpu::ComputePassEncoder m_pass;

	wgpu::Buffer m_particleBuf, m_particleCountBuf, m_freeIndicesBuf;
	wgpu::Buffer m_grids[3];
	wgpu::Buffer m_bukkitCountBuf, m_bukkitCountBuf2, m_threadDataBuf, m_particleDataBuf;
	wgpu::Buffer m_bukkitDispatchBuf, m_allocatorBuf, m_indexStartBuf;
	wgpu::Buffer m_simDispatchBuf, m_renderArgsBuf, m_shapesBuf;
	wgpu::Buffer m_clearMaskBuf, m_cbBuf, m_zeroBuf;
	wgpu::Buffer m_blankDispatchBuf, m_initCountBuf;
	wgpu::Buffer m_partStage, m_pieceStage, m_countStageA, m_countStageB;

	wgpu::BindGroupLayout m_bgl[KernelCount];
	wgpu::ComputePipeline m_pso[KernelCount];
	// g2p2g と emit は格子リングの位相ごとに束が要る
	wgpu::BindGroup m_bgG2p2g[3], m_bgEmit[3];
	wgpu::BindGroup m_bg[KernelCount];

	// 読み戻し: staging を 3 枚で回す。map 中の枚を書き潰さないため
	// partCount: その枠へ実際にコピーした粒子数。map の長さをこれで決める。
	// 別フレームの数で読むと、末尾に前の内容が残って「粒子が無いのに占有」になる
	struct Readback { wgpu::Buffer buf; bool inFlight = false; bool ready = false;
	                  std::uint32_t partCount = 0; };
	Readback m_countRb[3], m_gridRb[3], m_partRb[3];
	int m_rbSlot = 0;

	SimShape m_shapesCpu[64] = {};
	SimShape* m_shapes = m_shapesCpu;
	CpuParticle m_pieceCpu[kPieceMaxParticles] = {};
	CpuParticle* m_piece = m_pieceCpu;
	std::uint32_t m_countCpu[4] = {};
	std::uint32_t* m_count = m_countCpu;
	std::uint32_t m_clearMaskCpu[kGridX * kGridY] = {};
	std::uint32_t* m_clearMask = m_clearMaskCpu;
	CpuParticle* m_part = nullptr;   // 読み戻した粒子の書き戻し先（コンパクション用）
	float* m_splatPt = nullptr;

	std::int32_t* m_gridCpu = nullptr;
	CpuParticle* m_partCpu = nullptr;
	bool m_gridReady = false;
	bool m_partReady = false;
	int m_particleCount = 0;
	int m_partValid = 0;      // m_partCpu に実際に入っている粒子数

	// ── 描画資源 ──
	wgpu::Texture m_accumTex, m_matTex;
	wgpu::TextureView m_accumView, m_matView;
	wgpu::Buffer m_splatPtBuf, m_rcBuf, m_ccBuf, m_boxBuf;
	wgpu::BindGroupLayout m_gfxBgl[3]; // 0=粒子スプラット 1=点群スプラット 2=合成
	wgpu::BindGroupLayout m_boxBgl;
	wgpu::RenderPipeline m_gfx[GfxCount];
	wgpu::BindGroup m_bgSplatP, m_bgSplatPt, m_bgComp, m_bgBox;

	SimConstants m_cb[kMaxIterations + 2] = {};
	std::uint32_t m_simFrame = 0;
	int m_gridRingIdx = 0;
	bool m_inPass = false;
};
} // namespace ft
