// platform/android/app.hpp: the activity's side (android/app/src/main/java/com/ast/ouyawind/MainActivity.java)
#include "components/lang/lang.hpp"
#include "platform/android/app.hpp"
#include "platform/android/files.hpp"
#include "platform/pad.hpp"
#include "platform/platform.hpp"
#include "platform/textinput.hpp"
#include "mwgui/widgets.hpp"
#include "mwsound/soundmanagerimp.hpp"
#include "mwgui/brand.hpp"
#include "components/debug/debuglog.hpp"

#include <android/log.h>
#include <android/native_window_jni.h>
#include <errno.h>
#include <pthread.h>
#include <sys/time.h>
#include <unistd.h>

namespace
{
JavaVM* s_vm = nullptr;
jclass s_class = nullptr;
pthread_key_t s_joined;

pthread_mutex_t s_m = PTHREAD_MUTEX_INITIALIZER;
pthread_cond_t s_c = PTHREAD_COND_INITIALIZER;
ANativeWindow* s_window = nullptr;
int s_serial = 0, s_doneSerial = 0;
bool s_paused = true, s_quit = false, s_started = false;
AppPad s_pad;
u32 s_pressed = 0;
unsigned s_refreshes = 0;

struct Lock
{
	Lock() { pthread_mutex_lock(&s_m); }
	~Lock() { pthread_mutex_unlock(&s_m); }
};

void waitMs(int ms)
{
	timeval v;
	gettimeofday(&v, nullptr);
	const u64 end = (u64)v.tv_sec * 1000000ULL + (u64)v.tv_usec + (u64)ms * 1000ULL;
	timespec t = { (time_t)(end / 1000000ULL), (long)(end % 1000000ULL) * 1000 };
	pthread_cond_timedwait(&s_c, &s_m, &t);
}

void leaveJava(void*) { s_vm->DetachCurrentThread(); }

void* gameThread(void*)
{
	sysInit();
	appMain();
	__android_log_print(ANDROID_LOG_INFO, "ouyaWind", "the game ended");
	{
		Lock l;
		s_quit = true;
		pthread_cond_broadcast(&s_c);
	}
	JNIEnv* env = appJni();
	env->CallStaticVoidMethod(s_class, env->GetStaticMethodID(s_class, "gameEnded", "()V"));
	return nullptr;
}

u32 keyBit(int code)
{
	switch (code)
	{
	case 96: case 23: case 66: return KEY_A;         // O (A elsewhere), D-pad centre, Enter
	case 97: case 4: return KEY_B;                   // A (B elsewhere), Back
	case 99: return KEY_Y;                           // U
	case 100: return KEY_X;                          // Y
	case 102: return KEY_L;
	case 103: return KEY_R;
	case 104: return KEY_ZL;
	case 105: return KEY_ZR;
	case 106: case 107: case 109: return KEY_SELECT; // L3, R3, Select
	case 108: case 82: return KEY_START;             // Start, the OUYA's own button
	case 19: return KEY_DUP;
	case 20: return KEY_DDOWN;
	case 21: return KEY_DLEFT;
	case 22: return KEY_DRIGHT;
	default: return 0;
	}
}
}

JNIEnv* appJni()
{
	JNIEnv* env = nullptr;
	if (s_vm->GetEnv((void**)&env, JNI_VERSION_1_6) == JNI_OK)
		return env;
	s_vm->AttachCurrentThread(&env, nullptr);
	pthread_setspecific(s_joined, env);
	return env;
}
jclass appClass() { return s_class; }

ANativeWindow* appWindow(int& serial)
{
	Lock l;
	serial = s_serial;
	if (s_window)
		ANativeWindow_acquire(s_window);
	return s_window;
}
void appWindowDone(int serial)
{
	Lock l;
	s_doneSerial = serial;
	pthread_cond_broadcast(&s_c);
}
bool appPaused() { Lock l; return s_paused; }
bool appQuitting() { Lock l; return s_quit; }
void appWaitChange(int ms) { Lock l; waitMs(ms); }
AppPad appPad() { Lock l; return s_pad; }
u32 appPadPressed()
{
	Lock l;
	const u32 p = s_pressed;
	s_pressed = 0;
	return p;
}

void appVsyncOn(bool on)
{
	JNIEnv* env = appJni();
	env->CallStaticVoidMethod(s_class, env->GetStaticMethodID(s_class, "wantRefreshes", "(Z)V"), (jboolean)on);
}
unsigned appVsyncWait(unsigned until, int ms)
{
	const u64 end = sysTick() + (u64)ms * (kSysTickHz / 1000);
	Lock l;
	while ((int)(until - s_refreshes) > 0 && !s_paused)
	{
		const u64 now = sysTick();
		if (now >= end)
			break;
		waitMs((int)((end - now) * 1000 / kSysTickHz) + 1);
	}
	return s_refreshes;
}

void platformRunOver() {}
bool platformFailFast() { return false; }

// ---- the activity's calls

extern "C"
{
JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM* vm, void*)
{
	s_vm = vm;
	pthread_key_create(&s_joined, leaveJava);
	JNIEnv* env = nullptr;
	if (vm->GetEnv((void**)&env, JNI_VERSION_1_6) != JNI_OK)
		return -1;
	s_class = (jclass)env->NewGlobalRef(env->FindClass("com/ast/ouyawind/MainActivity"));
	return JNI_VERSION_1_6;
}

