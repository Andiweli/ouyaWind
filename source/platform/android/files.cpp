// The console's paths on Android:
//   ux0:data/vitawind/data, .../Data Files   the first ouyaWind folder with data/game.json in it: USB drives, then internal
//   ux0:data/vitawind/...                    what is written (saves, settings, the log, the caches): that same folder, so all
//                                            of the game is in one place; or <internal storage>/ouyaWind while its saves are
//                                            the newer ones (they were always there up to 1.0.1), or the drive can't be written
#include "platform/android/android_compat.h"
// (forced into every file with its redirections on: off again here, where the C library itself is meant)
#undef fopen
#undef stat
#undef remove
#undef rename
#undef mkdir
#undef rmdir
#undef fmemopen
#include "platform/android/app.hpp"
#include "platform/android/files.hpp"

#include <android/log.h>

static std::string s_home = "/sdcard/ouyaWind", s_data = "/sdcard/ouyaWind";

static bool there(const std::string& p)
{
	struct stat st;
	return ::stat(p.c_str(), &st) == 0;
}

// When the newest save in a folder was written; 0: there is none
static time_t newestSave(const std::string& home)
{
	struct stat st;
	time_t newest = ::stat((home + "/save.json").c_str(), &st) == 0 ? st.st_mtime : 0;
	const std::string saves = home + "/saves";
	if (DIR* d = ::opendir(saves.c_str()))
	{
		while (dirent* e = ::readdir(d))
			if (strlen(e->d_name) > 5 && !strcmp(e->d_name + strlen(e->d_name) - 5, ".json") && ::stat((saves + "/" + e->d_name).c_str(), &st) == 0 && S_ISREG(st.st_mode))
				newest = std::max(newest, st.st_mtime);
		::closedir(d);
	}
	return newest;
}

static bool canWrite(const std::string& home)
{
	const std::string probe = home + "/write.tmp";
	FILE* f = ::fopen(probe.c_str(), "w");
	if (!f)
		return false;
	const bool ok = fputc('1', f) != EOF;
	const bool closed = fclose(f) == 0;
	::remove(probe.c_str());
	return ok && closed;
}

void filesInit(const char* storage)
{
	s_home = std::string(storage && *storage ? storage : "/sdcard") + "/ouyaWind";
	s_data = s_home;
	std::vector<std::string> found;
	for (const char* top : { "/mnt", "/storage" })
		if (DIR* d = ::opendir(top))
		{
			while (dirent* e = ::readdir(d))
			{
				if (e->d_name[0] == '.' || !strncmp(e->d_name, "sdcard", 6) || !strcmp(e->d_name, "secure") || !strcmp(e->d_name, "asec")
					|| !strcmp(e->d_name, "obb") || !strcmp(e->d_name, "fuse") || !strcmp(e->d_name, "emulated"))
					continue;
				found.push_back(std::string(top) + "/" + e->d_name + "/ouyaWind");
			}
			::closedir(d);
		}
	std::sort(found.begin(), found.end());
	for (auto& f : found)
		if (there(f + "/data/game.json"))
		{
			s_data = f;
			break;
		}
	if (s_data != s_home)
	{
		const time_t internal = newestSave(s_home), drive = newestSave(s_data);
		if ((!internal || drive > internal) && canWrite(s_data))
			s_home = s_data;
	}
	::mkdir(s_home.c_str(), 0777);
	__android_log_print(ANDROID_LOG_INFO, "ouyaWind", "files: saves in %s, game data in %s", s_home.c_str(), s_data.c_str());
}

const char* filesHome() { return s_home.c_str(); }
const char* filesData() { return s_data.c_str(); }

