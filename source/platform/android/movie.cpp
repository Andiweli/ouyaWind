// platform/movieplayer.hpp on Android: the system's MediaPlayer, its pictures in a texture (SurfaceTexture). The Java calls
// are in MainActivity.java; they are made here on the game's thread, whose OpenGL context the texture is in
#include "platform/movieplayer.hpp"
#include "platform/android/app.hpp"
#include "platform/android/gles.hpp"
#include "components/debug/debuglog.hpp"

namespace
{
bool s_open = false, s_any = false;
C3D_Tex s_tex;
Gles::Texture s_picture;
u64 s_began = 0;
int s_frames = 0;

jmethodID method(const char* name, const char* signature) { return appJni()->GetStaticMethodID(appClass(), name, signature); }
}

bool movieOpen(const char* path)
{
	movieClose();
	if (!Gles::ready())
		return false;
	JNIEnv* env = appJni();
	s_picture = Gles::Texture();
	s_picture.target = GL_TEXTURE_EXTERNAL_OES;
	glGenTextures(1, &s_picture.id);
	const char* real = androidPath(path);
	jstring p = env->NewStringUTF(real);
	s_open = env->CallStaticBooleanMethod(appClass(), method("movieOpen", "(Ljava/lang/String;I)Z"), p, (jint)s_picture.id);
	env->DeleteLocalRef(p);
	if (!s_open)
	{
		logf("movie: %s didn't open", real);
		glDeleteTextures(1, &s_picture.id);
		s_picture = Gles::Texture();
		return false;
	}
	s_any = false;
	s_frames = 0;
	s_began = sysTimeMs();
	return true;
}

bool movieGoes()
{
	return s_open && appJni()->CallStaticBooleanMethod(appClass(), method("movieGoes", "()Z")) && (s_any || sysTimeMs() - s_began < 6000);
}

C3D_Tex* moviePicture()
{
	if (!s_open)
		return nullptr;
	JNIEnv* env = appJni();
	jfloatArray m = env->NewFloatArray(16);
	// (width and height in one, 0: nothing new)
	const jint size = env->CallStaticIntMethod(appClass(), method("moviePicture", "([F)I"), m);
	if (size)
	{
		env->GetFloatArrayRegion(m, 0, 16, s_picture.matrix);
		s_picture.width = (u32)size >> 16, s_picture.height = (u32)size & 0xFFFF;
		s_picture.levels = 1;
		s_tex = C3D_Tex();
		s_tex.width = (u16)s_picture.width, s_tex.height = (u16)s_picture.height;
		s_tex.filter = GPU_LINEAR;
		s_tex.wrapS = s_tex.wrapT = GPU_CLAMP_TO_EDGE;
		s_tex.native = &s_picture;
		if (s_frames++ == 0)
			logf("movie: first picture after %llu ms, %ux%u", sysTimeMs() - s_began, (unsigned)s_picture.width, (unsigned)s_picture.height);
		s_any = true;
	}
	env->DeleteLocalRef(m);
	return s_any ? &s_tex : nullptr;
}

void movieClose()
{
	if (!s_open)
		return;
	s_open = false;
	appJni()->CallStaticVoidMethod(appClass(), method("movieClose", "()V"));
	glDeleteTextures(1, &s_picture.id);
	s_picture = Gles::Texture();
	logf("movie: closed after %llu ms, %d pictures shown", sysTimeMs() - s_began, s_frames);
}
