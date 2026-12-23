// Files, paths, time, strings and other KERNEL32/ADVAPI32 services.
// Every drive letter means the game's data folder. Writes go to a separate save folder that is looked at first.
#include "rt.h"
#include <dirent.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/resource.h>
#include <errno.h>
#include <ctype.h>
static char ddir[1024], sdir[1024], cwd[512] = ""; // cwd: relative to the root, '/' separated, no leading slash
void paths_init(const char *d, const char *s) { strlcpy(ddir, d, sizeof ddir); strlcpy(sdir, s, sizeof sdir); size_t n = strlen(sdir); if (n && sdir[n - 1] == '/') sdir[n - 1] = 0; struct rlimit rl; getrlimit(RLIMIT_NOFILE, &rl); rl.rlim_cur = rl.rlim_max < 8192 ? rl.rlim_max : 8192; setrlimit(RLIMIT_NOFILE, &rl); LOG("data %s\nsaves %s", ddir, sdir); mkdir(sdir, 0755); }
static void rel(const char *w, char *out, size_t n) { // Windows path -> normalised relative path
    char t[1024]; if (w[0] && w[1] == ':') { w += 2; if (*w != '\\' && *w != '/') { snprintf(t, sizeof t, "%s/%s", cwd, w); goto go; } }
    if (*w == '\\' || *w == '/') strlcpy(t, w, sizeof t); else snprintf(t, sizeof t, "%s/%s", cwd, w);
go: for (char *p = t; *p; p++) if (*p == '\\') *p = '/';
    out[0] = 0; char *sv; for (char *p = strtok_r(t, "/", &sv); p; p = strtok_r(0, "/", &sv)) { if (!strcmp(p, ".")) continue; if (!strcmp(p, "..")) { char *q = strrchr(out, '/'); if (q) *q = 0; else out[0] = 0; continue; } if (out[0]) strlcat(out, "/", n); strlcat(out, p, n); }
}
static bool resolve(const char *root, const char *r, char *out, size_t n) { // case-insensitive; false if missing (out then holds a usable new path)
    strlcpy(out, root, n); char t[1024]; strlcpy(t, r, sizeof t); char *sv; bool ok = true; struct stat st;
    for (char *p = strtok_r(t, "/", &sv); p; p = strtok_r(0, "/", &sv)) {
        char found[256]; strlcpy(found, p, sizeof found); size_t k = strlen(out); snprintf(out + k, n - k, "/%s", p);
        if (ok && stat(out, &st)) { out[k] = 0; DIR *d = opendir(out); struct dirent *e; bool hit = false; if (d) { while ((e = readdir(d))) if (!strcasecmp(e->d_name, p)) { strlcpy(found, e->d_name, sizeof found); hit = true; break; } closedir(d); } snprintf(out + k, n - k, "/%s", found); if (!hit) ok = false; }
    }
    return ok;
}
static bool hidden(const char *r) { char b[1024], p[1100]; snprintf(b, sizeof b, "%s.deleted", r); return resolve(sdir, b, p, sizeof p); }
static bool find(const char *r, char *out, size_t n) { if (resolve(sdir, r, out, n)) return true; if (hidden(r)) return false; return resolve(ddir, r, out, n); }
static void mkparents(char *p) { for (char *q = p + strlen(sdir) + 1; (q = strchr(q, '/')); q++) { *q = 0; mkdir(p, 0755); *q = '/'; } }
extern void menu_shot_read(int slot, int fd, bool original), menu_shot_write(int slot, int fd);
static int slot_of(const char *r) { int n = -1, e = 0; return sscanf(r, "%*4[dataDATA]/%d.%*[nN]%*[gG]%*[bB]%n", &n, &e) == 1 && e && !r[e] && n >= 0 && n < 12 ? n : -1; } // picture of a saved game
typedef struct { int fd, shot; uint8_t *mem; uint32_t len, pos; bool used, map; char name[64]; } File;
static File files[4096];
static File *fil(uint32_t h) { return h >= 0x30000 && h < 0x30000 + 4096 * 4 && files[(h - 0x30000) / 4].used ? &files[(h - 0x30000) / 4] : 0; }
API(CreateFileA, 7) {
    char r[1024], p[1100]; const char *w = PSTR(a[0]); rel(w, r, sizeof r); int i = 1; while (i < 4096 && files[i].used) i++; if (i == 4096) { last_error = 4; return -1; } File *f = &files[i]; memset(f, 0, sizeof *f); f->fd = -1;
    bool wr = a[1] & 0x40000000; uint32_t disp = a[4];
    if (!strcasecmp(r, "config.dat") && !wr) { f->mem = (uint8_t *)"xgc:\\\r\n\x1a"; f->len = 8; } // picture through GDI, data in the root of c:
    else if (!wr) { if (!find(r, p, sizeof p) || (f->fd = open(p, O_RDONLY)) < 0) { LOG("open %s: missing", r); last_error = 2; return -1; } struct stat st; fstat(f->fd, &st); if (S_ISDIR(st.st_mode)) { close(f->fd); last_error = 5; return -1; } if (slot_of(r) >= 0) menu_shot_read(slot_of(r), f->fd, !strncmp(p, ddir, strlen(ddir)) && p[strlen(ddir)] == '/'); }
    else {
        char s[1100]; bool have = find(r, p, sizeof p), over = resolve(sdir, r, s, sizeof s);
        if (disp == 1 && have) { last_error = 80; return -1; } if ((disp == 3 || disp == 5) && !have) { last_error = 2; return -1; }
        mkparents(s); bool keep = disp == 3 || disp == 4;
        if (have && !over && keep) { int in = open(p, O_RDONLY), o = open(s, O_CREAT | O_TRUNC | O_WRONLY, 0644); char b[65536]; ssize_t k; while ((k = read(in, b, sizeof b)) > 0) if (write(o, b, k) != k) break; close(in); close(o); }
        f->fd = open(s, O_RDWR | O_CREAT | (keep ? 0 : O_TRUNC), 0644); if (f->fd < 0) { last_error = 5; return -1; }
        strlcat(s, ".deleted", sizeof s); unlink(s); LOG("write %s", r); f->shot = slot_of(r) + 1;
    }
    strlcpy(f->name, r, sizeof f->name); f->used = true; last_error = 0; if (verbose > 1 || !wr) LOG("open %s -> %x", r, 0x30000 + i * 4); return 0x30000 + i * 4;
}
extern bool obj_close(uint32_t h);
API(CloseHandle, 1) { File *f = fil(a[0]); if (!f) return obj_close(a[0]); if (f->shot) menu_shot_write(f->shot - 1, f->fd); if (f->fd >= 0) close(f->fd); f->used = false; return 1; }
API(ReadFile, 5) { File *f = fil(a[0]); if (!f) { last_error = 6; return 0; } ssize_t n; if (f->mem) { n = f->len - f->pos; if (n > a[2]) n = a[2]; memcpy(MEM + a[1], f->mem + f->pos, n); f->pos += n; } else n = read(f->fd, MEM + a[1], a[2]); if (n < 0) { last_error = 30; return 0; } if (a[3]) M32(a[3]) = n; return 1; }
API(WriteFile, 5) { if (a[0] == 0x7001 || a[0] == 0x7002) { fwrite(PSTR(a[1]), 1, a[2], stderr); if (a[3]) M32(a[3]) = a[2]; return 1; } File *f = fil(a[0]); if (!f || f->fd < 0) { last_error = 6; return 0; } ssize_t n = write(f->fd, MEM + a[1], a[2]); if (n < 0) { last_error = 112; return 0; } if (a[3]) M32(a[3]) = n; return 1; }
API(SetFilePointer, 4) { File *f = fil(a[0]); if (!f) { last_error = 6; return -1; } if (f->mem) { int64_t q = (int32_t)a[1] + (a[3] == 0 ? 0 : a[3] == 1 ? f->pos : f->len); if (q < 0) return -1; f->pos = q > f->len ? f->len : q; last_error = 0; return f->pos; } off_t o = lseek(f->fd, (int32_t)a[1], a[3]); if (o < 0) { last_error = 131; return -1; } if (a[2]) M32(a[2]) = 0; last_error = 0; return (uint32_t)o; }
API(GetFileSize, 2) { File *f = fil(a[0]); if (!f) return -1; if (a[1]) M32(a[1]) = 0; if (f->mem) return f->len; struct stat st; fstat(f->fd, &st); return st.st_size; }
API(SetEndOfFile, 1) { File *f = fil(a[0]); return f && f->fd >= 0 && !ftruncate(f->fd, lseek(f->fd, 0, SEEK_CUR)); }
STUB(FlushFileBuffers, 1, 1) STUB(LockFile, 5, 1) STUB(UnlockFile, 5, 1)
API(GetFileType, 1) { return fil(a[0]) ? 1 : (a[0] & ~3u) == 0x7000 ? 2 : 0; } API(GetStdHandle, 1) { return a[0] == 0xfffffff6 ? 0x7000 : a[0] == 0xfffffff5 ? 0x7001 : 0x7002; } STUB(SetStdHandle, 2, 1) API(SetHandleCount, 1) { return a[0]; }
API(DuplicateHandle, 7) { last_error = 6; return 0; }
API(CreateFileMappingA, 6) { return a[0]; } // the mapping is the file itself
API(MapViewOfFile, 5) { File *f = fil(a[0]); if (!f || f->fd < 0) return 0; struct stat st; fstat(f->fd, &st); uint32_t n = a[4] ? a[4] : st.st_size - a[3], p = gcalloc(n + 16); pread(f->fd, MEM + p, n, a[3]); return p; } API(UnmapViewOfFile, 1) { gfree(a[0]); return 1; }
API(DeleteFileA, 1) { char r[1024], p[1100]; rel(PSTR(a[0]), r, sizeof r); if (!find(r, p, sizeof p)) { last_error = 2; return 0; } if (resolve(sdir, r, p, sizeof p)) unlink(p); if (resolve(ddir, r, p, sizeof p)) { snprintf(p, sizeof p, "%s/%s.deleted", sdir, r); mkparents(p); int f = open(p, O_CREAT | O_WRONLY, 0644); if (f >= 0) close(f); } return 1; }
API(MoveFileA, 2) { char r[1024], q[1024], p[1100], s[1100]; rel(PSTR(a[0]), r, sizeof r); rel(PSTR(a[1]), q, sizeof q); if (!find(r, p, sizeof p)) { last_error = 2; return 0; } resolve(sdir, q, s, sizeof s); mkparents(s); int in = open(p, O_RDONLY), o = open(s, O_CREAT | O_TRUNC | O_WRONLY, 0644); char b[65536]; ssize_t k; while ((k = read(in, b, sizeof b)) > 0) if (write(o, b, k) != k) break; close(in); close(o); strlcat(s, ".deleted", sizeof s); unlink(s); uint32_t t[1] = {a[0]}; return h_DeleteFileA(c, t); }
API(GetFileAttributesA, 1) { char r[1024], p[1100]; struct stat st; rel(PSTR(a[0]), r, sizeof r); if (!find(r, p, sizeof p) || stat(p, &st)) { last_error = 2; return -1; } return S_ISDIR(st.st_mode) ? 0x10 : 0x20; } STUB(SetFileAttributesA, 2, 1)
// The game remembers its start folder without the drive and the last backslash. Here that is the root, so an empty path means the root.
API(SetCurrentDirectoryA, 1) { char r[1024], p[1100]; rel(M8(a[0]) ? PSTR(a[0]) : "\\", r, sizeof r); if (r[0] && !find(r, p, sizeof p)) { last_error = 3; return 0; } strlcpy(cwd, r, sizeof cwd); LOG("cd %s", cwd); return 1; }
static uint32_t full(const char *r, uint32_t n, uint32_t o) { char b[1100]; snprintf(b, sizeof b, "C:\\%s", r); for (char *p = b; *p; p++) if (*p == '/') *p = '\\'; if (strlen(b) + 1 > n) return strlen(b) + 1; strcpy(PSTR(o), b); return strlen(b); }
API(GetCurrentDirectoryA, 2) { return full(cwd, a[0], a[1]); }
API(GetFullPathNameA, 4) { char r[1024]; rel(PSTR(a[0]), r, sizeof r); uint32_t n = full(r, a[1], a[2]); if (a[3] && n < a[1]) { char *q = strrchr(PSTR(a[2]), '\\'); M32(a[3]) = q ? a[2] + (q + 1 - PSTR(a[2])) : a[2]; } return n; }
API(GetShortPathNameA, 3) { strlcpy(PSTR(a[1]), PSTR(a[0]), a[2]); return strlen(PSTR(a[1])); }
STUB(GetDriveTypeA, 1, 3) API(GetDiskFreeSpaceA, 5) { M32(a[1]) = 8; M32(a[2]) = 512; M32(a[3]) = 200000; M32(a[4]) = 400000; return 1; }
API(GetVolumeInformationA, 8) { if (a[1]) strlcpy(PSTR(a[1]), "ROBINSON", a[2]); if (a[3]) M32(a[3]) = 0x12345678; if (a[4]) M32(a[4]) = 255; if (a[5]) M32(a[5]) = 0; if (a[6]) strlcpy(PSTR(a[6]), "FAT32", a[7]); return 1; }
API(GetTempFileNameA, 4) { static int n = 1; int k = a[2] ? a[2] : n++; sprintf(PSTR(a[3]), "%s\\%.3s%04X.TMP", PSTR(a[0]), PSTR(a[1]), k); return k; }
// ---- time
static uint64_t ft_of(time_t t) { return ((uint64_t)t + 11644473600ull) * 10000000ull; }
static void systime(uint32_t p, struct tm *t, int ms) { M16(p) = t->tm_year + 1900; M16(p + 2) = t->tm_mon + 1; M16(p + 4) = t->tm_wday; M16(p + 6) = t->tm_mday; M16(p + 8) = t->tm_hour; M16(p + 10) = t->tm_min; M16(p + 12) = t->tm_sec; M16(p + 14) = ms; }
API(GetLocalTime, 1) { struct timeval v; gettimeofday(&v, 0); systime(a[0], localtime(&v.tv_sec), v.tv_usec / 1000); return 0; } API(GetSystemTime, 1) { struct timeval v; gettimeofday(&v, 0); systime(a[0], gmtime(&v.tv_sec), v.tv_usec / 1000); return 0; }
API(GetTimeZoneInformation, 1) { memset(MEM + a[0], 0, 172); time_t t = time(0); M32(a[0]) = -(localtime(&t)->tm_gmtoff / 60); return 0; }
API(FileTimeToLocalFileTime, 2) { M64(a[1]) = M64(a[0]); return 1; } API(LocalFileTimeToFileTime, 2) { M64(a[1]) = M64(a[0]); return 1; }
API(FileTimeToSystemTime, 2) { time_t t = M64(a[0]) / 10000000ull - 11644473600ull; systime(a[1], localtime(&t), 0); return 1; }
API(SystemTimeToFileTime, 2) { struct tm t = {0}; t.tm_year = M16(a[0]) - 1900; t.tm_mon = M16(a[0] + 2) - 1; t.tm_mday = M16(a[0] + 6); t.tm_hour = M16(a[0] + 8); t.tm_min = M16(a[0] + 10); t.tm_sec = M16(a[0] + 12); t.tm_isdst = -1; M64(a[1]) = ft_of(mktime(&t)); return 1; }
API(GetFileTime, 4) { File *f = fil(a[0]); struct stat st = {0}; if (f && f->fd >= 0) fstat(f->fd, &st); for (int i = 1; i < 4; i++) if (a[i]) M64(a[i]) = ft_of(st.st_mtime); return 1; } STUB(SetFileTime, 4, 1)
API(timeGetTime, 0) { if (is_main()) present(false); gil_yield(); return now_ms(); } API(GetTickCount, 0) { gil_yield(); return now_ms(); } STUB(timeBeginPeriod, 1, 0) STUB(timeEndPeriod, 1, 0)
API(QueryPerformanceCounter, 1) { M64(a[0]) = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000; return 1; } API(QueryPerformanceFrequency, 1) { M64(a[0]) = 1000000; return 1; }
API(mciSendStringA, 4) { LOG("mci: %s", PSTR(a[0])); if (a[1] && a[2]) M8(a[1]) = 0; return 277; } API(mciGetErrorStringA, 3) { strlcpy(PSTR(a[1]), "No video device", a[2]); return 1; }
// ---- directory search
typedef struct { char names[1024][64]; char dir[1024]; int n, i; bool used; } Search; static Search *srch[16];
static bool wild(const char *p, const char *s) { if (!*p) return !*s; if (*p == '*') { if (!strcmp(p, "*.*")) return true; for (;; s++) { if (wild(p + 1, s)) return true; if (!*s) return false; } } return *s && (*p == '?' || tolower(*p) == tolower(*s)) && wild(p + 1, s + 1); }
static void fdata(Search *s, uint32_t p) { char r[1100], q[1200]; struct stat st = {0}; snprintf(r, sizeof r, "%s/%s", s->dir, s->names[s->i]); find(r, q, sizeof q); stat(q, &st); memset(MEM + p, 0, 318); M32(p) = S_ISDIR(st.st_mode) ? 0x10 : 0x20; for (int i = 4; i <= 20; i += 8) M64(p + i) = ft_of(st.st_mtime); M32(p + 32) = st.st_size; strlcpy(PSTR(p + 44), s->names[s->i++], 260); }
API(FindFirstFileA, 2) {
    char r[1024], p[1100]; rel(PSTR(a[0]), r, sizeof r); LOG("find %s", r); int h = 0; while (h < 16 && srch[h] && srch[h]->used) h++; if (h == 16) return -1; if (!srch[h]) srch[h] = malloc(sizeof(Search)); Search *s = srch[h]; s->n = s->i = 0; char *q = strrchr(r, '/'); const char *pat = q ? q + 1 : r; if (q) { *q = 0; strlcpy(s->dir, r, sizeof s->dir); } else s->dir[0] = 0;
    for (int k = 0; k < 2; k++) { if (!resolve(k ? ddir : sdir, s->dir, p, sizeof p)) continue; DIR *d = opendir(p); struct dirent *e; if (!d) continue; while ((e = readdir(d))) { if (e->d_name[0] == '.' || strstr(e->d_name, ".deleted") || strlen(e->d_name) > 63 || !wild(pat, e->d_name) || s->n == 1024) continue; bool dup = false; for (int i = 0; i < s->n; i++) if (!strcasecmp(s->names[i], e->d_name)) dup = true; char x[1100]; snprintf(x, sizeof x, "%s/%s", s->dir, e->d_name); if (dup || (k && hidden(x))) continue; strlcpy(s->names[s->n++], e->d_name, 64); } closedir(d); }
    if (!s->n) { last_error = 2; return -1; } s->used = true; fdata(s, a[1]); return 0x7100 + h;
}
API(FindNextFileA, 2) { Search *s = srch[(a[0] - 0x7100) & 15]; if (s->i >= s->n) { last_error = 18; return 0; } fdata(s, a[1]); return 1; } API(FindClose, 1) { if (a[0] - 0x7100 < 16) srch[a[0] - 0x7100]->used = false; return 1; }
// ---- process
API(GetLastError, 0) { return last_error; } API(SetLastError, 1) { last_error = a[0]; return 0; } STUB(SetErrorMode, 1, 0) STUB(GetVersion, 0, 0xC0000A04)
API(GetVersionExA, 1) { M32(a[0] + 4) = 4; M32(a[0] + 8) = 10; M32(a[0] + 12) = 0x040a07ce; M32(a[0] + 16) = 1; M8(a[0] + 20) = 0; return 1; } STUB(GetProcessVersion, 1, 0x40000)
extern void quit_now(int code); API(ExitProcess, 1) { quit_now(a[0]); return 0; } API(TerminateProcess, 2) { quit_now(a[1]); return 0; } API(FatalAppExitA, 2) { fatal("%s", PSTR(a[1])); } STUB(SetConsoleCtrlHandler, 2, 1)
API(GetCommandLineA, 0) { static uint32_t p; if (!p) gstrdup("\"C:\\ROBY.EXE\"", &p); return p; } API(GetStartupInfoA, 1) { memset(MEM + a[0], 0, 68); M32(a[0]) = 68; return 0; }
API(GetEnvironmentStrings, 0) { static uint32_t p; if (!p) { p = gcalloc(32); strcpy(PSTR(p), "PATH=C:\\"); } return p; } STUB(GetEnvironmentStringsW, 0, 0) STUB(FreeEnvironmentStringsA, 1, 1) STUB(FreeEnvironmentStringsW, 1, 1) STUB(SetEnvironmentVariableA, 2, 1)
API(GetSystemInfo, 1) { memset(MEM + a[0], 0, 36); M32(a[0] + 4) = 4096; M32(a[0] + 8) = 0x10000; M32(a[0] + 12) = 0x7fffffff; M32(a[0] + 16) = 1; M32(a[0] + 20) = 1; M32(a[0] + 24) = 586; M32(a[0] + 28) = 0x10000; return 0; }
// ---- strings
API(lstrlenA, 1) { return a[0] ? strlen(PSTR(a[0])) : 0; } API(lstrcpyA, 2) { memmove(PSTR(a[0]), PSTR(a[1]), strlen(PSTR(a[1])) + 1); return a[0]; } API(lstrcatA, 2) { strcat(PSTR(a[0]), PSTR(a[1])); return a[0]; }
API(lstrcpynA, 3) { if (a[2]) strlcpy(PSTR(a[0]), PSTR(a[1]), a[2]); return a[0]; } API(lstrcmpA, 2) { return strcmp(PSTR(a[0]), PSTR(a[1])); } API(lstrcmpiA, 2) { return strcasecmp(PSTR(a[0]), PSTR(a[1])); }
static const uint16_t cp1250[128] = {0x20AC,0,0x201A,0,0x201E,0x2026,0x2020,0x2021,0,0x2030,0x160,0x2039,0x15A,0x164,0x17D,0x179,0,0x2018,0x2019,0x201C,0x201D,0x2022,0x2013,0x2014,0,0x2122,0x161,0x203A,0x15B,0x165,0x17E,0x17A,0xA0,0x2C7,0x2D8,0x141,0xA4,0x104,0xA6,0xA7,0xA8,0xA9,0x15E,0xAB,0xAC,0xAD,0xAE,0x17B,0xB0,0xB1,0x2DB,0x142,0xB4,0xB5,0xB6,0xB7,0xB8,0x105,0x15F,0xBB,0x13D,0x2DD,0x13E,0x17C,
 0x154,0xC1,0xC2,0x102,0xC4,0x139,0x106,0xC7,0x10C,0xC9,0x118,0xCB,0x11A,0xCD,0xCE,0x10E,0x110,0x143,0x147,0xD3,0xD4,0x150,0xD6,0xD7,0x158,0x16E,0xDA,0x170,0xDC,0xDD,0x162,0xDF,0x155,0xE1,0xE2,0x103,0xE4,0x13A,0x107,0xE7,0x10D,0xE9,0x119,0xEB,0x11B,0xED,0xEE,0x10F,0x111,0x144,0x148,0xF3,0xF4,0x151,0xF6,0xF7,0x159,0x16F,0xFA,0x171,0xFC,0xFD,0x163,0x2D9};
