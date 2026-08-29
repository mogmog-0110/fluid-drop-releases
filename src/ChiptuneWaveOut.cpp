// fluidtetris: 合成した音を Windows の waveOut へ流す常駐スレッド。
//
// 合成そのものは ChiptuneSynth（ChiptuneAudio.cpp）が持つ。ここは 3 枚の
// バッファを回して埋め続けるだけ。web では AudioWorklet が同じ役をする。

#include "ChiptuneAudio.hpp"

#include <windows.h>
#include <mmsystem.h>

#pragma comment(lib, "winmm.lib")

namespace ft
{
void musicThread()
{
	constexpr int kBlock = 2048; // フレーム数（ステレオ = 2 サンプル/フレーム）
	WAVEFORMATEX wf = {WAVE_FORMAT_PCM, 2, ChiptuneSynth::kRate,
	                   ChiptuneSynth::kRate * 4, 4, 16, 0};
	HWAVEOUT wo = nullptr;
	HANDLE ev = CreateEventA(nullptr, FALSE, FALSE, nullptr);
	if (waveOutOpen(&wo, WAVE_MAPPER, &wf, reinterpret_cast<DWORD_PTR>(ev), 0,
	                CALLBACK_EVENT) != MMSYSERR_NOERROR)
	{
		CloseHandle(ev);
		return; // 音は諦めてゲームは続行
	}
	static short buf[3][kBlock * 2];
	WAVEHDR hdr[3] = {};
	for (int i = 0; i < 3; ++i)
	{
		hdr[i].lpData = reinterpret_cast<LPSTR>(buf[i]);
		hdr[i].dwBufferLength = kBlock * 4;
		waveOutPrepareHeader(wo, &hdr[i], sizeof(WAVEHDR));
		hdr[i].dwFlags |= WHDR_DONE;
	}
	ChiptuneSynth synth;
	int bi = 0;
	while (g_musicRun.load())
	{
		if (!(hdr[bi].dwFlags & WHDR_DONE))
		{
			WaitForSingleObject(ev, 100);
			continue;
		}
		synth.render(buf[bi], kBlock);
		hdr[bi].dwFlags &= ~WHDR_DONE;
		waveOutWrite(wo, &hdr[bi], sizeof(WAVEHDR));
		bi = (bi + 1) % 3;
	}
	waveOutReset(wo);
	for (int i = 0; i < 3; ++i) { waveOutUnprepareHeader(wo, &hdr[i], sizeof(WAVEHDR)); }
	waveOutClose(wo);
	CloseHandle(ev);
}
} // namespace ft
