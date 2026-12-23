// The renderer's and the UI's drawing calls (legacy/citro3d.h, legacy/citro2d.h) drawn with OpenGL ES 2.0 on Android:
// platform/vita/legacygpu.cpp's counterpart, whose state, 2D pieces and citro2d calls these are.
//
// - Vertices: the GLSL below, in a variant for skinned meshes and one for the gamma curve (platform/vita/shaders/world_v.cg
//   says what the uniforms mean).
// - Pixels: each combiner state becomes a small shader (platform/android/combinerglsl.hpp), made the first time it is met.
// - Depth: near is 0 and far 1 here, the other way round than the game's: the Tegra's 16 bits, spread for a projection
//   (EGL_NV_depth_nonlinear), are fine far away only that way. The comparisons turn with it.
// - A texture drawn on is drawn upside down, so its first row is the picture's top as in every other one.
#include <citro2d.h>
#include <citro3d.h>
#include <tex3ds.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

#include "components/debug/debuglog.hpp"
#include "components/resource/image.hpp"
#include "components/vfs/manager.hpp"
#include "extern/mysticcards/mysticcards.hpp"
#include "platform/android/combinerglsl.hpp"
#include "platform/android/gles.hpp"
#include "platform/display.hpp"
#include "platform/gpumem.hpp"

struct C3D_RenderTarget
{
	enum Kind { TOP, BOTTOM, CANVAS, TEXTURE } kind = TOP;
	int width = 0, height = 0;               // in the game's units
	C3D_Tex* tex = nullptr;
	GLuint fbo = 0, depth = 0;               // (a texture's)
};

namespace
{
// ---- the state as the game sets it

C3D_TexEnv s_env[6];
bool s_envDirty = true;
float s_unif[128][4];
bool s_unifDirty = true;
C3D_FVec s_staged[96];                       // C3D_FVUnifWritePtr's rows until the next draw takes them
int s_stagedFrom = 0, s_stagedTo = 0;
bool s_lightOn = false, s_gammaOn = false;
int s_boneRows = 0;
C3D_AttrInfo s_attr;
C3D_BufInfo s_buf;
C3D_Tex* s_units[3];
bool s_depthOn = false, s_depthWrite = true, s_alphaTestOn = false, s_scissorOn = false;
int s_depthFunc = GPU_GREATER, s_cull = GPU_CULL_NONE, s_alphaFunc = GPU_ALWAYS, s_alphaRef = 0;
float s_zScale = -1.0f, s_zOffset = 0.0f;
int s_blend[4] = { GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA };

C3D_RenderTarget s_screens[2], s_canvas;
float s_clip[4];                             // C2D_Clip's rectangle: left, top, right, bottom
C3D_RenderTarget* s_target = nullptr;        // what the game draws on ...
C3D_RenderTarget* s_scene = nullptr;         // ... and what GL draws on (either screen: the display)
bool s_inFrame = false, s_shown = false;     // between FrameBegin and FrameEnd; the display was drawn on in it

bool onScreen(const C3D_RenderTarget* t) { return t->kind != C3D_RenderTarget::TEXTURE; }

// ---- what GL has set (so a draw like the last one sets nothing)

struct Program
{
	GLuint id = 0;
	bool tex[2] = { false, false };
	int constants = 0, rows = 0;
	GLint u[94], k = -1;
	float hasU[94][4], hasK[7][4];           // the values the program holds
	bool fresh = true;
};

struct Bound
{
	const Program* program = nullptr;
	GLuint id = 0;
	int depthTest = -1, depthFunc = -1, depthWrite = -1, cull = -1, blend = -1, attributes = -1;
	int factors[4] = { -1, -1, -1, -1 };
	const Gles::Texture* tex[2] = { nullptr, nullptr };
	int unit = -1;
	const void* verts = nullptr, *verts2 = nullptr;
	GLuint vertsId = 0;
	u32 layout = ~0u;
} s_bound;

void unbind()
{
	const int had = s_bound.attributes;
	s_bound = Bound();
	s_bound.attributes = had;                // (the arrays switched on stay so)
	s_envDirty = s_unifDirty = true;
}

int texBits(int fmt)
{
	switch (fmt)
	{
	case GPU_RGBA8: return 32;
	case GPU_RGB8: return 24;
	case GPU_RGBA5551: case GPU_RGB565: case GPU_RGBA4: case GPU_LA8: case GPU_HILO8: return 16;
	case GPU_L8: case GPU_A8: case GPU_LA4: case GPU_ETC1A4: return 8;
	default: return 4;      // L4, A4, ETC1
	}
}

// ---- the vertex shader

const char kWorldVertex[] = R"(
attribute vec4 aPosition;
attribute vec2 aTexcoord;
attribute vec4 aColor;
#ifdef SKIN
attribute vec4 aBones;
attribute vec4 aWeights;
uniform vec4 u[94];
#else
uniform vec4 u[21];
#endif
varying mediump vec2 vTexcoord;
varying mediump vec2 vFog;
varying lowp vec4 vColor;
#ifdef SKIN
vec3 boned(float n, vec4 bind)
{
	int b = int(n) * 3 + 19;
	return vec3(dot(u[b], bind), dot(u[b + 1], bind), dot(u[b + 2], bind));
}
#endif
void main()
{
#ifdef SKIN
	vec4 bind = vec4(aPosition.xyz * u[11].xyz, 1.0);
	vec4 p = vec4(aWeights.x * boned(aBones.x, bind) + aWeights.y * boned(aBones.y, bind)
		+ aWeights.z * boned(aBones.z, bind) + aWeights.w * boned(aBones.w, bind), 1.0);
#else
	vec4 p = vec4(u[10].xyz + aPosition.xyz * u[11].xyz, 1.0);
#endif
	vec4 eye = vec4(dot(u[4], p), dot(u[5], p), dot(u[6], p), dot(u[7], p));
	vec4 clip = vec4(dot(u[0], eye), dot(u[1], eye), dot(u[2], eye), dot(u[3], eye));
	// (u[18]: the depth's place and scale, and -1 for a texture drawn upside down)
	gl_Position = vec4(clip.x, clip.y * u[18].z, clip.w * u[18].x + clip.z * u[18].y, clip.w);
	vTexcoord = vec2(u[8].x + aTexcoord.x * u[12].x, 1.0 - (u[8].y + aTexcoord.y * u[12].y));
	vFog = vec2(dot(u[9], eye), 1.0 - dot(u[17], eye));
	vec4 color = aColor * u[13];
#ifndef SKIN
	float side = max(0.0, aColor.w * 255.0 * u[20].w + u[19].w);
	color.rgb += aPosition.w * u[19].xyz + side * u[20].xyz;
#endif
	vec3 toLight = eye.xyz - u[14].xyz;
	color.rgb += u[16].xyz + u[15].xyz * max(0.0, 1.0 - dot(toLight, toLight) * u[14].w);
#ifdef GAMMA
	color.rgb = pow(max(color.rgb, vec3(0.001)), u[16].www);
#endif
	vColor = clamp(color, 0.0, 1.0);
}
)";

int attrSize(int fmt) { return fmt == GPU_FLOAT ? 4 : fmt == GPU_SHORT ? 2 : 1; }

// ---- programs: a vertex variant with the combiners written out

using Combiner::argsOf;
using Combiner::hashByte;
using Combiner::passes;

