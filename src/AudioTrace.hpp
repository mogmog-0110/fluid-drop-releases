#pragma once
// 音声トレース。

// 毎フレームの音量・やる気と、SE の発火をためてテキストへ吐く。決定論リプレイと
// 併せて使い、映像と別に音をオフラインで合成するためのもの。--audio-trace が
// 無いときは何もしない。

#include <string>
#include <vector>

#include "ChiptuneAudio.hpp"

namespace ft
{
class AudioTrace
{
public:
	/// path が空なら以降すべて何もしない。
	void begin(const std::string& path);
	void record(int frame, float musicW, float bgmVol, float seVol);
	/// 書き出して SE の記録を止める。begin していなければ何もしない。
	void finish();

private:
	struct Frame { int frame; float musicW; float bgmVol; float seVol; };

	std::string m_path;
	std::vector<Frame> m_frames;
	std::vector<SeEvent> m_events;
};
} // namespace ft
