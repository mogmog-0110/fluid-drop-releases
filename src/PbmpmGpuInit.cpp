// fluidtetris: PbmpmGpu の生成処理（宣言は PbmpmGpu.hpp）。
// バッファ/PSO/ディスクリプタ/フェンスの生成と初期ゼロ転送、状態トラッカの実装。
#include "PbmpmGpu.hpp"

#include <cstdio>
#include <cstring>
#include <string>

#include "Debug.hpp"
#include "Dx12Util.hpp"
#include "Shaders.hpp"

namespace ft
{
PbmpmGpu::~PbmpmGpu()
{
	if (fenceEvent != nullptr) { CloseHandle(fenceEvent); }
}

bool PbmpmGpu::init(ID3D12Device* device, ID3D12CommandQueue* cmdQueue)
{
	dev = device;
	queue = cmdQueue;
	createCommandObjects();
	createSimBuffers();
	createTransferBuffers();
	mapUploadPointers();
	createRenderTargets();
	if (!createComputePipelines()) { return false; }
	initDescriptorsBase();
	initSimDescriptorTables();
	initKernelDescriptorTables();
	initSrvSlots();
	if (!createGfxPipelines()) { return false; }
	submitInitCommands();
	return true;
}

// ── 同期/バリアヘルパ ──

void PbmpmGpu::sync()
{
	++fenceValue;
	queue->Signal(fence.Get(), fenceValue);
	if (fence->GetCompletedValue() < fenceValue)
	{
		fence->SetEventOnCompletion(fenceValue, fenceEvent);
		WaitForSingleObject(fenceEvent, INFINITE);
	}
}

void PbmpmGpu::barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
{
	D3D12_RESOURCE_BARRIER b = {};
	b.Transition.pResource = r;
	b.Transition.StateBefore = from;
	b.Transition.StateAfter = to;
	b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	cmd->ResourceBarrier(1, &b);
}

void PbmpmGpu::uavBarrier()
{
	D3D12_RESOURCE_BARRIER b = {};
	b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
	cmd->ResourceBarrier(1, &b);
}

void PbmpmGpu::to(ID3D12Resource* r, D3D12_RESOURCE_STATES st)
{
	for (auto& e : trackedStates)
	{
		if (e.first == r)
		{
			if (e.second != st)
			{
				if (e.second == D3D12_RESOURCE_STATE_COMMON)
				{
					// 暗黙プロモーション（バリア不要）
				}
				else
				{
					barrier(r, e.second, st);
				}
				e.second = st;
			}
			return;
		}
	}
	trackedStates.push_back({r, st}); // COMMON からのプロモーション
}

void PbmpmGpu::decayAll() { trackedStates.clear(); }

void PbmpmGpu::zeroBuffer(ID3D12Resource* r, UINT64 bytes)
{
	to(r, D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(r, 0, zerosUp.Get(), 0, bytes);
	to(r, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

D3D12_CPU_DESCRIPTOR_HANDLE PbmpmGpu::cpuAt(UINT i)
{
	auto h = heap->GetCPUDescriptorHandleForHeapStart();
	h.ptr += static_cast<SIZE_T>(i) * inc;
	return h;
}

D3D12_GPU_DESCRIPTOR_HANDLE PbmpmGpu::gpuAt(UINT i)
{
	auto h = heap->GetGPUDescriptorHandleForHeapStart();
	h.ptr += static_cast<SIZE_T>(i) * inc;
	return h;
}

// シミュバッファのゼロ手順（init / リセット R 共通。順序は初期実装そのまま）
void PbmpmGpu::recordResetCore(bool withIndirectArgs)
{
	zeroBuffer(freeIndicesBuf.Get(), 4ull * (1 + kMaxParticles));
	for (auto& g : grids) { zeroBuffer(g.Get(), kGridBytes); }
	zeroBuffer(bukkitCountBuf.Get(), 4ull * kBukkitCount);
	zeroBuffer(bukkitCountBuf2.Get(), 4ull * kBukkitCount);
	zeroBuffer(threadDataBuf.Get(), 16ull * 10 * kBukkitCount);
	zeroBuffer(particleDataBuf.Get(), 4ull * kMaxParticles);
	zeroBuffer(allocatorBuf.Get(), 16);
	if (withIndirectArgs)
	{
		zeroBuffer(simDispatchBuf.Get(), 16);
		zeroBuffer(renderArgsBuf.Get(), 16);
	}
	to(particleCountBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(particleCountBuf.Get(), 0, initCountUp.Get(), 0, 16);
	to(bukkitDispatchBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(bukkitDispatchBuf.Get(), 0, blankDispatchUp.Get(), 0, 16);
}

// ── 生成処理 ──

void PbmpmGpu::createCommandObjects()
{
	dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(alloc.GetAddressOf()));
	dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr,
	                       IID_PPV_ARGS(cmd.GetAddressOf()));
	cmd->Close();
	// 後段リスト（CEF 合成後のスクショ採取 + PRESENT 遷移用）
	dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(alloc2.GetAddressOf()));
	dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc2.Get(), nullptr,
	                       IID_PPV_ARGS(cmd2.GetAddressOf()));
	cmd2->Close();
	dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence.GetAddressOf()));
	fenceEvent = CreateEventA(nullptr, FALSE, FALSE, nullptr);
}

