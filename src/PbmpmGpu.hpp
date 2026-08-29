#pragma once
// fluidtetris: PB-MPM の DX12 資源一式（バッファ/PSO/ディスクリプタ/フェンス）。
// main() から GPU セットアップを分離する集約 struct（実装は PbmpmGpuInit.cpp）。
// デバイス/キューはエンジン Dx12Device と共有し、それ以外の資源を所有する。

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <d3d12.h>
#include <wrl/client.h>

#include "SimTypes.hpp"

namespace ft
{
// 格子バッファのバイト数（<=gridSize 参照分の余白込み）
constexpr UINT64 kGridBytes = 4ull * 4 * (kGridX + 2) * (kGridY + 2);
// スクショ readback の行ピッチ（256B アライン）
constexpr UINT kShotRowPitch = (kW * 4 + 255) & ~255u;

struct GameState;

struct PbmpmGpu
{
	template <typename T>
	using ComPtr = Microsoft::WRL::ComPtr<T>;

	// ── デバイス/キュー（エンジン Dx12Device と共有）──
	ComPtr<ID3D12Device> dev;
	ComPtr<ID3D12CommandQueue> queue;

	// ── コマンドリスト + フェンス（cmd=シミュ/描画、cmd2=スクショ+PRESENT 遷移）──
	ComPtr<ID3D12CommandAllocator> alloc, alloc2;
	ComPtr<ID3D12GraphicsCommandList> cmd, cmd2;
	ComPtr<ID3D12Fence> fence;
	HANDLE fenceEvent = nullptr;
	std::uint64_t fenceValue = 0;

	// ── シミュレーションバッファ ──
	ComPtr<ID3D12Resource> particleBuf, particleCountBuf, freeIndicesBuf;
	ComPtr<ID3D12Resource> grids[3];
	ComPtr<ID3D12Resource> bukkitCountBuf, bukkitCountBuf2, threadDataBuf, particleDataBuf;
	ComPtr<ID3D12Resource> bukkitDispatchBuf, allocatorBuf, indexStartBuf;
	ComPtr<ID3D12Resource> simDispatchBuf, renderArgsBuf, shapesBuf, dummyBuf;
	ComPtr<ID3D12Resource> clearMaskBuf;

	// ── アップロード（mapped pointer は init 後ずっと有効）──
	ComPtr<ID3D12Resource> zerosUp, blankDispatchUp, initCountUp;
	ComPtr<ID3D12Resource> shapesUp;
	SimShape* shapesPtr = nullptr;
	ComPtr<ID3D12Resource> pieceUp; // ピース粒子化（着地時に particleBuf へ追記）
	CpuParticle* piecePtr = nullptr;
	ComPtr<ID3D12Resource> countUp;
	std::uint32_t* countUpPtr = nullptr;
	ComPtr<ID3D12Resource> clearMaskUp; // 消去マスク
	std::uint32_t* clearMaskPtr = nullptr;
	ComPtr<ID3D12Resource> partUp; // コンパクション用の全粒子書き戻し
	CpuParticle* partUpPtr = nullptr;
	ComPtr<ID3D12Resource> splatPtBuf; // スプラット点群（float4: xy=セル z=材質 4=発光）
	float* splatPtPtr = nullptr;
	ComPtr<ID3D12Resource> cbBuf; // SimConstants リング（iteration + emission + 相転移）
	SimConstants* cbPtr = nullptr;

	// ── readback ──
	ComPtr<ID3D12Resource> countRB, diagRB, gridRB, partRB;

	// ── メタボール蓄積 RT（RT0: RGBA16F 色+密度 / RT1: RG16F 水・ゼリー密度）──
	ComPtr<ID3D12Resource> accumRT, accumRT2;
	ComPtr<ID3D12DescriptorHeap> rtvHeap;
	UINT rtvInc = 0;
	bool accumIsSrv = false; // 蓄積 RT の状態追跡（テクスチャはディケイしない）

	// ── コンピュート（root sig + PSO 群 + 間接ディスパッチ署名）──
	ComPtr<ID3D12RootSignature> csRoot;
	ComPtr<ID3D12PipelineState> psoG2p2g, psoEmit, psoSetInd, psoCount;
	ComPtr<ID3D12PipelineState> psoAllocate, psoInsert, psoClear, psoTransform;
	ComPtr<ID3D12CommandSignature> dispatchSig;

	// ── ディスクリプタヒープ（8 スロット × 領域）──
	ComPtr<ID3D12DescriptorHeap> heap;
	UINT inc = 0;

	// ── 描画パイプライン ──
	ComPtr<ID3D12RootSignature> gfxRoot, ballRoot;
	ComPtr<ID3D12PipelineState> psoSplatP, psoSplatPt, psoComp, psoGrain, psoGrainPt;
	ComPtr<ID3D12PipelineState> psoBall, psoFill;

	// バッファ状態トラッカ: COMMON 生成 → 初回アクセスで暗黙プロモート →
	// ExecuteCommandLists 完了で COMMON にディケイ。CPU 側で正確に追跡する
	// （before 状態を仮定したバリアはデバッグレイヤで Close 失敗 → デバイスロスト。実測）。
	std::vector<std::pair<ID3D12Resource*, D3D12_RESOURCE_STATES>> trackedStates;

