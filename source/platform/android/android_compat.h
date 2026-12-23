// Force-included into every C++ file of the Android (OUYA) build. The game names its files as the Vita does
// ("ux0:data/vitawind/..."): the calls that take a path go through androidPath here, as the PC test build's do
// (tools/test/native/stub/native_compat.h). What Android 4.1's C library lacks of newlib's is filled in.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include <deque>
#include <list>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <fstream>
#include <zlib.h>
#undef far              // (its zconf.h leaves one behind: a name of the game's)
#include <dirent.h>
#include <malloc.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

// (a path of the console's as Android's: valid until this thread's eighth call after it)
const char* androidPath(const char* path);
FILE* android_fopen(const char* path, const char* mode);
int android_stat(const char* path, struct stat* st);
int android_remove(const char* path);
int android_rename(const char* from, const char* to);
int android_mkdir(const char* path, int mode);
int android_rmdir(const char* path);

// remove() is also std::remove(first, last, value): the helpers sort the two apart
namespace std { template<class I, class T> I android_remove_dispatch(I a, I b, const T& v) { return std::remove(a, b, v); }
	inline int android_remove_dispatch(const char* p) { return android_remove(p); } }
template<class I, class T> I android_remove_dispatch(I a, I b, const T& v) { return std::remove(a, b, v); }
inline int android_remove_dispatch(const char* p) { return android_remove(p); }

#undef F_LOCK        // (lockf's constants; the script functions F_LOCK / F_UNLOCK are enumerators)
#undef F_ULOCK
#undef F_TLOCK
#undef F_TEST

// ---- streams read by functions of the game's own (components/files/zfile.cpp): newlib's fopencookie over the BSD funopen
typedef struct
{
	ssize_t (*read)(void* cookie, char* buf, size_t n);
	ssize_t (*write)(void* cookie, const char* buf, size_t n);
	int (*seek)(void* cookie, off_t* off, int whence);
	int (*close)(void* cookie);
} cookie_io_functions_t;
FILE* fopencookie(void* cookie, const char* mode, cookie_io_functions_t io);
// (not in Android 4.1: the game's own reader takes its place, so this is never reached)
inline FILE* android_fmemopen(void*, size_t, const char*) { return nullptr; }

// (platform/android/heap.cpp)
struct mallinfo android_mallinfo();

#define mallinfo() android_mallinfo()
#define fopen(p, m) android_fopen(p, m)
#define stat(p, s) android_stat(p, s)
#define remove(...) android_remove_dispatch(__VA_ARGS__)
#define rename(a, b) android_rename(a, b)
#define mkdir(p, m) android_mkdir(p, m)
#define rmdir(p) android_rmdir(p)
#define fmemopen(b, n, m) android_fmemopen(b, n, m)
