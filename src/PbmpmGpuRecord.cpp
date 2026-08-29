// fluidtetris の毎フレームコマンド記録の実装。宣言は PbmpmGpu.hpp。
#include "PbmpmGpu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <vector>

#include <mitiru/render/SaveScreenshotPng.hpp>

#include "Debug.hpp"
#include "GameState.hpp"
#include "SimSetup.hpp"
#include "Tetromino.hpp"

namespace ft
{
void PbmpmGpu::dbg(const char* s)
{
	if (simFrame <= 2) { dbglog("  f%u %s\n", simFrame, s); }
}

// SimConstants リングの充填はバックエンド非依存の SimSetup が担う
void PbmpmGpu::fillSimConstants(float mx, float my, float mvx, float mvy,
                                const GameState& gs)
{
	fillSimConstantsRing(cbPtr, gs, simFrame, mx, my, mvx, mvy);
}

void PbmpmGpu::beginFrame()
{
	dbg("record start");
	alloc->Reset();
	cmd->Reset(alloc.Get(), nullptr);
	ID3D12DescriptorHeap* heaps[] = {heap.Get()};
	cmd->SetDescriptorHeaps(1, heaps);
	to(shapesBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(shapesBuf.Get(), 0, shapesUp.Get(), 0, sizeof(SimShape) * 64);
	to(shapesBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
}

// particleBuf の末尾へ着地ピースの粒子を追記する
void PbmpmGpu::recordPieceAppend(int lastCount, std::uint32_t pendingSpawn)
{
	to(particleBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(particleBuf.Get(),
		static_cast<UINT64>(lastCount) * sizeof(CpuParticle),
		pieceUp.Get(), 0,
		static_cast<UINT64>(pendingSpawn) * sizeof(CpuParticle));
	to(particleCountBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(particleCountBuf.Get(), 0, countUp.Get(), 0, 4);
}

void PbmpmGpu::recordClearKernel()
{
	to(clearMaskBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(clearMaskBuf.Get(), 0, clearMaskUp.Get(), 0,
	                      4ull * kGridX * kGridY);
	to(clearMaskBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(particleBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(particleCountBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(freeIndicesBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	cmd->SetComputeRootSignature(csRoot.Get());
	cmd->SetPipelineState(psoClear.Get());
	cmd->SetComputeRootConstantBufferView(0, cbBuf->GetGPUVirtualAddress() + kMaxIterations * sizeof(SimConstants));
	cmd->SetComputeRootDescriptorTable(1, gpuAt(10 * 8));
	cmd->Dispatch((kMaxParticles + kParticleDispatchSize - 1) / kParticleDispatchSize, 1, 1);
	uavBarrier();
}

// cbuffer の最終スロットを使い、y < yMax の領域で from 材質を to 材質へ変換する
void PbmpmGpu::recordTransformKernel()
{
	to(particleBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(particleCountBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	cmd->SetComputeRootSignature(csRoot.Get());
	cmd->SetPipelineState(psoTransform.Get());
	cmd->SetComputeRootConstantBufferView(0,
		cbBuf->GetGPUVirtualAddress() + (kMaxIterations + 1) * sizeof(SimConstants));
	cmd->SetComputeRootDescriptorTable(1, gpuAt(92));
	cmd->Dispatch((kMaxParticles + kParticleDispatchSize - 1) / kParticleDispatchSize, 1, 1);
	uavBarrier();
}

// 有効粒子を詰め直し、free list をリセットする
void PbmpmGpu::recordCompaction(std::uint32_t compactCount)
{
	to(particleBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(particleBuf.Get(), 0, partUp.Get(),
		0, static_cast<UINT64>(compactCount) * sizeof(CpuParticle));
	to(particleCountBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(particleCountBuf.Get(), 0, countUp.Get(), 0, 4);
	to(freeIndicesBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(freeIndicesBuf.Get(), 0, zerosUp.Get(), 0, 4);
}

// g2p2g を iterations 回、間接実行する
void PbmpmGpu::recordSim(bool skipG2p2g, bool simFrozen)
{
	cmd->SetComputeRootSignature(csRoot.Get());
	to(bukkitDispatchBuf.Get(), D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
	to(particleBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(grids[0].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(grids[1].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(grids[2].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(threadDataBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(particleDataBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(freeIndicesBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	for (std::uint32_t it = 0; it < kMaxIterations; ++it) // iterationCount=8（cbuffer と一致させる）
	{
		if (!skipG2p2g && !simFrozen) // 凍結中は時間停止（鉄のガチガチ）
		{
			cmd->SetPipelineState(psoG2p2g.Get());
			cmd->SetComputeRootConstantBufferView(0, cbBuf->GetGPUVirtualAddress() + it * sizeof(SimConstants));
			cmd->SetComputeRootDescriptorTable(1, gpuAt(gridRingIdx * 8));
			cmd->ExecuteIndirect(dispatchSig.Get(), 1, bukkitDispatchBuf.Get(), 0, nullptr, 0);
			uavBarrier();
		}
		// 凍結中は最後に有効だった格子を読むため、リングを進めない
		if (!simFrozen) { gridRingIdx = (gridRingIdx + 1) % 3; }
	}
	dbg("g2p2g recorded");
}

// doEmission は現在の src リングを格子として使う
void PbmpmGpu::recordEmitAndIndirect(bool skipEmit)
{
	if (!skipEmit)
	{
		to(particleCountBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		cmd->SetPipelineState(psoEmit.Get());
		cmd->SetComputeRootConstantBufferView(0, cbBuf->GetGPUVirtualAddress() + kMaxIterations * sizeof(SimConstants));
		cmd->SetComputeRootDescriptorTable(1, gpuAt((3 + gridRingIdx) * 8));
		cmd->Dispatch((kGridX + kGridDispatchSize - 1) / kGridDispatchSize,
		              (kGridY + kGridDispatchSize - 1) / kGridDispatchSize, 1);
		uavBarrier();
	}
	to(particleCountBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(simDispatchBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(renderArgsBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	cmd->SetPipelineState(psoSetInd.Get());
	cmd->SetComputeRootConstantBufferView(0, cbBuf->GetGPUVirtualAddress() + kMaxIterations * sizeof(SimConstants));
	cmd->SetComputeRootDescriptorTable(1, gpuAt(6 * 8));
	cmd->Dispatch(1, 1, 1);
	uavBarrier();
}

// bukkitize はカウント、割り当て、挿入の順に行う
void PbmpmGpu::recordBukkitize(bool skipBukkit)
{
	if (skipBukkit) { return; }
	zeroBuffer(bukkitCountBuf.Get(), 4ull * kBukkitCount);
	zeroBuffer(bukkitCountBuf2.Get(), 4ull * kBukkitCount);
	zeroBuffer(threadDataBuf.Get(), 16ull * 10 * kBukkitCount);
	zeroBuffer(particleDataBuf.Get(), 4ull * kMaxParticles);
	zeroBuffer(allocatorBuf.Get(), 16);
	to(bukkitDispatchBuf.Get(), D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->CopyBufferRegion(bukkitDispatchBuf.Get(), 0, blankDispatchUp.Get(), 0, 16);
	to(bukkitDispatchBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);

	to(simDispatchBuf.Get(), D3D12_RESOURCE_STATE_INDIRECT_ARGUMENT);
	to(indexStartBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	to(allocatorBuf.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	cmd->SetPipelineState(psoCount.Get());
	cmd->SetComputeRootDescriptorTable(1, gpuAt(7 * 8));
	cmd->ExecuteIndirect(dispatchSig.Get(), 1, simDispatchBuf.Get(), 0, nullptr, 0);
	uavBarrier();
	cmd->SetPipelineState(psoAllocate.Get());
	cmd->SetComputeRootDescriptorTable(1, gpuAt(8 * 8));
	cmd->Dispatch((kBukkitCountX + kGridDispatchSize - 1) / kGridDispatchSize,
	              (kBukkitCountY + kGridDispatchSize - 1) / kGridDispatchSize, 1);
	uavBarrier();
	cmd->SetPipelineState(psoInsert.Get());
	cmd->SetComputeRootDescriptorTable(1, gpuAt(9 * 8));
	cmd->ExecuteIndirect(dispatchSig.Get(), 1, simDispatchBuf.Get(), 0, nullptr, 0);
	uavBarrier();
}

// 格子は占有判定、粒子は消去判定に使う
void PbmpmGpu::recordReadbacks(int lastCount)
{
	to(particleCountBuf.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE);
	cmd->CopyBufferRegion(countRB.Get(), 0, particleCountBuf.Get(), 0, 16);
	to(bukkitDispatchBuf.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE);
	cmd->CopyBufferRegion(diagRB.Get(), 0, bukkitDispatchBuf.Get(), 0, 16);
	to(simDispatchBuf.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE);
	cmd->CopyBufferRegion(diagRB.Get(), 16, simDispatchBuf.Get(), 0, 16);
	to(threadDataBuf.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE);
	cmd->CopyBufferRegion(diagRB.Get(), 32, threadDataBuf.Get(), 0, 32);
	to(particleBuf.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE);
	cmd->CopyBufferRegion(diagRB.Get(), 64, particleBuf.Get(), 0, 160);
	// 格子の readback は着地、移動、ゲームオーバーの判定に使う
	to(grids[gridRingIdx].Get(), D3D12_RESOURCE_STATE_COPY_SOURCE);
	cmd->CopyResource(gridRB.Get(), grids[gridRingIdx].Get());
	// フレーム時間の変動を抑えるため、消去判定に必要な使用中の範囲だけを readback する
	const std::uint32_t copyCount = std::min<std::uint32_t>(
		static_cast<std::uint32_t>(std::max(lastCount, 0)) + kPieceMaxParticles,
		kMaxParticles);
	to(particleBuf.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE);
	cmd->CopyBufferRegion(partRB.Get(), 0, particleBuf.Get(), 0,
	                      static_cast<UINT64>(copyCount) * sizeof(CpuParticle));
}

// メタボールのスプラットを色と密度、水とゼリーの密度の MRT に蓄積する
void PbmpmGpu::recordSplatAccum(int lastCount, std::uint32_t splatPtCount, float timeF,
                                float worldYaruki)
{
	to(particleBuf.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	if (accumIsSrv)
	{
		barrier(accumRT.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
		        D3D12_RESOURCE_STATE_RENDER_TARGET);
		barrier(accumRT2.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
		        D3D12_RESOURCE_STATE_RENDER_TARGET);
	}
	D3D12_CPU_DESCRIPTOR_HANDLE accRtvs[2] = {rtvHeap->GetCPUDescriptorHandleForHeapStart(),
	                                          rtvHeap->GetCPUDescriptorHandleForHeapStart()};
	accRtvs[1].ptr += rtvInc;
	const float zero4[4] = {0, 0, 0, 0};
	cmd->OMSetRenderTargets(2, accRtvs, FALSE, nullptr);
	cmd->ClearRenderTargetView(accRtvs[0], zero4, 0, nullptr);
	cmd->ClearRenderTargetView(accRtvs[1], zero4, 0, nullptr);
	D3D12_VIEWPORT vp = {0, 0, (float)kFieldW, (float)kFieldH, 0, 1};
	D3D12_RECT sc = {0, 0, kFieldW, kFieldH};
	cmd->RSSetViewports(1, &vp);
	cmd->RSSetScissorRects(1, &sc);
	cmd->SetGraphicsRootSignature(gfxRoot.Get());
	// 水、ゼリー、粘性体は面、砂は粒として描く
	const float splatMask = 11.0f;
	cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	if (lastCount > 0)
	{
		const float rc[8] = {(float)kGridX, (float)kGridY, 1.45f, splatMask,
		                     timeF, worldYaruki, 0, 0};
		cmd->SetGraphicsRoot32BitConstants(1, 8, rc, 0);
		cmd->SetPipelineState(psoSplatP.Get());
		cmd->SetGraphicsRootDescriptorTable(0, gpuAt(88));
		cmd->DrawInstanced(4, static_cast<UINT>(lastCount), 0, 0);
	}
	if (splatPtCount > 0)
	{
		// bit 16 は発光を表す
		const float rc2[8] = {(float)kGridX, (float)kGridY, 1.45f, splatMask + 16.0f,
		                      timeF, worldYaruki, 0, 0};
		cmd->SetGraphicsRoot32BitConstants(1, 8, rc2, 0);
		cmd->SetPipelineState(psoSplatPt.Get());
		cmd->SetGraphicsRootDescriptorTable(0, gpuAt(89));
		cmd->DrawInstanced(4, splatPtCount, 0, 0);
	}
	barrier(accumRT.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
	        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	barrier(accumRT2.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET,
	        D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
	accumIsSrv = true;
}

// しきい値合成でバックバッファへ描画する。flash と揺れは呼び出し側で乱数を消費して渡す
void PbmpmGpu::recordComposite(ID3D12Resource* bb, D3D12_CPU_DESCRIPTOR_HANDLE rtv,
                               float flash, float shX, float shY, float timeF,
                               bool isResult, float worldYaruki, float dangerF)
{
	barrier(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
	const float bg[4] = {0.949f, 0.949f, 0.945f, 1.0f}; // パネル側の地色
	cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
	cmd->ClearRenderTargetView(rtv, bg, 0, nullptr);
	// フィールド領域へ合成、粒、ゴーストを描く。UI は CEF の HTML が描く
	D3D12_VIEWPORT vpField = {(float)kFieldOffX, (float)kFieldOffY,
	                          (float)kFieldW, (float)kFieldH, 0, 1};
	D3D12_RECT scField = {kFieldOffX, kFieldOffY,
	                      kFieldOffX + kFieldW, kFieldOffY + kFieldH};
	cmd->RSSetViewports(1, &vpField);
	cmd->RSSetScissorRects(1, &scField);
	cmd->SetPipelineState(psoComp.Get());
	cmd->SetGraphicsRootSignature(gfxRoot.Get());
	cmd->SetGraphicsRootDescriptorTable(0, gpuAt(90)); // t0=acc t1=macc
	const float cc[12] = {flash * 0.9f, shX, shY, timeF,
	                      kGameOverY, (float)kGridX, (float)kGridY,
	                      isResult ? 1.0f : 0.0f,
	                      worldYaruki, (float)kFieldOffX, (float)kFieldOffY, dangerF};
	cmd->SetGraphicsRoot32BitConstants(1, 12, cc, 0);
	cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	cmd->DrawInstanced(3, 1, 0, 0);
}

// CEF の初回描画前に素のフィールドが露出しないよう、バックバッファだけをクリアする
void PbmpmGpu::recordClearBackbuffer(ID3D12Resource* bb, D3D12_CPU_DESCRIPTOR_HANDLE rtv)
{
	barrier(bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
	const float bg[4] = {0.949f, 0.949f, 0.945f, 1.0f}; // パネル側の地色
	cmd->OMSetRenderTargets(1, &rtv, FALSE, nullptr);
	cmd->ClearRenderTargetView(rtv, bg, 0, nullptr);
}

// 砂と落下中の砂ピースは同じ粒表現で描く
void PbmpmGpu::recordGrainPass(int lastCount, std::uint32_t splatPtCount, float timeF)
{
	const float gmask = 4.0f; // 砂のみ
	cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	if (lastCount > 0)
	{
		const float rg[8] = {(float)kGridX, (float)kGridY, 0.30f, gmask, timeF, 0, 0, 0};
		cmd->SetGraphicsRoot32BitConstants(1, 8, rg, 0);
		cmd->SetPipelineState(psoGrain.Get());
		cmd->SetGraphicsRootDescriptorTable(0, gpuAt(88));
		cmd->DrawInstanced(4, static_cast<UINT>(lastCount), 0, 0);
	}
	if (splatPtCount > 0)
	{
		const float rg2[8] = {(float)kGridX, (float)kGridY, 0.30f, gmask, timeF, 0, 0, 0};
		cmd->SetGraphicsRoot32BitConstants(1, 8, rg2, 0);
		cmd->SetPipelineState(psoGrainPt.Get());
		cmd->SetGraphicsRootDescriptorTable(0, gpuAt(89));
		cmd->DrawInstanced(4, splatPtCount, 0, 0);
	}
}

// ミノ種別を 4 で割った余りに対応するキャンディパレット。シェーダの pieceColor と同じ配色
static const float kPalette[4][3] = {
	{0.38f, 0.84f, 0.98f}, {1.00f, 0.84f, 0.40f},
	{1.00f, 0.52f, 0.68f}, {0.50f, 0.92f, 0.58f},
};

// ゴーストピースは凍結中だけ描く。落下ピースとの縦間隔が自身の高さ未満なら非表示にする
void PbmpmGpu::recordGhostPiece(const GameState& gs)
{
	cmd->SetGraphicsRootSignature(ballRoot.Get());
	cmd->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	// 静的ブロックと落下ピースは質感を揃えるため、スプラットを経由してトゥーン合成する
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
	if (gs.ghostY > std::floor(gs.pieceY) - extent) { return; } // 重なり始め = 非表示
	// 暗い塗りとピース色の輪郭線で半透明のシルエットを描く
	const float* pc = kPalette[gs.pieceType % 4];
	for (int pass = 0; pass < 2; ++pass)
	{
		cmd->SetPipelineState(pass == 0 ? psoFill.Get() : psoBall.Get());
		for (int i = 0; i < 4; ++i)
		{
			const float cx2 =
				(kFieldX0 + (gs.pieceCol + gbx[i]) * kBlock + kBlock * 0.5f) /
				kGridX * 2 - 1;
			const float cy2 =
				(gs.ghostY - gby[i] * kBlock - kBlock * 0.5f) / kGridY * 2 - 1;
			// 明るい盤面で見分けられるよう、ピース色の淡い半透明塗りと同色の輪郭を使う
			const float mul = (pass == 0) ? 0.30f : 0.55f;
			const float base = (pass == 0) ? 0.62f : 0.0f;
			const float ga = (pass == 0) ? 0.42f : 1.0f;
			const float rc8[8] = {cx2, cy2,
			                      static_cast<float>(kBlock) / kGridX,
			                      static_cast<float>(kBlock) / kGridY,
			                      base + pc[0] * mul, base + pc[1] * mul,
			                      base + pc[2] * mul, ga};
			cmd->SetGraphicsRoot32BitConstants(0, 8, rc8, 0);
			cmd->DrawInstanced(4, 1, 0, 0);
		}
	}
}

// false はデバイスが取り外され、終了が必要なことを表す
bool PbmpmGpu::submitFrame()
{
	dbg("recorded all");
	cmd->Close();
	{
		ID3D12CommandList* lists[] = {cmd.Get()};
		queue->ExecuteCommandLists(1, lists);
		dbg("submitted");
		sync();
		decayAll();
		dbg("synced");
	}
	const HRESULT rr = dev->GetDeviceRemovedReason();
	ComPtr<ID3D12InfoQueue> iq;
	if (kDebugLog && SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(iq.GetAddressOf()))))
	{
		const UINT64 n = iq->GetNumStoredMessages();
		for (UINT64 i = 0; i < n; ++i)
		{
			SIZE_T len = 0;
			iq->GetMessage(i, nullptr, &len);
			std::vector<char> buf(len);
			auto* msg = reinterpret_cast<D3D12_MESSAGE*>(buf.data());
			if (SUCCEEDED(iq->GetMessage(i, msg, &len)) &&
			    msg->Severity <= D3D12_MESSAGE_SEVERITY_WARNING)
			{
				dbglog("D3D12[%d]: %s\n", static_cast<int>(msg->Severity),
				            msg->pDescription);
			}
		}
		iq->ClearStoredMessages();
	}
	if (rr != S_OK)
	{
		std::printf("DEVICE REMOVED: 0x%08lX (frame %u)\n",
		            static_cast<unsigned long>(rr), simFrame);
		return false;
	}
	return true;
}

// HUD を含むスクリーンショットを採取して PRESENT 状態へ遷移する。readback は shot が true の場合だけ返す
Microsoft::WRL::ComPtr<ID3D12Resource> PbmpmGpu::recordPresentList(ID3D12Resource* bb,
                                                                   bool shot)
{
	ComPtr<ID3D12Resource> shotBuf;
	alloc2->Reset();
	cmd2->Reset(alloc2.Get(), nullptr);
	D3D12_RESOURCE_BARRIER b = {};
	b.Transition.pResource = bb;
	b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	if (shot)
	{
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_READBACK;
		D3D12_RESOURCE_DESC rd = {};
		rd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
		rd.Width = static_cast<UINT64>(kShotRowPitch) * kH;
		rd.Height = 1; rd.DepthOrArraySize = 1; rd.MipLevels = 1;
		rd.SampleDesc.Count = 1; rd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &rd,
			D3D12_RESOURCE_STATE_COPY_DEST, nullptr,
			IID_PPV_ARGS(shotBuf.GetAddressOf()));
		b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
		b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
		cmd2->ResourceBarrier(1, &b);
		D3D12_TEXTURE_COPY_LOCATION src = {};
		src.pResource = bb;
		src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		D3D12_TEXTURE_COPY_LOCATION dst = {};
		dst.pResource = shotBuf.Get();
		dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		dst.PlacedFootprint.Footprint =
			{DXGI_FORMAT_R8G8B8A8_UNORM, kW, kH, 1, kShotRowPitch};
		cmd2->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		b.Transition.StateBefore = D3D12_RESOURCE_STATE_COPY_SOURCE;
		b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
		cmd2->ResourceBarrier(1, &b);
	}
	else
	{
		b.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
		b.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
		cmd2->ResourceBarrier(1, &b);
	}
	cmd2->Close();
	ID3D12CommandList* lists2[] = {cmd2.Get()};
	queue->ExecuteCommandLists(1, lists2);
	sync();
	return shotBuf;
}

void PbmpmGpu::dumpDiag(int totalFrames)
{
	if (!kDebugLog || (totalFrames % 120) != 2) { return; }
	void* mp = nullptr;
	diagRB->Map(0, nullptr, &mp);
	const auto* u = static_cast<const std::uint32_t*>(mp);
	const auto* f = static_cast<const float*>(mp);
	dbglog("diag: bukkitDisp=[%u,%u,%u] simDisp=[%u,%u,%u] td0={%u,%u,%u,%u} "
	            "p0 pos=(%.2f,%.2f) disp=(%.4f,%.4f) en=%.0f mass=%.3f\n",
	            u[0], u[1], u[2], u[4], u[5], u[6],
	            u[8], u[9], u[10], u[11],
	            f[16], f[17], f[18], f[19], f[16 + 14], f[16 + 9]);
	diagRB->Unmap(0, nullptr);
}

// readback の行ピッチを除いて、CEF の HUD を含む最終画像を PNG にする。
// captureDir が空でなければ、トレーラー収録用に <dir>/f_%05d.png へ連番保存する
void PbmpmGpu::savePresentShot(ID3D12Resource* shotBuf, int shotIdx, int totalFrames)
{
	const bool capture = !captureDir.empty();
	std::error_code ec;
	std::filesystem::create_directories(capture ? captureDir : "evidence/fluidtetris", ec);
	void* mapped = nullptr;
	shotBuf->Map(0, nullptr, &mapped);
	std::vector<std::uint8_t> px(static_cast<std::size_t>(kW) * kH * 4);
	for (int y = 0; y < kH; ++y)
	{
		std::memcpy(px.data() + static_cast<std::size_t>(y) * kW * 4,
		            static_cast<const std::uint8_t*>(mapped) + static_cast<std::size_t>(y) * kShotRowPitch,
		            static_cast<std::size_t>(kW) * 4);
	}
	shotBuf->Unmap(0, nullptr);
	for (std::size_t i = 0; i + 3 < px.size(); i += 4) { px[i + 3] = 255; }
	char path[256];
	if (capture)
	{
		// ffmpeg が欠番なく読めるよう、フレーム番号で連番保存する
		std::snprintf(path, sizeof(path), "%s/f_%05d.png", captureDir.c_str(), totalFrames);
		(void)mitiru::render::savePixelsToPng(px.data(), kW, kH, path);
		return; // 収録中は 1 行/フレームのログを出さない
	}
	std::snprintf(path, sizeof(path), "evidence/fluidtetris/shot_%02d.png", shotIdx);
	(void)mitiru::render::savePixelsToPng(px.data(), kW, kH, path);
	std::printf("fluidtetris shot: %s (frame %d)\n", path, totalFrames);
}
} // namespace ft
