// fluidtetris: ブラウザ側のホスト。
//
// Windows 版 (main.cpp) のフレームループに対応する。違いは 3 つ。
//   - ウィンドウと入力は DOM。キー添字は .mtrr と同じ仮想キーコードのまま使う
//   - HUD は CEF ではなくページそのもの。hudScript の一行をそのまま eval する
//   - フレームの刻みは requestAnimationFrame。60fps リミッタは要らない
// ゲームの中身は GameStep が持つ。ここは入力を集めて GPU へ渡すだけ。

#include <cstdio>
#include <cstring>
#include <string>

#include <emscripten.h>
#include <emscripten/html5.h>
#include <webgpu/webgpu_cpp.h>

#include <mitiru/module/ModuleApi.hpp>

#include "ChiptuneAudio.hpp"
#include "FlowControl.hpp"
#include "GameState.hpp"
#include "GameStep.hpp"
#include "HudBridge.hpp"
#include "PadMapping.hpp"
#include "PieceSpawn.hpp"
#include "Settings.hpp"
#include "SimGpuWeb.hpp"
#include "SimTypes.hpp"

// WebAudio.cpp。EM_JS が作る関数なので C リンケージ
extern "C" void installWebAudio();

namespace
{
using namespace ft;

wgpu::Instance g_instance;
wgpu::Device g_device;
wgpu::Surface g_surface;
wgpu::TextureFormat g_surfaceFormat = wgpu::TextureFormat::BGRA8Unorm;

SimGpuWeb g_sim;
GameState g_gs;
StepConfig g_cfg;
std::string g_shownTitle;

// DOM 側が押下中のキーを keysDown と同じ並び（仮想キーコード添字）で置く配列。
// JS から直接書き込むので、ここが唯一の受け渡し口になる。
std::uint8_t g_keys[256] = {};
float g_mouseX = 0.0f;
float g_mouseY = 0.0f;
std::uint8_t g_mouseDown = 0;

EM_JS(void, installInput, (std::uint8_t * keys, float* mouse, std::uint8_t* mouseBtn), {
	// ブラウザのキー名を仮想キーコードへ写す。値は .mtrr の記録形式と同じでなければ
	// ならないので、勝手な番号を割り当てない
	var map = {
		ArrowLeft: 0x25, ArrowUp: 0x26, ArrowRight: 0x27, ArrowDown: 0x28,
		Space: 0x20, Enter: 0x0D, Escape: 0x1B,
		KeyX: 0x58, KeyZ: 0x5A, KeyC: 0x43, KeyR: 0x52, KeyP: 0x50
	};
	var setKey = function (e, down) {
		var vk = map[e.code];
		if (vk === undefined) { return; }
		HEAPU8[keys + vk] = down ? 1 : 0;
		e.preventDefault();
	};
	window.addEventListener('keydown', function (e) { setKey(e, true); });
	window.addEventListener('keyup', function (e) { setKey(e, false); });
	var canvas = document.getElementById('canvas');
	var toLogical = function (e) {
		var r = canvas.getBoundingClientRect();
		HEAPF32[(mouse >> 2)] = (e.clientX - r.left) / r.width * canvas.width;
		HEAPF32[(mouse >> 2) + 1] = (e.clientY - r.top) / r.height * canvas.height;
	};
	canvas.addEventListener('mousemove', toLogical);
	canvas.addEventListener('mousedown', function (e) { toLogical(e); HEAPU8[mouseBtn] = 1; });
	window.addEventListener('mouseup', function () { HEAPU8[mouseBtn] = 0; });
});

// Gamepad API はイベントではなく走査なので、毎フレーム C++ から取りに行く。
// ボタンの並びは standard mapping。割り当ては src/PadMapping が持つので、
// ここでは XInput と同じビットへ写すだけにする（Windows と同じ操作になる）
EM_JS(int, pollGamepad, (std::uint32_t * buttons, float* axes), {
	var pads = navigator.getGamepads ? navigator.getGamepads() : [];
	var g = null;
	for (var i = 0; i < pads.length; ++i) { if (pads[i] && pads[i].connected) { g = pads[i]; break; } }
	if (!g) { return 0; }
	// standard mapping の添字 → XInput の wButtons ビット
	var map = [[12, 0x0001], [13, 0x0002], [14, 0x0004], [15, 0x0008],
	           [9, 0x0010], [8, 0x0020], [10, 0x0040], [11, 0x0080],
	           [4, 0x0100], [5, 0x0200],
	           [0, 0x1000], [1, 0x2000], [2, 0x4000], [3, 0x8000]];
	var bits = 0;
	for (var k = 0; k < map.length; ++k) {
		var b = g.buttons[map[k][0]];
		if (b && b.pressed) { bits |= map[k][1]; }
	}
	HEAPU32[buttons >> 2] = bits;
	HEAPF32[(axes >> 2)] = g.axes[0] || 0;
	// ブラウザの左スティック Y は下が正。XInput は上が正なので反転する
	HEAPF32[(axes >> 2) + 1] = -(g.axes[1] || 0);
	return 1;
});

EM_JS(void, runHudScript, (const char* js), { eval(UTF8ToString(js)); });

// 試作モードは URL の問い合わせ文字列で切る。デスクトップ版の --proto と同じ。
//   ?proto            ルールを 1 つに削った試作
//   ?proto&fill=0.97  消える充填率
//   ?proto&soft=0.45  固定する物性（高いほど硬い）
EM_JS(int, readProtoFlag, (float* fill, float* soft), {
	var q = new URLSearchParams(location.search);
	if (!q.has('proto')) { return 0; }
	HEAPF32[fill >> 2] = parseFloat(q.get('fill') || '0.90');
	HEAPF32[soft >> 2] = parseFloat(q.get('soft') || '0.30');
	return 1;
});
// AI に自動で打たせる。デスクトップ版の --demo と同じで、動作確認と収録に使う
EM_JS(int, readDemoFlag, (), {
	return new URLSearchParams(location.search).has('demo') ? 1 : 0;
});
EM_JS(void, setTitle, (const char* t), { document.title = UTF8ToString(t); });

void buildSnapshot(mitiru::module::InputSnapshot& snap)
{
	std::memcpy(snap.keysDown, g_keys, sizeof(g_keys));
	snap.mouseX = g_mouseX;
	snap.mouseY = g_mouseY;
	snap.mouseButtonsDown[0] = g_mouseDown;

	// パッドはキーへ畳んでから入れる。キーボードとは OR で並走する
	std::uint32_t buttons = 0;
	float axes[2] = {0.0f, 0.0f};
	const bool connected = pollGamepad(&buttons, axes) != 0;
	g_gs.padXi = connected; // HUD の表記はブラウザでは種別を見分けられない
	if (connected)
	{
		applyPad(PadState{buttons, axes[0], axes[1]}, inMenuNav(g_gs), snap);
	}
}

double g_nextStepMs = 0.0;

void frame()
{
	// requestAnimationFrame の刻みは画面まかせで、144Hz の環境ではゲームが 2.4 倍速で
	// 進む。Windows 版と同じ 60 刻みに揃える。絶対時刻で刻み、大きく遅れたときだけ
	// 再同期する（前フレームからの加算方式だと遅れが次の周期へ伝播する）
	const double now = emscripten_get_now();
	if (g_nextStepMs == 0.0) { g_nextStepMs = now; }
	if (now < g_nextStepMs) { return; }
	g_nextStepMs += 1000.0 / 60.0;
	if (g_nextStepMs < now - 50.0) { g_nextStepMs = now; }

	mitiru::module::InputSnapshot snap = {};
	buildSnapshot(snap);

	StepReadback rb;
	rb.grid = g_sim.gridData();
	rb.ctx = &g_sim;
	rb.acquireParticles = [](void* ctx) {
		return static_cast<SimGpuWeb*>(ctx)->particleData();
	};
	const StepUpload up{g_sim.piece(), g_sim.count(), g_sim.clearMask(),
	                    g_sim.part(), g_sim.splatPt()};
	const StepPlan plan = stepGame(g_gs, snap, rb, up, g_cfg);
	if (plan.quit)
	{
		resetGame(g_gs);
		g_gs.gstate = GState::Title;
	}

	g_sim.fillSimConstants(plan.mouseX, plan.mouseY, plan.mouseVx, plan.mouseVy, g_gs);
	g_sim.beginFrame();
	if (plan.reset) { g_sim.recordResetCore(); }
	if (plan.pieceAppend > 0) { g_sim.recordPieceAppend(g_gs.lastCount, plan.pieceAppend); }
	if (plan.clearKernel) { g_sim.recordClearKernel(); }
	if (plan.transformKernel) { g_sim.recordTransformKernel(); }
	if (plan.compact) { g_sim.recordCompaction(plan.compactCount); }
	g_sim.recordSim(g_gs.simFrozen);
	g_sim.recordEmitAndIndirect();
	g_sim.recordBukkitize();
	g_sim.recordReadbacks(g_gs.lastCount);

	g_sim.recordSplatAccum(g_gs.lastCount, plan.splatPtCount, plan.timeF, g_gs.worldYaruki);

	wgpu::SurfaceTexture st;
	g_surface.GetCurrentTexture(&st);
	if (st.texture != nullptr)
	{
		g_sim.recordScreen(st.texture.CreateView(), g_gs, g_gs.lastCount, plan.splatPtCount,
		                   plan.timeF, plan.flash, plan.shakeX, plan.shakeY);
	}
	g_sim.submitFrame();
	if (g_sim.particleCount() > 0 || g_gs.lastCount > 0)
	{
		g_gs.lastCount = g_sim.particleCount();
	}
	g_gs.avgYaruki = static_cast<int>(g_gs.worldYaruki * 100.0f);

	// 初回だけは 6 フレーム待たずに送る。待つと best などが空のまま数フレーム出る
	if ((g_gs.totalFrames % 6) == 0 || g_gs.totalFrames == 1)
	{
		runHudScript(hudScript(g_gs).c_str());
	}
	const std::string t = titleText(g_gs);
	if (t != g_shownTitle) { g_shownTitle = t; setTitle(t.c_str()); }

	const AudioLevels lv = audioLevels(g_gs);
	g_bgmVol.store(lv.bgm);
	g_seVol.store(lv.se);
	g_musicYaruki.store(lv.music);
}

void start()
{
	wgpu::SurfaceConfiguration sc;
	sc.device = g_device;
	sc.format = g_surfaceFormat;
	sc.width = kW;
	sc.height = kH;
	g_surface.Configure(&sc);

	if (!g_sim.init(g_device)) { std::printf("fluidtetris: sim init 失敗\n"); return; }
	if (!g_sim.initRender(g_surfaceFormat))
	{
		std::printf("fluidtetris: render init 失敗\n");
		return;
	}

	installInput(g_keys, &g_mouseX, &g_mouseDown);
	installWebAudio();
	// localStorage の鍵。デスクトップ版のファイル名をそのまま使う
	g_cfg.bestPath = "fluidtetris_best.txt";
	g_cfg.optPath = "fluidtetris_opt.txt";
	g_gs.bestScore = loadBestScore(g_cfg.bestPath);
	g_gs.protoMode = readProtoFlag(&g_gs.protoFill, &g_gs.protoSoft) != 0;
	g_cfg.demo = readDemoFlag() != 0;
	loadOptions(g_cfg.optPath, g_gs.optBgm, g_gs.optSe, g_gs.optShake, g_gs.aiDifficulty);
	g_bgmVol.store(g_gs.optBgm);
	g_seVol.store(g_gs.optSe);
	g_gs.gstate = GState::Title;
	rollNext(g_gs);
	spawnPiece(g_gs);
	emscripten_set_main_loop(frame, 0, 0);
}
} // namespace

