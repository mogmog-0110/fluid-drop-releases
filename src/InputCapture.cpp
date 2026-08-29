// fluidtetris: 実入力のスナップショット構築（宣言は InputCapture.hpp）。
// キーボード（GetAsyncKeyState）、XInput、SDL_GameController、マウスを
// InputSnapshot のキー状態へ合成する。
#include "InputCapture.hpp"

#include <cstdint>

#include <Xinput.h>

#include <mitiru/input/SdlGamepadInput.hpp>

#include "Debug.hpp"
#include "PadMapping.hpp"

namespace ft
{
namespace
{
std::uint8_t key(int vk)
{
	return (GetAsyncKeyState(vk) & 0x8000) ? 1 : 0;
}

void captureKeyboard(mitiru::module::InputSnapshot& snap)
{
	snap.keysDown[VK_ESCAPE] = key(VK_ESCAPE);
	snap.keysDown[VK_LEFT] = key(VK_LEFT);
	snap.keysDown[VK_RIGHT] = key(VK_RIGHT);
	snap.keysDown[VK_UP] = key(VK_UP);
	snap.keysDown[VK_DOWN] = key(VK_DOWN);
	snap.keysDown[VK_SPACE] = key(VK_SPACE);
	snap.keysDown[VK_RETURN] = key(VK_RETURN); // タイトル/リザルトの決定
	snap.keysDown['P'] = key('P');
	snap.keysDown['X'] = key('X'); // 右回転（↑ と同じ）
	snap.keysDown['Z'] = key('Z'); // 左回転
	snap.keysDown['C'] = key('C'); // ホールド
}

// 未接続時は、負荷の高い XInputGetState の全スロット走査を 1 秒間隔に制限する
bool pollXinput(XINPUT_STATE& pad)
{
	static int padSlot = -1; // 接続スロット（-1 = 未接続）
	static int padRetry = 60;
	bool padNow = false;
	if (padSlot >= 0)
	{
		padNow = (XInputGetState(static_cast<DWORD>(padSlot), &pad) == ERROR_SUCCESS);
		if (!padNow)
		{
			dbglog("gamepad: disconnected (slot %d)\n", padSlot);
			padSlot = -1;
		}
	}
	else if (++padRetry >= 60)
	{
		padRetry = 0;
		for (DWORD slot = 0; slot < 4; ++slot)
		{
			if (XInputGetState(slot, &pad) == ERROR_SUCCESS)
			{
				padSlot = static_cast<int>(slot);
				padNow = true;
				dbglog("gamepad: connected (slot %d)\n", padSlot);
				break;
			}
		}
	}
	return padNow;
}

void captureXinput(GameState& gs, mitiru::module::InputSnapshot& snap, bool menuNav)
{
	XINPUT_STATE pad = {};
	const bool padNow = pollXinput(pad);
	gs.padXi = padNow;
	if (!padNow) { return; }
	namespace gp = mitiru::module::gamepad;
	const auto& g = pad.Gamepad;
	static const struct { WORD xi; std::uint32_t bit; } kMap[] = {
		{XINPUT_GAMEPAD_DPAD_LEFT, gp::DPadLeft},
		{XINPUT_GAMEPAD_DPAD_RIGHT, gp::DPadRight},
		{XINPUT_GAMEPAD_DPAD_UP, gp::DPadUp},
		{XINPUT_GAMEPAD_DPAD_DOWN, gp::DPadDown},
		{XINPUT_GAMEPAD_A, gp::A}, {XINPUT_GAMEPAD_B, gp::B},
		{XINPUT_GAMEPAD_Y, gp::Y},
		{XINPUT_GAMEPAD_LEFT_SHOULDER, gp::LB},
		{XINPUT_GAMEPAD_RIGHT_SHOULDER, gp::RB},
		{XINPUT_GAMEPAD_START, gp::Start}, {XINPUT_GAMEPAD_BACK, gp::Back},
	};
	PadState st;
	for (const auto& m : kMap)
	{
		if ((g.wButtons & m.xi) != 0) { st.buttons |= m.bit; }
	}
	st.leftX = g.sThumbLX / 32768.0f;
	st.leftY = g.sThumbLY / 32768.0f;
	applyPad(st, menuNav, snap);
}

// XInput 非対応パッド（DS4/DS5 等）。XInput とは OR で並走する。
// 割り当ては src/PadMapping が持つ
void captureSdlPad(GameState& gs, mitiru::module::InputSnapshot& snap, bool menuNav)
{
	static mitiru::input::SdlGamepadInput sdlPad;
	sdlPad.update();
	gs.padSdlOn = sdlPad.connected();
	if (!gs.padSdlOn) { return; }
	namespace gp = mitiru::module::gamepad;
	PadState st;
	st.buttons = sdlPad.buttonsDown();
	st.leftX = sdlPad.axis(gp::LeftStickX);
	st.leftY = sdlPad.axis(gp::LeftStickY);
	applyPad(st, menuNav, snap);
	sdlPad.endTick();
}
} // namespace

void captureInput(GameState& gs, HWND hwnd, mitiru::module::InputSnapshot& snap)
{
	const bool focused = (GetForegroundWindow() == hwnd);
	if (!focused)
	{
		snap.mouseX = -1.0f;
		snap.mouseY = -1.0f;
		return;
	}
	captureKeyboard(snap);
	const bool menuNav = inMenuNav(gs);
	captureXinput(gs, snap, menuNav);
	captureSdlPad(gs, snap, menuNav);
	snap.mouseButtonsDown[0] = key(VK_LBUTTON);
	snap.mouseButtonsDown[1] = key(VK_RBUTTON);
	POINT cur;
	GetCursorPos(&cur);
	ScreenToClient(hwnd, &cur);
	snap.mouseX = static_cast<float>(cur.x);
	snap.mouseY = static_cast<float>(cur.y);
}
} // namespace ft
