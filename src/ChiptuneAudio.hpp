#pragma once
// fluidtetris: declarations for the chiptune music/SE system (see ChiptuneAudio.cpp).
#include <atomic>
#include <cstdint>
#include <vector>

namespace ft
{
// トレーラー収録用の SE トレース（非 null の間 seFire が発火を記録する）。
// 通常プレイでは null = 無効。決定論リプレイと併用してオフライン音声合成に使う。
struct SeEvent { int frame; std::uint32_t bits; int clearKind; };
extern std::vector<SeEvent>* g_seTrace;
extern int g_seTraceFrame;

// 「音楽のやる気」連動 BGM + ワンショット SE。実装は .cpp。
extern std::atomic<float> g_musicYaruki;
extern std::atomic<float> g_bgmVol;
extern std::atomic<float> g_seVol;
extern std::atomic<bool> g_musicRun;
// SE トリガ（ビットマスク。音楽スレッドがワンショット voice として消費）
constexpr std::uint32_t kSeLock = 1, kSeClear = 2, kSeMelt = 4, kSeOver = 8,
                        kSeCoffee = 16, kSeRotate = 32, kSeLevelUp = 64,
                        kSeTspin = 128, kSeFanfare = 256, kSeDanger = 512;
extern std::atomic<std::uint32_t> g_seFlags;
extern std::atomic<int> g_clearKind; // 直近の消去ライン数 1-4（消去音のピッチ用）
void seFire(std::uint32_t bits);

struct GameState;

/// このフレームの音量とやる気。ホストが g_bgmVol などへ流し込む。
struct AudioLevels
{
	float music; ///< 音楽のやる気 0-1。低いほどテンポも音程も崩れる
	float bgm;
	float se;
};

/// 画面と相から音量を決める。Windows とブラウザで同じ判断を使う。
AudioLevels audioLevels(const GameState& gs);

/// チップチューンの合成器。出力先を持たず、渡されたバッファを埋めるだけ。
/// 状態は全部ここに入っているので、Windows の waveOut でもブラウザの
/// AudioWorklet でも同じものを鳴らせる。
class ChiptuneSynth
{
public:
	static constexpr int kRate = 44100;

	/// 16bit ステレオを frames 分だけ書く。out は frames * 2 要素。
	void render(short* out, int frames);

private:
	static constexpr int kDly = kRate / 6;
	struct Voice { bool on; double t, ph; int kind; };

	double phase = 0.0, phase2 = 0.0, phaseB = 0.0, noteTime = 0.0;
	int noteIdx = 0, noteSeq = 0;
	double beatBase = 0.0, kickPh = 0.0;
	int lastB8 = -1;
	float dlyL[kDly] = {};
	float dlyR[kDly] = {};
	int dlyPos = 0;
	Voice vLock{}, vClear{}, vMelt{}, vOver{}, vCoffee{}, vRot{};
	Voice vLevelUp{}, vTspin{}, vFanfare{}, vDanger{};
	std::uint32_t ns = 0x9E3779B9u;
};

// waveOut へ流し続ける常駐スレッド（Windows のみ。実装は ChiptuneWaveOut.cpp）。
void musicThread();
} // namespace ft