u32 envKey(bool rampFog)
{
	u32 h = 2166136261u;
	h = hashByte(h, s_alphaTestOn ? 1 + (s_alphaFunc == GPU_GEQUAL) : 0);
	h = hashByte(h, rampFog);
	for (int i = 0; i < 6; i++)
	{
		const C3D_TexEnv& e = s_env[i];
		if (i > 0 && passes(e))
			continue;
		h = hashByte(h, 0x80 + i);
		h = hashByte(h, e.funcRgb);
		for (int a = 0; a < argsOf(e.funcRgb); a++)
			h = hashByte(hashByte(h, e.srcRgb[a]), e.opRgb[a]);
		h = hashByte(h, e.funcAlpha);
		for (int a = 0; a < argsOf(e.funcAlpha); a++)
			h = hashByte(h, e.srcAlpha[a]);
		h = hashByte(hashByte(h, (int)e.scaleRgb), (int)e.scaleAlpha);
	}
	return h;
}

Program* makeProgram(int variant, const C3D_TexEnv env[6], bool alphaTest, bool ramp)
{
	Program p;
	Combiner::CombinerUse use;
	const std::string fragment = Combiner::glslSource(env, alphaTest, ramp, use);
	const std::string vertex = std::string(variant & 1 ? "#define SKIN 1\n" : "") + (variant & 2 ? "#define GAMMA 1\n" : "") + kWorldVertex;
	const std::string name = Combiner::combinerName(fragment) + (variant & 1 ? " skin" : "") + (variant & 2 ? " gamma" : "");
	static const char* const kAttr[5] = { "aPosition", "aTexcoord", "aColor", "aBones", "aWeights" };
	p.id = Gles::program(vertex.c_str(), fragment.c_str(), name.c_str(), kAttr, variant & 1 ? 5 : 3);
	if (!p.id)
		return nullptr;
	p.tex[0] = use.tex[0], p.tex[1] = use.tex[1];
	p.constants = use.constants;
	p.rows = variant & 1 ? 94 : 21;
	for (int i = 0; i < p.rows; i++)
		p.u[i] = glGetUniformLocation(p.id, ("u[" + std::to_string(i) + "]").c_str());
	p.k = glGetUniformLocation(p.id, "k[0]");
	if (p.k < 0)
		p.k = glGetUniformLocation(p.id, "k");
	glUseProgram(p.id);
	for (int i = 0; i < 2; i++)
	{
		const GLint at = glGetUniformLocation(p.id, i ? "uTexture1" : "uTexture0");
		if (at >= 0)
			glUniform1i(at, i);
	}
	s_bound.program = nullptr;
	s_bound.id = p.id;
	static std::vector<Program*> kept;
	kept.push_back(new Program(p));
	return kept.back();
}

Program* worldProgram()
{
	const int variant = (s_attr.count >= 5 ? 1 : 0) | (s_gammaOn ? 2 : 0);
	const bool rampFog = s_units[1] && s_units[1]->alphaIsU;
	// The state the last draw of this variant had, but for its colours (most changes are only those): the same program
	static struct { C3D_TexEnv env[6]; int test; bool ramp; Program* program; } last[4];
	auto& l = last[variant];
	const int test = s_alphaTestOn ? 1 + (s_alphaFunc == GPU_GEQUAL) : 0;
	if (!s_envDirty && s_bound.program && s_bound.program == l.program)
		return l.program;
	bool same = l.program && l.test == test && l.ramp == rampFog;
	for (int i = 0; i < 6 && same; i++)
		same = memcmp(&l.env[i], &s_env[i], offsetof(C3D_TexEnv, color)) == 0;
	if (same)
		return l.program;
	static std::unordered_map<u32, Program*> programs;
	const u32 key = envKey(rampFog) * 4u + (u32)variant;
	auto it = programs.find(key);
	if (it == programs.end())
	{
		Program* p = makeProgram(variant, s_env, s_alphaTestOn, rampFog);
		if (!p)
		{
			C3D_TexEnv plain[6];
			for (auto& e : plain)
				C3D_TexEnvInit(&e);
			C3D_TexEnvSrc(&plain[0], C3D_Both, s_units[0] ? GPU_TEXTURE0 : GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR, GPU_PRIMARY_COLOR);
			C3D_TexEnvFunc(&plain[0], C3D_Both, s_units[0] ? GPU_MODULATE : GPU_REPLACE);
			p = makeProgram(variant, plain, s_alphaTestOn && s_units[0], false);
		}
		it = programs.emplace(key, p).first;
	}
	memcpy(l.env, s_env, sizeof(l.env));
	l.test = test;
	l.ramp = rampFog;
	l.program = it->second;
	return l.program;
}

void useProgram(GLuint id)
{
	if (s_bound.id != id)
		glUseProgram(id);
	s_bound.id = id;
}

// ---- what is drawn on

void flush2d();

void endScene()
{
	if (!s_scene)
		return;
	flush2d();
	s_scene = nullptr;
}

// GL set to draw on what the game draws on now; false: it can't be drawn on
bool openScene()
{
	if (!s_inFrame || !s_target)
		return false;
	if (s_scene && (s_scene == s_target || (onScreen(s_scene) && onScreen(s_target))))
		return true;
	endScene();
	if (onScreen(s_target))
	{
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, Gles::screenW(), Gles::screenH());
		s_shown = true;
	}
	else
	{
		if (!s_target->fbo)
			return false;
		glBindFramebuffer(GL_FRAMEBUFFER, s_target->fbo);
		glViewport(0, 0, s_target->width, s_target->height);
		// (a texture that was read last may be drawn on now: bound again when it is read next)
		s_bound.tex[0] = s_bound.tex[1] = nullptr;
	}
	s_scene = s_target;
	unbind();
	return true;
}

// The scene's size in the pixels 2D is laid out in
void sceneSize(float& w, float& h)
{
	w = onScreen(s_scene) ? Gles::kScreenW : s_scene->width;
	h = onScreen(s_scene) ? Gles::kScreenH : s_scene->height;
}

void setDepth(bool test, GLenum func, bool write)
{
	if (s_bound.depthTest != (int)test)
		(test ? glEnable : glDisable)(GL_DEPTH_TEST);
	if (test && s_bound.depthFunc != (int)func)
	{
		glDepthFunc(func);
		s_bound.depthFunc = (int)func;
	}
	if (s_bound.depthWrite != (int)write)
		glDepthMask(write);
	s_bound.depthTest = test;
	s_bound.depthWrite = write;
}

// (counter-clockwise on the screen is the front; a texture's picture is upside down, so there it is the other)
void setCull(bool on)
{
	const int mode = !on ? 0 : onScreen(s_scene) ? 1 : 2;
	if (s_bound.cull == mode)
		return;
	if (!mode)
		glDisable(GL_CULL_FACE);
	else
	{
		glEnable(GL_CULL_FACE);
		glCullFace(GL_BACK);
		glFrontFace(mode == 1 ? GL_CCW : GL_CW);
	}
	s_bound.cull = mode;
}

GLenum factor(int f)
{
	switch (f)
	{
	case GPU_ZERO: return GL_ZERO;
	case GPU_SRC_ALPHA: return GL_SRC_ALPHA;
	case GPU_ONE_MINUS_SRC_ALPHA: return GL_ONE_MINUS_SRC_ALPHA;
	default: return GL_ONE;
	}
}