	// ── フレーム進行状態 ──
	std::uint32_t simFrame = 0; // 起動からの GPU フレーム番号（デバッグログ用）
	int gridRingIdx = 0;        // 次の g2p2g の src（凍結中は回さない）

	// トレーラー収録: 非空なら savePresentShot が <dir>/f_%05d.png へ全フレーム連番保存
	std::string captureDir;

	~PbmpmGpu();

	// 全資源の生成 + 初期ゼロ転送。失敗時 false（PSO コンパイル失敗等）
	bool init(ID3D12Device* device, ID3D12CommandQueue* cmdQueue);

	// ── 同期/バリアヘルパ ──
	void sync(); // fence で GPU 完了待ち
	void barrier(ID3D12Resource* r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to);
	void uavBarrier();
	void to(ID3D12Resource* r, D3D12_RESOURCE_STATES st); // 追跡付き状態遷移
	void decayAll(); // 提出完了後に全バッファ COMMON へ
	void zeroBuffer(ID3D12Resource* r, UINT64 bytes);
	D3D12_CPU_DESCRIPTOR_HANDLE cpuAt(UINT i);
	D3D12_GPU_DESCRIPTOR_HANDLE gpuAt(UINT i);

	// シミュバッファのゼロ手順 + 粒子数初期化（init とリセット R で共有。
	// cmd が open であること。withIndirectArgs = simDispatch/renderArgs も含める）
	void recordResetCore(bool withIndirectArgs);

	// SimConstants リング充填（iteration ごと + emission 用 + 相転移用スロット）
	void fillSimConstants(float mx, float my, float mvx, float mvy, const GameState& gs);

	// ── 毎フレームのコマンド記録（実装は PbmpmGpuRecord.cpp。呼び順は main 参照）──
	void beginFrame(); // cmd open + ディスクリプタヒープ + shapes 転送
	void recordPieceAppend(int lastCount, std::uint32_t pendingSpawn);
	void recordClearKernel();     // 消去マスク転送 → 消去カーネル
	void recordTransformKernel(); // 相転移: from 材質 → to 材質
	void recordCompaction(std::uint32_t compactCount);
	void recordSim(bool skipG2p2g, bool simFrozen); // iterations × g2p2g（間接）
	void recordEmitAndIndirect(bool skipEmit);      // doEmission + setIndirectArgs
	void recordBukkitize(bool skipBukkit);
	void recordReadbacks(int lastCount); // 粒子数/診断/格子/粒子の readback
	void recordSplatAccum(int lastCount, std::uint32_t splatPtCount, float timeF,
	                      float worldYaruki); // 描画パス1: スプラット蓄積（メタボール）
	// 描画パス2: しきい値合成 → バックバッファ。dangerF は積み上がりの警告 (0-1)
	void recordComposite(ID3D12Resource* bb, D3D12_CPU_DESCRIPTOR_HANDLE rtv, float flash,
	                     float shX, float shY, float timeF, bool isResult,
	                     float worldYaruki, float dangerF);
	// クリアのみ（CEF 初回ペイント前にフィールドを見せない起動フラッシュ対策用）
	void recordClearBackbuffer(ID3D12Resource* bb, D3D12_CPU_DESCRIPTOR_HANDLE rtv);
	void recordGrainPass(int lastCount, std::uint32_t splatPtCount, float timeF); // 砂の粒
	void recordGhostPiece(const GameState& gs); // ゴーストピース（凍結相のみ）
	bool submitFrame(); // close + 提出 + 完了待ち。false = デバイスロスト（要終了）
	// 後段リスト: スクショ採取（HUD 込み）+ PRESENT への遷移。shot 時のみ readback を返す
	ComPtr<ID3D12Resource> recordPresentList(ID3D12Resource* bb, bool shot);
	// 診断 readback の定期ダンプ（kDebugLog 時のみ。120 フレームごと）
	void dumpDiag(int totalFrames);
	// スクショ readback を PNG 保存（evidence/fluidtetris/shot_%02d.png）
	void savePresentShot(ID3D12Resource* shotBuf, int shotIdx, int totalFrames);

private:
	void dbg(const char* s); // 初期数フレームだけのデバッグログ
	ComPtr<ID3D12PipelineState> makeCsPso(std::string_view body);
	ComPtr<ID3D12PipelineState> makeGfxPso(std::string_view vsSrc, std::string_view psSrc,
	                                       ID3D12RootSignature* rs,
	                                       D3D12_PRIMITIVE_TOPOLOGY_TYPE topo,
	                                       DXGI_FORMAT rtvFormat = DXGI_FORMAT_R8G8B8A8_UNORM,
	                                       bool additive = false,
	                                       DXGI_FORMAT rtv2Format = DXGI_FORMAT_UNKNOWN);
	void makeUavAt(UINT slot, ID3D12Resource* r, UINT num, UINT stride);
	void createCommandObjects();
	void createSimBuffers();
	void createTransferBuffers();
	void mapUploadPointers();
	void createRenderTargets();
	bool createComputePipelines();
	void initDescriptorsBase();
	void initSimDescriptorTables();
	void initKernelDescriptorTables();
	void initSrvSlots();
	bool createGfxPipelines();
	void submitInitCommands();
};
} // namespace ft
