// fluidtetris: 合成した音をブラウザで鳴らす。
//
// AudioWorklet は使わない。emscripten でワークレットを回すには pthread ＝
// SharedArrayBuffer が要り、そのためにページへ COOP/COEP ヘッダを付けなければ
// ならない。GitHub Pages はそれを送れないので、置いた瞬間に音が消える。
// ScriptProcessorNode は非推奨だがヘッダを要求せず、どこに置いても鳴る。
// バッファは 2048 フレーム = 46ms で、Windows 版の waveOut と同じ刻み。

#include <cstdint>

#include <emscripten.h>

#include "ChiptuneAudio.hpp"

namespace
{
constexpr int kBlock = 2048;
ft::ChiptuneSynth g_synth;
short g_pcm[kBlock * 2];
float g_out[kBlock * 2];
} // namespace

extern "C"
{
/// ステレオを frames 分だけ合成し、-1..1 のインタリーブ列を返す。JS が読む
EMSCRIPTEN_KEEPALIVE float* ft_web_audio_render(int frames)
{
	if (frames > kBlock) { frames = kBlock; }
	g_synth.render(g_pcm, frames);
	for (int i = 0; i < frames * 2; ++i)
	{
		g_out[i] = static_cast<float>(g_pcm[i]) / 32768.0f;
	}
	return g_out;
}
}

// 自動再生の制限は操作で解ける。最初の操作を拾って AudioContext を起こす。
// EM_JS が作る関数は C リンケージなので namespace には入れられない
EM_JS(void, installWebAudio, (), {
	if (window.__ftAudio) { return; }
	var start = function () {
		if (window.__ftAudio) { return; }
		var Ctx = window.AudioContext || window.webkitAudioContext;
		if (!Ctx) { return; }
		var ctx = new Ctx({sampleRate: 44100});
		var node = ctx.createScriptProcessor(2048, 0, 2);
		node.onaudioprocess = function (e) {
			var frames = e.outputBuffer.length;
			var ptr = Module._ft_web_audio_render(frames);
			var src = Module.HEAPF32.subarray(ptr >> 2, (ptr >> 2) + frames * 2);
			var l = e.outputBuffer.getChannelData(0);
			var r = e.outputBuffer.getChannelData(1);
			for (var i = 0; i < frames; ++i) { l[i] = src[i * 2]; r[i] = src[i * 2 + 1]; }
		};
		node.connect(ctx.destination);
		window.__ftAudio = {ctx: ctx, node: node};
	};
	['pointerdown', 'keydown', 'touchend'].forEach(function (t) {
		window.addEventListener(t, start, {once: false});
	});
});
