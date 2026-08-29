// fluidtetris: 音声トレース（宣言は AudioTrace.hpp）。
#include "AudioTrace.hpp"

#include <cstdio>

namespace ft
{
void AudioTrace::begin(const std::string& path)
{
	if (path.empty()) { return; }
	m_path = path;
	m_frames.reserve(8192);
	g_seTrace = &m_events; // 以降 seFire が発火を書き込む
}

void AudioTrace::record(int frame, float musicW, float bgmVol, float seVol)
{
	if (m_path.empty()) { return; }
	m_frames.push_back({frame, musicW, bgmVol, seVol});
}

void AudioTrace::finish()
{
	if (m_path.empty()) { return; }
	g_seTrace = nullptr;
	std::FILE* f = std::fopen(m_path.c_str(), "wb");
	if (f == nullptr)
	{
		std::fprintf(stderr, "fluidtetris: 音声トレースを書けません: %s\n", m_path.c_str());
		return;
	}
	// S = SE の発火 / F = 毎フレームの制御値
	std::fprintf(f, "FT_AUDIO_TRACE 1\nframes %d rate 44100 fps 60\n",
	             static_cast<int>(m_frames.size()));
	for (const SeEvent& e : m_events)
	{
		std::fprintf(f, "S %d %u %d\n", e.frame, e.bits, e.clearKind);
	}
	for (const Frame& c : m_frames)
	{
		std::fprintf(f, "F %d %.5f %.5f %.5f\n", c.frame, c.musicW, c.bgmVol, c.seVol);
	}
	std::fclose(f);
	std::printf("audio trace: %s (%d frames, %d SE)\n", m_path.c_str(),
	            static_cast<int>(m_frames.size()), static_cast<int>(m_events.size()));
}
} // namespace ft
