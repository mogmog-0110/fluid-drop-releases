// fluidtetris: チップチューンの合成（宣言は ChiptuneAudio.hpp）。
//
// 出力先を持たない。ここが鳴らす音は Windows の waveOut でも
// ブラウザの AudioWorklet でも同じになる。

#include "ChiptuneAudio.hpp"

#include <algorithm>
#include <cmath>

#include "GameState.hpp"

namespace ft
{
std::vector<SeEvent>* g_seTrace = nullptr;
int g_seTraceFrame = 0;
std::atomic<float> g_musicYaruki{1.0f};
std::atomic<float> g_bgmVol{0.8f}; // BGM 音量 0-1（オプション）
std::atomic<float> g_seVol{0.9f};  // SE 音量 0-1（オプション）
std::atomic<bool> g_musicRun{true};
std::atomic<std::uint32_t> g_seFlags{0};
std::atomic<int> g_clearKind{1}; // 直近の消去ライン数 1-4（消去音のピッチ用）

void seFire(std::uint32_t bits)
{
	g_seFlags.fetch_or(bits);
	if (g_seTrace) { g_seTrace->push_back({g_seTraceFrame, bits, g_clearKind.load()}); }
}

AudioLevels audioLevels(const GameState& gs)
{
	// 凍結中は普通のテトリスなので音楽は正常。液状化してから崩れ始め、
	// ゲージが下がるほどテンポ・音程・震えが悪化する
	const float musicW = gs.simFrozen ? 1.0f : std::min(gs.worldYaruki / 0.45f, 1.0f);
	// タイトル・確認・操作説明と、タイトルから開いたオプションは BGM 無音。
	// ポーズから開いたオプションは本編の続きなのでそのまま鳴らす
	const bool preGame = gs.gstate == GState::Title || gs.gstate == GState::Ask ||
	                     gs.gstate == GState::Controls ||
	                     (gs.gstate == GState::Options && gs.optReturn != GState::Paused);
	return AudioLevels{gs.gstate == GState::Result ? 0.05f : musicW,
	                   preGame ? 0.0f : gs.optBgm, gs.optSe};
}

void ChiptuneSynth::render(short* out, int frames)
{
	// {A4 からの半音, 8 分音符の数}。99 = 休符。伝統旋律の単音転写（イ短調）
	static const struct { int semi; int len; } kMelody[] = {
		{7, 2}, {2, 1}, {3, 1}, {5, 2}, {3, 1}, {2, 1},
		{0, 2}, {0, 1}, {3, 1}, {7, 2}, {5, 1}, {3, 1},
		{2, 3}, {3, 1}, {5, 2}, {7, 2}, {3, 2}, {0, 2}, {0, 2}, {99, 2},
		{5, 3}, {8, 1}, {12, 2}, {10, 1}, {8, 1},
		{7, 3}, {3, 1}, {7, 2}, {5, 1}, {3, 1},
		{2, 2}, {2, 1}, {3, 1}, {5, 2}, {7, 2}, {3, 2}, {0, 2}, {0, 2}, {99, 2},
	};
	constexpr int kNotes = static_cast<int>(sizeof(kMelody) / sizeof(kMelody[0]));
	constexpr int kRate = ChiptuneSynth::kRate;
		const std::uint32_t fl = g_seFlags.exchange(0);
		if (fl & kSeLock)   { vLock = {true, 0, 0}; }
		if (fl & kSeClear)  { vClear = {true, 0, 0}; }
		if (fl & kSeMelt)   { vMelt = {true, 0, 0}; }
		if (fl & kSeOver)   { vOver = {true, 0, 0}; }
		if (fl & kSeCoffee) { vCoffee = {true, 0, 0}; }
		if (fl & kSeRotate) { vRot = {true, 0, 0, 0}; }
		if (fl & kSeClear)  { vClear.kind = g_clearKind.load(); }
		if (fl & kSeLevelUp){ vLevelUp = {true, 0, 0, 0}; }
		if (fl & kSeTspin)  { vTspin = {true, 0, 0, 0}; }
		if (fl & kSeFanfare){ vFanfare = {true, 0, 0, 0}; }
		if (fl & kSeDanger) { vDanger = {true, 0, 0, 0}; }
		const float w = g_musicYaruki.load();
		const double eps = 3.0 + 2.5 * w;          // 8 分音符/秒（やる気でテンポが落ちる）
		const double pitchMul = 0.86 + 0.14 * w;   // しょんぼりすると音程ごと下がる
		const float vol = 0.06f + 0.08f * w;       // 元気がないと声も小さい
		for (int s = 0; s < frames; ++s)
		{
			const auto& nt = kMelody[noteIdx];
			double sample = 0.0;
			if (nt.semi != 99)
			{
				// やる気が低いと「絶妙に音程を外す」: 音符ごとにハッシュで
				// ±80 セントずれ、さらに確率で半音まるごと間違える
				std::uint32_t h = static_cast<std::uint32_t>(noteSeq) * 747796405u + 2891336453u;
				h = ((h >> ((h >> 28u) + 4u)) ^ h) * 277803737u;
				const double r01 = ((h >> 22) ^ h) % 1000u / 1000.0;
				const double cents = (r01 * 2.0 - 1.0) * 80.0 * (1.0 - w);
				const int wrong = (r01 < 0.35 * (1.0 - w)) ? ((h & 1u) ? 1 : -1) : 0;
				double freq = 440.0 *
					std::pow(2.0, (nt.semi + wrong + cents / 100.0) / 12.0) * pitchMul;
				// 歌うようなビブラート（元気なほど艶やか）。低やる気では力ない震えに
				freq *= 1.0 + 0.004 * w * std::sin(noteTime * 5.5 * 6.2832) +
				        (1.0 - w) * 0.012 * std::sin(noteTime * 6.0 * 3.14159);
				// 高やる気（柔ゼリー〜液体）では曲調そのものが溶ける: ゆっくりした
				// 大きいピッチうねり + パルス幅も呼吸させて輪郭をにじませる
				const double meltW = std::max(0.0, (w - 0.55) / 0.45); // 0.55 から効き始める
				freq *= 1.0 + meltW * 0.020 * std::sin(noteTime * 1.3 * 6.2832 + phaseB);
				// 2 オシレータ（僅かにデチューン = コーラス感）+ 三角サブベース（-2 oct）。
				// パルス幅 30% = チャープした明るい音色（キャンディポップな声色）
				phase += freq / kRate;
				phase2 += freq * 1.007 / kRate;
				phaseB += freq * 0.25 / kRate;
				// やわらかく自然な音色: 基音は三角波（NES の三角ch のような丸い音）+
				// サインで角を取り、-2oct サブで温かみ。矩形はごく少量だけ芯づけに
				const double triMain = 4.0 * std::abs(std::fmod(phase, 1.0) - 0.5) - 1.0;
				const double sine = std::sin(6.2832 * phase2);
				const double sub = 4.0 * std::abs(std::fmod(phaseB, 1.0) - 0.5) - 1.0;
				const double sq1 = (std::fmod(phase, 1.0) < 0.5) ? 1.0 : -1.0;
				sample = 0.54 * triMain + 0.24 * sine + 0.16 * sub + 0.06 * sq1;
			}
			// 音符ごとの減衰 + 立ち上がり 2ms + スタッカートゲート（80% で切って
			// 音符間に隙間を作る = ぽんぽん跳ねるノリ）
			const double gate = (noteTime < nt.len * 0.80)
				? 1.0 : std::exp(-16.0 * (noteTime - nt.len * 0.80));
			const double env = std::exp(-2.2 * noteTime / nt.len) *
			                   std::min(noteTime * 90.0, 1.0) * gate;
			// ── SE ミックス ──
			double se = 0.0;
			ns = ns * 1664525u + 1013904223u;
			const double noise = ((ns >> 16) & 0xFFFF) / 32768.0 - 1.0;
			if (vLock.on) // 着地: ぽよん（低音のピッチが弾んで落ちる + 柔らかいノイズ）
			{
				const double fb = 190.0 * std::pow(0.5, vLock.t / 0.11);
				vLock.ph += fb / kRate;
				se += 0.20 * std::sin(6.2832 * vLock.ph) * std::exp(-16.0 * vLock.t);
				se += 0.05 * noise * std::exp(-60.0 * vLock.t);
				vLock.t += 1.0 / kRate; if (vLock.t > 0.30) { vLock.on = false; }
			}
			if (vRot.on) // 回転: ぴっ♪（軽く上ずるサイン）
			{
				vRot.ph += 1150.0 * (1.0 + vRot.t * 6.0) / kRate;
				se += 0.06 * std::sin(6.2832 * vRot.ph) * std::exp(-70.0 * vRot.t);
				vRot.t += 1.0 / kRate; if (vRot.t > 0.07) { vRot.on = false; }
			}
			if (vClear.on) // 消去: 上昇アルペジオ。ライン数が多いほど高く長く華やか
			{
				// single=3和音 / double=明るく / triple=さらに上 / tetris=長い上昇
				static const int kArp[5][6] = {
					{0, 4, 7, 12, 12, 12},   // 0 (未使用)
					{0, 4, 7, 12, 12, 12},   // single
					{0, 5, 9, 12, 16, 16},   // double
					{0, 4, 7, 12, 16, 19},   // triple
					{0, 7, 12, 16, 19, 24},  // tetris
				};
				const int kd = std::clamp(vClear.kind, 1, 4);
				const double dur = 0.6 + 0.12 * kd;
				const int step = std::min(static_cast<int>(vClear.t / (dur / 6.0)), 5);
				vClear.ph += 660.0 * std::pow(2.0, kArp[kd][step] / 12.0) / kRate;
				const double amp = 0.07 + 0.009 * kd; // 他 SE より浮かない音量に抑える
				se += amp * ((std::fmod(vClear.ph, 1.0) < 0.5) ? 1 : -1) * std::exp(-3.0 * vClear.t / (dur / 0.6));
				se += 0.035 * std::sin(6.2832 * vClear.ph * 2.0) * std::exp(-2.5 * vClear.t);
				vClear.t += 1.0 / kRate; if (vClear.t > dur) { vClear.on = false; }
			}
			if (vMelt.on) // 溶解: にゅるっと下降グリッサンド
			{
				const double f = 340.0 * std::pow(95.0 / 340.0, std::min(vMelt.t / 0.35, 1.0));
				vMelt.ph += f / kRate;
				se += 0.12 * std::sin(6.2832 * vMelt.ph) * std::exp(-5.0 * vMelt.t);
				vMelt.t += 1.0 / kRate; if (vMelt.t > 0.5) { vMelt.on = false; }
			}
			if (vOver.on) // ゲームオーバー: 3 音下降（がっくり）
			{
				const double f = (vOver.t < 0.28) ? 220.0 : (vOver.t < 0.56) ? 164.8 : 110.0;
				vOver.ph += f / kRate;
				const double segT = std::fmod(vOver.t, 0.28);
				se += 0.16 * std::sin(6.2832 * vOver.ph) * std::exp(-4.0 * segT);
				vOver.t += 1.0 / kRate; if (vOver.t > 1.1) { vOver.on = false; }
			}
			if (vCoffee.on) // コーヒー提供: チン
			{
				se += 0.09 * (std::sin(6.2832 * 1250.0 * vCoffee.t) +
				              0.5 * std::sin(6.2832 * 1650.0 * vCoffee.t)) *
				      std::exp(-7.0 * vCoffee.t);
				vCoffee.t += 1.0 / kRate; if (vCoffee.t > 0.5) { vCoffee.on = false; }
			}
			if (vLevelUp.on) // レベルアップ: 2 音上昇のきらきらチャイム
			{
				const double f = (vLevelUp.t < 0.10) ? 784.0
					: (vLevelUp.t < 0.20) ? 1046.5 : 1318.5;
				vLevelUp.ph += f / kRate;
				se += 0.10 * std::sin(6.2832 * vLevelUp.ph) * std::exp(-5.0 * vLevelUp.t);
				se += 0.05 * std::sin(6.2832 * vLevelUp.ph * 2.0) * std::exp(-6.0 * vLevelUp.t);
				vLevelUp.t += 1.0 / kRate; if (vLevelUp.t > 0.45) { vLevelUp.on = false; }
			}
			if (vTspin.on) // T スピン: きゅいーん（上ずるレゾナンス + きらめき）
			{
				const double f = 420.0 * (1.0 + std::min(vTspin.t / 0.18, 1.0) * 1.6);
				vTspin.ph += f / kRate;
				se += 0.12 * ((std::fmod(vTspin.ph, 1.0) < 0.4) ? 1 : -1) * std::exp(-4.0 * vTspin.t);
				se += 0.06 * std::sin(6.2832 * vTspin.ph * 3.0) * std::exp(-5.0 * vTspin.t);
				vTspin.t += 1.0 / kRate; if (vTspin.t > 0.5) { vTspin.on = false; }
			}
			if (vFanfare.on) // テトリス/新記録ファンファーレ: 分散和音アルペジオ
			{
				static const int kFan[8] = {0, 4, 7, 12, 7, 12, 16, 19};
				const int step = std::min(static_cast<int>(vFanfare.t / 0.11), 7);
				vFanfare.ph += 523.25 * std::pow(2.0, kFan[step] / 12.0) / kRate;
				se += 0.11 * ((std::fmod(vFanfare.ph, 1.0) < 0.5) ? 1 : -1) * std::exp(-1.4 * vFanfare.t);
				se += 0.05 * std::sin(6.2832 * vFanfare.ph * 2.0) * std::exp(-1.8 * vFanfare.t);
				vFanfare.t += 1.0 / kRate; if (vFanfare.t > 1.0) { vFanfare.on = false; }
			}
			if (vDanger.on) // 危険警告: 2 連の鋭いビープ
			{
				const double seg = std::fmod(vDanger.t, 0.16);
				if (vDanger.t < 0.32)
				{
					se += 0.10 * ((std::fmod(880.0 * vDanger.t, 1.0) < 0.5) ? 1 : -1)
					      * std::exp(-10.0 * seg);
				}
				vDanger.t += 1.0 / kRate; if (vDanger.t > 0.34) { vDanger.on = false; }
			}
			// ── チップドラム: キック(拍頭) / スネア(裏拍) / ハット(毎 8 分) ──
			const double b8 = beatBase + noteTime;
			const int b8i = static_cast<int>(b8);
			if (b8i != lastB8) { lastB8 = b8i; kickPh = 0.0; }
			const double bt = (b8 - b8i) / eps; // この 8 分の経過秒
			double drum = 0.0;
			if ((b8i & 3) == 0) // キック（ピッチが沈む丸い音）
			{
				const double kf = 42.0 + 120.0 * std::exp(-bt * 26.0);
				kickPh += kf / kRate;
				drum += 0.20 * std::sin(6.2832 * kickPh) * std::exp(-8.0 * bt);
			}
			else if ((b8i & 3) == 2) // スネア（裏拍のぱしっ）
			{
				drum += 0.085 * noise * std::exp(-22.0 * bt);
				drum += 0.05 * std::sin(6.2832 * 190.0 * bt) * std::exp(-30.0 * bt);
			}
			drum += 0.035 * noise * std::exp(-70.0 * bt); // ハット
			drum *= 0.25 + 0.75 * w; // 元気がないとリズム隊も元気がない
			// オプションの音量を適用（BGM=メロディ+ドラム+エコー / SE=効果音）
			const double bgmV = g_bgmVol.load();
			const double seV = g_seVol.load();
			// ステレオミックス: ドライ中央 + ピンポンエコー（SE も薄く残響へ）
			const double dry = sample * env * vol * bgmV;
			const double seM = se * seV;
			const double drumM = drum * bgmV * 0.4;
			const double echoL = dlyL[dlyPos];
			const double echoR = dlyR[dlyPos];
			dlyL[dlyPos] = static_cast<float>(dry * 0.28 + seM * 0.12 + echoR * 0.36);
			dlyR[dlyPos] = static_cast<float>(echoL * 0.42);
			dlyPos = (dlyPos + 1) % kDly;
			const double mixL = std::clamp(dry + echoL + seM + drumM, -1.0, 1.0);
			const double mixR = std::clamp(dry + echoR + seM + drumM, -1.0, 1.0);
			out[s * 2]     = static_cast<short>(mixL * 32767.0 * 0.9);
			out[s * 2 + 1] = static_cast<short>(mixR * 32767.0 * 0.9);
			noteTime += eps / kRate;
			if (noteTime >= nt.len)
			{
				beatBase += nt.len; // 拍時計は音符の長さで進む
				noteTime = 0.0;
				noteIdx = (noteIdx + 1) % kNotes;
				++noteSeq;
			}
		}
}
} // namespace ft
