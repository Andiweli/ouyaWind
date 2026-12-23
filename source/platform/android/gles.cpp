// platform/android/gles.hpp: EGL over the activity's surface, and textures
#include "platform/android/gles.hpp"
#include "platform/android/app.hpp"
#include "platform/console.hpp"
#include "components/debug/debuglog.hpp"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <cstring>
#include <new>

#ifndef EGL_DEPTH_ENCODING_NV
#define EGL_DEPTH_ENCODING_NV 0x30E2
#define EGL_DEPTH_ENCODING_NONLINEAR_NV 0x30E3
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#endif
#define COMPRESSED_DXT3 0x83F2
#define COMPRESSED_DXT5 0x83F3

namespace
{
EGLDisplay s_display = EGL_NO_DISPLAY;
EGLConfig s_config = nullptr;
EGLContext s_context = EGL_NO_CONTEXT;
EGLSurface s_surface = EGL_NO_SURFACE;
int s_serial = -1, s_w = Gles::kScreenW, s_h = Gles::kScreenH, s_wantW = 960, s_wantH = 544;
bool s_ready = false, s_dxt = false;
SysLock s_queueLock = {};
std::vector<Gles::Texture*> s_queue;
unsigned long s_texBytes = 0;

bool isPow2(u32 n) { return n && !(n & (n - 1)); }

bool chooseConfig()
{
	const char* ext = eglQueryString(s_display, EGL_EXTENSIONS);
	const bool nonlinear = ext && strstr(ext, "EGL_NV_depth_nonlinear");
	// 24 bits of depth, else the Tegra's 16 spread as a projection needs them, else whatever there is
	for (int attempt = 0; attempt < 4; attempt++)
	{
		if (attempt == 1 && !nonlinear)
			continue;
		const EGLint want[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
			EGL_RED_SIZE, attempt == 3 ? 5 : 8, EGL_GREEN_SIZE, attempt == 3 ? 6 : 8, EGL_BLUE_SIZE, attempt == 3 ? 5 : 8,
			EGL_DEPTH_SIZE, attempt == 0 ? 24 : 16,
			attempt == 1 ? EGL_DEPTH_ENCODING_NV : EGL_NONE, EGL_DEPTH_ENCODING_NONLINEAR_NV, EGL_NONE };
		EGLConfig found[32];
		EGLint n = 0;
		if (!eglChooseConfig(s_display, want, found, 32, &n) || n < 1)
			continue;
		int best = -1, bestScore = -1;
		for (int i = 0; i < n; i++)
		{
			EGLint alpha = 0, samples = 0, stencil = 0;
			eglGetConfigAttrib(s_display, found[i], EGL_ALPHA_SIZE, &alpha);
			eglGetConfigAttrib(s_display, found[i], EGL_SAMPLES, &samples);
			eglGetConfigAttrib(s_display, found[i], EGL_STENCIL_SIZE, &stencil);
			const int score = (alpha == 0 ? 4 : 0) + (samples == 0 ? 8 : 0) + (stencil == 0 ? 1 : 0);
			if (score > bestScore)
				best = i, bestScore = score;
		}
		s_config = found[best];
		EGLint r = 0, a = 0, d = 0;
		eglGetConfigAttrib(s_display, s_config, EGL_RED_SIZE, &r);
		eglGetConfigAttrib(s_display, s_config, EGL_ALPHA_SIZE, &a);
		eglGetConfigAttrib(s_display, s_config, EGL_DEPTH_SIZE, &d);
		logf("gles: %d bits a colour, alpha %d, depth %d%s", r, a, d, attempt == 1 ? " (nonlinear)" : "");
		return true;
	}
	return false;
}

// The activity's surface as it is now; waits while there is none (the game in the background). False: quitting
bool takeSurface()
{
	for (;;)
	{
		if (appQuitting())
			return false;
		int serial = 0;
		ANativeWindow* w = appWindow(serial);
		const bool paused = appPaused();
		if (w && serial == s_serial && s_surface != EGL_NO_SURFACE && !paused)
		{
			ANativeWindow_release(w);
			return true;
		}
		if (serial != s_serial && s_surface != EGL_NO_SURFACE)
		{
			eglMakeCurrent(s_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
			eglDestroySurface(s_display, s_surface);
			s_surface = EGL_NO_SURFACE;
		}
		if (serial != s_serial)
		{
			s_serial = serial;
			appWindowDone(serial);
		}
		if (w && !paused && s_surface == EGL_NO_SURFACE)
		{
			EGLint format = 0;
			eglGetConfigAttrib(s_display, s_config, EGL_NATIVE_VISUAL_ID, &format);
			// (the display's own hardware makes the picture larger)
			ANativeWindow_setBuffersGeometry(w, s_wantW, s_wantH, format);
			s_surface = eglCreateWindowSurface(s_display, s_config, w, nullptr);
			if (s_surface != EGL_NO_SURFACE && eglMakeCurrent(s_display, s_surface, s_surface, s_context))
			{
				eglSwapInterval(s_display, appConfigInt("vsync", 1));
				EGLint ew = s_wantW, eh = s_wantH;
				eglQuerySurface(s_display, s_surface, EGL_WIDTH, &ew);
				eglQuerySurface(s_display, s_surface, EGL_HEIGHT, &eh);
				s_w = ew, s_h = eh;
				logf("gles: drawing at %d x %d", s_w, s_h);
				ANativeWindow_release(w);
				return true;
			}
			logf("gles: no surface (%04x)", (unsigned)eglGetError());
			if (s_surface != EGL_NO_SURFACE)
				eglDestroySurface(s_display, s_surface);
			s_surface = EGL_NO_SURFACE;
		}
		if (w)
			ANativeWindow_release(w);
		g_mainFrames++;                  // (waiting here is no hang)
		appWaitChange(500);
	}
}

GLenum blocksFormat(ImageFormat f)
{
	return f == IMAGE_DXT1 ? GL_COMPRESSED_RGBA_S3TC_DXT1_EXT : f == IMAGE_DXT3 ? COMPRESSED_DXT3 : COMPRESSED_DXT5;
}

void upload(Gles::Texture& t)
{
	Image& img = *t.waiting;
	const bool again = t.id != 0;
	if (!again)
		glGenTextures(1, &t.id);
	glBindTexture(GL_TEXTURE_2D, t.id);
	if (imageCompressed(img.format))
	{
		// (a texture with mip levels needs every one down to 1 x 1: the last the file has stands in for those it lacks)
		u32 all = 1;
		while ((std::max(t.width, t.height) >> all) != 0)
			all++;
		const u32 have = img.levels;
		const u32 lastSide = std::max(imageLevelDim(t.width, have - 1), imageLevelDim(t.height, have - 1));
		t.mips = have > 1 && (have >= all || lastSide <= 8);
		const u32 levels = t.mips ? all : 1;
		for (u32 l = 0; l < levels; l++)
		{
			const u32 w = imageLevelDim(t.width, l), h = imageLevelDim(t.height, l), from = std::min(l, have - 1);
			glCompressedTexImage2D(GL_TEXTURE_2D, (GLint)l, blocksFormat(img.format), (GLsizei)w, (GLsizei)h, 0,
				(GLsizei)imageLevelBytes(img.format, w, h), img.data.data() + img.levelOffset[from]);
		}
	}
	else
	{
		glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
		if (again)
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, (GLsizei)t.width, (GLsizei)t.height, GL_RGBA, GL_UNSIGNED_BYTE, img.data.data());
		else
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, (GLsizei)t.width, (GLsizei)t.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.data.data());
		t.mips = false;
	}
	if (!again)
		s_texBytes += t.bytes;
	delete t.waiting;
	t.waiting = nullptr;
}