uint16_t to_uni(uint8_t b) { return b < 128 ? b : cp1250[b - 128]; }
uint8_t from_uni(uint32_t u) { if (u < 128) return u; for (int i = 0; i < 128; i++) if (cp1250[i] == u) return 128 + i; return '?'; }
static bool upper(uint8_t b) { uint16_t u = to_uni(b); return (b >= 'A' && b <= 'Z') || (b >= 0xC0 && b <= 0xDE && b != 0xD7) || b == 0x8A || b == 0x8C || b == 0x8D || b == 0x8E || b == 0x8F || (u && (b == 0xA3 || b == 0xA5 || b == 0xAA || b == 0xAF || b == 0xBC)); }
static bool lower(uint8_t b) { return (b >= 'a' && b <= 'z') || (b >= 0xDF && b != 0xF7 && b != 0xFF) || b == 0x9A || b == 0x9C || b == 0x9D || b == 0x9E || b == 0x9F || b == 0xB3 || b == 0xB9 || b == 0xBA || b == 0xBE || b == 0xBF; }
static uint8_t up(uint8_t b) { if (!lower(b) || b == 0xDF) return b; if (b < 128 || b >= 0xE0) return b - 32; if (b >= 0x9A && b <= 0x9F) return b - 16; return b == 0xB3 ? 0xA3 : b == 0xB9 ? 0xA5 : b == 0xBA ? 0xAA : b == 0xBE ? 0xBC : 0xAF; }
static uint8_t down(uint8_t b) { if (!upper(b)) return b; if (b < 128 || b >= 0xC0) return b + 32; if (b <= 0x8F) return b + 16; return b == 0xA3 ? 0xB3 : b == 0xA5 ? 0xB9 : b == 0xAA ? 0xBA : b == 0xBC ? 0xBE : 0xBF; }
API(CharUpperA, 1) { if (!(a[0] >> 16)) return up(a[0]); for (uint8_t *p = (uint8_t *)PSTR(a[0]); *p; p++) *p = up(*p); return a[0]; }
API(LCMapStringA, 6) { int n = (int)a[3] < 0 ? strlen(PSTR(a[2])) + 1 : a[3]; if (!a[5]) return n; if ((int)a[5] < n) return 0; for (int i = 0; i < n; i++) { uint8_t b = M8(a[2] + i); M8(a[4] + i) = a[1] & 0x200 ? up(b) : a[1] & 0x100 ? down(b) : b; } return n; } STUB(LCMapStringW, 6, 0)
API(GetStringTypeA, 5) { int n = (int)a[3] < 0 ? strlen(PSTR(a[2])) + 1 : a[3]; for (int i = 0; i < n; i++) { uint8_t b = M8(a[2] + i); int t = 0; if (upper(b)) t |= 0x101; if (lower(b)) t |= 0x102; if (b >= '0' && b <= '9') t |= 4; if (b == 32 || (b >= 9 && b <= 13) || b == 0xA0) t |= 8; if (b < 32 || b == 127) t |= 0x20; if (b == 32 || b == 9) t |= 0x40; if (isxdigit(b) && b < 128) t |= 0x80; if (b < 128 && ispunct(b)) t |= 0x10; M16(a[4] + i * 2) = a[1] == 1 ? t : 0; } return 1; } STUB(GetStringTypeW, 4, 0)
API(GetStringTypeExA, 5) { return h_GetStringTypeA(c, a); }
API(CompareStringA, 6) { const char *x = PSTR(a[2]), *y = PSTR(a[4]); size_t n = (int)a[3] < 0 ? strlen(x) : a[3], m = (int)a[5] < 0 ? strlen(y) : a[5]; for (size_t i = 0; i < n && i < m; i++) { uint8_t p = x[i], q = y[i]; if (a[1] & 1) p = up(p), q = up(q); if (p != q) return p < q ? 1 : 3; } return n < m ? 1 : n > m ? 3 : 2; } STUB(CompareStringW, 6, 0)
API(MultiByteToWideChar, 6) { int n = (int)a[3] < 0 ? strlen(PSTR(a[2])) + 1 : a[3]; if (!a[5]) return n; if ((int)a[5] < n) return 0; for (int i = 0; i < n; i++) M16(a[4] + i * 2) = to_uni(M8(a[2] + i)); return n; }
API(WideCharToMultiByte, 8) { int n = a[3]; if (n < 0) { n = 0; while (M16(a[2] + n * 2)) n++; n++; } if (!a[5]) return n; if ((int)a[5] < n) return 0; for (int i = 0; i < n; i++) M8(a[4] + i) = from_uni(M16(a[2] + i * 2)); return n; }
STUB(GetACP, 0, 1250) STUB(GetOEMCP, 0, 852) API(GetCPInfo, 2) { memset(MEM + a[1], 0, 20); M32(a[1]) = 1; M8(a[1] + 4) = '?'; return 1; } STUB(IsValidLocale, 2, 1) STUB(IsValidCodePage, 1, 1) STUB(GetUserDefaultLCID, 0, 0x405) STUB(GetThreadLocale, 0, 0x405) STUB(EnumSystemLocalesA, 2, 1) STUB(GetLocaleInfoA, 4, 0) STUB(GetLocaleInfoW, 4, 0)
API(OemToCharA, 2) { strcpy(PSTR(a[1]), PSTR(a[0])); return 1; } API(CharToOemA, 2) { strcpy(PSTR(a[1]), PSTR(a[0])); return 1; }
API(wsprintfA, -1) {
    uint32_t v = c->r[4] + 12; const char *f = PSTR(a[1]); char *o = PSTR(a[0]), *s = o; for (; *f; f++) { if (*f != '%') { *o++ = *f; continue; } char sp[32]; int k = 0; sp[k++] = *f++; while (*f && strchr("-+ #0123456789.", *f) && k < 20) sp[k++] = *f++; while (*f == 'l' || *f == 'h') f++;
        if (*f == '%') { *o++ = '%'; continue; } sp[k++] = *f; sp[k] = 0; uint32_t x = M32(v); v += 4; if (*f == 's') o += sprintf(o, sp, x ? PSTR(x) : "(null)"); else o += sprintf(o, sp, x); } *o = 0; return o - s; }
