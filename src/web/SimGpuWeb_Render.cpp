// fluidtetris: WebGPU の描画パス（宣言は SimGpuWeb.hpp）。
//
// パス構成は DirectX 版と同じ 2 段。
//   1. スプラット蓄積: 粒子と点群を加算合成で 2 枚の RT へ落とす（メタボール）
//   2. 合成: しきい値で面を起こし、砂の粒とゴースト枠を上に重ねる
// 合成以降はフィールドの矩形だけを viewport にする。パネル UI は HTML が描く。

#include "SimGpuWeb.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "GameState.hpp"
#include "Tetromino.hpp"

namespace ft
{
namespace
{
#include "WgslSources.inc"

using BU = wgpu::BufferUsage;
using BBT = wgpu::BufferBindingType;
using TF = wgpu::TextureFormat;

constexpr TF kAccumFormat = TF::RGBA16Float;
constexpr TF kMatFormat = TF::RG16Float;
// ゴーストは 2 パス × 4 セル = 8 回描く。定数を 1 枠ずつ動的オフセットで引く
constexpr std::uint64_t kBoxSlots = 8;
constexpr std::uint64_t kBoxSlotBytes = 256;

// 材質と描画の固定結合: 水(1) + ゼリー(2) + 粘性体(8) = 面、砂 = 粒
constexpr float kSplatMask = 11.0f;
constexpr float kGrainMask = 4.0f;

// ミノ 4 色。シェーダ側 pieceColor と同じ表（キャンディパレット）
constexpr float kPalette[4][3] = {
	{0.38f, 0.84f, 0.98f}, {1.00f, 0.84f, 0.40f},
	{1.00f, 0.52f, 0.68f}, {0.50f, 0.92f, 0.58f},
};

struct RenderConstants
{
	float gridSizeX, gridSizeY, radiusCells, maskF;
	float timeF, worldW, pad0, pad1;
};
struct CompConstants
{
	float flash, shakeX, shakeY, timeF;
	float dangerY, gridXf, gridYf, gameOverF;
	float worldW, fieldOffX, fieldOffY, dangerF;
};
struct BoxConstants
{
	float rect[4];
	float color[4];
};
} // namespace

wgpu::RenderPipeline SimGpuWeb::makeGfxPipeline(const char* body, const char* vs, const char* fs,
                                                const wgpu::BindGroupLayout& bgl, bool additive,
                                                TF rt0, TF rt1, bool triangleList)
{
	const std::string code = std::string(kWgslCommon) + "\n" + body;
	wgpu::ShaderSourceWGSL wgsl;
	wgsl.code = code.c_str();
	wgpu::ShaderModuleDescriptor smd;
	smd.nextInChain = &wgsl;
	wgpu::ShaderModule mod = m_device.CreateShaderModule(&smd);

	wgpu::BlendState blend;
	blend.color.srcFactor = wgpu::BlendFactor::One;
	blend.color.dstFactor = wgpu::BlendFactor::One;
	blend.color.operation = wgpu::BlendOperation::Add;
	blend.alpha = blend.color;

	wgpu::ColorTargetState targets[2] = {};
	targets[0].format = rt0;
	targets[0].writeMask = wgpu::ColorWriteMask::All;
	if (additive) { targets[0].blend = &blend; }
	targets[1].format = rt1;
	targets[1].writeMask = wgpu::ColorWriteMask::All;
	if (additive) { targets[1].blend = &blend; }

	wgpu::FragmentState frag;
	frag.module = mod;
	frag.entryPoint = fs;
	frag.targetCount = (rt1 == TF::Undefined) ? 1 : 2;
	frag.targets = targets;

	wgpu::PipelineLayoutDescriptor pld;
	pld.bindGroupLayoutCount = 1;
	pld.bindGroupLayouts = &bgl;

	wgpu::RenderPipelineDescriptor rpd;
	rpd.layout = m_device.CreatePipelineLayout(&pld);
	rpd.vertex.module = mod;
	rpd.vertex.entryPoint = vs;
	rpd.primitive.topology = triangleList ? wgpu::PrimitiveTopology::TriangleList
	                                      : wgpu::PrimitiveTopology::TriangleStrip;
	rpd.primitive.cullMode = wgpu::CullMode::None;
	rpd.fragment = &frag;
	return m_device.CreateRenderPipeline(&rpd);
}

bool SimGpuWeb::initRender(TF surfaceFormat)
{
	wgpu::TextureDescriptor td;
	td.size = {kFieldW, kFieldH, 1};
	td.format = kAccumFormat;
	td.usage = wgpu::TextureUsage::RenderAttachment | wgpu::TextureUsage::TextureBinding;
	m_accumTex = m_device.CreateTexture(&td);
	td.format = kMatFormat;
	m_matTex = m_device.CreateTexture(&td);
	m_accumView = m_accumTex.CreateView();
	m_matView = m_matTex.CreateView();

	m_splatPtBuf = makeBuffer(16ull * kSplatPtMax, BU::Storage | BU::CopyDst);
	m_rcBuf = makeBuffer(kCbSlotBytes * 4, BU::Uniform | BU::CopyDst);
	m_ccBuf = makeBuffer(kCbSlotBytes, BU::Uniform | BU::CopyDst);
	m_boxBuf = makeBuffer(kBoxSlotBytes * kBoxSlots, BU::Uniform | BU::CopyDst);

	wgpu::BindGroupLayoutEntry e[2] = {};
	e[0].binding = 0;
	e[0].visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
	e[0].buffer.type = BBT::Uniform;
	e[0].buffer.hasDynamicOffset = true;
	e[1].binding = 1;
	e[1].visibility = wgpu::ShaderStage::Vertex;
	e[1].buffer.type = BBT::ReadOnlyStorage;
	wgpu::BindGroupLayoutDescriptor bd;
	bd.entryCount = 2;
	bd.entries = e;
	m_gfxBgl[0] = m_device.CreateBindGroupLayout(&bd); // 粒子スプラット / 砂の粒
	m_gfxBgl[1] = m_device.CreateBindGroupLayout(&bd); // 点群スプラット

	{
		wgpu::BindGroupLayoutEntry ce[3] = {};
		ce[0].binding = 0;
		ce[0].visibility = wgpu::ShaderStage::Fragment;
		ce[0].buffer.type = BBT::Uniform;
		ce[1].binding = 1;
		ce[1].visibility = wgpu::ShaderStage::Fragment;
		ce[1].texture.sampleType = wgpu::TextureSampleType::UnfilterableFloat;
		ce[2].binding = 2;
		ce[2].visibility = wgpu::ShaderStage::Fragment;
		ce[2].texture.sampleType = wgpu::TextureSampleType::UnfilterableFloat;
		wgpu::BindGroupLayoutDescriptor cd;
		cd.entryCount = 3;
		cd.entries = ce;
		m_gfxBgl[2] = m_device.CreateBindGroupLayout(&cd);
	}
	{
		wgpu::BindGroupLayoutEntry be = {};
		be.binding = 0;
		be.visibility = wgpu::ShaderStage::Vertex | wgpu::ShaderStage::Fragment;
		be.buffer.type = BBT::Uniform;
		be.buffer.hasDynamicOffset = true;
		wgpu::BindGroupLayoutDescriptor bbd;
		bbd.entryCount = 1;
		bbd.entries = &be;
		m_boxBgl = m_device.CreateBindGroupLayout(&bbd);
	}

	m_gfx[GSplatP] = makeGfxPipeline(kWgslSplatParticle, "vsMain", "fsMain", m_gfxBgl[0],
	                                 true, kAccumFormat, kMatFormat, false);
	m_gfx[GSplatPt] = makeGfxPipeline(kWgslSplatPoint, "vsMain", "fsMain", m_gfxBgl[1],
	                                  true, kAccumFormat, kMatFormat, false);
	m_gfx[GComp] = makeGfxPipeline(kWgslComposite, "vsMain", "fsMain", m_gfxBgl[2],
	                               false, surfaceFormat, TF::Undefined, true);
	m_gfx[GGrainP] = makeGfxPipeline(kWgslGrainParticle, "vsMain", "fsMain", m_gfxBgl[0],
	                                 false, surfaceFormat, TF::Undefined, false);
	m_gfx[GGrainPt] = makeGfxPipeline(kWgslGrainPoint, "vsMain", "fsMain", m_gfxBgl[1],
	                                  false, surfaceFormat, TF::Undefined, false);
	m_gfx[GGhostFill] = makeGfxPipeline(kWgslGhostBox, "vsMain", "fsFill", m_boxBgl,
	                                    false, surfaceFormat, TF::Undefined, false);
	m_gfx[GGhostFrame] = makeGfxPipeline(kWgslGhostBox, "vsMain", "fsFrame", m_boxBgl,
	                                     false, surfaceFormat, TF::Undefined, false);
	for (int i = 0; i < GfxCount; ++i)
	{
		if (m_gfx[i] == nullptr) { return false; }
	}

	{
		wgpu::BindGroupEntry ge[2] = {};
		ge[0].binding = 0;
		ge[0].buffer = m_rcBuf;
		ge[0].size = kCbSlotBytes;
		ge[1].binding = 1;
		ge[1].buffer = m_particleBuf;
		ge[1].size = m_particleBuf.GetSize();
		wgpu::BindGroupDescriptor gd;
		gd.layout = m_gfxBgl[0];
		gd.entryCount = 2;
		gd.entries = ge;
		m_bgSplatP = m_device.CreateBindGroup(&gd);
		ge[1].buffer = m_splatPtBuf;
		ge[1].size = m_splatPtBuf.GetSize();
		gd.layout = m_gfxBgl[1];
		m_bgSplatPt = m_device.CreateBindGroup(&gd);
	}
	{
		wgpu::BindGroupEntry ce[3] = {};
		ce[0].binding = 0;
		ce[0].buffer = m_ccBuf;
		ce[0].size = kCbSlotBytes;
		ce[1].binding = 1;
		ce[1].textureView = m_accumView;
		ce[2].binding = 2;
		ce[2].textureView = m_matView;
		wgpu::BindGroupDescriptor cd;
		cd.layout = m_gfxBgl[2];
		cd.entryCount = 3;
		cd.entries = ce;
		m_bgComp = m_device.CreateBindGroup(&cd);
	}
	{
		wgpu::BindGroupEntry be = {};
		be.binding = 0;
		be.buffer = m_boxBuf;
		be.size = kBoxSlotBytes;
		wgpu::BindGroupDescriptor bd2;
		bd2.layout = m_boxBgl;
		bd2.entryCount = 1;
		bd2.entries = &be;
		m_bgBox = m_device.CreateBindGroup(&bd2);
	}
	return true;
}

void SimGpuWeb::recordSplatAccum(int lastCount, std::uint32_t splatPtCount, float timeF,
                                 float worldYaruki)
{
	endCompute();
	if (splatPtCount > 0)
	{
		m_queue.WriteBuffer(m_splatPtBuf, 0, m_splatPt,
		                    static_cast<std::size_t>(splatPtCount) * 16);
	}
	const RenderConstants rc{static_cast<float>(kGridX), static_cast<float>(kGridY), 1.45f,
	                         kSplatMask, timeF, worldYaruki, 0.0f, 0.0f};
	// 点群は落下ピース（世界ゲージ反映）に加えて発光（bit16）も通す
	const RenderConstants rcPt{rc.gridSizeX, rc.gridSizeY, 1.45f, kSplatMask + 16.0f,
	                           timeF, worldYaruki, 0.0f, 0.0f};
	const RenderConstants rg{rc.gridSizeX, rc.gridSizeY, 0.30f, kGrainMask,
	                         timeF, 0.0f, 0.0f, 0.0f};
	m_queue.WriteBuffer(m_rcBuf, 0, &rc, sizeof(rc));
	m_queue.WriteBuffer(m_rcBuf, kCbSlotBytes, &rcPt, sizeof(rcPt));
	m_queue.WriteBuffer(m_rcBuf, 2 * kCbSlotBytes, &rg, sizeof(rg));

	wgpu::RenderPassColorAttachment att[2] = {};
	att[0].view = m_accumView;
	att[0].loadOp = wgpu::LoadOp::Clear;
	att[0].storeOp = wgpu::StoreOp::Store;
	att[0].clearValue = {0.0, 0.0, 0.0, 0.0};
	att[1] = att[0];
	att[1].view = m_matView;
	wgpu::RenderPassDescriptor rpd;
	rpd.colorAttachmentCount = 2;
	rpd.colorAttachments = att;
	wgpu::RenderPassEncoder pass = m_enc.BeginRenderPass(&rpd);

	if (lastCount > 0)
	{
		const std::uint32_t off = 0;
		pass.SetPipeline(m_gfx[GSplatP]);
		pass.SetBindGroup(0, m_bgSplatP, 1, &off);
		pass.Draw(4, static_cast<std::uint32_t>(lastCount));
	}
	if (splatPtCount > 0)
	{
		const std::uint32_t off = kCbSlotBytes;
		pass.SetPipeline(m_gfx[GSplatPt]);
		pass.SetBindGroup(0, m_bgSplatPt, 1, &off);
		pass.Draw(4, splatPtCount);
	}
	pass.End();
}

void SimGpuWeb::drawGhost(const wgpu::RenderPassEncoder& pass, const GameState& gs)
{
	// 静的ブロックと落下ピースはスプラット経由で合成パスが描く。ここは枠だけ
	if (gs.gstate != GState::Playing || !gs.simFrozen) { return; }
	int gbx[4], gby[4];
	pieceCells(gs.pieceType, gs.pieceRot, gbx, gby);
	int minB = 9, maxB = -9;
	for (int i = 0; i < 4; ++i)
	{
		minB = std::min(minB, gby[i]);
		maxB = std::max(maxB, gby[i]);
	}
	const float extent = static_cast<float>((maxB - minB + 1) * kBlock);
	if (gs.ghostY > std::floor(gs.pieceY) - extent) { return; } // 重なり始めたら消す

	// 塗りだけだと「謎の染み」に見えるので、淡い塗りとピース色の輪郭を重ねる
	const float* pc = kPalette[gs.pieceType % 4];
	BoxConstants boxes[kBoxSlots];
	for (int pass2 = 0; pass2 < 2; ++pass2)
	{
		for (int i = 0; i < 4; ++i)
		{
			const float mul = (pass2 == 0) ? 0.30f : 0.55f;
			const float base = (pass2 == 0) ? 0.62f : 0.0f;
			const float ga = (pass2 == 0) ? 0.42f : 1.0f;
			BoxConstants& b = boxes[pass2 * 4 + i];
			b.rect[0] = (kFieldX0 + (gs.pieceCol + gbx[i]) * kBlock + kBlock * 0.5f) /
			            kGridX * 2 - 1;
			b.rect[1] = (gs.ghostY - gby[i] * kBlock - kBlock * 0.5f) / kGridY * 2 - 1;
			b.rect[2] = static_cast<float>(kBlock) / kGridX;
			b.rect[3] = static_cast<float>(kBlock) / kGridY;
			b.color[0] = base + pc[0] * mul;
			b.color[1] = base + pc[1] * mul;
			b.color[2] = base + pc[2] * mul;
			b.color[3] = ga;
		}
	}
	for (std::uint64_t s = 0; s < kBoxSlots; ++s)
	{
		m_queue.WriteBuffer(m_boxBuf, s * kBoxSlotBytes, &boxes[s], sizeof(BoxConstants));
	}
	for (int pass2 = 0; pass2 < 2; ++pass2)
	{
		pass.SetPipeline(m_gfx[pass2 == 0 ? GGhostFill : GGhostFrame]);
		for (int i = 0; i < 4; ++i)
		{
			const std::uint32_t off =
				static_cast<std::uint32_t>((pass2 * 4 + i) * kBoxSlotBytes);
			pass.SetBindGroup(0, m_bgBox, 1, &off);
			pass.Draw(4, 1);
		}
	}
}

void SimGpuWeb::recordScreen(const wgpu::TextureView& target, const GameState& gs, int lastCount,
                             std::uint32_t splatPtCount, float timeF, float flash,
                             float shakeX, float shakeY)
{
	const CompConstants cc{flash * 0.9f, shakeX, shakeY, timeF,
	                       kGameOverY, static_cast<float>(kGridX), static_cast<float>(kGridY),
	                       gs.gstate == GState::Result ? 1.0f : 0.0f,
	                       gs.worldYaruki, static_cast<float>(kFieldOffX),
	                       static_cast<float>(kFieldOffY),
	                       gs.dangerHold >= 6 ? 1.0f : 0.0f};
	m_queue.WriteBuffer(m_ccBuf, 0, &cc, sizeof(cc));

	wgpu::RenderPassColorAttachment att = {};
	att.view = target;
	att.loadOp = wgpu::LoadOp::Clear;
	att.storeOp = wgpu::StoreOp::Store;
	att.clearValue = {0.949, 0.949, 0.945, 1.0}; // パネル側の地色
	wgpu::RenderPassDescriptor rpd;
	rpd.colorAttachmentCount = 1;
	rpd.colorAttachments = &att;
	wgpu::RenderPassEncoder pass = m_enc.BeginRenderPass(&rpd);

	// 以降はフィールドの矩形だけに描く。パネル UI は HTML の担当
	pass.SetViewport(static_cast<float>(kFieldOffX), static_cast<float>(kFieldOffY),
	                 static_cast<float>(kFieldW), static_cast<float>(kFieldH), 0.0f, 1.0f);
	pass.SetPipeline(m_gfx[GComp]);
	pass.SetBindGroup(0, m_bgComp);
	pass.Draw(3, 1);

	// 砂はメタボールにせず粒のまま重ねる
	if (lastCount > 0)
	{
		const std::uint32_t off = 2 * kCbSlotBytes;
		pass.SetPipeline(m_gfx[GGrainP]);
		pass.SetBindGroup(0, m_bgSplatP, 1, &off);
		pass.Draw(4, static_cast<std::uint32_t>(lastCount));
	}
	if (splatPtCount > 0)
	{
		const std::uint32_t off = 2 * kCbSlotBytes;
		pass.SetPipeline(m_gfx[GGrainPt]);
		pass.SetBindGroup(0, m_bgSplatPt, 1, &off);
		pass.Draw(4, splatPtCount);
	}
	drawGhost(pass, gs);
	pass.End();
}
} // namespace ft
