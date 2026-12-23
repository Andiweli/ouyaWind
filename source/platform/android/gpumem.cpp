// platform/gpumem.hpp on Android: one pool of ordinary memory with the Vita's best-fit allocator. OpenGL ES can't draw from
// it where it lies, so each piece drawn gets a copy in a buffer of the GPU's (Gles::buffer), kept up by gpuMemFlush, which
// the game calls after every write. A piece rewritten all the time (a skinned mesh) is drawn from here instead.
// There is no video memory of its own: the cdram calls have nothing to give
#include "platform/gpumem.hpp"
#include "platform/sys.hpp"
#include "platform/android/app.hpp"
#include "platform/android/gles.hpp"
#include "components/debug/debuglog.hpp"

#include <sys/mman.h>
#include <map>
#include <vector>

namespace
{
struct Piece
{
	size_t size = 0;
	GLuint copy = 0;
	size_t dirtyFrom = 0, dirtyTo = 0;       // what the copy lacks
	u32 uploadedAt = 0;
	int uploads = 0;                         // in frames close to each other
	bool changing = false;                   // drawn from memory
};

uintptr_t s_base = 0;
size_t s_size = 0, s_avail = 0;
SysLock s_lock = {};
std::map<uintptr_t, size_t> s_freeAt;
std::multimap<size_t, uintptr_t> s_freeBySize;
std::map<uintptr_t, Piece> s_used;
std::vector<GLuint> s_deadCopies;
u32 s_frame = 1;
bool s_copies = true;
GLuint s_boundTo[2] = { 0, 0 };

void dropBySize(uintptr_t at, size_t n)
{
	auto range = s_freeBySize.equal_range(n);
	for (auto it = range.first; it != range.second; ++it)
		if (it->second == at)
		{
			s_freeBySize.erase(it);
			return;
		}
}

void addFree(uintptr_t at, size_t n)
{
	auto next = s_freeAt.lower_bound(at);
	if (next != s_freeAt.end() && at + n == next->first)
	{
		n += next->second;
		dropBySize(next->first, next->second);
		next = s_freeAt.erase(next);
	}
	if (next != s_freeAt.begin())
	{
		auto prev = std::prev(next);
		if (prev->first + prev->second == at)
		{
			at = prev->first;
			n += prev->second;
			dropBySize(prev->first, prev->second);
			s_freeAt.erase(prev);
		}
	}
	s_freeAt[at] = n;
	s_freeBySize.emplace(n, at);
}

// (with the lock held)
std::map<uintptr_t, Piece>::iterator pieceOf(uintptr_t a)
{
	auto it = s_used.upper_bound(a);
	if (it == s_used.begin())
		return s_used.end();
	--it;
	return a < it->first + it->second.size ? it : s_used.end();
}
}