void setBlend(int srcColor, int dstColor, int srcAlpha, int dstAlpha)
{
	const bool on = !(srcColor == GPU_ONE && dstColor == GPU_ZERO && srcAlpha == GPU_ONE && dstAlpha == GPU_ZERO);
	if (s_bound.blend != (int)on)
		(on ? glEnable : glDisable)(GL_BLEND);
	s_bound.blend = on;
	const int f[4] = { srcColor, dstColor, srcAlpha, dstAlpha };
	if (!on || memcmp(f, s_bound.factors, sizeof(f)) == 0)
		return;
	memcpy(s_bound.factors, f, sizeof(f));
	glBlendFuncSeparate(factor(srcColor), factor(dstColor), factor(srcAlpha), factor(dstAlpha));
}

void setAttributes(int count)
{
	if (s_bound.attributes == count)
		return;
	for (int i = 0; i < 5; i++)
		(i < count ? glEnableVertexAttribArray : glDisableVertexAttribArray)((GLuint)i);
	s_bound.attributes = count;
}

struct Vertex2d
{
	float x, y, u, v, blend;
	u32 color;
};

// ---- textures

Gles::Texture* nativeOf(C3D_Tex* t) { return t ? (Gles::Texture*)t->native : nullptr; }

Gles::Texture s_white;

Gles::Texture& whiteTexture()
{
	if (!s_white.id && !s_white.waiting)
	{
		std::vector<u8> texels(8 * 8 * 4, 255);
		Gles::textureCreateRgba(s_white, texels.data(), 8, 8);
	}
	return s_white;
}

// A texture on a unit, read as the game set it up: its wrapping and filter (nullptr: plain white)
void setTexture(int unit, C3D_Tex* of, bool ui)
{
	Gles::Texture* had = nativeOf(of);
	Gles::Texture& t = had ? *had : whiteTexture();
	// (what isn't a power of two can't repeat in OpenGL ES 2)
	const int wrapS = had && of->wrapS == GPU_REPEAT && t.pow2, wrapT = had && of->wrapT == GPU_REPEAT && t.pow2;
	const int linear = ui || (had && of->filter == GPU_LINEAR);
	const bool set = t.wrapS != wrapS || t.wrapT != wrapT || t.linear != linear;
	if (s_bound.tex[unit] == &t && !t.waiting && !set)
		return;
	if (s_bound.unit != unit)
		glActiveTexture(GL_TEXTURE0 + (GLenum)unit);
	s_bound.unit = unit;
	const bool fresh = t.waiting != nullptr;
	Gles::textureReady(t);
	s_bound.tex[unit] = &t;
	if (!set && !fresh)
		return;
	glTexParameteri(t.target, GL_TEXTURE_WRAP_S, wrapS ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	glTexParameteri(t.target, GL_TEXTURE_WRAP_T, wrapT ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	glTexParameteri(t.target, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
	glTexParameteri(t.target, GL_TEXTURE_MIN_FILTER, t.mips ? (linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST_MIPMAP_NEAREST) : linear ? GL_LINEAR : GL_NEAREST);
	t.wrapS = wrapS, t.wrapT = wrapT, t.linear = linear;
}

// What was let go: any thread's, deleted by the main one
struct Dead { Gles::Texture* texture; void* data; };
std::vector<Dead> s_dead;
SysLock s_deadLock = {};

void bury()
{
	std::vector<Dead> gone;
	{
		SysLockGuard<SysLock> g(&s_deadLock);
		gone.swap(s_dead);
	}
	for (Dead& d : gone)
	{
		if (d.texture)
		{
			for (auto& b : s_bound.tex)
				if (b == d.texture)
					b = nullptr;
			Gles::textureFree(*d.texture);
		}
		delete d.texture;
		if (d.data)
			gpuMemRelease(d.data);
	}
}

// The HUD panel's runs as last drawn (displayPanelReplay)
struct Run { C3D_Tex* tex; std::vector<Vertex2d> verts; std::vector<u16> indices; };
std::vector<Run> s_panelRuns;
bool s_panelRecording = false, s_panelKept = false;

// ---- 2D

const char kUiVertex[] = R"(
attribute vec2 aPosition;
attribute vec2 aTexcoord;
attribute float aBlend;
attribute vec4 aColor;
uniform vec4 uScreen;
uniform mat4 uPicture;
varying mediump vec2 vTexcoord;
varying mediump float vBlend;
varying lowp vec4 vColor;
void main()
{
	gl_Position = vec4(aPosition.x * uScreen.x - 1.0, (1.0 - aPosition.y * uScreen.y) * uScreen.z, 0.0, 1.0);
#ifdef MOVIE
	vTexcoord = (uPicture * vec4(aTexcoord.x, 1.0 - aTexcoord.y, 0.0, 1.0)).xy;
#else
	vTexcoord = aTexcoord;
#endif
	vBlend = aBlend;
	vColor = aColor;
}
)";
const char kUiFragment[] = R"(
precision lowp float;
varying mediump vec2 vTexcoord;
varying mediump float vBlend;
varying lowp vec4 vColor;
uniform PICTURE uTexture0;
void main()
{
	vec4 t = texture2D(uTexture0, vTexcoord);
	float plain = clamp(vBlend - 1.0, 0.0, 1.0);
	gl_FragColor = vec4(mix(t.rgb, vColor.rgb, clamp(vBlend, 0.0, 1.0)), mix(t.a, 1.0, plain) * vColor.a);
}
)";

struct Ui
{
	bool tried = false;
	GLuint id = 0;
	GLint screen = -1, picture = -1;
} s_ui[2];                                   // the pictures', and a movie's
std::vector<Vertex2d> s_verts;
std::vector<u16> s_indices;
C3D_Tex* s_run = nullptr;                    // the texture of the pieces waiting (nullptr: plain ones only, so far)
const Gles::Texture* s_runNative = nullptr;
float s_view2d[2];

bool uiReady(int which)
{
	Ui& u = s_ui[which];
	if (u.tried)
		return u.id != 0;
	u.tried = true;
	static const char* const kAttr[4] = { "aPosition", "aTexcoord", "aBlend", "aColor" };
	const std::string v = std::string(which ? "#define MOVIE 1\n" : "") + kUiVertex;
	const std::string f = std::string(which ? "#extension GL_OES_EGL_image_external : require\n#define PICTURE samplerExternalOES\n"
		: "#define PICTURE sampler2D\n") + kUiFragment;
	u.id = Gles::program(v.c_str(), f.c_str(), which ? "ui movie" : "ui", kAttr, 4);
	if (!u.id)
		return false;
	u.screen = glGetUniformLocation(u.id, "uScreen");
	u.picture = glGetUniformLocation(u.id, "uPicture");
	useProgram(u.id);
	const GLint t = glGetUniformLocation(u.id, "uTexture0");
	if (t >= 0)
		glUniform1i(t, 0);
	return true;
}

// The pieces in s_verts / s_indices, in screen pixels
void send2d(C3D_Tex* tex)
{
	const int which = tex && nativeOf(tex) && nativeOf(tex)->target != GL_TEXTURE_2D;
	if (!s_indices.empty() && s_scene && uiReady(which))
	{
		useProgram(s_ui[which].id);
		s_bound.program = nullptr;
		s_unifDirty = s_envDirty = true;
		setDepth(false, GL_ALWAYS, false);
		setCull(false);
		setBlend(GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ONE_MINUS_SRC_ALPHA);
		setTexture(0, tex, true);
		float w, h;
		sceneSize(w, h);
		glUniform4f(s_ui[which].screen, 2.0f / w, 2.0f / h, onScreen(s_scene) ? 1.0f : -1.0f, 0.0f);
		if (which && s_ui[which].picture >= 0)
			glUniformMatrix4fv(s_ui[which].picture, 1, GL_FALSE, nativeOf(tex)->matrix);
		setAttributes(4);
		Gles::bindBuffer(GL_ARRAY_BUFFER, 0);
		Gles::bindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
		const u8* v = (const u8*)s_verts.data();
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex2d), v);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex2d), v + 8);
		glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, sizeof(Vertex2d), v + 16);
		glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Vertex2d), v + 20);
		s_bound.layout = ~0u;
		glDrawElements(GL_TRIANGLES, (GLsizei)s_indices.size(), GL_UNSIGNED_SHORT, s_indices.data());
	}
	s_verts.clear();
	s_indices.clear();
}

