// How much of the heap is in use, counted as it is handed out: the game asks for it (mallinfo) all the time, and Android
// 4.1's own answer walks the whole heap. The linker sends every malloc and free of the game's here (--wrap, android/app/
// src/main/cpp/CMakeLists.txt); what the system's libraries take themselves isn't counted
#include "platform/android/android_compat.h"
// (forced into every file with its redirections on: off again here, where the C library itself is meant)
#undef fopen
#undef stat
#undef remove
#undef rename
#undef mkdir
#undef rmdir
#undef fmemopen
#undef mallinfo

#include <dlfcn.h>

extern "C"
{
void* __real_malloc(size_t n);
void* __real_calloc(size_t n, size_t each);
void* __real_realloc(void* p, size_t n);
void* __real_memalign(size_t align, size_t n);
void __real_free(void* p);
}

namespace
{
typedef size_t (*SizeOf)(const void*);
int s_used = 0;
SizeOf s_sizeOf = nullptr;

inline int sizeOf(const void* p) { return p && s_sizeOf ? (int)s_sizeOf(p) + 8 : 0; }
inline void* taken(void* p)
{
	__atomic_fetch_add(&s_used, sizeOf(p), __ATOMIC_RELAXED);
	return p;
}
}

extern "C"
{
void* __wrap_malloc(size_t n) { return taken(__real_malloc(n)); }
void* __wrap_calloc(size_t n, size_t each) { return taken(__real_calloc(n, each)); }
void* __wrap_memalign(size_t align, size_t n) { return taken(__real_memalign(align, n)); }
void* __wrap_realloc(void* p, size_t n)
{
	const int had = sizeOf(p);
	void* q = __real_realloc(p, n);
	if (q || n == 0)
		__atomic_fetch_add(&s_used, sizeOf(q) - had, __ATOMIC_RELAXED);
	return q;
}
void __wrap_free(void* p)
{
	if (!p)
		return;
	__atomic_fetch_sub(&s_used, sizeOf(p), __ATOMIC_RELAXED);
	__real_free(p);
}
}

// Not in Android 4.1's headers, but in its library, by one name or the other. Once the library is loaded only: 4.1's loader
// holds its lock over the constructors, and dlsym from one of them waits for it for ever
void heapCountStart()
{
	SizeOf f = (SizeOf)dlsym(RTLD_DEFAULT, "malloc_usable_size");
	s_sizeOf = f ? f : (SizeOf)dlsym(RTLD_DEFAULT, "dlmalloc_usable_size");
}

struct mallinfo android_mallinfo()
{
	struct mallinfo m;
	memset(&m, 0, sizeof(m));
	const int used = __atomic_load_n(&s_used, __ATOMIC_RELAXED);
	m.uordblks = used > 0 ? used : 0;
	return m;
}