int main()
{
	wgpu::EmscriptenSurfaceSourceCanvasHTMLSelector canvasDesc;
	canvasDesc.selector = "#canvas";
	wgpu::SurfaceDescriptor sd;
	sd.nextInChain = &canvasDesc;

	g_instance = wgpu::CreateInstance(nullptr);
	g_surface = g_instance.CreateSurface(&sd);
	g_instance.RequestAdapter(nullptr, wgpu::CallbackMode::AllowSpontaneous,
		[](wgpu::RequestAdapterStatus st, wgpu::Adapter adapter, wgpu::StringView, ...) {
			if (st != wgpu::RequestAdapterStatus::Success)
			{
				std::printf("fluidtetris: WebGPU の adapter が取れない\n");
				return;
			}
			wgpu::SurfaceCapabilities caps;
			if (g_surface.GetCapabilities(adapter, &caps) == wgpu::Status::Success &&
			    caps.formatCount > 0)
			{
				g_surfaceFormat = caps.formats[0];
			}
			adapter.RequestDevice(nullptr, wgpu::CallbackMode::AllowSpontaneous,
				[](wgpu::RequestDeviceStatus ds, wgpu::Device dev, wgpu::StringView, ...) {
					if (ds != wgpu::RequestDeviceStatus::Success)
					{
						std::printf("fluidtetris: WebGPU の device が取れない\n");
						return;
					}
					g_device = dev;
					start();
				});
		});
	return 0;
}