void flush2d()
{
	if (!s_indices.empty())
	{
		if (s_panelRecording && s_target && s_target->kind == C3D_RenderTarget::BOTTOM)
			s_panelRuns.push_back({ s_run, s_verts, s_indices });
		send2d(s_run);
	}
	s_run = nullptr;
	s_runNative = nullptr;
}

// Where the target's units lie on the scene: pixels = at + units x scale
void placeOf(const C3D_RenderTarget* t, float at[2], float scale[2])
{
	at[0] = at[1] = 0.0f;
	scale[0] = scale[1] = 1.0f;
	if (onScreen(t) && t->kind != C3D_RenderTarget::CANVAS)
	{
		DisplayRect r = t->kind == C3D_RenderTarget::TOP ? displayTop() : displayPanel();
		at[0] = r.x, at[1] = r.y;
		scale[0] = r.w / t->width, scale[1] = r.h / t->height;
	}
}

// A convex piece, its corners in order around it, in the target's units: cut to the scissor and the target's own edges
void piece(const Vertex2d* in, int n, C3D_Tex* tex)
{
	if (!openScene())
		return;
	if (tex && !nativeOf(tex))
		return;
	if (s_verts.size() > 60000 || (tex && s_run && (tex != s_run || nativeOf(tex) != s_runNative)))
		flush2d();
	if (tex)
	{
		s_run = tex;
		s_runNative = nativeOf(tex);
	}
	const C3D_RenderTarget* t = s_target;
	float lo[2] = { 0.0f, 0.0f }, hi[2] = { (float)t->width, (float)t->height };
	if (s_scissorOn)
	{
		for (int k = 0; k < 2; k++)
			lo[k] = std::max(lo[k], s_clip[k]), hi[k] = std::min(hi[k], s_clip[k + 2]);
	}
	Vertex2d a[12], b[12];
	for (int i = 0; i < n; i++)
	{
		a[i] = in[i];
		a[i].x += s_view2d[0];
		a[i].y += s_view2d[1];
	}
	for (int edge = 0; edge < 4 && n > 0; edge++)
	{
		const int axis = edge >> 1;
		const bool low = !(edge & 1);
		const float at = low ? lo[axis] : hi[axis];
		auto inside = [&](const Vertex2d& v) { float d = (axis ? v.y : v.x) - at; return low ? d : -d; };
		bool all = true;
		for (int i = 0; i < n; i++)
			all = all && inside(a[i]) >= 0.0f;
		if (all)
			continue;
		int m = 0;
		for (int i = 0; i < n; i++)
		{
			const Vertex2d &p = a[i], &q = a[(i + 1) % n];
			float dp = inside(p), dq = inside(q);
			if (dp >= 0.0f)
				b[m++] = p;
			if ((dp >= 0.0f) != (dq >= 0.0f))
			{
				float k = dp / (dp - dq);
				Vertex2d c = p;
				c.x += (q.x - p.x) * k, c.y += (q.y - p.y) * k;
				c.u += (q.u - p.u) * k, c.v += (q.v - p.v) * k;
				c.blend += (q.blend - p.blend) * k;
				if (p.color != q.color)
				{
					u32 mixed = 0;
					for (int s = 0; s < 32; s += 8)
					{
						float x = (float)(p.color >> s & 255), y = (float)(q.color >> s & 255);
						mixed |= (u32)(x + (y - x) * k + 0.5f) << s;
					}
					c.color = mixed;
				}
				b[m++] = c;
			}
		}
		n = m;
		memcpy(a, b, n * sizeof(Vertex2d));
	}
	if (n < 3)
		return;
	float at[2], scale[2];
	placeOf(t, at, scale);
	u16 base = (u16)s_verts.size();
	for (int i = 0; i < n; i++)
	{
		a[i].x = at[0] + a[i].x * scale[0];
		a[i].y = at[1] + a[i].y * scale[1];
		s_verts.push_back(a[i]);
	}
	for (int i = 1; i + 1 < n; i++)
	{
		s_indices.push_back(base);
		s_indices.push_back((u16)(base + i));
		s_indices.push_back((u16)(base + i + 1));
	}
}

// The whole of the scene (or the panel) in one colour, 0xAABBGGRR, its depth emptied
void clear(C3D_RenderTarget* t, u32 color)
{
	C3D_RenderTarget* was = s_target;
	if (was != t)
		flush2d();
	s_target = t;
	if (t->kind == C3D_RenderTarget::BOTTOM)
	{
		bool scissor = s_scissorOn;
		float view[2] = { s_view2d[0], s_view2d[1] };
		s_scissorOn = false;
		s_view2d[0] = s_view2d[1] = 0.0f;
		flush2d();
		C2D_DrawRectSolid(0, 0, 0, (float)t->width, (float)t->height, color);
		flush2d();                   // (while the panel is the target: displayPanelRecord keeps its pieces by that)
		s_scissorOn = scissor;
		s_view2d[0] = view[0], s_view2d[1] = view[1];
	}
	else if (openScene())
	{
		flush2d();
		setDepth(s_bound.depthTest == 1, s_bound.depthFunc < 0 ? GL_LESS : (GLenum)s_bound.depthFunc, true);
		glClearColor((float)(color & 255) / 255.0f, (float)(color >> 8 & 255) / 255.0f, (float)(color >> 16 & 255) / 255.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	}
	s_target = was;
}
}

// ---- frames

bool C3D_Init(size_t)
{
	s_screens[0].kind = C3D_RenderTarget::TOP;
	s_screens[0].width = 400, s_screens[0].height = 240;
	s_screens[1].kind = C3D_RenderTarget::BOTTOM;
	s_screens[1].width = 320, s_screens[1].height = 240;
	s_canvas.kind = C3D_RenderTarget::CANVAS;
	s_canvas.width = Gles::kScreenW, s_canvas.height = Gles::kScreenH;
	for (auto& e : s_env)
		C3D_TexEnvInit(&e);
	return true;
}
void C3D_Fini() {}

bool C3D_FrameBegin(u8)
{
	if (!Gles::ready())
		return true;
	if (s_inFrame)
		return false;
	diagWorkStop();
	if (!Gles::beginFrame())
		return true;                 // (quitting: nothing more is drawn)
	bury();
	Gles::buffersFrame();
	s_bound.layout = ~0u;            // (a buffer let go leaves its number to the next)
	Gles::uploadSome();
	s_bound.unit = -1;
	s_bound.tex[0] = s_bound.tex[1] = nullptr;
	diagWorkStart();
	s_inFrame = true;
	s_shown = false;
	s_scene = nullptr;
	s_target = nullptr;
	return true;
}