JNIEXPORT void JNICALL Java_com_ast_ouyawind_MainActivity_nativeStart(JNIEnv* env, jclass, jstring storage, jstring language)
{
	if (s_started)
		return;
	s_started = true;
	heapCountStart();
	const char* dir = env->GetStringUTFChars(storage, nullptr);
	filesInit(dir);
	env->ReleaseStringUTFChars(storage, dir);
	const char* iso = env->GetStringUTFChars(language, nullptr);
	langSystem(appConfig("language", iso).c_str());
	env->ReleaseStringUTFChars(language, iso);
	pthread_attr_t a;
	pthread_attr_init(&a);
	pthread_attr_setstacksize(&a, 2 * 1024 * 1024);
	pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
	pthread_t t;
	pthread_create(&t, &a, gameThread, nullptr);
	pthread_attr_destroy(&a);
}

// (waits until the game let go of the one before: Android takes it back when this returns)
JNIEXPORT void JNICALL Java_com_ast_ouyawind_MainActivity_nativeSurface(JNIEnv* env, jclass, jobject surface)
{
	ANativeWindow* w = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
	Lock l;
	if (s_window)
		ANativeWindow_release(s_window);
	s_window = w;
	const int serial = ++s_serial;
	pthread_cond_broadcast(&s_c);
	for (int i = 0; !w && i < 20 && s_started && !s_quit && s_doneSerial != serial; i++)
		waitMs(100);
}

JNIEXPORT void JNICALL Java_com_ast_ouyawind_MainActivity_nativePause(JNIEnv*, jclass, jboolean paused)
{
	{
		Lock l;
		s_paused = paused;
		s_pad = AppPad();
		pthread_cond_broadcast(&s_c);
	}
	audioOutPause(paused);
}

JNIEXPORT void JNICALL Java_com_ast_ouyawind_MainActivity_nativeVsync(JNIEnv*, jclass)
{
	Lock l;
	s_refreshes++;
	pthread_cond_broadcast(&s_c);
}

JNIEXPORT jboolean JNICALL Java_com_ast_ouyawind_MainActivity_nativeKey(JNIEnv*, jclass, jint code, jboolean down)
{
	const u32 bit = keyBit(code);
	if (!bit)
		return JNI_FALSE;
	Lock l;
	if (down)
		s_pad.buttons |= bit, s_pressed |= bit;
	else
		s_pad.buttons &= ~bit;
	return JNI_TRUE;
}

JNIEXPORT void JNICALL Java_com_ast_ouyawind_MainActivity_nativeAxes(JNIEnv*, jclass, jfloat lx, jfloat ly, jfloat rx, jfloat ry,
	jfloat l2, jfloat r2, jfloat hatX, jfloat hatY)
{
	Lock l;
	s_pad.lx = lx, s_pad.ly = ly, s_pad.rx = rx, s_pad.ry = ry;
	s_pad.l2 = l2, s_pad.r2 = r2, s_pad.hatX = hatX, s_pad.hatY = hatY;
}
}

// ---- text entry: a dialog of the activity's over the game, which goes on drawing behind it

bool textInput(char* out, size_t outSize, const char* hint, const char* initial, TextInputKind kind, int maxChars, bool notBlank)
{
	if (!out || outSize == 0)
		return false;
	out[0] = 0;
	JNIEnv* env = appJni();
	const jmethodID show = env->GetStaticMethodID(s_class, "showText", "([B[BZIZ)V");
	const jmethodID answer = env->GetStaticMethodID(s_class, "textAnswer", "()[B");
	const jmethodID state = env->GetStaticMethodID(s_class, "textState", "()I");
	auto bytes = [&](const char* s) {
		const jsize n = (jsize)strlen(s);
		jbyteArray a = env->NewByteArray(n);
		env->SetByteArrayRegion(a, 0, n, (const jbyte*)s);
		return a;
	};
	jbyteArray h = bytes(hint ? hint : ""), i = bytes(initial ? initial : "");
	env->CallStaticVoidMethod(s_class, show, h, i, (jboolean)(kind == TEXT_INPUT_NUMBER), (jint)(maxChars > 0 ? maxChars : 500), (jboolean)notBlank);
	env->DeleteLocalRef(h);
	env->DeleteLocalRef(i);
	int done = 0;
	while (!(done = env->CallStaticIntMethod(s_class, state)) && !appQuitting())
	{
		audioUpdate();
		UiInput none = {};
		uiBeginFrame(none);
		C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
		C3D_RenderTargetClear(C2D_Canvas(), C3D_CLEAR_ALL, 0x000000FF, 0);
		C2D_SceneBegin(C2D_Canvas());
		uiRect(0, 0, Brand::kW, Brand::kH, Brand::kNight);
		Brand::text(Brand::kW / 2, 40, 1.0f, Brand::kBone, hint ? hint : "", 0);
		uiRect(Brand::kW / 2 - 160, 84, 320, 1, Brand::kBronze);
		g_mainFrames++;
		C3D_FrameEnd(0);
	}
	const bool entered = done == 1;
	if (entered)
		if (jbyteArray a = (jbyteArray)env->CallStaticObjectMethod(s_class, answer))
		{
			const size_t n = std::min((size_t)env->GetArrayLength(a), outSize - 1);
			env->GetByteArrayRegion(a, 0, (jsize)n, (jbyte*)out);
			out[n] = 0;
			// (cut within a letter: the rest of it goes)
			if ((size_t)env->GetArrayLength(a) > n)
			{
				size_t end = n;
				while (end > 0 && ((u8)out[end] & 0xC0) == 0x80)
					end--;
				out[end] = 0;
			}
			env->DeleteLocalRef(a);
		}
	// (the button that closed it is the dialog's, not the game's)
	appPadPressed();
	padScan();
	return entered;
}
