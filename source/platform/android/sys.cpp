// platform/sys.hpp on Android: pthreads, the monotonic clock. (Files: platform/android/files.cpp)
#include "platform/sys.hpp"

#include <errno.h>
#include <pthread.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <cstring>
#include <new>

static_assert(sizeof(pthread_mutex_t) <= sizeof(SysLock::work), "SysLock's room for the mutex");

static pthread_t s_mainThread;

void sysInit() { s_mainThread = pthread_self(); }
bool sysIsMainThread() { return pthread_equal(pthread_self(), s_mainThread); }
uintptr_t sysThreadSelf() { return (uintptr_t)pthread_self(); }

// (what the game's own checks take the heap to be, the Vita's: Android has no such line, its limit is the console's memory)
size_t sysHeapBytes() { return (size_t)192 << 20; }

u64 sysTick()
{
	timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (u64)t.tv_sec * 1000000ULL + (u64)t.tv_nsec / 1000;
}

u64 sysTimeMs()
{
	// (local time: the zone's offset looked up once a minute, localtime reads the zone's file)
	static volatile long s_offset = 0;
	static volatile time_t s_offsetAt = 0;
	timeval v;
	gettimeofday(&v, nullptr);
	if (!s_offsetAt || v.tv_sec - s_offsetAt > 60 || v.tv_sec < s_offsetAt)
	{
		tm local;
		time_t now = v.tv_sec;
		localtime_r(&now, &local);
		s_offset = local.tm_gmtoff;
		s_offsetAt = now;
	}
	return (2208988800ULL + (u64)v.tv_sec + (s64)s_offset) * 1000ULL + (u64)v.tv_usec / 1000;
}

void sysSleepNs(s64 ns)
{
	if (ns <= 0)
	{
		sched_yield();
		return;
	}
	timespec t = { (time_t)(ns / 1000000000LL), (long)(ns % 1000000000LL) };
	nanosleep(&t, nullptr);
}

// ---- locks: made on first use, so a zeroed one is ready

static void lockMake(volatile int* state, unsigned char* work, bool recursive)
{
	int expected = 0;
	if (__atomic_compare_exchange_n(state, &expected, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
	{
		pthread_mutexattr_t a;
		pthread_mutexattr_init(&a);
		pthread_mutexattr_settype(&a, recursive ? PTHREAD_MUTEX_RECURSIVE : PTHREAD_MUTEX_NORMAL);
		pthread_mutex_init((pthread_mutex_t*)work, &a);
		pthread_mutexattr_destroy(&a);
		__atomic_store_n(state, 2, __ATOMIC_RELEASE);
		return;
	}
	while (__atomic_load_n(state, __ATOMIC_ACQUIRE) != 2)
		sched_yield();
}
static inline void lockReady(volatile int* state, unsigned char* work, bool recursive)
{
	if (__atomic_load_n(state, __ATOMIC_ACQUIRE) != 2)
		lockMake(state, work, recursive);
}

void sysLockInit(SysLock* l)
{
	if (__atomic_load_n(&l->state, __ATOMIC_ACQUIRE) != 2)
		memset(l, 0, sizeof(*l));
}
void sysLock(SysLock* l) { lockReady(&l->state, l->work, false); pthread_mutex_lock((pthread_mutex_t*)l->work); }
void sysUnlock(SysLock* l) { pthread_mutex_unlock((pthread_mutex_t*)l->work); }
bool sysTryLock(SysLock* l) { lockReady(&l->state, l->work, false); return pthread_mutex_trylock((pthread_mutex_t*)l->work) == 0; }
void sysLock(SysRecursiveLock* l) { lockReady(&l->state, l->work, true); pthread_mutex_lock((pthread_mutex_t*)l->work); }
void sysUnlock(SysRecursiveLock* l) { pthread_mutex_unlock((pthread_mutex_t*)l->work); }

// ---- events

namespace
{
struct Signal
{
	pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER;
	pthread_cond_t c = PTHREAD_COND_INITIALIZER;
	bool on = false;
	void raise()
	{
		pthread_mutex_lock(&m);
		on = true;
		pthread_cond_broadcast(&c);
		pthread_mutex_unlock(&m);
	}
	bool wait(s64 timeoutNs)
	{
		pthread_mutex_lock(&m);
		if (timeoutNs < 0)
			while (!on)
				pthread_cond_wait(&c, &m);
		else
		{
			timeval v;
			gettimeofday(&v, nullptr);
			const u64 end = (u64)v.tv_sec * 1000000000ULL + (u64)v.tv_usec * 1000ULL + (u64)timeoutNs;
			timespec t = { (time_t)(end / 1000000000ULL), (long)(end % 1000000000ULL) };
			while (!on && pthread_cond_timedwait(&c, &m, &t) != ETIMEDOUT)
			{
			}
		}
		const bool r = on;
		pthread_mutex_unlock(&m);
		return r;
	}
};
static_assert(sizeof(int) >= sizeof(void*), "SysEvent keeps a pointer in its id: a 32-bit build only");
}

void sysEventInit(SysEvent* e)
{
	e->id = (int)(intptr_t)new Signal();
	e->state = 2;
}
void sysEventSignal(SysEvent* e)
{
	if (e->state == 2)
		((Signal*)(intptr_t)e->id)->raise();
}
bool sysEventWait(SysEvent* e, s64 timeoutNs) { return e->state == 2 && ((Signal*)(intptr_t)e->id)->wait(timeoutNs); }
void sysEventFree(SysEvent* e)
{
	if (e->state == 2)
		delete (Signal*)(intptr_t)e->id;
	e->state = 0;
}

// ---- threads

struct SysThread
{
	pthread_t id;
	void (*fn)(void*);
	void* arg;
	int nice;
	Signal ended;
	bool joined = false;
};

static void* threadEntry(void* p)
{
	SysThread* t = (SysThread*)p;
	setpriority(PRIO_PROCESS, gettid(), t->nice);
	t->fn(t->arg);
	t->ended.raise();
	return nullptr;
}

// (the core is the system's to choose: the OUYA's four are free, and it puts them to sleep and wakes them as it likes)
SysThread* sysThreadCreate(void (*fn)(void*), void* arg, size_t stackBytes, int priorityBelow, SysCore, const char*)
{
	SysThread* t = new (std::nothrow) SysThread();
	if (!t)
		return nullptr;
	t->fn = fn;
	t->arg = arg;
	t->nice = priorityBelow <= 0 ? priorityBelow * 2 : priorityBelow > 60 ? 10 : priorityBelow > 8 ? 5 : 2;
	pthread_attr_t a;
	pthread_attr_init(&a);
	pthread_attr_setstacksize(&a, (std::max(stackBytes, (size_t)256 * 1024) + 4095) & ~(size_t)4095);
	const int r = pthread_create(&t->id, &a, threadEntry, t);
	pthread_attr_destroy(&a);
	if (r != 0)
	{
		delete t;
		return nullptr;
	}
	return t;
}
bool sysThreadJoin(SysThread* t, s64 timeoutNs)
{
	if (!t || t->joined)
		return true;
	if (!t->ended.wait(timeoutNs))
		return false;
	pthread_join(t->id, nullptr);
	t->joined = true;
	return true;
}
void sysThreadFree(SysThread* t)
{
	if (!t)
		return;
	sysThreadJoin(t, -1);
	delete t;
}
