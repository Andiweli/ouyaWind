#pragma once

// The Android side of the game (platform/android/app.cpp): the activity's calls in, and what the game asks of it. The game
// runs on a thread of its own, its main thread; the activity's own thread only hands things over
#include <jni.h>
#include <android/native_window.h>
#include <string>

#include "platform/sys.hpp"

// This thread's Java environment (the thread joined to the machine the first time)
JNIEnv* appJni();
jclass appClass();

// The surface to draw on now (a reference of the caller's: ANativeWindow_release), or nullptr while there is none; serial
// counts the changes. appWindowDone: the caller let go of the one before
ANativeWindow* appWindow(int& serial);
void appWindowDone(int serial);
bool appPaused();
bool appQuitting();
void appWaitChange(int ms);

// The pad as the activity last heard of it
struct AppPad
{
	u32 buttons = 0;                 // KEY_ bits (platform/pad.hpp)
	float lx = 0, ly = 0, rx = 0, ry = 0, l2 = 0, r2 = 0, hatX = 0, hatY = 0;
};
AppPad appPad();
// The bits pressed since the last call, so that a press and its release between two frames isn't lost
u32 appPadPressed();

// The display's refreshes, counted while asked for (Choreographer). appVsyncWait: until the count is `until` or `ms` have gone
// by; returns the count
void appVsyncOn(bool on);
unsigned appVsyncWait(unsigned until, int ms);

void heapCountStart();              // (platform/android/heap.cpp)
void audioOutPause(bool paused);

// ouya.txt in the game's folder: "name=value" lines
std::string appConfig(const char* name, const char* otherwise);
int appConfigInt(const char* name, int otherwise);
