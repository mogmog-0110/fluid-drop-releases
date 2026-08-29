// fluidtetris: デスクトップ版のホスト（宣言は DesktopHost.hpp）。
#include "DesktopHost.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>

#include <d3d12.h>
#include <wrl/client.h>

#include <mitiru/gfx/dx12/Dx12RenderTarget.hpp>

#include "ChiptuneAudio.hpp"
#include "Debug.hpp"
#include "HudBridge.hpp"
#include "InputCapture.hpp"
#include "PieceSpawn.hpp"
#include "Settings.hpp"
#include "SimTypes.hpp"

using Microsoft::WRL::ComPtr;

namespace ft
{
namespace
{
// 60fps の 1 フレーム。flip モデルの Present(1) は CPU を確実にはブロックしないので、
// 待ちは自前で持つ
constexpr auto kFramePeriod = std::chrono::microseconds(16667);

// exe の置き場。設定と HUD のパスをここから作る。求まらなければ空
std::string exeDir(const char* argv0)
{
	std::error_code ec;
	const auto p = std::filesystem::weakly_canonical(std::filesystem::path(argv0), ec);
	return ec ? std::string{} : p.parent_path().string();
}
} // namespace

DesktopHost::~DesktopHost()
{
	g_musicRun.store(false);
	if (m_music.joinable()) { m_music.join(); }
}

bool DesktopHost::openReplayFiles()
{
	if (m_opt.replayMode() && !m_player.open(m_opt.replayPath.c_str()))
	{
		std::printf("fluidtetris: replay open failed: %s (err=%d)\n",
		            m_opt.replayPath.c_str(), static_cast<int>(m_player.lastError()));
		return false;
	}
	if (m_opt.recording() && !m_recorder.open(m_opt.recordPath.c_str(), 0x12345u))
	{
		std::printf("fluidtetris: record open failed: %s\n", m_opt.recordPath.c_str());
		return false;
	}
	return true;
}

bool DesktopHost::createDeviceAndGpu()
{
	{
		ComPtr<ID3D12Debug> dbgIf; // デバッグレイヤ（調査用）
		if (SUCCEEDED(D3D12GetDebugInterface(IID_PPV_ARGS(dbgIf.GetAddressOf()))))
		{
			dbgIf->EnableDebugLayer();
		}
	}
	m_win = std::make_unique<mitiru::Win32Window>("FLUID DROP", kW, kH,
	                                              mitiru::DisplayMode::Windowed, false);
	// デバイスはエンジンの Dx12Device を使う（CEF の合成が getSwapChain() 経由で
	// backbuffer を参照するため）。最小化より先に作ること。最小化後だと
	// スワップチェーンが 0 サイズで生成されて画面が真っ黒になる
	m_dev = std::make_unique<mitiru::gfx::Dx12Device>(m_win.get());
	if (m_opt.replayMode() || m_opt.minimized)
	{
		// 最小化起動: OS が直前のウィンドウへフォーカスを返すので、自動テストが
		// ユーザの操作を妨げない（描画とスクショは続く）
		ShowWindow(m_win->getHandle(), SW_MINIMIZE);
	}
	m_swap = m_dev->getSwapChain();
	m_swap->setVSync(true);
	if (!m_gpu.init(m_dev->nativeDevice(), m_dev->commandQueue())) { return false; }
	if (!m_opt.capturePath.empty()) { m_gpu.captureDir = m_opt.capturePath; }
	return true;
}

void DesktopHost::loadPersistedState(const std::string& dir)
{
	const std::string bestPath = dir.empty() ? "fluidtetris_best.txt"
	                                         : dir + "/fluidtetris_best.txt";
	const std::string optPath = dir.empty() ? "fluidtetris_opt.txt"
	                                        : dir + "/fluidtetris_opt.txt";
	m_gs.bestScore = loadBestScore(bestPath);
	loadOptions(optPath, m_gs.optBgm, m_gs.optSe, m_gs.optShake, m_gs.aiDifficulty);
	g_bgmVol.store(m_gs.optBgm);
	g_seVol.store(m_gs.optSe);
	m_gs.protoMode = m_opt.proto;
	m_gs.protoFill = m_opt.protoFill;
	m_gs.protoSoft = m_opt.protoSoft;
	// リプレイと録画はゲームプレイの検証用なので、タイトルを飛ばして本編から。
	// ただし --tutorial は Title から入らないと injectStartFlags が効かない
	m_gs.gstate = ((m_opt.replayMode() || m_opt.recording()) && !m_opt.start.tutorial)
		? GState::Playing : GState::Title;
	rollNext(m_gs);
	spawnPiece(m_gs);
	m_cfg = StepConfig{m_opt.start, m_opt.demo, m_opt.replayMode(), bestPath, optPath};
}

bool DesktopHost::init(const char* argv0)
{
	if (!openReplayFiles()) { return false; }
	if (!createDeviceAndGpu()) { return false; }
	m_music = std::thread(musicThread); // BGM（やる気連動）。デストラクタで join

	// HTML/CSS の HUD。失敗してもゲームは続ける（HUD が出ないだけ）。
	// assets/hud.html は POST_BUILD で exe の隣へコピーされている
	const std::string dir = exeDir(argv0);
	if (!dir.empty())
	{
		std::string fwd = dir;
		std::replace(fwd.begin(), fwd.end(), '\\', '/');
		m_cefOk = m_cef.initialize(*m_dev, dir, dir + "/cef.log", kW, kH,
		                           "file:///" + fwd + "/assets/hud.html");
	}
	dbglog("fluidtetris: CEF HUD %s\n", m_cefOk ? "ok" : "disabled");
	m_cefPainted = !m_cefOk; // 初回ペイントまで素のフィールドを見せない

	loadPersistedState(dir);
	m_audioTrace.begin(m_opt.audioTracePath);
	m_fpsClock = std::chrono::steady_clock::now();
	m_frameClock = m_fpsClock;
	return true;
}

// 入力を 1 フレーム分そろえる。再生中は実キーボードとマウスを完全に無視する
// （フォーカスも奪わない）。録画中は状態の要約も残し、あとで Player::diffState が
// 回帰を見つけられるようにする。false = 再生の終端
bool DesktopHost::acquireInput(mitiru::module::InputSnapshot& snap)
{
	if (m_opt.replayMode())
	{
		std::uint32_t rIdx = 0;
		return m_player.readNext(snap, rIdx);
	}
	captureInput(m_gs, m_win->getHandle(), snap);
	if (m_opt.recording())
	{
		struct StateBlob
		{
			std::int64_t score;
			std::int32_t pieces, particles, yaruki, stackTop, state;
		} blob = {m_gs.score, m_gs.piecesPlaced, m_gs.lastCount, m_gs.avgYaruki,
		          m_gs.stackTop, m_gs.gstate == GState::Result ? 1 : 0};
		m_recorder.record(static_cast<std::uint32_t>(m_gs.totalFrames), snap,
		                  &blob, sizeof(blob));
	}
	return true;
}

// 格子は毎フレーム読む。粒子は消去判定を回すフレームでしか要らないので、
// GameStep が要ると判断した時点で取りに行く
StepReadback DesktopHost::makeReadback()
{
	StepReadback rb;
	rb.ctx = &m_gpu;
	rb.acquireParticles = [](void* ctx) -> const CpuParticle* {
		void* pm = nullptr;
		auto* g = static_cast<PbmpmGpu*>(ctx);
		if (FAILED(g->partRB->Map(0, nullptr, &pm))) { return nullptr; }
		return static_cast<const CpuParticle*>(pm);
	};
	rb.releaseParticles = [](void* ctx) {
		static_cast<PbmpmGpu*>(ctx)->partRB->Unmap(0, nullptr);
	};
	return rb;
}

// 1 フレーム分のコマンドを積む。シミュレーションを進めてから、蓄積 → 合成 →
// 砂の粒 → ゴーストの順に描く。パネル UI は CEF の HTML が担うので、
// backbuffer は RENDER_TARGET のまま後段（CEF 合成 → 提出）へ渡す
ID3D12Resource* DesktopHost::recordFrame(const StepPlan& plan)
{
	m_gpu.beginFrame();
	if (plan.reset) { m_gpu.recordResetCore(false); }
	if (plan.pieceAppend > 0) { m_gpu.recordPieceAppend(m_gs.lastCount, plan.pieceAppend); }
	if (plan.clearKernel) { m_gpu.recordClearKernel(); }
	if (plan.transformKernel) { m_gpu.recordTransformKernel(); }
	if (plan.compact) { m_gpu.recordCompaction(plan.compactCount); }
	m_gpu.recordSim(m_opt.skipG2p2g, m_gs.simFrozen);
	m_gpu.recordEmitAndIndirect(m_opt.skipEmit);
	m_gpu.recordBukkitize(m_opt.skipBukkit);
	m_gpu.recordReadbacks(m_gs.lastCount);
	m_gpu.recordSplatAccum(m_gs.lastCount, plan.splatPtCount, plan.timeF, m_gs.worldYaruki);

	ID3D12Resource* bb = m_swap->getBackBufferResource(m_swap->currentBackBufferIndex());
	auto* rt = static_cast<mitiru::gfx::Dx12RenderTarget*>(m_swap->backBuffer());
	const auto rtv = rt->rtvHandle();
	if (!m_cefPainted)
	{
		m_gpu.recordClearBackbuffer(bb, rtv); // CEF の初回ペイント前はクリアだけ
		return bb;
	}
	m_gpu.recordComposite(bb, rtv, plan.flash, plan.shakeX, plan.shakeY, plan.timeF,
	                      m_gs.gstate == GState::Result, m_gs.worldYaruki,
	                      m_gs.dangerHold >= 6 ? 1.0f : 0.0f);
	m_gpu.recordGrainPass(m_gs.lastCount, plan.splatPtCount, plan.timeF);
	m_gpu.recordGhostPiece(m_gs);
	return bb;
}

bool DesktopHost::wantScreenshot(const StepPlan& plan) const
{
	for (int k = 0; k < m_opt.shotAtCount; ++k)
	{
		if (m_gs.totalFrames == m_opt.shotAtFrames[k]) { return true; }
	}
	return plan.shotRequested || m_gs.totalFrames == 240 || m_gs.totalFrames == 900 ||
	       !m_opt.capturePath.empty();
}

void DesktopHost::pushTitleHudAudio()
{
	// タイトルバーは gs から導かれる表示なので、変わったときだけ OS へ渡す
	std::string t = titleText(m_gs);
	if (t != m_shownTitle)
	{
		m_shownTitle = t;
		SetWindowTextA(m_win->getHandle(), t.c_str());
	}
	if (m_cefOk && (m_gs.totalFrames % 6) == 0) // HUD へ状態 push（10Hz）
	{
		m_cef.executeJavaScript(hudScript(m_gs).c_str());
	}
	const AudioLevels lv = audioLevels(m_gs);
	g_bgmVol.store(lv.bgm);
	g_seVol.store(lv.se);
	g_musicYaruki.store(lv.music);
	m_audioTrace.record(m_gs.totalFrames, lv.music, lv.bgm, lv.se);
}

void DesktopHost::waitForNextFrame()
{
	// 絶対時刻で刻む。「処理を終えてから +16.67ms」だと、遅れた 1 フレームぶんが
	// 次の周期へ持ち越されて落下がかくつく。大きく遅れたときだけ再同期する
	m_frameClock += kFramePeriod;
	const auto now = std::chrono::steady_clock::now();
	if (m_frameClock < now - std::chrono::milliseconds(50)) { m_frameClock = now; }
	while (std::chrono::steady_clock::now() < m_frameClock) { std::this_thread::yield(); }
}

bool DesktopHost::stepOnce()
{
	m_win->pollEvents();
	if (m_win->shouldClose()) { return false; }
	if (m_cefOk)
	{
		m_cef.doMessageLoopWork();
		if (m_cef.hasDirtyFrame()) { m_cef.upload(); m_cefPainted = true; }
	}

	mitiru::module::InputSnapshot snap = {};
	if (!acquireInput(snap)) { return false; }

	StepReadback rb = makeReadback();
	void* gm = nullptr;
	const bool haveGrid = SUCCEEDED(m_gpu.gridRB->Map(0, nullptr, &gm));
	if (haveGrid) { rb.grid = static_cast<const std::int32_t*>(gm); }
	const StepUpload up{m_gpu.piecePtr, m_gpu.countUpPtr, m_gpu.clearMaskPtr,
	                    m_gpu.partUpPtr, m_gpu.splatPtPtr};
	const StepPlan plan = stepGame(m_gs, snap, rb, up, m_cfg);
	if (haveGrid) { m_gpu.gridRB->Unmap(0, nullptr); }
	if (plan.quit) { return false; }

	m_gpu.fillSimConstants(plan.mouseX, plan.mouseY, plan.mouseVx, plan.mouseVy, m_gs);
	ID3D12Resource* bb = recordFrame(plan);
	const bool shot = wantScreenshot(plan);

	if (!m_gpu.submitFrame()) { m_exitCode = 2; return false; } // デバイスロスト
	if (m_cefOk) { m_cef.composite(*m_dev, kW, kH); }
	// 後段リスト: スクショ採取（HUD 込み）+ PRESENT への遷移
	ComPtr<ID3D12Resource> shotBuf = m_gpu.recordPresentList(bb, shot);
	++m_gpu.simFrame;

	{
		void* mp = nullptr; // 粒子数の読み戻しを消費
		m_gpu.countRB->Map(0, nullptr, &mp);
		m_gs.lastCount = static_cast<int>(*static_cast<const std::uint32_t*>(mp));
		m_gpu.countRB->Unmap(0, nullptr);
	}
	m_gs.avgYaruki = static_cast<int>(m_gs.worldYaruki * 100.0f);
	pushTitleHudAudio();
	m_gpu.dumpDiag(m_gs.totalFrames);

	++m_frameCount;
	const auto now = std::chrono::steady_clock::now();
	const float el = std::chrono::duration<float>(now - m_fpsClock).count();
	if (el >= 2.0f)
	{
		dbglog("fps: %.1f  particles: %d\n", m_frameCount / el, m_gs.lastCount);
		m_frameCount = 0;
		m_fpsClock = now;
	}
	if (shot && shotBuf) { m_gpu.savePresentShot(shotBuf.Get(), m_shotIdx++, m_gs.totalFrames); }
	m_swap->present();
	waitForNextFrame();
	return true;
}

void DesktopHost::printReplaySummary() const
{
	// 終了経路の診断（窓を閉じた / 入力ファイルの終端・破損 / フロー終了の切り分け）
	std::printf("replay end: shouldClose=%d playerErr=%d\n",
	            m_win->shouldClose() ? 1 : 0, static_cast<int>(m_player.lastError()));
	// 自動テスト用の最終状態。ESC 終了でもファイル終端でも必ず出す
	std::printf("replay done: frames=%d score=%lld pieces=%d yaruki=%d "
	            "particles=%d state=%s\n",
	            m_gs.totalFrames, m_gs.score, m_gs.piecesPlaced, m_gs.avgYaruki,
	            m_gs.lastCount, m_gs.gstate == GState::Result ? "result" : "playing");
}

int DesktopHost::run()
{
	while (stepOnce()) {}
	m_gpu.sync();
	if (m_cefOk) { m_cef.shutdown(); }
	m_audioTrace.finish();
	if (m_opt.replayMode()) { printReplaySummary(); }
	m_recorder.close(); // frameCount をヘッダへ確定（未使用時は no-op）
	return m_exitCode;
}
} // namespace ft