void unqueue(Gles::Texture* t)
{
	SysLockGuard<SysLock> g(&s_queueLock);
	for (size_t i = 0; i < s_queue.size(); i++)
		if (s_queue[i] == t)
		{
			s_queue.erase(s_queue.begin() + i);
			return;
		}
}
}

namespace Gles
{
bool ready() { return s_ready; }
int screenW() { return s_w; }
int screenH() { return s_h; }

bool init()
{
	if (s_ready)
		return true;
	const std::string size = appConfig("resolution", "960x544");
	if (sscanf(size.c_str(), "%dx%d", &s_wantW, &s_wantH) != 2 || s_wantW < 320 || s_wantH < 180 || s_wantW > 1920 || s_wantH > 1080)
		s_wantW = 960, s_wantH = 544;
	s_display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	if (s_display == EGL_NO_DISPLAY || !eglInitialize(s_display, nullptr, nullptr) || !chooseConfig())
	{
		logf("gles: EGL gave nothing to draw with (%04x)", (unsigned)eglGetError());
		return false;
	}
	const EGLint version[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	s_context = eglCreateContext(s_display, s_config, EGL_NO_CONTEXT, version);
	if (s_context == EGL_NO_CONTEXT || !takeSurface())
	{
		logf("gles: no context (%04x)", (unsigned)eglGetError());
		return false;
	}
	const char* ext = (const char*)glGetString(GL_EXTENSIONS);
	s_dxt = ext && (strstr(ext, "texture_compression_s3tc") || (strstr(ext, "texture_compression_dxt1") && strstr(ext, "texture_compression_dxt5")));
	GLint texSize = 0, vectors = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texSize);
	glGetIntegerv(GL_MAX_VERTEX_UNIFORM_VECTORS, &vectors);
	logf("gles: %s, %s; textures to %d, %d vertex uniforms, DXT %s", (const char*)glGetString(GL_RENDERER),
		(const char*)glGetString(GL_VERSION), texSize, vectors, s_dxt ? "yes" : "NO");
	logf("gles: %s", ext ? ext : "");
	s_ready = true;
	return true;
}

void shutdown()
{
	if (s_display == EGL_NO_DISPLAY)
		return;
	s_ready = false;
	eglMakeCurrent(s_display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
	if (s_surface != EGL_NO_SURFACE)
		eglDestroySurface(s_display, s_surface);
	if (s_context != EGL_NO_CONTEXT)
		eglDestroyContext(s_display, s_context);
	eglTerminate(s_display);
	s_surface = EGL_NO_SURFACE;
	s_context = EGL_NO_CONTEXT;
	s_display = EGL_NO_DISPLAY;
}

bool beginFrame() { return takeSurface(); }

void present()
{
	if (s_surface == EGL_NO_SURFACE)
		return;
	// Held to 30: each picture for two refreshes. (Android 4.1 takes no swap interval over 1.) The GPU gets the frame's work
	// before the wait, so that it is done by the time the picture is handed over
	static bool s_held = false;
	static unsigned s_lastRefresh = 0;
	static const int s_forced = appConfigInt("framecap", 0);         // (scripted runs leave the settings unread)
	const bool hold = (s_forced ? s_forced : g_picture.cap) == 30;
	if (hold != s_held)
	{
		s_held = hold;
		appVsyncOn(hold);
		logf("gles: %s", hold ? "held to 30 frames a second" : "up to 60 frames a second");
	}
	if (hold)
	{
		glFlush();
		s_lastRefresh = appVsyncWait(s_lastRefresh + 2, 50);
	}
	if (!eglSwapBuffers(s_display, s_surface))
	{
		const EGLint e = eglGetError();
		monitorOnce("egl-swap", "gles: a frame wasn't shown (%04x)", (unsigned)e);
		if (e == EGL_CONTEXT_LOST)
			logf("gles: the context was lost: the game has to be started again");
	}
}

bool textureCreate(Texture& t, Image& img, const char* nameForLog)
{
	t = Texture();
	if (!s_ready || !img.width || !img.height || !img.levels)
		return false;
	t.width = img.width;
	t.height = img.height;
	t.pow2 = isPow2(img.width) && isPow2(img.height);
	if (!imageCompressed(img.format) || !t.pow2 || !s_dxt)
	{
		imageToRgba(img);
		imageKeepLevels(img, 1);
	}
	t.levels = img.levels;
	t.bytes = img.levelOffset[img.levels - 1] + img.levelSize[img.levels - 1];
	t.waiting = new (std::nothrow) Image(std::move(img));
	if (!t.waiting)
		logf("gles: no memory for %s", nameForLog);
	return t.waiting != nullptr;
}

bool textureCreateRgba(Texture& t, const u8* rgba, u32 width, u32 height)
{
	Image img;
	img.format = IMAGE_RGBA8;
	img.width = width;
	img.height = height;
	img.levels = 1;
	img.data.assign(rgba, rgba + (size_t)width * height * 4);
	img.levelOffset = { 0 };
	img.levelSize = { (u32)img.data.size() };
	return textureCreate(t, img, "an RGBA texture");
}

void textureLater(Texture* t)
{
	SysLockGuard<SysLock> g(&s_queueLock);
	s_queue.push_back(t);
}

void uploadSome()
{
	const u64 from = sysTick();
	for (;;)
	{
		Texture* t = nullptr;
		{
			SysLockGuard<SysLock> g(&s_queueLock);
			if (s_queue.empty())
				return;
			t = s_queue.front();
			s_queue.erase(s_queue.begin());
		}
		if (t->waiting)
			upload(*t);
		if (sysTick() - from > kSysTickHz / 400)
			return;
	}
}

bool textureReady(Texture& t)
{
	if (t.waiting)
	{
		upload(t);
		unqueue(&t);
		return true;
	}
	if (!t.id)
		return false;
	glBindTexture(t.target, t.id);
	return true;
}

void textureFree(Texture& t)
{
	unqueue(&t);
	delete t.waiting;
	if (t.id)
	{
		glDeleteTextures(1, &t.id);
		if (t.target == GL_TEXTURE_2D)
			s_texBytes -= std::min(s_texBytes, (unsigned long)t.bytes);
	}
	t = Texture();
}
unsigned long textureBytes() { return s_texBytes; }

static GLuint shader(GLenum kind, const char* source, const char* name)
{
	GLuint s = glCreateShader(kind);
	glShaderSource(s, 1, &source, nullptr);
	glCompileShader(s);
	GLint ok = 0;
	glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
	if (!ok)
	{
		char why[600] = "";
		glGetShaderInfoLog(s, sizeof(why), nullptr, why);
		logf("gles: %s didn't compile: %s\n%s", name, why, source);
		glDeleteShader(s);
		return 0;
	}
	return s;
}

GLuint program(const char* vertex, const char* fragment, const char* name, const char* const* attributes, int count)
{
	const u64 from = sysTick();
	GLuint v = shader(GL_VERTEX_SHADER, vertex, name), f = v ? shader(GL_FRAGMENT_SHADER, fragment, name) : 0;
	if (!v || !f)
	{
		glDeleteShader(v);
		return 0;
	}
	GLuint p = glCreateProgram();
	glAttachShader(p, v);
	glAttachShader(p, f);
	for (int i = 0; i < count; i++)
		glBindAttribLocation(p, (GLuint)i, attributes[i]);
	glLinkProgram(p);
	glDeleteShader(v);
	glDeleteShader(f);
	GLint ok = 0;
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok)
	{
		char why[600] = "";
		glGetProgramInfoLog(p, sizeof(why), nullptr, why);
		logf("gles: %s didn't link: %s", name, why);
		glDeleteProgram(p);
		return 0;
	}
	logf("gles: %s made in %.1f ms", name, sysTicksToMs(sysTick() - from));
	return p;
}
}