const char* androidPath(const char* path)
{
	static const char kGame[] = "ux0:data/vitawind", kUx0[] = "ux0:data";
	if (strncmp(path, "ux0:", 4) != 0 && strncmp(path, "app0:", 5) != 0)
		return path;
	static __thread char kept[8][512];
	static __thread int at = 0;
	char* out = kept[at = (at + 1) & 7];
	const size_t game = sizeof(kGame) - 1;
	if (strncmp(path, kGame, game) == 0 && (path[game] == 0 || path[game] == '/'))
	{
		const char* rest = path + game;
		auto under = [&](const char* dir) { const size_t n = strlen(dir); return strncmp(rest, dir, n) == 0 && (rest[n] == 0 || rest[n] == '/'); };
		snprintf(out, sizeof(kept[0]), "%s%s", under("/data") || under("/Data Files") ? s_data.c_str() : s_home.c_str(), rest);
	}
	else if (strncmp(path, kUx0, sizeof(kUx0) - 1) == 0)
		snprintf(out, sizeof(kept[0]), "%s%s", s_home.c_str(), path + sizeof(kUx0) - 1);
	else
		snprintf(out, sizeof(kept[0]), "/nowhere/%s", strchr(path, ':') + 1);
	return out;
}

FILE* android_fopen(const char* path, const char* mode)
{
	FILE* f = ::fopen(androidPath(path), mode);
	// (Android 4.1's own buffer is a small one: every refill is a call into the drive's file system)
	if (f && mode[0] == 'r' && !strchr(mode, '+'))
		setvbuf(f, nullptr, _IOFBF, 16 * 1024);
	return f;
}
int android_stat(const char* path, struct stat* st) { return ::stat(androidPath(path), st); }
int android_remove(const char* path) { return ::remove(androidPath(path)); }
int android_rename(const char* from, const char* to) { return ::rename(androidPath(from), androidPath(to)); }
int android_mkdir(const char* path, int mode) { return ::mkdir(androidPath(path), (mode_t)mode); }
int android_rmdir(const char* path) { return ::rmdir(androidPath(path)); }

bool sysListDir(const char* path, const std::function<void(const char* name, bool isDir)>& fn)
{
	const std::string dir = androidPath(path);
	DIR* d = ::opendir(dir.c_str());
	if (!d)
		return false;
	while (dirent* e = ::readdir(d))
	{
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		bool isDir = e->d_type == DT_DIR;
		if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK)
		{
			struct stat st;
			isDir = ::stat((dir + "/" + e->d_name).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
		}
		fn(e->d_name, isDir);
	}
	::closedir(d);
	return true;
}

// ---- fopencookie over funopen

namespace
{
struct Cookie { void* cookie; cookie_io_functions_t io; };
int cookieRead(void* c, char* buf, int n) { Cookie* k = (Cookie*)c; return (int)k->io.read(k->cookie, buf, (size_t)n); }
fpos_t cookieSeek(void* c, fpos_t off, int whence)
{
	Cookie* k = (Cookie*)c;
	off_t at = (off_t)off;
	return k->io.seek && k->io.seek(k->cookie, &at, whence) == 0 ? (fpos_t)at : (fpos_t)-1;
}
int cookieClose(void* c)
{
	Cookie* k = (Cookie*)c;
	const int r = k->io.close ? k->io.close(k->cookie) : 0;
	delete k;
	return r;
}
}

FILE* fopencookie(void* cookie, const char*, cookie_io_functions_t io)
{
	Cookie* k = new Cookie{ cookie, io };
	FILE* f = funopen(k, cookieRead, nullptr, cookieSeek, cookieClose);
	if (!f)
		delete k;
	return f;
}

// ---- ouya.txt

std::string appConfig(const char* name, const char* otherwise)
{
	std::string out = otherwise;
	if (FILE* f = ::fopen((s_home + "/ouya.txt").c_str(), "r"))
	{
		char line[128];
		const size_t n = strlen(name);
		while (fgets(line, sizeof(line), f))
			if (strncmp(line, name, n) == 0 && line[n] == '=')
			{
				line[strcspn(line, "\r\n")] = 0;
				out = line + n + 1;
			}
		fclose(f);
	}
	return out;
}
int appConfigInt(const char* name, int otherwise)
{
	const std::string v = appConfig(name, "");
	return v.empty() ? otherwise : atoi(v.c_str());
}
