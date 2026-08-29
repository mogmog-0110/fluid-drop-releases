// fluidtetris: PB-MPM の WebGPU 資源一式（宣言は SimGpuWeb.hpp）。
//
// 手順は DirectX 版 (PbmpmGpuInit.cpp / PbmpmGpuRecord.cpp) と同じ。
// 違うのは 3 点だけ。
//   - バリアが要らない。WebGPU はパス境界で依存を面倒みる
//   - 定数リングは動的オフセットで引く。束を反復ごとに作らない
//   - 読み戻しが非同期。staging を 3 枚で回し、届いた順に受け取る

#include "SimGpuWeb.hpp"

#include <cstdio>
#include <cstring>

#include "GameState.hpp"
#include "SimSetup.hpp"

namespace ft
{
namespace
{
// WGSL は CMake が wgsl_*.wgsl から生成したヘッダで入ってくる
#include "WgslSources.inc"

using BU = wgpu::BufferUsage;
using BBT = wgpu::BufferBindingType;

constexpr std::uint32_t kGridInts = static_cast<std::uint32_t>(kGridBytes / 4);

wgpu::BindGroupLayout makeLayout(const wgpu::Device& dev, std::initializer_list<BBT> types,
                                 bool dynamicUniform)
{
	wgpu::BindGroupLayoutEntry entries[12] = {};
	std::uint32_t i = 0;
	for (BBT t : types)
	{
		entries[i].binding = i;
		entries[i].visibility = wgpu::ShaderStage::Compute;
		entries[i].buffer.type = t;
		if (t == BBT::Uniform && dynamicUniform) { entries[i].buffer.hasDynamicOffset = true; }
		++i;
	}
	wgpu::BindGroupLayoutDescriptor d;
	d.entryCount = i;
	d.entries = entries;
	return dev.CreateBindGroupLayout(&d);
}

wgpu::BindGroup makeGroup(const wgpu::Device& dev, const wgpu::BindGroupLayout& layout,
                          std::initializer_list<wgpu::Buffer> buffers)
{
	wgpu::BindGroupEntry entries[12] = {};
	std::uint32_t i = 0;
	for (const wgpu::Buffer& b : buffers)
	{
		entries[i].binding = i;
		entries[i].buffer = b;
		entries[i].size = (i == 0 && b.GetUsage() & BU::Uniform) ? kCbSlotBytes : b.GetSize();
		++i;
	}
	wgpu::BindGroupDescriptor d;
	d.layout = layout;
	d.entryCount = i;
	d.entries = entries;
	return dev.CreateBindGroup(&d);
}
} // namespace

wgpu::Buffer SimGpuWeb::makeBuffer(std::uint64_t bytes, wgpu::BufferUsage usage)
{
	wgpu::BufferDescriptor d;
	d.size = bytes;
	d.usage = usage;
	return m_device.CreateBuffer(&d);
}

wgpu::ComputePipeline SimGpuWeb::makePipeline(const char* body, const wgpu::BindGroupLayout& bgl)
{
	std::string code = std::string(kWgslCommon) + "\n" + body;
	wgpu::ShaderSourceWGSL wgsl;
	wgsl.code = code.c_str();
	wgpu::ShaderModuleDescriptor smd;
	smd.nextInChain = &wgsl;
	wgpu::ShaderModule mod = m_device.CreateShaderModule(&smd);

	wgpu::PipelineLayoutDescriptor pld;
	pld.bindGroupLayoutCount = 1;
	pld.bindGroupLayouts = &bgl;
	wgpu::ComputePipelineDescriptor cpd;
	cpd.layout = m_device.CreatePipelineLayout(&pld);
	cpd.compute.module = mod;
	cpd.compute.entryPoint = "main";
	return m_device.CreateComputePipeline(&cpd);
}

void SimGpuWeb::createBuffers()
{
	const BU storage = BU::Storage | BU::CopySrc | BU::CopyDst;
	const BU indirect = storage | BU::Indirect;

	m_particleBuf = makeBuffer(sizeof(CpuParticle) * kMaxParticles, storage);
	m_particleCountBuf = makeBuffer(16, storage);
	m_freeIndicesBuf = makeBuffer(4ull * (1 + kMaxParticles), storage);
	for (auto& g : m_grids) { g = makeBuffer(kGridBytes, storage); }
	m_bukkitCountBuf = makeBuffer(4ull * kBukkitCount, storage);
	m_bukkitCountBuf2 = makeBuffer(4ull * kBukkitCount, storage);
	m_threadDataBuf = makeBuffer(16ull * 10 * kBukkitCount, storage);
	m_particleDataBuf = makeBuffer(4ull * kMaxParticles, storage);
	m_bukkitDispatchBuf = makeBuffer(16, indirect);
	m_allocatorBuf = makeBuffer(16, storage);
	m_indexStartBuf = makeBuffer(4ull * kBukkitCount, storage);
	m_simDispatchBuf = makeBuffer(16, indirect);
	m_renderArgsBuf = makeBuffer(16, storage);
	// 静的ブロックを Box コライダーとして粒子へ見せるための 64 枠
	m_shapesBuf = makeBuffer(sizeof(SimShape) * 64, storage);
	m_clearMaskBuf = makeBuffer(4ull * kGridX * kGridY, storage);
	m_cbBuf = makeBuffer(kCbSlotBytes * (kMaxIterations + 2), BU::Uniform | BU::CopyDst);
	// ゼロ埋め用の種。一番大きいゼロ化対象（粒子インデックス）より大きく取る。
	// WebGPU のバッファは生成時にゼロで埋まることが仕様で決まっているので、何も書かない
	m_zeroBuf = makeBuffer(4ull * (1 + kMaxParticles), BU::CopySrc | BU::CopyDst);
	// 間接引数と粒子数の初期値。フレームの途中で書き戻すため、queue の書き込みでは
	// なくコマンドのコピーで渡す（下の注記を参照）
	m_blankDispatchBuf = makeBuffer(16, BU::CopySrc | BU::CopyDst);
	m_initCountBuf = makeBuffer(16, BU::CopySrc | BU::CopyDst);
	// フレーム途中の書き戻し用の中継。ピース追加とコンパクションは同じフレームに
	// 両方来るので、種を共有すると後の WriteBuffer が先の内容を潰す。別々に持つ
	m_partStage = makeBuffer(sizeof(CpuParticle) * kMaxParticles,
	                         BU::CopySrc | BU::CopyDst);
	m_pieceStage = makeBuffer(sizeof(CpuParticle) * kPieceMaxParticles,
	                          BU::CopySrc | BU::CopyDst);
	m_countStageA = makeBuffer(16, BU::CopySrc | BU::CopyDst);
	m_countStageB = makeBuffer(16, BU::CopySrc | BU::CopyDst);

	for (int i = 0; i < 3; ++i)
	{
		m_countRb[i].buf = makeBuffer(16, BU::CopyDst | BU::MapRead);
		m_gridRb[i].buf = makeBuffer(kGridBytes, BU::CopyDst | BU::MapRead);
		m_partRb[i].buf = makeBuffer(sizeof(CpuParticle) * kMaxParticles,
		                             BU::CopyDst | BU::MapRead);
	}
	m_gridCpu = new std::int32_t[kGridInts];
	m_partCpu = new CpuParticle[kMaxParticles];
	m_part = new CpuParticle[kMaxParticles];
	m_splatPt = new float[4 * kSplatPtMax];
	std::memset(m_gridCpu, 0, kGridBytes);
}

bool SimGpuWeb::createPipelines()
{
	m_bgl[KG2p2g] = makeLayout(m_device, {BBT::Uniform, BBT::Storage, BBT::ReadOnlyStorage,
	                                      BBT::Storage, BBT::Storage, BBT::ReadOnlyStorage,
	                                      BBT::ReadOnlyStorage, BBT::ReadOnlyStorage,
	                                      BBT::Storage}, true);
	m_bgl[KEmit] = makeLayout(m_device, {BBT::Uniform, BBT::Storage, BBT::Storage,
	                                     BBT::ReadOnlyStorage, BBT::Storage,
	                                     BBT::ReadOnlyStorage}, true);
	m_bgl[KSetInd] = makeLayout(m_device, {BBT::Storage, BBT::Storage, BBT::Storage}, false);
	m_bgl[KCount] = makeLayout(m_device, {BBT::Uniform, BBT::ReadOnlyStorage,
	                                      BBT::ReadOnlyStorage, BBT::Storage}, true);
	m_bgl[KAllocate] = makeLayout(m_device, {BBT::Uniform, BBT::ReadOnlyStorage, BBT::Storage,
	                                         BBT::Storage, BBT::Storage, BBT::Storage}, true);
	m_bgl[KInsert] = makeLayout(m_device, {BBT::Uniform, BBT::ReadOnlyStorage, BBT::Storage,
	                                       BBT::ReadOnlyStorage, BBT::Storage,
	                                       BBT::ReadOnlyStorage}, true);
	m_bgl[KClear] = makeLayout(m_device, {BBT::Uniform, BBT::ReadOnlyStorage, BBT::Storage,
	                                      BBT::ReadOnlyStorage, BBT::Storage}, true);
	m_bgl[KTransform] = makeLayout(m_device, {BBT::Uniform, BBT::ReadOnlyStorage,
	                                          BBT::Storage}, true);

	m_pso[KG2p2g] = makePipeline(kWgslG2p2g, m_bgl[KG2p2g]);
	m_pso[KEmit] = makePipeline(kWgslEmit, m_bgl[KEmit]);
	m_pso[KSetInd] = makePipeline(kWgslSetIndirectArgs, m_bgl[KSetInd]);
	m_pso[KCount] = makePipeline(kWgslBukkitCount, m_bgl[KCount]);
	m_pso[KAllocate] = makePipeline(kWgslBukkitAllocate, m_bgl[KAllocate]);
	m_pso[KInsert] = makePipeline(kWgslBukkitInsert, m_bgl[KInsert]);
	m_pso[KClear] = makePipeline(kWgslClearRegion, m_bgl[KClear]);
	m_pso[KTransform] = makePipeline(kWgslTransform, m_bgl[KTransform]);

	for (int i = 0; i < KernelCount; ++i)
	{
		if (m_pso[i] == nullptr)
		{
			std::printf("fluidtetris: compute pipeline %d の生成に失敗\n", i);
			return false;
		}
	}
	return true;
}

void SimGpuWeb::createBindGroups()
{
	// g2p2g と emit は格子リングの位相ごとに束が要る。src / dst / clear が巡回する
	for (int r = 0; r < 3; ++r)
	{
		m_bgG2p2g[r] = makeGroup(m_device, m_bgl[KG2p2g],
			{m_cbBuf, m_particleBuf, m_grids[r], m_grids[(r + 1) % 3], m_grids[(r + 2) % 3],
			 m_threadDataBuf, m_particleDataBuf, m_shapesBuf, m_freeIndicesBuf});
		m_bgEmit[r] = makeGroup(m_device, m_bgl[KEmit],
			{m_cbBuf, m_particleCountBuf, m_particleBuf, m_shapesBuf, m_freeIndicesBuf,
			 m_grids[r]});
	}
	m_bg[KSetInd] = makeGroup(m_device, m_bgl[KSetInd],
		{m_particleCountBuf, m_simDispatchBuf, m_renderArgsBuf});
	m_bg[KCount] = makeGroup(m_device, m_bgl[KCount],
		{m_cbBuf, m_particleCountBuf, m_particleBuf, m_bukkitCountBuf});
	m_bg[KAllocate] = makeGroup(m_device, m_bgl[KAllocate],
		{m_cbBuf, m_bukkitCountBuf, m_bukkitDispatchBuf, m_threadDataBuf, m_allocatorBuf,
		 m_indexStartBuf});
	m_bg[KInsert] = makeGroup(m_device, m_bgl[KInsert],
		{m_cbBuf, m_particleCountBuf, m_bukkitCountBuf2, m_particleBuf, m_particleDataBuf,
		 m_indexStartBuf});
	m_bg[KClear] = makeGroup(m_device, m_bgl[KClear],
		{m_cbBuf, m_particleCountBuf, m_particleBuf, m_clearMaskBuf, m_freeIndicesBuf});
	m_bg[KTransform] = makeGroup(m_device, m_bgl[KTransform],
		{m_cbBuf, m_particleCountBuf, m_particleBuf});
}

bool SimGpuWeb::init(const wgpu::Device& device)
{
	m_device = device;
	m_queue = device.GetQueue();
	createBuffers();
	if (!createPipelines()) { return false; }
	createBindGroups();

	// 初期状態。粒子数 0、容量、間接引数の y/z = 1
	const std::uint32_t initCount[4] = {0, kMaxParticles, 0, 0};
	m_queue.WriteBuffer(m_initCountBuf, 0, initCount, 16);
	m_queue.WriteBuffer(m_particleCountBuf, 0, initCount, 16);
	const std::uint32_t blank[4] = {0, 1, 1, 0};
	m_queue.WriteBuffer(m_blankDispatchBuf, 0, blank, 16);
	m_queue.WriteBuffer(m_bukkitDispatchBuf, 0, blank, 16);
	const std::uint32_t zero4[4] = {0, 0, 0, 0};
	m_queue.WriteBuffer(m_simDispatchBuf, 0, zero4, 16);
	m_queue.WriteBuffer(m_renderArgsBuf, 0, zero4, 16);

	m_enc = m_device.CreateCommandEncoder();
	recordResetCore();
	wgpu::CommandBuffer cb = m_enc.Finish();
	m_queue.Submit(1, &cb);
	m_enc = nullptr;
	return true;
}

void SimGpuWeb::zeroBuffer(const wgpu::Buffer& b, std::uint64_t bytes)
{
	// WebGPU に「バッファを塗る」命令は無い。ゼロのままの種からコピーする
	m_enc.CopyBufferToBuffer(m_zeroBuf, 0, b, 0, bytes);
}

void SimGpuWeb::beginCompute()
{
	if (m_inPass) { return; }
	m_pass = m_enc.BeginComputePass();
	m_inPass = true;
}

void SimGpuWeb::endCompute()
{
	if (!m_inPass) { return; }
	m_pass.End();
	m_pass = nullptr;
	m_inPass = false;
}

void SimGpuWeb::fillSimConstants(float mx, float my, float mvx, float mvy, const GameState& gs)
{
	fillSimConstantsRing(m_cb, gs, m_simFrame, mx, my, mvx, mvy);
	for (std::uint32_t i = 0; i < kMaxIterations + 2; ++i)
	{
		m_queue.WriteBuffer(m_cbBuf, i * kCbSlotBytes, &m_cb[i], sizeof(SimConstants));
	}
}

void SimGpuWeb::beginFrame()
{
	m_enc = m_device.CreateCommandEncoder();
	m_queue.WriteBuffer(m_shapesBuf, 0, m_shapesCpu, sizeof(SimShape) * 64);
}

void SimGpuWeb::recordResetCore()
{
	zeroBuffer(m_freeIndicesBuf, 4ull * (1 + kMaxParticles));
	for (auto& g : m_grids) { zeroBuffer(g, kGridBytes); }
	zeroBuffer(m_bukkitCountBuf, 4ull * kBukkitCount);
	zeroBuffer(m_bukkitCountBuf2, 4ull * kBukkitCount);
	zeroBuffer(m_threadDataBuf, 16ull * 10 * kBukkitCount);
	zeroBuffer(m_particleDataBuf, 4ull * kMaxParticles);
	zeroBuffer(m_allocatorBuf, 16);
	m_enc.CopyBufferToBuffer(m_initCountBuf, 0, m_particleCountBuf, 0, 16);
	m_enc.CopyBufferToBuffer(m_blankDispatchBuf, 0, m_bukkitDispatchBuf, 0, 16);
}

void SimGpuWeb::recordPieceAppend(int lastCount, std::uint32_t pendingSpawn)
{
	endCompute();
	// queue の書き込みはコマンドの列に入らず、submit 時にコマンドバッファより
	// 先へ回る。粒子バッファへ直接書くと、同じフレームの消去カーネルや
	// コンパクションとの前後が入れ替わる。中継へ書いてコピーで渡す
	const std::size_t bytes = static_cast<std::size_t>(pendingSpawn) * sizeof(CpuParticle);
	m_queue.WriteBuffer(m_pieceStage, 0, m_pieceCpu, bytes);
	m_queue.WriteBuffer(m_countStageA, 0, m_countCpu, 4);
	m_enc.CopyBufferToBuffer(m_pieceStage, 0, m_particleBuf,
	                         static_cast<std::uint64_t>(lastCount) * sizeof(CpuParticle), bytes);
	m_enc.CopyBufferToBuffer(m_countStageA, 0, m_particleCountBuf, 0, 4);
}

void SimGpuWeb::recordClearKernel()
{
	endCompute();
	m_queue.WriteBuffer(m_clearMaskBuf, 0, m_clearMaskCpu, 4ull * kGridX * kGridY);
	beginCompute();
	m_pass.SetPipeline(m_pso[KClear]);
	const std::uint32_t off = kMaxIterations * kCbSlotBytes;
	m_pass.SetBindGroup(0, m_bg[KClear], 1, &off);
	m_pass.DispatchWorkgroups((kMaxParticles + kParticleDispatchSize - 1) / kParticleDispatchSize);
}

void SimGpuWeb::recordTransformKernel()
{
	beginCompute();
	m_pass.SetPipeline(m_pso[KTransform]);
	const std::uint32_t off = (kMaxIterations + 1) * kCbSlotBytes;
	m_pass.SetBindGroup(0, m_bg[KTransform], 1, &off);
	m_pass.DispatchWorkgroups((kMaxParticles + kParticleDispatchSize - 1) / kParticleDispatchSize);
}

void SimGpuWeb::recordCompaction(std::uint32_t compactCount)
{
	endCompute();
	// 消去カーネルが粒子を無効化した「あと」に詰め直す順序でなければならない。
	// queue の書き込みではコマンドバッファ全体より前へ回ってしまい、
	// 詰め直したあとの並びへ古いマスクで消去がかかる（残骸と当たり判定のずれ）
	const std::size_t bytes = static_cast<std::size_t>(compactCount) * sizeof(CpuParticle);
	m_queue.WriteBuffer(m_partStage, 0, m_part, bytes);
	m_queue.WriteBuffer(m_countStageB, 0, m_countCpu, 4);
	m_enc.CopyBufferToBuffer(m_partStage, 0, m_particleBuf, 0, bytes);
	m_enc.CopyBufferToBuffer(m_countStageB, 0, m_particleCountBuf, 0, 4);
	m_enc.CopyBufferToBuffer(m_zeroBuf, 0, m_freeIndicesBuf, 0, 4);
}

void SimGpuWeb::recordSim(bool simFrozen)
{
	for (std::uint32_t it = 0; it < kMaxIterations; ++it)
	{
		if (!simFrozen) // 凍結中は時間停止（鉄のガチガチ）
		{
			beginCompute();
			m_pass.SetPipeline(m_pso[KG2p2g]);
			const std::uint32_t off = it * kCbSlotBytes;
			m_pass.SetBindGroup(0, m_bgG2p2g[m_gridRingIdx], 1, &off);
			m_pass.DispatchWorkgroupsIndirect(m_bukkitDispatchBuf, 0);
			// 反復どうしは同じ格子を読み書きするので、パスを切って順序を確定させる
			endCompute();
			m_gridRingIdx = (m_gridRingIdx + 1) % 3;
		}
	}
}

void SimGpuWeb::recordEmitAndIndirect()
{
	beginCompute();
	m_pass.SetPipeline(m_pso[KEmit]);
	const std::uint32_t off = kMaxIterations * kCbSlotBytes;
	m_pass.SetBindGroup(0, m_bgEmit[m_gridRingIdx], 1, &off);
	m_pass.DispatchWorkgroups((kGridX + kGridDispatchSize - 1) / kGridDispatchSize,
	                          (kGridY + kGridDispatchSize - 1) / kGridDispatchSize);
	endCompute();

	beginCompute();
	m_pass.SetPipeline(m_pso[KSetInd]);
	m_pass.SetBindGroup(0, m_bg[KSetInd]);
	m_pass.DispatchWorkgroups(1);
	endCompute();
}

void SimGpuWeb::recordBukkitize()
{
	endCompute();
	zeroBuffer(m_bukkitCountBuf, 4ull * kBukkitCount);
	zeroBuffer(m_bukkitCountBuf2, 4ull * kBukkitCount);
	zeroBuffer(m_threadDataBuf, 16ull * 10 * kBukkitCount);
	zeroBuffer(m_particleDataBuf, 4ull * kMaxParticles);
	zeroBuffer(m_allocatorBuf, 16);
	// ここは必ずコマンドのコピーで書く。queue.writeBuffer は呼んだ順に「提出の前」へ
	// 積まれるので、同じフレームの g2p2g が読むより先に間接引数を潰してしまう
	// （実測: 粒子が 1 mm も動かなかった原因がこれ）
	m_enc.CopyBufferToBuffer(m_blankDispatchBuf, 0, m_bukkitDispatchBuf, 0, 16);

	const std::uint32_t off = kMaxIterations * kCbSlotBytes;
	beginCompute();
	m_pass.SetPipeline(m_pso[KCount]);
	m_pass.SetBindGroup(0, m_bg[KCount], 1, &off);
	m_pass.DispatchWorkgroupsIndirect(m_simDispatchBuf, 0);
	endCompute();

	beginCompute();
	m_pass.SetPipeline(m_pso[KAllocate]);
	m_pass.SetBindGroup(0, m_bg[KAllocate], 1, &off);
	m_pass.DispatchWorkgroups((kBukkitCountX + kGridDispatchSize - 1) / kGridDispatchSize,
	                          (kBukkitCountY + kGridDispatchSize - 1) / kGridDispatchSize);
	endCompute();

	beginCompute();
	m_pass.SetPipeline(m_pso[KInsert]);
	m_pass.SetBindGroup(0, m_bg[KInsert], 1, &off);
	m_pass.DispatchWorkgroupsIndirect(m_simDispatchBuf, 0);
	endCompute();
}

void SimGpuWeb::recordReadbacks(int lastCount)
{
	endCompute();
	Readback& cr = m_countRb[m_rbSlot];
	Readback& gr = m_gridRb[m_rbSlot];
	Readback& pr = m_partRb[m_rbSlot];
	if (cr.inFlight) { return; } // まだ前回の map が終わっていない枠。今回は諦める
	m_enc.CopyBufferToBuffer(m_particleCountBuf, 0, cr.buf, 0, 16);
	m_enc.CopyBufferToBuffer(m_grids[m_gridRingIdx], 0, gr.buf, 0, kGridBytes);
	pr.partCount = static_cast<std::uint32_t>(lastCount > 0 ? lastCount : 0);
	if (pr.partCount > 0)
	{
		m_enc.CopyBufferToBuffer(m_particleBuf, 0, pr.buf, 0,
		                         static_cast<std::uint64_t>(pr.partCount) * sizeof(CpuParticle));
	}
}

void SimGpuWeb::pollReadbacks()
{
	Readback& cr = m_countRb[m_rbSlot];
	Readback& gr = m_gridRb[m_rbSlot];
	Readback& pr = m_partRb[m_rbSlot];
	if (cr.inFlight) { return; }
	cr.inFlight = true;
	gr.inFlight = true;
	pr.inFlight = true;

	cr.buf.MapAsync(wgpu::MapMode::Read, 0, 16, wgpu::CallbackMode::AllowSpontaneous,
		[this, &cr](wgpu::MapAsyncStatus st, wgpu::StringView) {
			if (st == wgpu::MapAsyncStatus::Success)
			{
				const auto* p = static_cast<const std::uint32_t*>(cr.buf.GetConstMappedRange(0, 16));
				m_particleCount = static_cast<int>(p[0]);
				cr.buf.Unmap();
			}
			cr.inFlight = false;
		});
	gr.buf.MapAsync(wgpu::MapMode::Read, 0, kGridBytes, wgpu::CallbackMode::AllowSpontaneous,
		[this, &gr](wgpu::MapAsyncStatus st, wgpu::StringView) {
			if (st == wgpu::MapAsyncStatus::Success)
			{
				const void* p = gr.buf.GetConstMappedRange(0, kGridBytes);
				std::memcpy(m_gridCpu, p, kGridBytes);
				m_gridReady = true;
				gr.buf.Unmap();
			}
			gr.inFlight = false;
		});
	// この枠へ書いた分だけを読む。m_particleCount は別フレームの数なので使わない
	const std::uint64_t partBytes =
		static_cast<std::uint64_t>(pr.partCount > 0 ? pr.partCount : 1) * sizeof(CpuParticle);
	pr.buf.MapAsync(wgpu::MapMode::Read, 0, partBytes, wgpu::CallbackMode::AllowSpontaneous,
		[this, &pr, partBytes](wgpu::MapAsyncStatus st, wgpu::StringView) {
			if (st == wgpu::MapAsyncStatus::Success)
			{
				const void* p = pr.buf.GetConstMappedRange(0, partBytes);
				std::memcpy(m_partCpu, p, static_cast<std::size_t>(partBytes));
				// 有効長より先は前フレームの内容が残る。enabled=0 で埋めて走査から外す
				const std::size_t valid = static_cast<std::size_t>(partBytes / sizeof(CpuParticle));
				m_partValid = static_cast<int>(valid);
				if (valid < kMaxParticles)
				{
					std::memset(m_partCpu + valid, 0,
					            (kMaxParticles - valid) * sizeof(CpuParticle));
				}
				m_partReady = true;
				pr.buf.Unmap();
			}
			pr.inFlight = false;
		});
}

void SimGpuWeb::submitFrame()
{
	endCompute();
	wgpu::CommandBuffer cb = m_enc.Finish();
	m_queue.Submit(1, &cb);
	m_enc = nullptr;
	pollReadbacks();
	m_rbSlot = (m_rbSlot + 1) % 3;
	++m_simFrame;
}
} // namespace ft