static uint32_t atoms; static char atom[128][64]; API(GlobalAddAtomA, 1) { for (uint32_t i = 0; i < atoms; i++) if (!strcasecmp(atom[i], PSTR(a[0]))) return 0xC000 + i; if (atoms == 128) return 0; strlcpy(atom[atoms], PSTR(a[0]), 64); return 0xC000 + atoms++; } STUB(GlobalDeleteAtom, 1, 0) API(GlobalGetAtomNameA, 3) { if (a[0] - 0xC000 >= atoms) return 0; strlcpy(PSTR(a[1]), atom[a[0] - 0xC000], a[2]); return strlen(PSTR(a[1])); }
API(MulDiv, 3) { return a[2] ? (uint32_t)llround((double)(int32_t)a[0] * (int32_t)a[1] / (int32_t)a[2]) : ~0u; }
API(GetPrivateProfileIntA, 4) { return a[2]; } API(GetPrivateProfileStringA, 6) { strlcpy(PSTR(a[3]), a[2] ? PSTR(a[2]) : "", a[4]); return strlen(PSTR(a[3])); } STUB(WritePrivateProfileStringA, 4, 1)
API(GetFileTitleA, 3) { const char *q = strrchr(PSTR(a[0]), '\\'); strlcpy(PSTR(a[1]), q ? q + 1 : PSTR(a[0]), a[2] & 0xffff); return 0; }
// ---- registry: empty
STUB(RegOpenKeyExA, 5, 2) STUB(RegOpenKeyA, 3, 2) API(RegCreateKeyExA, 9) { M32(a[7]) = 0x7777; if (a[8]) M32(a[8]) = 1; return 0; } STUB(RegQueryValueExA, 6, 2) STUB(RegSetValueExA, 6, 0) STUB(RegCloseKey, 1, 0) STUB(RegDeleteKeyA, 2, 0) STUB(RegDeleteValueA, 2, 0) STUB(GetFileSecurityA, 5, 0) STUB(SetFileSecurityA, 3, 0)
STUB(CoInitialize, 1, 0) STUB(CoUninitialize, 0, 0) STUB(GetFileVersionInfoSizeA, 2, 0) STUB(GetFileVersionInfoA, 4, 0) STUB(VerQueryValueA, 4, 0) STUB(DragAcceptFiles, 2, 0)