void PbmpmGpu::createSimBuffers()
{
	particleBuf = makeBuffer(dev.Get(), sizeof(CpuParticle) * kMaxParticles,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	particleCountBuf = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	freeIndicesBuf = makeBuffer(dev.Get(), 4ull * (1 + kMaxParticles),
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	for (auto& g : grids)
	{
		g = makeBuffer(dev.Get(), kGridBytes, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	}
	bukkitCountBuf = makeBuffer(dev.Get(), 4ull * kBukkitCount,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	bukkitCountBuf2 = makeBuffer(dev.Get(), 4ull * kBukkitCount,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	threadDataBuf = makeBuffer(dev.Get(), 16ull * 10 * kBukkitCount,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	particleDataBuf = makeBuffer(dev.Get(), 4ull * kMaxParticles,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	bukkitDispatchBuf = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	allocatorBuf = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	indexStartBuf = makeBuffer(dev.Get(), 4ull * kBukkitCount,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	simDispatchBuf = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	renderArgsBuf = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	// 静的ブロックを Box コライダーとして粒子へ見せるため 64 枠（公式は 8 で十分だった）
	shapesBuf = makeBuffer(dev.Get(), sizeof(SimShape) * 64,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
	dummyBuf = makeBuffer(dev.Get(), 64,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true); // 未使用テーブルスロット埋め用
	// 消去ルール用の消去マスク（CPU で組んで GPU カーネルが消費）
	clearMaskBuf = makeBuffer(dev.Get(), 4ull * kGridX * kGridY,
		D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
}

void PbmpmGpu::createTransferBuffers()
{
	// アップロード/readback
	const UINT64 zerosBytes = 512ull * 1024; // 最大のゼロ初期化対象（grids 270,400B 等）より大きく
	zerosUp = makeBuffer(dev.Get(), zerosBytes,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	blankDispatchUp = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	initCountUp = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	shapesUp = makeBuffer(dev.Get(), sizeof(SimShape) * 64,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	countRB = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_COPY_DEST, false, D3D12_HEAP_TYPE_READBACK);
	diagRB = makeBuffer(dev.Get(), 256,
		D3D12_RESOURCE_STATE_COPY_DEST, false, D3D12_HEAP_TYPE_READBACK);
	gridRB = makeBuffer(dev.Get(), kGridBytes,
		D3D12_RESOURCE_STATE_COPY_DEST, false, D3D12_HEAP_TYPE_READBACK);
	// ピース粒子化用アップロード（着地時に particleBuf へ追記コピー）
	pieceUp = makeBuffer(dev.Get(), sizeof(CpuParticle) * kPieceMaxParticles,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	countUp = makeBuffer(dev.Get(), 16,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	// 消去ルール用: 粒子 readback（占有マップ構築）/ 消去マスク / コンパクション用
	partRB = makeBuffer(dev.Get(), sizeof(CpuParticle) * kMaxParticles,
		D3D12_RESOURCE_STATE_COPY_DEST, false, D3D12_HEAP_TYPE_READBACK);
	clearMaskUp = makeBuffer(dev.Get(), 4ull * kGridX * kGridY,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	partUp = makeBuffer(dev.Get(), sizeof(CpuParticle) * kMaxParticles,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	// 落下ピース/静的ブロック/発光のスプラット点群（float4: xy=セル z=材質 4=発光）
	// 粒子と同じ 2×2/セル密度で敷く（密度差はトゥーン陰影でドット模様になる — 実測）
	splatPtBuf = makeBuffer(dev.Get(), 16ull * kSplatPtMax,
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
	// SimConstants リング（iteration ごと + emission 用 +1 + 相転移用 +1）
	cbBuf = makeBuffer(dev.Get(), sizeof(SimConstants) * (kMaxIterations + 2),
		D3D12_RESOURCE_STATE_GENERIC_READ, false, D3D12_HEAP_TYPE_UPLOAD);
}

void PbmpmGpu::mapUploadPointers()
{
	{
		void* mp = nullptr;
		zerosUp->Map(0, nullptr, &mp);
		std::memset(mp, 0, 512ull * 1024);
		zerosUp->Unmap(0, nullptr);
		std::uint32_t blank[4] = {0, 1, 1, 0};
		blankDispatchUp->Map(0, nullptr, &mp);
		std::memcpy(mp, blank, 16);
		blankDispatchUp->Unmap(0, nullptr);
		std::uint32_t ic[4] = {0, kMaxParticles, 0, 0}; // [0]=count [1]=容量
		initCountUp->Map(0, nullptr, &mp);
		std::memcpy(mp, ic, 16);
		initCountUp->Unmap(0, nullptr);
	}
	shapesUp->Map(0, nullptr, reinterpret_cast<void**>(&shapesPtr));
	pieceUp->Map(0, nullptr, reinterpret_cast<void**>(&piecePtr));
	countUp->Map(0, nullptr, reinterpret_cast<void**>(&countUpPtr));
	clearMaskUp->Map(0, nullptr, reinterpret_cast<void**>(&clearMaskPtr));
	partUp->Map(0, nullptr, reinterpret_cast<void**>(&partUpPtr));
	splatPtBuf->Map(0, nullptr, reinterpret_cast<void**>(&splatPtPtr));
	cbBuf->Map(0, nullptr, reinterpret_cast<void**>(&cbPtr));
}

void PbmpmGpu::createRenderTargets()
{
	// メタボール蓄積 RT（RT0: RGBA16F 色+密度 / RT1: RG16F 水・ゼリー密度）
	{
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC td = {};
		td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		td.Width = kFieldW; td.Height = kFieldH; td.DepthOrArraySize = 1; td.MipLevels = 1;
		td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		td.SampleDesc.Count = 1;
		td.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
		D3D12_CLEAR_VALUE cv = {};
		cv.Format = td.Format;
		dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &td,
			D3D12_RESOURCE_STATE_RENDER_TARGET, &cv, IID_PPV_ARGS(accumRT.GetAddressOf()));
		td.Format = DXGI_FORMAT_R16G16_FLOAT;
		cv.Format = td.Format;
		dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &td,
			D3D12_RESOURCE_STATE_RENDER_TARGET, &cv, IID_PPV_ARGS(accumRT2.GetAddressOf()));
	}
	{
		D3D12_DESCRIPTOR_HEAP_DESC hd = {};
		hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
		hd.NumDescriptors = 2;
		dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(rtvHeap.GetAddressOf()));
		rtvInc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
		dev->CreateRenderTargetView(accumRT.Get(), nullptr,
			rtvHeap->GetCPUDescriptorHandleForHeapStart());
		auto h2 = rtvHeap->GetCPUDescriptorHandleForHeapStart();
		h2.ptr += rtvInc;
		dev->CreateRenderTargetView(accumRT2.Get(), nullptr, h2);
	}
}

Microsoft::WRL::ComPtr<ID3D12PipelineState> PbmpmGpu::makeCsPso(std::string_view body)
{
	std::string src = std::string(HLSL_COMMON) + std::string(body);
	ComPtr<ID3DBlob> cs = compileSrc(src, "CSMain", "cs_5_0");
	if (!cs) { return {}; }
	D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
	pd.pRootSignature = csRoot.Get();
	pd.CS = {cs->GetBufferPointer(), cs->GetBufferSize()};
	ComPtr<ID3D12PipelineState> pso;
	dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(pso.GetAddressOf()));
	return pso;
}

bool PbmpmGpu::createComputePipelines()
{
	// ルートシグネチャ（CBV b0 + UAV テーブル u0..u7）
	{
		D3D12_DESCRIPTOR_RANGE range = {};
		range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
		range.NumDescriptors = 8;
		D3D12_ROOT_PARAMETER rp[2] = {};
		rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
		rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		rp[1].DescriptorTable.NumDescriptorRanges = 1;
		rp[1].DescriptorTable.pDescriptorRanges = &range;
		D3D12_ROOT_SIGNATURE_DESC rsd = {};
		rsd.NumParameters = 2;
		rsd.pParameters = rp;
		ComPtr<ID3DBlob> sig, err;
		D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, sig.GetAddressOf(), err.GetAddressOf());
		dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(csRoot.GetAddressOf()));
	}
	psoG2p2g = makeCsPso(CS_G2P2G);
	psoEmit = makeCsPso(CS_EMIT);
	psoSetInd = makeCsPso(CS_SET_INDIRECT);
	psoCount = makeCsPso(CS_BUKKIT_COUNT);
	psoAllocate = makeCsPso(CS_BUKKIT_ALLOCATE);
	psoInsert = makeCsPso(CS_BUKKIT_INSERT);
	psoClear = makeCsPso(CS_CLEAR);
	psoTransform = makeCsPso(CS_TRANSFORM);
	if (!psoG2p2g || !psoEmit || !psoSetInd || !psoCount || !psoAllocate || !psoInsert ||
	    !psoClear || !psoTransform)
	{
		return false;
	}
	// 間接ディスパッチ用コマンドシグネチャ
	{
		D3D12_INDIRECT_ARGUMENT_DESC arg = {};
		arg.Type = D3D12_INDIRECT_ARGUMENT_TYPE_DISPATCH;
		D3D12_COMMAND_SIGNATURE_DESC csd = {};
		csd.ByteStride = 16;
		csd.NumArgumentDescs = 1;
		csd.pArgumentDescs = &arg;
		dev->CreateCommandSignature(&csd, nullptr, IID_PPV_ARGS(dispatchSig.GetAddressOf()));
	}
	return true;
}

void PbmpmGpu::makeUavAt(UINT slot, ID3D12Resource* r, UINT num, UINT stride)
{
	D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {};
	ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
	ud.Buffer.NumElements = num;
	ud.Buffer.StructureByteStride = stride;
	dev->CreateUnorderedAccessView(r, nullptr, &ud, cpuAt(slot));
}

void PbmpmGpu::initDescriptorsBase()
{
	inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	D3D12_DESCRIPTOR_HEAP_DESC hd = {};
	hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
	hd.NumDescriptors = 8 * 16;
	hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
	dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(heap.GetAddressOf()));
	// 全スロットを先にダミーで初期化（テーブル 8 枠に未初期化ディスクリプタが
	// 混ざると DXGI_ERROR_INVALID_CALL でデバイスロストする — 実測）
	for (UINT s = 0; s < 8 * 16; ++s) { makeUavAt(s, dummyBuf.Get(), 16, 4); }
}

void PbmpmGpu::initSimDescriptorTables()
{
	const UINT gridInts = static_cast<UINT>(kGridBytes / 4);
	// 領域: g2p2g × 3 ローテーション（src, dst, clear が巡回）
	for (UINT r = 0; r < 3; ++r)
	{
		const UINT b = r * 8;
		makeUavAt(b + 0, particleBuf.Get(), kMaxParticles, sizeof(CpuParticle));
		makeUavAt(b + 1, grids[r].Get(), gridInts, 4);
		makeUavAt(b + 2, grids[(r + 1) % 3].Get(), gridInts, 4);
		makeUavAt(b + 3, grids[(r + 2) % 3].Get(), gridInts, 4);
		makeUavAt(b + 4, threadDataBuf.Get(), 10 * kBukkitCount, 16);
		makeUavAt(b + 5, particleDataBuf.Get(), kMaxParticles, 4);
		makeUavAt(b + 6, shapesBuf.Get(), 64, sizeof(SimShape));
		makeUavAt(b + 7, freeIndicesBuf.Get(), 1 + kMaxParticles, 4);
	}
	// 領域 3..5: emit × 3（grid = 反復後の src）
	for (UINT r = 0; r < 3; ++r)
	{
		const UINT b = (3 + r) * 8;
		makeUavAt(b + 0, particleCountBuf.Get(), 4, 4);
		makeUavAt(b + 1, particleBuf.Get(), kMaxParticles, sizeof(CpuParticle));
		makeUavAt(b + 2, shapesBuf.Get(), 64, sizeof(SimShape));
		makeUavAt(b + 3, freeIndicesBuf.Get(), 1 + kMaxParticles, 4);
		makeUavAt(b + 4, grids[r].Get(), gridInts, 4);
	}
}

void PbmpmGpu::initKernelDescriptorTables()
{
	// 領域 6: setIndirectArgs
	{
		const UINT b = 6 * 8;
		makeUavAt(b + 0, particleCountBuf.Get(), 4, 4);
		makeUavAt(b + 1, simDispatchBuf.Get(), 4, 4);
		makeUavAt(b + 2, renderArgsBuf.Get(), 4, 4);
	}
	// 領域 7: bukkitCount
	{
		const UINT b = 7 * 8;
		makeUavAt(b + 0, particleCountBuf.Get(), 4, 4);
		makeUavAt(b + 1, particleBuf.Get(), kMaxParticles, sizeof(CpuParticle));
		makeUavAt(b + 2, bukkitCountBuf.Get(), kBukkitCount, 4);
	}
	// 領域 8: bukkitAllocate
	{
		const UINT b = 8 * 8;
		makeUavAt(b + 0, bukkitCountBuf.Get(), kBukkitCount, 4);
		makeUavAt(b + 1, bukkitDispatchBuf.Get(), 4, 4);
		makeUavAt(b + 2, threadDataBuf.Get(), 10 * kBukkitCount, 16);
		makeUavAt(b + 3, allocatorBuf.Get(), 4, 4);
		makeUavAt(b + 4, indexStartBuf.Get(), kBukkitCount, 4);
	}
	// 領域 9: bukkitInsert
	{
		const UINT b = 9 * 8;
		makeUavAt(b + 0, particleCountBuf.Get(), 4, 4);
		makeUavAt(b + 1, bukkitCountBuf2.Get(), kBukkitCount, 4);
		makeUavAt(b + 2, particleBuf.Get(), kMaxParticles, sizeof(CpuParticle));
		makeUavAt(b + 3, particleDataBuf.Get(), kMaxParticles, 4);
		makeUavAt(b + 4, indexStartBuf.Get(), kBukkitCount, 4);
	}
	// 領域 10: 消去カーネル
	{
		const UINT b = 10 * 8;
		makeUavAt(b + 0, particleCountBuf.Get(), 4, 4);
		makeUavAt(b + 1, particleBuf.Get(), kMaxParticles, sizeof(CpuParticle));
		makeUavAt(b + 2, clearMaskBuf.Get(), kGridX * kGridY, 4);
		makeUavAt(b + 3, freeIndicesBuf.Get(), 1 + kMaxParticles, 4);
	}
	// 領域 11+: 相転移カーネル（スロット 92-93。94-99 はダミー先埋め済み）
	{
		makeUavAt(92, particleCountBuf.Get(), 4, 4);
		makeUavAt(93, particleBuf.Get(), kMaxParticles, sizeof(CpuParticle));
	}
}

void PbmpmGpu::initSrvSlots()
{
	// スロット 88: 粒子 SRV / 89: スプラット点群 SRV / 90-91: 蓄積 RT SRV
	D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
	sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	sd.Buffer.NumElements = kMaxParticles;
	sd.Buffer.StructureByteStride = sizeof(CpuParticle);
	dev->CreateShaderResourceView(particleBuf.Get(), &sd, cpuAt(88));
	sd.Buffer.NumElements = kSplatPtMax;
	sd.Buffer.StructureByteStride = 16;
	dev->CreateShaderResourceView(splatPtBuf.Get(), &sd, cpuAt(89));
	D3D12_SHADER_RESOURCE_VIEW_DESC st = {};
	st.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
	st.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	st.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	st.Texture2D.MipLevels = 1;
	dev->CreateShaderResourceView(accumRT.Get(), &st, cpuAt(90));
	st.Format = DXGI_FORMAT_R16G16_FLOAT;
	dev->CreateShaderResourceView(accumRT2.Get(), &st, cpuAt(91));
}

Microsoft::WRL::ComPtr<ID3D12PipelineState> PbmpmGpu::makeGfxPso(
	std::string_view vsSrc, std::string_view psSrc, ID3D12RootSignature* rs,
	D3D12_PRIMITIVE_TOPOLOGY_TYPE topo, DXGI_FORMAT rtvFormat, bool additive,
	DXGI_FORMAT rtv2Format)
{
	ComPtr<ID3DBlob> vsb = compileSrc(std::string(vsSrc), "VSMain", "vs_5_0");
	ComPtr<ID3DBlob> psb = compileSrc(std::string(psSrc), "PSMain", "ps_5_0");
	if (!vsb || !psb) { return {}; }
	D3D12_GRAPHICS_PIPELINE_STATE_DESC pd = {};
	pd.pRootSignature = rs;
	pd.VS = {vsb->GetBufferPointer(), vsb->GetBufferSize()};
	pd.PS = {psb->GetBufferPointer(), psb->GetBufferSize()};
	pd.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
	pd.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
	pd.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
	if (additive)
	{
		// IndependentBlendEnable=FALSE → RT[0] の設定が全 RT に適用される
		auto& bt = pd.BlendState.RenderTarget[0];
		bt.BlendEnable = TRUE;
		bt.SrcBlend = D3D12_BLEND_ONE; bt.DestBlend = D3D12_BLEND_ONE;
		bt.BlendOp = D3D12_BLEND_OP_ADD;
		bt.SrcBlendAlpha = D3D12_BLEND_ONE; bt.DestBlendAlpha = D3D12_BLEND_ONE;
		bt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
	}
	pd.DepthStencilState.DepthEnable = FALSE;
	pd.SampleMask = UINT_MAX;
	pd.PrimitiveTopologyType = topo;
	pd.NumRenderTargets = (rtv2Format != DXGI_FORMAT_UNKNOWN) ? 2 : 1;
	pd.RTVFormats[0] = rtvFormat;
	if (rtv2Format != DXGI_FORMAT_UNKNOWN)
	{
		pd.BlendState.RenderTarget[1] = pd.BlendState.RenderTarget[0];
		pd.RTVFormats[1] = rtv2Format;
	}
	pd.SampleDesc.Count = 1;
	ComPtr<ID3D12PipelineState> pso;
	dev->CreateGraphicsPipelineState(&pd, IID_PPV_ARGS(pso.GetAddressOf()));
	return pso;
}

bool PbmpmGpu::createGfxPipelines()
{
	// 描画ルートシグネチャ（SRV テーブル t0-t1 + 32bit 定数）
	{
		D3D12_DESCRIPTOR_RANGE range = {};
		range.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		range.NumDescriptors = 2; // t0 + t1（合成パスで acc/macc の 2 枚を読む）
		D3D12_ROOT_PARAMETER rp[2] = {};
		rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		rp[0].DescriptorTable.NumDescriptorRanges = 1;
		rp[0].DescriptorTable.pDescriptorRanges = &range;
		rp[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL; // VS スプラット & PS 合成の両用
		rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		rp[1].Constants.Num32BitValues = 12; // PS_COMP は 9 個目以降も使う（worldW 等）
		rp[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
		D3D12_ROOT_SIGNATURE_DESC rsd = {};
		rsd.NumParameters = 2;
		rsd.pParameters = rp;
		ComPtr<ID3DBlob> sig, err;
		D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, sig.GetAddressOf(), err.GetAddressOf());
		dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(gfxRoot.GetAddressOf()));
	}
	dbglog("init: compute PSOs ok\n");
	psoSplatP =
		makeGfxPso(VS_SPLAT, PS_SPLAT, gfxRoot.Get(), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
		           DXGI_FORMAT_R16G16B16A16_FLOAT, true, DXGI_FORMAT_R16G16_FLOAT);
	psoSplatPt =
		makeGfxPso(VS_SPLAT_PT, PS_SPLAT, gfxRoot.Get(), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE,
		           DXGI_FORMAT_R16G16B16A16_FLOAT, true, DXGI_FORMAT_R16G16_FLOAT);
	psoComp =
		makeGfxPso(VS_COMP, PS_COMP, gfxRoot.Get(), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
	psoGrain =
		makeGfxPso(VS_GRAIN, PS_GRAIN, gfxRoot.Get(), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
	psoGrainPt =
		makeGfxPso(VS_SPLAT_PT, PS_GRAIN_PT, gfxRoot.Get(), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
	// 矩形（ゴーストピース等）用ルートシグネチャ（32bit 定数のみ）
	{
		D3D12_ROOT_PARAMETER rp = {};
		rp.ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
		rp.Constants.Num32BitValues = 8; // rect + color
		D3D12_ROOT_SIGNATURE_DESC rsd = {};
		rsd.NumParameters = 1;
		rsd.pParameters = &rp;
		ComPtr<ID3DBlob> sig, err;
		D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, sig.GetAddressOf(), err.GetAddressOf());
		dev->CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), IID_PPV_ARGS(ballRoot.GetAddressOf()));
	}
	psoBall =
		makeGfxPso(VS_BALL, PS_BALL, ballRoot.Get(), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
	psoFill =
		makeGfxPso(VS_BALL, PS_FILL, ballRoot.Get(), D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE);
	if (!psoBall || !psoSplatP || !psoSplatPt || !psoComp ||
	    !psoGrain || !psoGrainPt || !psoFill)
	{
		std::printf("fluidtetris: gfx PSO creation failed\n");
		return false;
	}
	return true;
}

// 初期化コマンド（全バッファゼロ + particleCount 設定）を提出して完了待ち
void PbmpmGpu::submitInitCommands()
{
	alloc->Reset();
	cmd->Reset(alloc.Get(), nullptr);
	recordResetCore(true);
	cmd->Close();
	ID3D12CommandList* lists[] = {cmd.Get()};
	queue->ExecuteCommandLists(1, lists);
	sync();
	decayAll();
	dbglog("init: buffers zeroed\n");
}
} // namespace ft