bool gpuMemInit()
{
	const size_t want = (size_t)std::max(32, std::min(256, appConfigInt("gpumem", 128))) << 20;
	void* p = mmap(nullptr, want, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (p == MAP_FAILED)
	{
		logf("gpumem: no room for %lu KB", (unsigned long)(want / 1024));
		return false;
	}
	s_base = (uintptr_t)p;
	s_size = s_avail = want;
	addFree(s_base, s_size);
	s_copies = appConfigInt("vbo", 1) != 0;
	logf("gpumem: main got %lu KB%s", (unsigned long)(want / 1024), s_copies ? "" : ", drawn from memory (vbo=0)");
	return true;
}
bool gpuMemMapForGpu() { return true; }
void gpuMemExit() {}

void* gpuMemAlloc(size_t n, size_t align)
{
	if (!s_base || n == 0)
		return nullptr;
	n = (n + 15) & ~(size_t)15;
	align = std::max(align, (size_t)16);
	SysLockGuard<SysLock> g(&s_lock);
	for (auto it = s_freeBySize.lower_bound(n); it != s_freeBySize.end(); ++it)
	{
		const uintptr_t start = it->second, len = it->first;
		const uintptr_t at = (start + align - 1) & ~(uintptr_t)(align - 1);
		if (at + n > start + len)
			continue;
		s_freeBySize.erase(it);
		s_freeAt.erase(start);
		if (at > start)
		{
			s_freeAt[start] = at - start;
			s_freeBySize.emplace(at - start, start);
		}
		if (start + len > at + n)
		{
			s_freeAt[at + n] = start + len - (at + n);
			s_freeBySize.emplace(start + len - (at + n), at + n);
		}
		s_used[at].size = n;
		s_avail -= n;
		return (void*)at;
	}
	return nullptr;
}

void gpuMemRelease(void* p)
{
	if (!p)
		return;
	SysLockGuard<SysLock> g(&s_lock);
	auto it = s_used.find((uintptr_t)p);
	if (it == s_used.end())
	{
		monitorOnce("gpumem-bad-free", "gpumem: a free of %p, which it never handed out", p);
		return;
	}
	if (it->second.copy)
		s_deadCopies.push_back(it->second.copy);
	s_avail += it->second.size;
	addFree(it->first, it->second.size);
	s_used.erase(it);
}

unsigned long gpuMemAvail() { return s_avail; }
unsigned long gpuMemTotal() { return s_size; }

void gpuMemFlush(const void* p, size_t n)
{
	SysLockGuard<SysLock> g(&s_lock);
	auto it = pieceOf((uintptr_t)p);
	if (it == s_used.end())
		return;
	Piece& a = it->second;
	const size_t from = (uintptr_t)p - it->first, to = std::min(a.size, from + n);
	if (a.dirtyTo > a.dirtyFrom)
		a.dirtyFrom = std::min(a.dirtyFrom, from), a.dirtyTo = std::max(a.dirtyTo, to);
	else
		a.dirtyFrom = from, a.dirtyTo = to;
}

void* cdramAlloc(size_t, size_t) { return nullptr; }
void cdramRelease(void* p) { gpuMemRelease(p); }
unsigned long cdramAvail() { return 0; }
unsigned long cdramTotal() { return 0; }
bool gpuMemOwns(const void* p) { return s_base && (uintptr_t)p >= s_base && (uintptr_t)p < s_base + s_size; }
bool inCdram(const void*) { return false; }

void Gles::bindBuffer(GLenum target, GLuint id)
{
	GLuint& bound = s_boundTo[target == GL_ELEMENT_ARRAY_BUFFER];
	if (bound != id)
		glBindBuffer(target, id);
	bound = id;
}

bool Gles::buffer(const void* p, GLenum target, size_t& offset, GLuint& id)
{
	id = 0;
	offset = 0;
	if (!s_copies)
		return false;
	// (held over the upload: a loading thread's next allocation waits those few ms rather than find its piece gone)
	SysLockGuard<SysLock> g(&s_lock);
	auto it = pieceOf((uintptr_t)p);
	if (it == s_used.end())
		return false;
	Piece& a = it->second;
	if (a.changing)
	{
		// (still for two seconds: worth a copy again)
		if (a.dirtyTo > a.dirtyFrom)
		{
			a.dirtyFrom = a.dirtyTo = 0;
			a.uploadedAt = s_frame;
		}
		if (s_frame - a.uploadedAt < 120)
			return false;
		a.changing = false;
		a.uploads = 0;
	}
	const bool dirty = a.dirtyTo > a.dirtyFrom;
	if (a.copy && dirty)
	{
		a.uploads = s_frame - a.uploadedAt < 20 ? a.uploads + (s_frame != a.uploadedAt) : 0;
		if (a.uploads >= 4)
		{
			s_deadCopies.push_back(a.copy);
			a.copy = 0;
			a.changing = true;
			a.dirtyFrom = a.dirtyTo = 0;
			a.uploadedAt = s_frame;
			return false;
		}
	}
	if (!a.copy)
	{
		glGenBuffers(1, &a.copy);
		bindBuffer(target, a.copy);
		glBufferData(target, (GLsizeiptr)a.size, (const void*)it->first, GL_STATIC_DRAW);
		a.uploadedAt = s_frame;
	}
	else
	{
		bindBuffer(target, a.copy);
		if (dirty)
		{
			glBufferSubData(target, (GLintptr)a.dirtyFrom, (GLsizeiptr)(a.dirtyTo - a.dirtyFrom), (const void*)(it->first + a.dirtyFrom));
			a.uploadedAt = s_frame;
		}
	}
	a.dirtyFrom = a.dirtyTo = 0;
	offset = (uintptr_t)p - it->first;
	id = a.copy;
	return true;
}

void Gles::buffersFrame()
{
	std::vector<GLuint> gone;
	{
		SysLockGuard<SysLock> g(&s_lock);
		gone.swap(s_deadCopies);
		s_frame++;
	}
	if (gone.empty())
		return;
	bindBuffer(GL_ARRAY_BUFFER, 0);
	bindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	glDeleteBuffers((GLsizei)gone.size(), gone.data());
}
