// platform/display.hpp on Android: where the two old screens go on the one, and the frame's times. (The layout is the Vita's:
// platform/vita/display.cpp)
#include <citro2d.h>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "platform/android/gles.hpp"
#include "platform/console.hpp"
#include "platform/display.hpp"
#include "platform/gpumem.hpp"
#include "platform/sys.hpp"
#include "components/debug/debuglog.hpp"

namespace
{
const int kW = Gles::kScreenW, kH = Gles::kScreenH;
u64 s_fpsSince = 0;
int s_frames = 0;
float s_fps = 0.0f, s_workPeak = 0.0f, s_workShown = 0.0f, s_peakShown = 0.0f;
}

bool diagInit()
{
	s_fpsSince = sysTick();
	return Gles::init();
}
void diagExit() { Gles::shutdown(); }
void diagNoteWork(float) {}
// (no OpenGL: nothing to show the log on; logcat has it)
void diagFrame() { sysSleepNs(16000000); }

static DisplayLayout s_layout = DISPLAY_TITLE;
void displayLayout(DisplayLayout l) { s_layout = l; }
// (320 x 240 of the game's units)
DisplayRect displayPanel()
{
	if (s_layout == DISPLAY_PLAY)
		return { 0.0f, 0.0f, (float)kW, (float)kH };
	if (s_layout == DISPLAY_MENU)
		return { (float)kW - 512.0f - 8.0f, 80.0f, 512.0f, 384.0f };
	return { 200.0f, 116.0f, 560.0f, 420.0f };
}

DisplayRect displayTouchUnits()
{
	if (s_layout == DISPLAY_PLAY)
		return { 0.0f, 0.0f, (float)kW, (float)kH };
	return { 0.0f, 0.0f, 320.0f, 240.0f };
}

// (400 x 240 of them)
DisplayRect displayTop()
{
	if (s_layout == DISPLAY_MENU)
		return { 8.0f, 80.0f, 424.0f, 254.0f };
	return { 0.0f, 0.0f, (float)kW, (float)kH };
}

static u64 s_workSince = 0, s_workSum = 0, s_waitSum = 0, s_workTicks = 0;
static u64 s_stopped = 0;

void diagWorkStart()
{
	s_workSince = sysTick();
	if (s_stopped)
		s_waitSum += s_workSince - s_stopped;
	s_stopped = 0;
}

void diagWorkStop()
{
	u64 now = sysTick();
	if (s_workSince)
		s_workTicks += now - s_workSince;
	s_workSince = 0;
	s_stopped = now;
}

static float s_waitShown = 0.0f;
void diagFrameDone(bool shown)
{
	if (!shown)
		return;
	float ms = sysTicksToMs(s_workTicks);
	s_workPeak = fmaxf(s_workPeak, ms);
	s_workSum += s_workTicks;
	s_workTicks = 0;
	s_frames++;
	u64 now = sysTick();
	if (now - s_fpsSince < kSysTickHz)
		return;
	s_fps = s_frames * (float)kSysTickHz / (float)(now - s_fpsSince);
	s_workShown = sysTicksToMs(s_workSum) / s_frames;
	s_waitShown = sysTicksToMs(s_waitSum) / s_frames;
	s_peakShown = s_workPeak;
	logf("display: %.1f fps, cpu %.2f ms (peak %.1f), waits %.2f ms", s_fps, s_workShown, s_peakShown, s_waitShown);
	s_frames = 0;
	s_fpsSince = now;
	s_workSum = s_waitSum = 0;
	s_workPeak = 0.0f;
}

void diagOverlay()
{
	if (g_picture.stats < 0)
	{
		// (drawn over the title too, before the game reads its settings. No setting yet: overlay.txt, if it is there)
		FILE* dev = fopen("ux0:data/vitawind/overlay.txt", "r");
		g_picture.stats = dev != nullptr;
		if (dev)
			fclose(dev);
		if (FILE* f = fopen("ux0:data/vitawind/settings.txt", "r"))
		{
			char line[64];
			while (fgets(line, sizeof(line), f))
				if (strncmp(line, "stats=", 6) == 0)
					g_picture.stats = strncmp(line + 6, "on", 2) == 0;
			fclose(f);
		}
	}
	if (!g_picture.stats)
		return;
	char line[160];
	snprintf(line, sizeof(line), "%.0f fps  cpu %.1f (%.1f)  wait %.1f ms  verts %lu MB free  tex %lu MB", s_fps, s_workShown,
		s_peakShown, s_waitShown, gpuMemAvail() >> 20, Gles::textureBytes() >> 20);
	C2D_SceneBegin(C2D_Canvas());
	C2D_ClipOff();
	C2D_ViewReset();
	C2D_DrawRectSolid(0, 0, 0, 620, 22, C2D_Color32(0, 0, 0, 150));
	const C2D_Text t = { line };
	C2D_DrawText(&t, C2D_WithColor, 6, 2, 0, 0.6f, 0.6f, C2D_Color32(232, 200, 112, 255));
}
