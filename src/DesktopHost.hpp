#pragma once
// デスクトップ版のホスト（実装は DesktopHost.cpp）。

// 役割はブラウザ版の src/web/WebMain.cpp と同じ。ウィンドウと GPU デバイスを
// 用意し、入力を集め、GameStep に 1 フレーム進めさせ、その結果を PbmpmGpu の
// コマンドへ翻訳して画面へ出す。ゲームのルールはここには無い。
//
//   main.cpp / src/web/WebMain.cpp   ホスト（窓・デバイス・入力・HUD の届け先）
//   src/GameStep.cpp                 1 フレームのゲーム更新。platform に触れない
//   src/PbmpmGpu.* / src/web/SimGpuWeb.*   GPU バックエンド

#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>

#include <mitiru/cef/MitiruCefContext.hpp>
#include <mitiru/gfx/dx12/Dx12Device.hpp>
#include <mitiru/platform/win32/Win32Window.hpp>
#include <mitiru/replay/Player.hpp>
#include <mitiru/replay/Recorder.hpp>

#include "AudioTrace.hpp"
#include "Cli.hpp"
#include "GameState.hpp"
#include "GameStep.hpp"
#include "PbmpmGpu.hpp"

namespace ft
{
class DesktopHost
{
public:
	explicit DesktopHost(Options opt) : m_opt(std::move(opt)) {}
	~DesktopHost();

	DesktopHost(const DesktopHost&) = delete;
	DesktopHost& operator=(const DesktopHost&) = delete;

	/// 窓・デバイス・GPU 資源・HUD をそろえる。false = 起動できない
	bool init(const char* argv0);

	/// フレームループ。戻り値はプロセスの終了コード
	int run();

private:
	bool openReplayFiles();
	bool createDeviceAndGpu();
	void loadPersistedState(const std::string& dir);
	/// 1 フレーム分。false = 終了（窓を閉じた / リプレイの終端 / フロー終了）
	bool stepOnce();
	bool acquireInput(mitiru::module::InputSnapshot& snap);
	StepReadback makeReadback();
	/// コマンドを積む。戻り値は今フレームの backbuffer
	ID3D12Resource* recordFrame(const StepPlan& plan);
	bool wantScreenshot(const StepPlan& plan) const;
	void pushTitleHudAudio();
	/// 固定カデンツの 60fps リミッタ
	void waitForNextFrame();
	void printReplaySummary() const;

	Options m_opt; // 参照で持つと呼ぶ側の寿命に暗黙依存するので値で持つ
	std::unique_ptr<mitiru::Win32Window> m_win;
	std::unique_ptr<mitiru::gfx::Dx12Device> m_dev;
	mitiru::gfx::Dx12SwapChain* m_swap = nullptr;
	PbmpmGpu m_gpu;
	mitiru::cef::MitiruCefContext m_cef;
	bool m_cefOk = false;
	bool m_cefPainted = false;

	mitiru::replay::Recorder m_recorder;
	mitiru::replay::Player m_player;
	AudioTrace m_audioTrace;
	std::thread m_music;

	GameState m_gs;
	StepConfig m_cfg;
	std::string m_shownTitle; // 直近に OS へ渡したタイトル文字列
	std::chrono::steady_clock::time_point m_fpsClock;
	std::chrono::steady_clock::time_point m_frameClock;
	int m_shotIdx = 0;
	int m_frameCount = 0;
	int m_exitCode = 0;
};
} // namespace ft
