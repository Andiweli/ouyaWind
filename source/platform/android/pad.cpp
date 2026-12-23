// platform/pad.hpp on Android: the OUYA's controller (or any other), as the activity hears it (platform/android/app.cpp)
#include "platform/pad.hpp"
#include "platform/android/app.hpp"

namespace
{
u32 s_held = 0, s_down = 0, s_up = 0;
PadStick s_left = {}, s_right = {};

s16 axis(float v) { return (s16)(std::max(-1.0f, std::min(1.0f, v)) * 150.0f); }

u32 stickBits(PadStick s, u32 right, u32 left, u32 up, u32 down)
{
	const int kPush = 40;
	return (s.dx > kPush ? right : 0) | (s.dx < -kPush ? left : 0) | (s.dy > kPush ? up : 0) | (s.dy < -kPush ? down : 0);
}
}

void padInit() {}

void padScan()
{
	const AppPad p = appPad();
	u32 held = p.buttons | appPadPressed();
	s_left = { axis(p.lx), axis(-p.ly) };
	s_right = { axis(p.rx), axis(-p.ry) };
	held |= stickBits(s_left, KEY_CPAD_RIGHT, KEY_CPAD_LEFT, KEY_CPAD_UP, KEY_CPAD_DOWN);
	held |= stickBits(s_right, KEY_CSTICK_RIGHT, KEY_CSTICK_LEFT, KEY_CSTICK_UP, KEY_CSTICK_DOWN);
	held |= (p.l2 > 0.4f ? KEY_ZL : 0) | (p.r2 > 0.4f ? KEY_ZR : 0);
	held |= (p.hatX > 0.5f ? KEY_DRIGHT : 0) | (p.hatX < -0.5f ? KEY_DLEFT : 0) | (p.hatY > 0.5f ? KEY_DDOWN : 0) | (p.hatY < -0.5f ? KEY_DUP : 0);
	s_down = held & ~s_held;
	s_up = s_held & ~held;
	s_held = held;
}

u32 padDown() { return s_down; }
u32 padHeld() { return s_held; }
u32 padUp() { return s_up; }
PadStick padLeftStick() { return s_left; }
PadStick padRightStick() { return s_right; }
PadTouch padTouch() { return { 0, 0 }; }

// (no motion sensors in the controller)
void padMotionStart() {}
void padMotionStop() {}
bool padGyroDps(float out[3]) { out[0] = out[1] = out[2] = 0.0f; return false; }
bool padAccel(float out[3]) { out[0] = out[2] = 0.0f; out[1] = -512.0f; return false; }
