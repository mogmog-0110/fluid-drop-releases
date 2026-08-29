// fluidtetris: チュートリアルの進行（宣言は TutorialDirector.hpp）。
#include "TutorialDirector.hpp"

#include "Keys.hpp"

#include "FlowControl.hpp"
#include "TetrisAi.hpp"

namespace ft
{
void updateTutorial(GameState& gs, mitiru::module::InputSnapshot& snap)
{
	// ── 実入力を遮断し、配置ディレクタが自動で実演する ──
	// tutFrames を基準とする絶対タイムライン。説明中は cyc を固定して
	// 読ませ、フェーズの間だけ早送りでつなぐ
	if (gs.gstate != GState::Tutorial) { return; }

	const int zeroKeys[] = {ft::key::Left, ft::key::Right, ft::key::Up, ft::key::Down,
	                        ft::key::Space, 'X', 'Z', 'C', ft::key::Return};
	for (const int vk : zeroKeys) { snap.keysDown[vk] = 0; }
	// ── Phase A（tutFrames < 900）: 凍結帯で AI が本物のテトリスを打つ ──
	// frozenOcc を読んで最善手を選び、回転 → 横移動 → ハードドロップを
	// 数フレームおきに 1 手ずつ実行する（目で追える速さにするため）
	if (gs.tutFrames < 900)
	{
		gs.cycleFrames = 200; // カチカチを保持（AI が積む間は溶けない）
		if (gs.aiPlanSeq != gs.spawnSeq) { aiPlan(gs, gs.pieceType); gs.aiPlanSeq = gs.spawnSeq; }
		gs.tutHold = true;    // 既定はピースを上端で保持（位置決め中は落とさない）
		if ((gs.tutFrames % 6) == 0)
		{
			if (gs.pieceRot != gs.aiTargetRot)     { snap.keysDown['X'] = 1; }
			else if (gs.pieceCol < gs.aiTargetCol) { snap.keysDown[ft::key::Right] = 1; }
			else if (gs.pieceCol > gs.aiTargetCol) { snap.keysDown[ft::key::Left] = 1; }
			else { snap.keysDown[ft::key::Space] = 1; gs.tutHold = false; } // 確定→落とす
		}
	}
	else if (gs.tutFrames < 3180)
	{
		gs.tutHold = false;
	// ── Phase B: 溶解 → ゼリー → 液体 → 再結晶を順に早送りする ──
		static const struct { int t; int cyc; } kTutLine[] = {
			{900, 1200},   // カチカチ（AI 実演の締め）
			{1080, 2200},  // → 硬ゼリーへ
			{1500, 2200},  // 硬ゼリーを 7 秒ホールド
			{1680, 3300},  // → 柔ゼリーへ
			{2040, 3300},  // 柔ゼリーを 6 秒ホールド
			{2220, 4150},  // → 液体へ
			{2580, 4150},  // 液体を 6 秒ホールド
			{2800, 4500},  // → 再結晶へ
			{3180, 4500},  // 灰の大地を 6 秒ホールド
		};
		constexpr int kTutLineN =
			static_cast<int>(sizeof(kTutLine) / sizeof(kTutLine[0]));
		int prevT = 900, prevC = 1200;
		int cyc = kTutLine[kTutLineN - 1].cyc;
		for (int ki = 0; ki < kTutLineN; ++ki)
		{
			const auto& k = kTutLine[ki];
			if (gs.tutFrames <= k.t)
			{
				const float u = (k.t == prevT) ? 1.0f
					: static_cast<float>(gs.tutFrames - prevT) / (k.t - prevT);
				cyc = prevC + static_cast<int>((k.cyc - prevC) * u);
				break;
			}
			prevT = k.t; prevC = k.cyc;
		}
		gs.cycleFrames = cyc;
	}
	else
	{
		// ── Phase C: 鉄の上でテトリスを打つ。1 列消すと真下の鉄も崩れる ──
		gs.cycleFrames = 4400; // 再結晶後の凍結を保持（鉄が残る）
		if (gs.simFrozen)
		{
			if (gs.aiPlanSeq != gs.spawnSeq) { aiPlan(gs, gs.pieceType); gs.aiPlanSeq = gs.spawnSeq; }
			gs.tutHold = true;
			if ((gs.tutFrames % 6) == 0)
			{
				if (gs.pieceRot != gs.aiTargetRot)     { snap.keysDown['X'] = 1; }
				else if (gs.pieceCol < gs.aiTargetCol) { snap.keysDown[ft::key::Right] = 1; }
				else if (gs.pieceCol > gs.aiTargetCol) { snap.keysDown[ft::key::Left] = 1; }
				else { snap.keysDown[ft::key::Space] = 1; gs.tutHold = false; }
			}
		}
		else { gs.tutHold = false; }
	}
	++gs.tutFrames;
	if (gs.tutFrames > 4380) // 一周＋鉄の実演まで見せたら終了
	{
		resetGame(gs);
		gs.gstate = GState::Title;
	}
}

void updateDemo(GameState& gs, mitiru::module::InputSnapshot& snap)
{
	// 録画用デモでは cycleFrames を操作せず、自然な速度で相を一周させる。
	// AI は凍結中だけ操作する。
	const int zeroKeys[] = {ft::key::Left, ft::key::Right, ft::key::Up, ft::key::Down,
	                        ft::key::Space, 'X', 'Z', 'C', ft::key::Return};
	for (const int vk : zeroKeys) { snap.keysDown[vk] = 0; }
	if (gs.simFrozen)
	{
		if (gs.aiPlanSeq != gs.spawnSeq) { aiPlan(gs, gs.pieceType); gs.aiPlanSeq = gs.spawnSeq; }
		gs.tutHold = true;
		if ((gs.totalFrames % 6) == 0)
		{
			if (gs.pieceRot != gs.aiTargetRot)     { snap.keysDown['X'] = 1; }
			else if (gs.pieceCol < gs.aiTargetCol) { snap.keysDown[ft::key::Right] = 1; }
			else if (gs.pieceCol > gs.aiTargetCol) { snap.keysDown[ft::key::Left] = 1; }
			else { snap.keysDown[ft::key::Space] = 1; gs.tutHold = false; }
		}
	}
	else { gs.tutHold = false; }
}
} // namespace ft