void C3D_FrameEnd(u8)
{
	if (!Gles::ready())
	{
		diagFrame();
		return;
	}
	if (!s_inFrame)
		return;
	if (s_scene && onScreen(s_scene))
	{
		flush2d();
		diagOverlay();
		flush2d();
	}
	endScene();
	diagWorkStop();
	if (s_shown)
		Gles::present();
	s_inFrame = false;
	diagFrameDone(s_shown);
	diagWorkStart();
}

void C3D_FrameDrawOn(C3D_RenderTarget* t)
{
	if (t != s_target)
		flush2d();
	s_target = t;
}
float C3D_GetDrawingTime() { return 0.0f; }

// ---- render targets

C3D_RenderTarget* C3D_RenderTargetCreate(int, int, int, int)
{
	return &s_screens[0];            // (every one the game makes by size is the top screen's, in some depth format)
}

C3D_RenderTarget* C3D_RenderTargetCreateFromTex(C3D_Tex* tex, int, int, int)
{
	auto* t = new (std::nothrow) C3D_RenderTarget();
	if (!t)
		return nullptr;
	t->kind = C3D_RenderTarget::TEXTURE;
	t->width = tex->width;
	t->height = tex->height;
	t->tex = tex;
	if (!Gles::ready())
		return t;
	auto* g = new Gles::Texture();
	g->width = tex->width, g->height = tex->height;
	g->levels = 1;
	g->bytes = (u32)tex->width * tex->height * 4;
	g->pow2 = !(g->width & (g->width - 1)) && !(g->height & (g->height - 1));
	glActiveTexture(GL_TEXTURE0);
	glGenTextures(1, &g->id);
	glBindTexture(GL_TEXTURE_2D, g->id);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, tex->width, tex->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	s_bound.unit = -1;
	s_bound.tex[0] = s_bound.tex[1] = nullptr;
	tex->native = g;
	glGenRenderbuffers(1, &t->depth);
	glBindRenderbuffer(GL_RENDERBUFFER, t->depth);
	glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, tex->width, tex->height);
	GLint was = 0;
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &was);
	glGenFramebuffers(1, &t->fbo);
	glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, g->id, 0);
	glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t->depth);
	const GLenum state = glCheckFramebufferStatus(GL_FRAMEBUFFER);
	glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)was);
	if (state != GL_FRAMEBUFFER_COMPLETE)
	{
		logf("gpu: a %dx%d picture can't be drawn on (%04x)", tex->width, tex->height, (unsigned)state);
		C3D_RenderTargetDelete(t);
		return nullptr;
	}
	return t;
}

void C3D_RenderTargetSetOutput(C3D_RenderTarget*, int, int, u32) {}

void C3D_RenderTargetClear(C3D_RenderTarget* t, int, u32 c, u32)
{
	if (t && s_inFrame)
		clear(t, c >> 24 | (c >> 8 & 0xFF00) | (c << 8 & 0xFF0000) | 0xFF000000);       // (0xRRGGBBAA)
}

void C3D_RenderTargetDelete(C3D_RenderTarget* t)
{
	if (!t || onScreen(t))
		return;
	if (s_scene == t)
		endScene();
	if (s_target == t)
		s_target = nullptr;
	if (t->fbo)
		glDeleteFramebuffers(1, &t->fbo);
	if (t->depth)
		glDeleteRenderbuffers(1, &t->depth);
	delete t;
}

C3D_RenderTarget* C2D_Canvas() { return &s_canvas; }
C3D_RenderTarget* C2D_CreateScreenTarget(int screen, int)
{
	return &s_screens[screen == GFX_TOP ? 0 : 1];
}

// ---- state

void C3D_DepthTest(bool enable, int function, int writemask)
{
	s_depthOn = enable;
	s_depthFunc = function;
	s_depthWrite = writemask == GPU_WRITE_ALL;
}
void C3D_DepthMap(bool, float zScale, float zOffset) { s_zScale = zScale; s_zOffset = zOffset; }
void C3D_CullFace(int mode) { s_cull = mode; }
void C3D_AlphaTest(bool enable, int function, int ref)
{
	s_envDirty = s_envDirty || enable != s_alphaTestOn || function != s_alphaFunc || ref != s_alphaRef;
	s_alphaTestOn = enable;
	s_alphaFunc = function;
	s_alphaRef = ref;
}
void C3D_AlphaBlend(int, int, int srcClr, int dstClr, int srcAlpha, int dstAlpha)
{
	const int b[4] = { srcClr, dstClr, srcAlpha, dstAlpha };
	s_envDirty = s_envDirty || memcmp(b, s_blend, sizeof(b)) != 0;
	memcpy(s_blend, b, sizeof(b));
}
void C2D_Clip(float x, float y, float w, float h)
{
	s_scissorOn = true;
	s_clip[0] = x, s_clip[1] = y, s_clip[2] = x + w, s_clip[3] = y + h;
}
void C2D_ClipOff() { s_scissorOn = false; }

// ---- textures

bool C3D_TexInit(C3D_Tex* t, u16 w, u16 h, int fmt)
{
	t->width = w;
	t->height = h;
	t->fmt = fmt;
	t->size = (u32)w * h * texBits(fmt) / 8;
	t->maxLevel = 0;
	t->wrapS = t->wrapT = GPU_CLAMP_TO_EDGE;
	t->filter = GPU_NEAREST;
	t->native = nullptr;
	t->data = gpuMemAlloc(t->size ? t->size : 16, 256);
	if (t->data)
		memset(t->data, 0, t->size);
	return t->data != nullptr;
}
bool C3D_TexInitVRAM(C3D_Tex* t, u16 w, u16 h, int fmt) { return C3D_TexInit(t, w, h, fmt); }

void C3D_TexDelete(C3D_Tex* t)
{
	if (sysIsMainThread())
	{
		// (pieces waiting to be drawn with it go out first)
		if (s_run == t)
			flush2d();
		for (C3D_Tex*& u : s_units)
			if (u == t)
				u = nullptr;
		for (const Run& r : s_panelRuns)
			if (r.tex == t)
				s_panelKept = false;
	}
	if (t->native || t->data)
	{
		SysLockGuard<SysLock> g(&s_deadLock);
		s_dead.push_back({ nativeOf(t), t->data });
	}
	t->native = nullptr;
	t->data = nullptr;
}

