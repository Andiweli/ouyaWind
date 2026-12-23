#pragma once

// OpenGL ES 2.0 on Android (platform/android/gles.cpp): the display's surface, textures, and the vertex memory's copies in
// the GPU's own buffers. Everything here but textureCreate* is the main thread's
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>

#include "components/resource/image.hpp"
#include "platform/sys.hpp"

namespace Gles
{
// The picture's size as the game lays it out; the surface's own may differ (screenW, screenH)
static const int kScreenW = 960, kScreenH = 544;

bool init();                         // waits for the activity's surface
void shutdown();
bool ready();
int screenW();
int screenH();
// Before a frame: false while there is nothing to draw on (the wait for it is done inside)
bool beginFrame();
void present();

struct Texture
{
	GLuint id = 0;
	GLenum target = GL_TEXTURE_2D;
	u32 width = 0, height = 0, levels = 0, bytes = 0;
	bool pow2 = false, mips = false;
	int wrapS = -1, wrapT = -1, linear = -1;       // as last set
	Image* waiting = nullptr;        // still to be given to the GPU
	float matrix[16];                // (a movie's picture: where in the texture it lies)
};
// Any thread: the picture is given to the GPU later, by the main one. img is emptied
bool textureCreate(Texture& t, Image& img, const char* nameForLog);
bool textureCreateRgba(Texture& t, const u8* rgba, u32 width, u32 height);
void textureLater(Texture* t);       // queued, to be uploaded some at a time (uploadSome) unless a draw needs it before
void uploadSome();
bool textureReady(Texture& t);       // uploaded now if it wasn't; bound to the active unit then
void textureFree(Texture& t);
unsigned long textureBytes();

GLuint program(const char* vertex, const char* fragment, const char* name, const char* const* attributes, int count);
// The GPU's copy of memory from gpuMemAlloc: bound to target, offset where p lies in it. False: it changes too often for
// one, draw from the memory itself (nothing bound)
bool buffer(const void* p, GLenum target, size_t& offset, GLuint& id);
void bindBuffer(GLenum target, GLuint id);
void buffersFrame();                 // once a frame: the copies of what was freed go
}
