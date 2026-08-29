// fluidtetris: ゲームパッドの割り当て（宣言は PadMapping.hpp）。
#include "PadMapping.hpp"

#include "Keys.hpp"

namespace ft
{
bool inMenuNav(const GameState& gs)
{
	return gs.gstate == GState::Title || gs.gstate == GState::Ask ||
	       gs.gstate == GState::Controls || gs.gstate == GState::Options ||
	       gs.gstate == GState::Paused || gs.gstate == GState::Result;
}

void applyPad(const PadState& pad, bool menuNav, mitiru::module::InputSnapshot& snap)
{
	namespace gp = mitiru::module::gamepad;
	const std::uint32_t d = pad.buttons;
	auto onIf = [&](int vk, bool cond) {
		if (cond) { snap.keysDown[vk] = 1; }
	};
	onIf(key::Left, (d & gp::DPadLeft) != 0 || pad.leftX < -0.5f);
	onIf(key::Right, (d & gp::DPadRight) != 0 || pad.leftX > 0.5f);
	onIf(key::Down, (d & gp::DPadDown) != 0 || pad.leftY < -0.5f);
	// 十字上はメニューではカーソル上、プレイ中はハードドロップ
	if (menuNav) { onIf(key::Up, (d & gp::DPadUp) != 0 || pad.leftY > 0.5f); }
	else { onIf(key::Space, (d & gp::DPadUp) != 0); }
	onIf('X', (d & gp::A) != 0);              // × = 右回転
	onIf('Z', (d & gp::B) != 0);              // ○ = 左回転
	onIf(key::Space, (d & gp::Y) != 0);       // △ = ハード落下
	onIf('C', (d & (gp::LB | gp::RB)) != 0);  // L1/R1 = ホールド
	onIf(key::Return, (d & gp::Start) != 0);  // OPTIONS = 決定
	onIf(key::Escape, (d & gp::Back) != 0);   // SHARE = 終了
}
} // namespace ft