// A picture the game wrote itself (the fog's ramp, the map's fog): its texels lie in the 3DS's order (8 x 8 tiles, Morton
// order inside one, alpha in the low byte), put in rows here
void C3D_TexFlush(C3D_Tex* t)
{
	if (!Gles::ready() || !t->data || t->fmt != GPU_RGBA8)
		return;
	const u32 w = t->width, h = t->height;
	std::vector<u8> rows((size_t)w * h * 4);
	const u8* d = (const u8*)t->data;
	for (u32 y = 0; y < h; y++)
		for (u32 x = 0; x < w; x++)
		{
			u32 m = (x & 1) | (y & 1) << 1 | (x & 2) << 1 | (y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
			const u8* s = d + ((size_t)((y >> 3) * (w >> 3) + (x >> 3)) * 64 + m) * 4;
			u8* o = &rows[((size_t)y * w + x) * 4];
			o[0] = s[3], o[1] = s[2], o[2] = s[1], o[3] = s[0];
		}
	auto* g = nativeOf(t);
	if (g)
	{
		// (written into the texture there is, at its next use)
		Gles::Texture next;
		if (Gles::textureCreateRgba(next, rows.data(), w, h))
		{
			delete g->waiting;
			g->waiting = next.waiting;
		}
		return;
	}
	g = new Gles::Texture();
	if (Gles::textureCreateRgba(*g, rows.data(), w, h))
		t->native = g;
	else
		delete g;
}
void C3D_TexSetFilter(C3D_Tex* t, int mag, int) { t->filter = mag; }
void C3D_TexSetWrap(C3D_Tex* t, int s, int tt) { t->wrapS = s; t->wrapT = tt; }
void C3D_TexBind(int unit, C3D_Tex* t)
{
	if (unit < 0 || unit >= 3)
		return;
	if (unit == 1 && (!!t != !!s_units[1] || (t && t->alphaIsU != s_units[1]->alphaIsU)))
		s_envDirty = true;
	s_units[unit] = t;
}

bool C3D_TexFromPicture(C3D_Tex* tex, const char* key)
{
	if (!Gles::ready())
	{
		// (no GPU: the game runs on under the diagnostic screen)
		*tex = C3D_Tex();
		tex->width = tex->height = 8;
		return Vfs::exists(key);
	}
	std::vector<u8> file;
	Image img;
	std::string error;
	if (!Vfs::read(key, file))
		return false;
	if (!imageDecode(file.data(), file.size(), key, img, &error))
	{
		logf("gpu: %s: %s", key, error.c_str());
		return false;
	}
	std::vector<u8>().swap(file);
	auto* g = new (std::nothrow) Gles::Texture();
	if (!g || !Gles::textureCreate(*g, img, key))
	{
		delete g;
		return false;
	}
	*tex = C3D_Tex();
	tex->width = (u16)g->width;
	tex->height = (u16)g->height;
	tex->size = g->bytes;
	tex->filter = GPU_LINEAR;
	tex->native = g;
	Gles::textureLater(g);
	return true;
}

// The 3DS's own texture files aren't read here: a picture comes from Data Files or the converter's folder over it
Tex3DS_Texture Tex3DS_TextureImport(const void*, size_t, C3D_Tex*, void*, bool) { return nullptr; }
Tex3DS_Texture Tex3DS_TextureImportStdio(FILE*, C3D_Tex*, void*, bool) { return nullptr; }
void Tex3DS_TextureFree(Tex3DS_Texture) {}

// ---- the texture combiners

C3D_TexEnv* C3D_GetTexEnv(int id) { return &s_env[std::clamp(id, 0, 5)]; }
void C3D_TexEnvInit(C3D_TexEnv* env)
{
	for (int i = 0; i < 3; i++)
	{
		env->srcRgb[i] = env->srcAlpha[i] = i == 0 ? GPU_PREVIOUS : GPU_PRIMARY_COLOR;
		env->opRgb[i] = GPU_TEVOP_RGB_SRC_COLOR;
		env->opAlpha[i] = GPU_TEVOP_A_SRC_ALPHA;
	}
	env->funcRgb = env->funcAlpha = GPU_REPLACE;
	env->scaleRgb = env->scaleAlpha = 1.0f;
	env->color = 0xFFFFFFFF;
	s_envDirty = true;
}
void C3D_TexEnvSrc(C3D_TexEnv* env, int mode, int s1, int s2, int s3)
{
	if (mode & C3D_RGB)
		env->srcRgb[0] = s1, env->srcRgb[1] = s2, env->srcRgb[2] = s3;
	if (mode & C3D_Alpha)
		env->srcAlpha[0] = s1, env->srcAlpha[1] = s2, env->srcAlpha[2] = s3;
	s_envDirty = true;
}
void C3D_TexEnvOpRgb(C3D_TexEnv* env, int o1, int o2, int o3)
{
	env->opRgb[0] = o1, env->opRgb[1] = o2, env->opRgb[2] = o3;
	s_envDirty = true;
}
void C3D_TexEnvFunc(C3D_TexEnv* env, int mode, int func)
{
	if (mode & C3D_RGB)
		env->funcRgb = func;
	if (mode & C3D_Alpha)
		env->funcAlpha = func;
	s_envDirty = true;
}
void C3D_TexEnvColor(C3D_TexEnv* env, u32 color)
{
	env->color = color;
	s_envDirty = true;
}
void C3D_TexEnvScale(C3D_TexEnv* env, int mode, int scale)
{
	float f = scale == GPU_TEVSCALE_4 ? 4.0f : scale == GPU_TEVSCALE_2 ? 2.0f : 1.0f;
	if (mode & C3D_RGB)
		env->scaleRgb = f;
	if (mode & C3D_Alpha)
		env->scaleAlpha = f;
	s_envDirty = true;
}

// ---- shaders and their uniforms

DVLB_s* DVLB_ParseFile(u32*, u32) { return new DVLB_s(); }
void DVLB_Free(DVLB_s* d) { delete d; }
int shaderProgramInit(shaderProgram_s* p)
{
	static shaderInstance_s si;
	p->vertexShader = &si;
	return 0;
}
int shaderProgramFree(shaderProgram_s*) { return 0; }
int shaderProgramSetVsh(shaderProgram_s*, DVLE_s*) { return 0; }
// (the rows of world_v.cg's array)
s8 shaderInstanceGetUniformLocation(shaderInstance_s*, const char* name)
{
	static const struct { const char* name; int slot; } kSlots[] = { { "projection", 0 }, { "modelView", 4 },
		{ "uvOffset", 8 }, { "fogVec", 9 }, { "posOffset", 10 }, { "posScale", 11 }, { "uvScale", 12 }, { "tint", 13 },
		{ "lightPos", 14 }, { "lightColor", 15 }, { "ambientAdd", 16 }, { "torchVec", 17 }, { "stereoCurve", 18 },
		{ "bones", 19 }, { "lamp", 19 }, { "sideLight", 20 }, { "gammaOn", 0 }, { "lightOn", 1 }, { "stereoOn", 2 } };
	for (auto& s : kSlots)
		if (strcmp(s.name, name) == 0)
			return (s8)s.slot;
	return -1;
}
void C3D_BindProgram(shaderProgram_s*) {}

static void takeStaged()
{
	for (int i = s_stagedFrom; i < s_stagedTo; i++)
	{
		s_unif[i][0] = s_staged[i].x, s_unif[i][1] = s_staged[i].y;
		s_unif[i][2] = s_staged[i].z, s_unif[i][3] = s_staged[i].w;
	}
	s_stagedFrom = s_stagedTo = 0;
}
C3D_FVec* C3D_FVUnifWritePtr(int, int id, int size)
{
	static C3D_FVec spare[96];
	if (id < 0 || size < 0 || id + size > 96)
		return spare;
	takeStaged();
	s_stagedFrom = id;
	s_stagedTo = id + size;
	s_boneRows = id + size;
	s_unifDirty = true;
	return &s_staged[id];
}
void C3D_FVUnifSet(int, int id, float x, float y, float z, float w)
{
	if (id < 0 || id >= 96)
		return;
	if (s_stagedTo)
		takeStaged();
	float* u = s_unif[id];
	if (u[0] == x && u[1] == y && u[2] == z && u[3] == w)
		return;
	u[0] = x, u[1] = y, u[2] = z, u[3] = w;
	s_unifDirty = true;
}
void C3D_BoolUnifSet(int, int id, bool value)
{
	bool& b = id == 0 ? s_gammaOn : s_lightOn;
	if (id > 1 || b == value)
		return;
	b = value;
	s_unifDirty = true;
}
void C3D_FVUnifMtx4x4(int, int id, const C3D_Mtx* m)
{
	for (int r = 0; r < 4; r++)
		C3D_FVUnifSet(GPU_VERTEX_SHADER, id + r, m->r[r].x, m->r[r].y, m->r[r].z, m->r[r].w);
}

// ---- vertex layouts and the draws

C3D_AttrInfo* C3D_GetAttrInfo() { return &s_attr; }
void AttrInfo_Init(C3D_AttrInfo* info) { info->count = 0; }
int AttrInfo_AddLoader(C3D_AttrInfo* info, int, int format, int count)
{
	if (info->count >= 8)
		return -1;
	info->format[info->count] = format;
	info->elements[info->count] = count;
	return info->count++;
}
C3D_BufInfo* C3D_GetBufInfo() { return &s_buf; }
void BufInfo_Init(C3D_BufInfo* info)
{
	info->data = nullptr;
	info->stride = 0;
	info->data2 = nullptr;
	info->stride2 = 0;
	info->split = 8;
}
int BufInfo_Add(C3D_BufInfo* info, const void* data, ptrdiff_t stride, int attribCount, u64)
{
	if (info->data)
	{
		info->data2 = data;
		info->stride2 = (int)stride;
		return 1;
	}
	info->data = data;
	info->stride = (int)stride;
	info->split = attribCount;
	return 0;
}

// (near is 0 here: what was greater is less)
static GLenum depthFunc(int f)
{
	switch (f)
	{
	case GPU_NEVER: return GL_NEVER;
	case GPU_LESS: return GL_GREATER;
	case GPU_LEQUAL: return GL_GEQUAL;
	case GPU_EQUAL: return GL_EQUAL;
	case GPU_NOTEQUAL: return GL_NOTEQUAL;
	case GPU_GREATER: return GL_LESS;
	case GPU_GEQUAL: return GL_LEQUAL;
	default: return GL_ALWAYS;
	}
}

// The attributes' places in the buffers bound (offsets), or in memory
static void setLayout()
{
	size_t at = 0, at2 = 0;
	GLuint id = 0, id2 = 0;
	bool kept = Gles::buffer(s_buf.data, GL_ARRAY_BUFFER, at, id);
	if (kept && s_buf.data2)
		kept = Gles::buffer(s_buf.data2, GL_ARRAY_BUFFER, at2, id2);
	if (!kept)
		id = id2 = 0;
	const void* first = kept ? (const void*)at : s_buf.data;
	const void* second = kept ? (const void*)at2 : s_buf.data2;
	const u32 layout = (u32)s_buf.stride | (u32)s_buf.stride2 << 8 | (u32)s_attr.count << 16 | (s_buf.data2 ? 1u << 24 : 0)
		| (s_attr.format[0] == GPU_FLOAT ? 1u << 25 : 0);
	setAttributes(std::min(s_attr.count, 5));
	static GLuint boundId2 = 0;
	if (s_bound.layout == layout && s_bound.verts == first && s_bound.verts2 == second && s_bound.vertsId == id && boundId2 == id2)
		return;
	s_bound.layout = layout;
	s_bound.verts = first, s_bound.verts2 = second;
	s_bound.vertsId = id, boundId2 = id2;
	Gles::bindBuffer(GL_ARRAY_BUFFER, id);
	const u8* p = (const u8*)first;
	int stride = s_buf.stride;
	for (int i = 0; i < s_attr.count && i < 5; i++)
	{
		if (s_buf.data2 && i == s_buf.split)
		{
			Gles::bindBuffer(GL_ARRAY_BUFFER, id2);
			p = (const u8*)second;
			stride = s_buf.stride2;
		}
		// (bytes as 0 to 1 but for the bone numbers, shorts as the numbers they are)
		const int f = s_attr.format[i];
		glVertexAttribPointer((GLuint)i, s_attr.elements[i], f == GPU_FLOAT ? GL_FLOAT : f == GPU_SHORT ? GL_SHORT : GL_UNSIGNED_BYTE,
			f != GPU_FLOAT && f != GPU_SHORT && i != 3, stride, p);
		p += attrSize(f) * s_attr.elements[i];
	}
}

// The uniform rows the program doesn't hold yet, in runs
static void sendRows(Program& p, const float (*want)[4], int from, int to)
{
	for (int i = from; i < to;)
	{
		if (!p.fresh && memcmp(p.hasU[i], want[i], 16) == 0)
		{
			i++;
			continue;
		}
		int end = i + 1;
		while (end < to && (p.fresh || memcmp(p.hasU[end], want[end], 16) != 0))
			end++;
		memcpy(p.hasU[i], want[i], (size_t)(end - i) * 16);
		if (p.u[i] >= 0)
			glUniform4fv(p.u[i], end - i, want[i]);
		i = end;
	}
}

void C3D_DrawElements(int, int count, int, const void* indices)
{
	if (count < 3 || !s_buf.data || !openScene())
		return;
	if (!gpuMemOwns(s_buf.data) || !gpuMemOwns(indices) || (s_buf.data2 && !gpuMemOwns(s_buf.data2)))
	{
		monitorOnce("gpu-memory", "gpu: a draw from memory outside the pool (vertices %p, indices %p), left out", s_buf.data, indices);
		return;
	}
	flush2d();
	if (s_stagedTo)
		takeStaged();
	Program* p = worldProgram();
	if (!p)
		return;
	const bool newProgram = s_bound.program != p;
	useProgram(p->id);
	s_bound.program = p;
	setDepth(s_depthOn, depthFunc(s_depthFunc), s_depthOn && s_depthWrite);
	setCull(s_cull == GPU_CULL_BACK_CCW);
	setBlend(s_blend[0], s_blend[1], s_blend[2], s_blend[3]);
	for (int i = 0; i < 2; i++)
		if (p->tex[i])
			setTexture(i, s_units[i], false);
	float place[4] = { 1.0f - 2.0f * s_zOffset, -2.0f * s_zScale, onScreen(s_scene) ? 1.0f : -1.0f, 0.0f };
	if (newProgram || s_unifDirty || memcmp(place, s_unif[18], 16) != 0)
	{
		memcpy(s_unif[18], place, 16);
		const int rows = std::min(p->rows, p->rows > 21 ? std::max(19, s_boneRows) : 21);
		float light[4];
		memcpy(light, s_unif[15], 16);
		if (!s_lightOn)
			memset(s_unif[15], 0, 16);                   // (no carried light: its colour nothing)
		sendRows(*p, s_unif, 0, p->fresh ? p->rows : rows);
		memcpy(s_unif[15], light, 16);
		s_unifDirty = false;
	}
	if (p->constants && (newProgram || s_envDirty))
	{
		float k[7][4] = {};
		for (int i = 0; i < 6; i++)
			for (int c = 0; c < 4; c++)
				k[i][c] = (float)(s_env[i].color >> (c * 8) & 255) / 255.0f;
		k[6][0] = ((float)s_alphaRef + (s_alphaFunc == GPU_GEQUAL ? -0.5f : 0.5f)) / 255.0f;
		if (p->fresh || memcmp(k, p->hasK, (size_t)p->constants * 16) != 0)
		{
			memcpy(p->hasK, k, sizeof(k));
			glUniform4fv(p->k, p->constants, k[0]);
		}
	}
	p->fresh = false;
	s_envDirty = false;
	setLayout();
	size_t at = 0;
	GLuint id = 0;
	// (vertices from memory: the driver looks through the indices for how many, so those from memory too)
	const bool kept = s_bound.vertsId && Gles::buffer(indices, GL_ELEMENT_ARRAY_BUFFER, at, id);
	if (!kept)
		Gles::bindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	glDrawElements(GL_TRIANGLES, count / 3 * 3, GL_UNSIGNED_SHORT, kept ? (const void*)at : indices);
}

void gpuMemReclaim() { bury(); }

// ---- the HUD's panel kept: most of it shows the same for seconds, and building it again (its text above all) costs the
// CPU more than drawing it, so the frames between two builds draw the pieces the last one made

void displayPanelRecord(bool on)
{
	flush2d();
	if (on)
		s_panelRuns.clear();
	s_panelRecording = on;
	s_panelKept = !on;
}

bool displayPanelReplay()
{
	if (!s_panelKept || s_panelRuns.empty())
		return false;
	s_target = &s_screens[1];
	if (!openScene())
		return false;
	flush2d();
	for (const Run& r : s_panelRuns)
	{
		if (r.tex && !nativeOf(r.tex))
			continue;
		s_verts = r.verts;
		s_indices = r.indices;
		send2d(r.tex);
	}
	return true;
}

// ---- citro2d

void C2D_Prepare() {}
void C2D_SceneBegin(C3D_RenderTarget* t) { C3D_FrameDrawOn(t); }
void C2D_TargetClear(C3D_RenderTarget* t, u32 color)
{
	if (t && s_inFrame)
		clear(t, color);
}
void C2D_ViewReset() { s_view2d[0] = s_view2d[1] = 0.0f; }
void C2D_ViewTranslate(float x, float y) { s_view2d[0] += x; s_view2d[1] += y; }

bool C2D_DrawRectSolid(float x, float y, float, float w, float h, u32 c)
{
	if (w < 0.0f)
		x += w, w = -w;
	if (h < 0.0f)
		y += h, h = -h;
	const Vertex2d v[4] = { { x, y, 0, 0, 2, c }, { x + w, y, 0, 0, 2, c }, { x + w, y + h, 0, 0, 2, c }, { x, y + h, 0, 0, 2, c } };
	piece(v, 4, nullptr);
	return true;
}

bool C2D_DrawTriangle(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2, float)
{
	const Vertex2d v[3] = { { x0, y0, 0, 0, 2, c0 }, { x1, y1, 0, 0, 2, c1 }, { x2, y2, 0, 0, 2, c2 } };
	piece(v, 3, nullptr);
	return true;
}

// Corners around (cx, cy), turned by angle; the subtexture's v runs up from the picture's foot
static bool drawImage(C2D_Image img, float cx, float cy, float hw, float hh, float angle, const C2D_ImageTint* tint)
{
	if (!img.tex || !img.subtex)
		return true;
	const Tex3DS_SubTexture* s = img.subtex;
	const float c = cosf(angle), sn = sinf(angle);
	// (around the piece: top left, top right, bottom right, bottom left; the tint's corners are in reading order)
	static const float kCorner[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
	static const int kTint[4] = { 0, 1, 3, 2 };
	const float uv[4][2] = { { s->left, s->top }, { s->right, s->top }, { s->right, s->bottom }, { s->left, s->bottom } };
	Vertex2d v[4];
	for (int i = 0; i < 4; i++)
	{
		const float dx = kCorner[i][0] * hw, dy = kCorner[i][1] * hh;
		const C2D_Tint t = tint ? tint->corners[kTint[i]] : C2D_Tint{ 0xFFFFFFFF, 0.0f };
		v[i] = { cx + dx * c - dy * sn, cy + dx * sn + dy * c, uv[i][0], 1.0f - uv[i][1], std::clamp(t.blend, 0.0f, 1.0f), t.color };
	}
	piece(v, 4, img.tex);
	return true;
}

bool C2D_DrawImageAt(C2D_Image img, float x, float y, float, const C2D_ImageTint* tint, float sx, float sy)
{
	if (!img.subtex)
		return true;
	float w = img.subtex->width * sx, h = img.subtex->height * sy;
	return drawImage(img, x + w / 2, y + h / 2, w / 2, h / 2, 0.0f, tint);
}

bool C2D_DrawImageAtRotated(C2D_Image img, float x, float y, float, float angle, const C2D_ImageTint* tint, float sx, float sy)
{
	if (!img.subtex)
		return true;
	return drawImage(img, x, y, img.subtex->width * sx / 2, img.subtex->height * sy / 2, angle, tint);
}

// Before the theme's Morrowind font is loaded, as on the setup screens of a Vita with none of Morrowind's files yet: OpenMW's
// Mystic Cards (extern/mysticcards), 30 to a line as the 3DS's system font was
static const float kSystemScale = 30.0f / MysticCards::kLine;

int systemFontWidth(int cp)
{
	const int g = cp >= 32 && cp < 127 ? cp - 32 : '?' - 32;
	return (int)lroundf(MysticCards::kWidth[g] * 0.25f * kSystemScale);
}

void C2D_DrawText(const C2D_Text* t, u32, float x, float y, float, float sx, float sy, ...)
{
	if (!t || !t->s)
		return;
	va_list args;
	va_start(args, sy);
	u32 color = va_arg(args, u32);
	va_end(args);
	using namespace MysticCards;
	const int w = kCellW * kCols, h = kCellH * kRows;
	static Gles::Texture sheet;
	static C3D_Tex font;
	if (!font.native)
	{
		std::vector<u8> px((size_t)w * h * 4, 255);
		for (int i = 0; i < w * h; i++)
			px[i * 4 + 3] = (u8)((i & 1 ? kSheet[i / 2] >> 4 : kSheet[i / 2] & 15) * 17);
		Gles::textureCreateRgba(sheet, px.data(), w, h);
		if (!sheet.waiting)
			return;
		font.native = &sheet;
		font.width = (u16)w, font.height = (u16)h;
	}
	float pen = x;
	const float kx = kSystemScale * sx, ky = kSystemScale * sy;
	for (const char* p = t->s; *p; p++)
	{
		if ((u8)*p >= 0x80 && ((u8)*p & 0xC0) == 0x80)
			continue;
		const int g = *p >= 32 && *p < 127 ? *p - 32 : '?' - 32;
		if (g)
		{
			const float u = (float)(g % kCols) / kCols, v0 = (float)(g / kCols) / kRows, l = pen - kLeft * kx, top = y - kTop * ky;
			const float r = l + kCellW * kx, b = top + kCellH * ky, u1 = u + 1.0f / kCols, v1 = v0 + 1.0f / kRows;
			const Vertex2d v[4] = { { l, top, u, v0, 1, color }, { r, top, u1, v0, 1, color }, { r, b, u1, v1, 1, color }, { l, b, u, v1, 1, color } };
			piece(v, 4, &font);
		}
		pen += systemFontWidth(g + 32) * sx;
	}
}
