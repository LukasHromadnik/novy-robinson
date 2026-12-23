// CPU support, memory, loader, threads and exceptions.
#include "rt.h"
#include <sys/mman.h>
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdarg.h>
#include <time.h>
#include <unistd.h>
#include "../gen/table.h"
#include <SDL.h>
int verbose; uint32_t last_error; __thread CPU *me;
extern const Entry roby_entries[], ngi32_entries[], minigame_entries[], nav32_entries[];
extern const uint8_t roby_image[], ngi32_image[], minigame_image[], nav32_image[]; extern const uint32_t roby_image_size, ngi32_image_size, minigame_image_size, nav32_image_size;
static Chunk *code[256];
static struct { const char *name; ApiFn f; int n; } api[1024]; static int napi;
static struct { uint32_t a[64]; } dummy_;

void fatal(const char *fmt, ...) {
    char b[1024]; va_list v; va_start(v, fmt); vsnprintf(b, sizeof b, fmt, v); va_end(v);
    fprintf(stderr, "FATAL: %s\n", b);
    if (!getenv("ROBY_TEST") && is_main()) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Nový Robinson", b, NULL);
    _exit(70);
}
static void backtrace_guest(CPU *c) {
    if (!c) return;
    fprintf(stderr, "eax=%08x ecx=%08x edx=%08x ebx=%08x esp=%08x ebp=%08x esi=%08x edi=%08x\nrecent:", c->r[0], c->r[1], c->r[2], c->r[3], c->r[4], c->r[5], c->r[6], c->r[7]);
    for (int i = 1; i <= 16; i++) { uint32_t p = c->lastpc[(c->lastn - i) & 15]; if (p >= HOST) fprintf(stderr, " %s", api[(p - HOST) / 4].name); else fprintf(stderr, " %x", p); }
    fprintf(stderr, "\nstack:"); int n = 0;
    for (uint32_t s = c->r[4]; n < 24 && s > 0x10000 && s < c->r[4] + 4096; s += 4) { uint32_t v = M32(s); if (code[v >> 24] && (v & 0xffffff) < 0x500000 && code[v >> 24][v & 0xffffff]) fprintf(stderr, " %x", v), n++; }
    fputc('\n', stderr);
}
void trap(CPU *c, uint32_t pc, const char *what) { backtrace_guest(c); fatal("The game stopped at %08x: %s", pc, what); }
static void on_segv(int s, siginfo_t *i, void *u) {
    fprintf(stderr, "signal %d at guest address %llx\n", s, (unsigned long long)((uint8_t *)i->si_addr - MEM)); backtrace_guest(me); _exit(71);
}
// ---- odd instructions
void op_cpuid(CPU *c) { // a plain Pentium: the engine then uses its ordinary integer/FPU code paths
    if (c->r[0] == 0) { c->r[0] = 1; c->r[3] = 0x756e6547; c->r[2] = 0x49656e69; c->r[1] = 0x6c65746e; }
    else if (c->r[0] == 1) { c->r[0] = 0x52c; c->r[3] = c->r[1] = 0; c->r[2] = 0x11; }
    else c->r[0] = c->r[1] = c->r[2] = c->r[3] = 0;
}
void op_rdtsc(CPU *c) { uint64_t t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 5; c->r[0] = (uint32_t)t; c->r[2] = t >> 32; }
double fld80(uint32_t a) {
    uint64_t m = M64(a); uint16_t e = M16(a + 8); double s = e & 0x8000 ? -1 : 1; e &= 0x7fff;
    if (!m) return s * 0.0; if (e == 0x7fff) return m << 1 ? NAN : s * INFINITY; return s * ldexp((double)m, e - 16383 - 63);
}
void fst80(uint32_t a, double d) {
    uint16_t s = signbit(d) ? 0x8000 : 0; int e; d = fabs(d);
    if (d == 0) { M64(a) = 0; M16(a + 8) = s; return; }
    if (!isfinite(d)) { M64(a) = isnan(d) ? 0xc000000000000000ull : 0x8000000000000000ull; M16(a + 8) = s | 0x7fff; return; }
    double f = frexp(d, &e); M64(a) = (uint64_t)ldexp(f, 64); M16(a + 8) = s | (uint16_t)(e - 1 + 16383);
}
void fxam(CPU *c) { double d = ST(0).d; c->sw &= ~0x4700; if (signbit(d)) c->sw |= 0x200; if (isnan(d)) c->sw |= 0x100; else if (isinf(d)) c->sw |= 0x500; else if (d == 0) c->sw |= 0x4000; else c->sw |= 0x400; }
void fprem(CPU *c, int ieee) { int q = 0; double r = ieee ? remquo(ST(0).d, ST(1).d, &q) : fmod(ST(0).d, ST(1).d); if (!ieee) q = (int)fmod(trunc(ST(0).d / ST(1).d), 8); q = abs(q); fset(c, 0, r); c->sw &= ~0x4700; if (q & 1) c->sw |= 0x200; if (q & 2) c->sw |= 0x4000; if (q & 4) c->sw |= 0x100; }
// ---- host functions
void api_register(const char *name, ApiFn f, int n) { for (int i = 0; i < napi; i++) if (!strcmp(api[i].name, name)) { fprintf(stderr, "duplicate %s\n", name); abort(); } api[napi].name = name; api[napi].f = f; api[napi++].n = n; }
uint32_t api_addr(const char *n) { for (int i = 0; i < napi; i++) if (!strcmp(api[i].name, n)) return api[i].f ? HOST + i * 4 : 0; return 0; }
uint32_t import_addr(const char *n) { for (int i = 0; i < napi; i++) if (!strcmp(api[i].name, n)) return HOST + i * 4; LOG("not provided: %s", n); api[napi].name = strdup(n); api[napi].n = 0; api[napi].f = 0; return HOST + 4 * napi++; }
// ---- interpreter-free execution: jump from chunk to chunk
typedef struct Frame { jmp_buf jb; uint32_t esp; struct Frame *prev; } Frame;
static __thread Frame *frames;
static volatile int waiters;
static void run(CPU *c, uint32_t pc) {
    uint32_t n = 0;
    for (;;) {
        c->lastpc[c->lastn++ & 15] = pc;
        if (pc >= HOST) {
            int i = (pc - HOST) / 4; if (i >= napi) trap(c, pc, "bad host call");
            if (!api[i].f) { static char b[128]; snprintf(b, sizeof b, "missing system function %s", api[i].name); trap(c, pc, b); }
            uint32_t sp = c->r[4], ret = M32(sp), a[16]; memcpy(a, MEM + sp + 4, sizeof a);
            if (verbose > 1) fprintf(stderr, "%s(%x,%x,%x,%x) from %x\n", api[i].name, a[0], a[1], a[2], a[3], ret);
            uint32_t v = api[i].f(c, a); c->r[0] = v;
            c->r[4] = sp + 4 + (api[i].n > 0 ? api[i].n * 4 : 0); pc = ret; continue;
        }
        if (pc == MAGIC) {
            if (c->r[4] > frames->esp) { Frame *f = frames; while (f && c->r[4] > f->esp) f = f->prev; if (!f) trap(c, pc, "lost frame"); frames = f; longjmp(f->jb, 1); }
            return;
        }
        Chunk *t = code[pc >> 24], f = t && (pc & 0xffffff) < 0x500000 ? t[pc & 0xffffff] : 0;
        if (!f) trap(c, pc, "jump to untranslated code");
        pc = f(c, pc);
        if (!(++n & 1023) && waiters) gil_yield();
    }
}
uint32_t guest_call(CPU *c, uint32_t fn, int n, ...) {
    Frame f; uint32_t esp = c->r[4]; va_list v; va_start(v, n); uint32_t a[16]; for (int i = 0; i < n; i++) a[i] = va_arg(v, uint32_t); va_end(v);
    f.esp = esp; f.prev = frames; frames = &f;
    if (!_setjmp(f.jb)) { for (int i = n; i--;) { c->r[4] -= 4; M32(c->r[4]) = a[i]; } c->r[4] -= 4; M32(c->r[4]) = MAGIC; run(c, fn); }
    c = me; frames = f.prev; c->r[4] = f.esp; return c->r[0];
}
// ---- the lock that lets one game thread run at a time
static pthread_mutex_t gm = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t gc = PTHREAD_COND_INITIALIZER; static uint32_t tnext, tserve;
void gil_lock(void) { pthread_mutex_lock(&gm); uint32_t t = tnext++; waiters++; while (t != tserve) pthread_cond_wait(&gc, &gm); waiters--; pthread_mutex_unlock(&gm); }
void gil_unlock(void) { pthread_mutex_lock(&gm); tserve++; pthread_cond_broadcast(&gc); pthread_mutex_unlock(&gm); }
void gil_yield(void) { if (waiters) { uint32_t e = last_error; gil_unlock(); gil_lock(); last_error = e; } }
void nap(int us) { uint32_t e = last_error; gil_unlock(); if (us > 0) usleep(us); else sched_yield(); gil_lock(); last_error = e; }
static pthread_t mainth; bool is_main(void) { return pthread_self() == mainth; }
uint32_t now_ms(void) { static uint64_t t0; uint64_t t = clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1000000; if (!t0) t0 = t - 100000; return (uint32_t)(t - t0); }
// ---- heap: size classes with free lists, 16-byte header {size, class}
static uint32_t hp = 0x20000000, freel[128];
static int cls(uint32_t n, uint32_t *sz) { int k = 0; uint32_t s = 16; while (s < n) { uint32_t q = (1u << (31 - __builtin_clz(s))) / 4; s += q < 16 ? 16 : q; k++; } *sz = s; return k; }
uint32_t galloc(uint32_t n) {
    uint32_t s; if (n > 0x30000000) return 0; int k = cls(n ? n : 1, &s); uint32_t p = freel[k];
    if (p) freel[k] = M32(p); else { if (hp + s + 16 > 0x7f000000) return 0; p = hp + 16; hp += s + 16; M32(p - 12) = k; }
    M32(p - 16) = n; M32(p - 8) = 0x600dbeef; return p;
}
uint32_t gcalloc(uint32_t n) { uint32_t p = galloc(n); if (p) memset(MEM + p, 0, n); return p; }
void gfree(uint32_t p) { if (!p) return; if (M32(p - 8) != 0x600dbeef) { LOG("bad free %x", p); return; } int k = M32(p - 12); M32(p - 8) = 0; M32(p) = freel[k]; freel[k] = p; }
uint32_t gsize(uint32_t p) { return M32(p - 16); }
char *gstrdup(const char *s, uint32_t *addr) { uint32_t p = galloc(strlen(s) + 1); strcpy(PSTR(p), s); if (addr) *addr = p; return PSTR(p); }
API(HeapCreate, 3) { return 0x1000; } STUB(HeapDestroy, 1, 1) STUB(HeapValidate, 3, 1) STUB(GetProcessHeap, 0, 0x1000)
API(HeapAlloc, 3) { return a[1] & 8 ? gcalloc(a[2]) : galloc(a[2]); }
API(HeapFree, 3) { gfree(a[2]); return 1; }
API(HeapSize, 3) { return gsize(a[2]); }
static uint32_t re(uint32_t p, uint32_t n, bool zero, bool inplace) {
    uint32_t s, old = gsize(p); int k = cls(n ? n : 1, &s);
    if (k == (int)M32(p - 12)) { M32(p - 16) = n; if (zero && n > old) memset(MEM + p + old, 0, n - old); return p; }
    if (inplace) return 0;
    uint32_t q = galloc(n); if (!q) return 0; memcpy(MEM + q, MEM + p, old < n ? old : n); if (zero && n > old) memset(MEM + q + old, 0, n - old); gfree(p); return q;
}
API(HeapReAlloc, 4) { return a[2] ? re(a[2], a[3], a[1] & 8, a[1] & 16) : 0; }
API(GlobalAlloc, 2) { return a[0] & 0x40 ? gcalloc(a[1]) : galloc(a[1]); } API(LocalAlloc, 2) { return a[0] & 0x40 ? gcalloc(a[1]) : galloc(a[1]); }
API(GlobalFree, 1) { gfree(a[0]); return 0; } API(LocalFree, 1) { gfree(a[0]); return 0; }
API(GlobalReAlloc, 3) { return re(a[0], a[1], a[2] & 0x40, false); } API(LocalReAlloc, 3) { return re(a[0], a[1], a[2] & 0x40, false); }
API(GlobalLock, 1) { return a[0]; } STUB(GlobalUnlock, 1, 1) API(GlobalHandle, 1) { return a[0]; } STUB(GlobalFlags, 1, 0) API(GlobalSize, 1) { return gsize(a[0]); }
static uint32_t vp = 0x80000000; static struct { uint32_t p, n; bool used; } va[4096]; static int nva;
API(VirtualAlloc, 4) {
    if (a[0]) return a[0] & ~0xfffu; uint32_t n = (a[1] + 0xffff) & ~0xffffu;
    for (int i = 0; i < nva; i++) if (!va[i].used && va[i].n == n) { va[i].used = true; memset(MEM + va[i].p, 0, n); return va[i].p; }
    if (nva == 4096 || vp + n > 0xE0000000) return 0; va[nva].p = vp; va[nva].n = n; va[nva++].used = true; vp += n; return vp - n;
}
API(VirtualFree, 3) { if (a[2] & 0x8000) { for (int i = 0; i < nva; i++) if (va[i].p == a[0]) va[i].used = false; } else if (a[1]) memset(MEM + (a[0] & ~0xfffu), 0, a[1]); return 1; }
API(GlobalMemoryStatus, 1) { M32(a[0]) = 32; M32(a[0] + 4) = 20; for (int i = 8; i < 32; i += 4) M32(a[0] + i) = 512u << 20; M32(a[0] + 24) = 0x7ffe0000; M32(a[0] + 28) = 0x60000000; return 0; }
API(IsBadReadPtr, 2) { return a[0] < 0x10000; } API(IsBadWritePtr, 2) { return a[0] < 0x10000; } API(IsBadCodePtr, 1) { return a[0] < 0x10000; }
// ---- modules
typedef struct { const char *file; uint32_t base, size, entry; const Entry *e; const uint8_t *image; const uint32_t *len; } Module;
static Module mods[] = {{"Roby.exe", 0x400000, 0, 0, roby_entries, roby_image, &roby_image_size}, {"Ngi32.dll", 0x10000000, 0, 0, ngi32_entries, ngi32_image, &ngi32_image_size}, {"MiniGame.dll", 0x11000000, 0, 0, minigame_entries, minigame_image, &minigame_image_size}, {"NAV32.DLL", 0x12000000, 0, 0, nav32_entries, nav32_image, &nav32_image_size}};
static const char *sysdlls[] = {"KERNEL32", "USER32", "GDI32", "WINMM", "DSOUND", "COMCTL32", "ADVAPI32", "SHELL32", "OLE32", "MSACM32", "VERSION", "COMDLG32", "WINSPOOL", "MSVFW32", 0};
static bool dllname(const char *n, const char *w) { size_t k = strlen(w); const char *b = strrchr(n, '\\'); n = b ? b + 1 : n; if (strncasecmp(n, w, k)) return false; return !n[k] || !strcasecmp(n + k, ".dll") || !strcasecmp(n + k, ".drv") || !strcasecmp(n + k, ".exe"); }
static uint32_t modaddr(const char *n) { static const char *w[] = {"ROBY", "NGI32", "MINIGAME", "NAV32"}; for (int i = 0; i < 4; i++) if (dllname(n, w[i])) return mods[i].base; for (int i = 0; sysdlls[i]; i++) if (dllname(n, sysdlls[i])) return 0x60000000 + i * 0x10000; return 0; }
static uint32_t export_of(uint32_t base, uint32_t ord, const char *name) {
    uint32_t pe = base + M32(base + 0x3c), ex = M32(pe + 0x78); if (!ex) return 0; ex += base; uint32_t fns = base + M32(ex + 28), names = base + M32(ex + 32), ords = base + M32(ex + 36);
    if (name) { ord = 0; for (uint32_t i = 0; i < M32(ex + 24); i++) if (!strcmp(PSTR(base + M32(names + i * 4)), name)) ord = M16(ords + i * 2) + M32(ex + 16); if (!ord) return 0; }
    ord -= M32(ex + 16); return ord < M32(ex + 20) && M32(fns + ord * 4) ? base + M32(fns + ord * 4) : 0;
}
static void load(Module *m) { // the image is embedded in this program, already relocated to its base (tools/recompile.py)
    memcpy(MEM + m->base, m->image, *m->len); uint32_t pe = m->base + M32(m->base + 0x3c); m->size = M32(pe + 0x50); m->entry = m->base + M32(pe + 0x28);
    Chunk *t = code[m->base >> 24] = code[m->base >> 24] ? code[m->base >> 24] : calloc(0x500000, sizeof(Chunk));
    for (const Entry *e = m->e; e->a; e++) t[e->a & 0xffffff] = e->f;
}
static void link_imports(Module *m) {
    uint32_t pe = m->base + M32(m->base + 0x3c), im = M32(pe + 0x80); if (!im) return;
    for (im += m->base; M32(im + 12); im += 20) {
        const char *dll = PSTR(m->base + M32(im + 12)); uint32_t iat = m->base + M32(im + 16), t = M32(im) ? m->base + M32(im) : iat, mod = modaddr(dll); bool own = mod && mod < 0x60000000;
        for (; M32(t); t += 4, iat += 4) {
            uint32_t v = M32(t), x; char b[64];
            if (own) { x = v >> 31 ? export_of(mod, v & 0xffff, 0) : export_of(mod, 0, PSTR(m->base + v + 2)); if (!x) fatal("%s: missing export in %s", m->file, dll); }
            else if (v >> 31) { snprintf(b, sizeof b, "%.8s#%d", dll, v & 0xffff); x = import_addr(b); }
            else x = import_addr(PSTR(m->base + v + 2));
            M32(iat) = x;
        }
    }
}
API(GetModuleHandleA, 1) { return a[0] ? modaddr(PSTR(a[0])) : 0x400000; }
API(LoadLibraryA, 1) { uint32_t m = modaddr(PSTR(a[0])); LOG("LoadLibrary %s -> %x", PSTR(a[0]), m); if (!m) last_error = 126; return m; } STUB(FreeLibrary, 1, 1)
API(GetProcAddress, 2) { uint32_t r = a[0] >= 0x60000000 ? (a[1] >> 16 ? api_addr(PSTR(a[1])) : 0) : a[1] >> 16 ? export_of(a[0], 0, PSTR(a[1])) : export_of(a[0], a[1], 0); LOG("GetProcAddress %x %s -> %x", a[0], a[1] >> 16 ? PSTR(a[1]) : "#", r); if (!r) last_error = 127; return r; }
API(GetModuleFileNameA, 3) { const char *n = a[0] == 0x10000000 ? "C:\\NGI32.DLL" : a[0] == 0x11000000 ? "C:\\MINIGAME.DLL" : a[0] == 0x12000000 ? "C:\\NAV32.DLL" : "C:\\ROBY.EXE"; strlcpy(PSTR(a[1]), n, a[2]); return strlen(n); }
// ---- resources
static uint32_t rdir(uint32_t rs, uint32_t d, uint32_t id) { // id: number or string address
    uint32_t nn = M16(d + 12), ni = M16(d + 14); char b[64]; const char *s = id >> 16 ? PSTR(id) : 0; if (s && *s == '#') { id = atoi(s + 1); s = 0; }
    for (uint32_t i = 0; i < nn + ni; i++) { uint32_t e = d + 16 + i * 8, k = M32(e); if (k >> 31) { if (!s) continue; k = rs + (k & 0x7fffffff); int n = M16(k); for (int j = 0; j < n && j < 63; j++) b[j] = (char)M16(k + 2 + j * 2); b[n < 63 ? n : 63] = 0; if (strcasecmp(b, s)) continue; } else if (s || k != id) continue; return M32(e + 4); }
    return 0;
}
uint32_t res_find(uint32_t mod, uint32_t type, uint32_t name) {
    if (!mod) mod = 0x400000; if (mod >= 0x60000000) return 0; uint32_t rs = M32(mod + M32(mod + 0x3c) + 0x88); if (!rs) return 0; rs += mod;
    uint32_t d = rdir(rs, rs, type); if (!d) return 0; d = rdir(rs, rs + (d & 0x7fffffff), name); if (!d) return 0; d = rs + (d & 0x7fffffff); return rs + M32(d + 16 + 4);
}
API(FindResourceA, 3) { return res_find(a[0], a[2], a[1]); }
static uint32_t resmod(uint32_t r) { for (int i = 0; i < 4; i++) if (r >= mods[i].base && r < mods[i].base + mods[i].size) return mods[i].base; return 0; }
API(LoadResource, 2) { return a[1] ? resmod(a[1]) + M32(a[1]) : 0; } API(LockResource, 1) { return a[0]; } STUB(FreeResource, 1, 0) API(SizeofResource, 2) { return a[1] ? M32(a[1] + 4) : 0; }
// ---- threads and events
enum { EVENT = 1, THREAD = 2 };
typedef struct { int type, sig, manual, susp, prio; uint32_t fn, arg, id, code; } Obj;
static Obj objs[512]; static uint32_t tid = 100, nstack;
static Obj *obj(uint32_t h) { return h >= 0x5000 && h < 0x5000 + 512 * 4 && objs[(h - 0x5000) / 4].type ? &objs[(h - 0x5000) / 4] : 0; }
static uint32_t newobj(int type) { for (int i = 1; i < 512; i++) if (!objs[i].type) { memset(&objs[i], 0, sizeof(Obj)); objs[i].type = type; return 0x5000 + i * 4; } fatal("out of handles"); }
CPU *cpu_new(uint32_t stack) {
    CPU *c = calloc(1, sizeof *c); c->df = 1; c->cw = 0x27f; uint32_t base = 0x05000000 + nstack++ * 0x200000; c->r[4] = base + 0x1f0000; c->fs = base; if (nstack > 60) fatal("too many threads");
    memset(MEM + base, 0, 4096); M32(base) = 0xffffffff; M32(base + 4) = base + 0x1ff000; M32(base + 8) = base + 0x2000; M32(base + 0x18) = base; M32(base + 0x24) = tid++; return c;
}
static uint32_t tret(CPU *c) { return M32(c->fs + 0x24); }
static void *tmain(void *p) {
    Obj *o = p; gil_lock(); while (o->susp) nap(500); CPU *c = me = cpu_new(0); M32(c->fs + 0x24) = o->id; c->thread = o; Frame f; f.prev = 0; f.esp = c->r[4]; o->code = guest_call(c, o->fn, 1, o->arg); o->sig = 1; gil_unlock(); return 0;
}
API(CreateThread, 6) { uint32_t h = newobj(THREAD); Obj *o = obj(h); o->fn = a[2]; o->arg = a[3]; o->susp = (a[4] & 4) != 0; o->id = tid++; if (a[5]) M32(a[5]) = o->id; LOG("CreateThread %x", a[2]); pthread_t t; pthread_attr_t at; pthread_attr_init(&at); pthread_attr_setstacksize(&at, 8 << 20); pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED); if (pthread_create(&t, &at, tmain, o)) return 0; return h; }
API(ExitThread, 1) { Obj *o = c->thread; if (!o) exit(a[0]); o->code = a[0]; o->sig = 1; gil_unlock(); pthread_exit(0); }
API(ResumeThread, 1) { Obj *o = obj(a[0]); if (!o) return -1; int s = o->susp; if (s) o->susp--; return s; } STUB(SuspendThread, 1, 0) STUB(SetThreadPriority, 2, 1) STUB(GetThreadPriority, 1, 0) STUB(GetCurrentThread, 0, 0xfffffffe) STUB(GetCurrentProcess, 0, 0xffffffff)
API(GetCurrentThreadId, 0) { return tret(c); } STUB(GetCurrentProcessId, 0, 77) STUB(TerminateThread, 2, 0)
API(CreateEventA, 4) { uint32_t h = newobj(EVENT); obj(h)->manual = a[1]; obj(h)->sig = a[2] != 0; return h; }
API(SetEvent, 1) { Obj *o = obj(a[0]); if (o) o->sig = 1; return o != 0; } API(ResetEvent, 1) { Obj *o = obj(a[0]); if (o) o->sig = 0; return o != 0; }
bool obj_close(uint32_t h) { Obj *o = obj(h); if (!o) return false; if (o->type == EVENT) o->type = 0; return true; }
API(WaitForSingleObject, 2) { Obj *o = obj(a[0]); if (!o) return 0xffffffff; uint32_t t = now_ms(); while (!o->sig) { if (a[1] != 0xffffffff && now_ms() - t >= a[1]) return 0x102; if (is_main()) pump(); nap(300); } if (o->type == EVENT && !o->manual) o->sig = 0; return 0; }
API(Sleep, 1) { if (is_main()) { uint32_t t = now_ms(); do { present(false); nap(a[0] ? 1000 : 0); } while (now_ms() - t < a[0]); } else nap(a[0] * 1000); return 0; }
static uint32_t tlsmap[64];
API(TlsAlloc, 0) { for (int i = 0; i < 64; i++) if (!tlsmap[i]) { tlsmap[i] = 1; return i; } return -1; } API(TlsFree, 1) { if (a[0] < 64) tlsmap[a[0]] = 0; return 1; }
API(TlsGetValue, 1) { last_error = 0; return M32(c->fs + 0x200 + (a[0] & 63) * 4); } API(TlsSetValue, 2) { M32(c->fs + 0x200 + (a[0] & 63) * 4) = a[1]; return 1; }
API(InitializeCriticalSection, 1) { memset(MEM + a[0], 0, 24); M32(a[0] + 4) = -1; return 0; } STUB(DeleteCriticalSection, 1, 0)
API(EnterCriticalSection, 1) { uint32_t p = a[0], id = tret(c); while (M32(p + 8) && M32(p + 12) != id) nap(100); M32(p + 12) = id; M32(p + 8)++; return 0; }
API(LeaveCriticalSection, 1) { if (M32(a[0] + 8) && !--M32(a[0] + 8)) M32(a[0] + 12) = 0; return 0; }
API(InterlockedIncrement, 1) { return ++M32(a[0]); } API(InterlockedDecrement, 1) { return --M32(a[0]); }
// ---- structured exceptions (C++ throw)
static void ctx_save(CPU *c, uint32_t x, uint32_t eip) { memset(MEM + x, 0, 0x2cc); M32(x) = 0x10007; static const int o[8] = {0xb0, 0xac, 0xa8, 0xa4, 0xc4, 0xb4, 0xa0, 0x9c}; for (int i = 0; i < 8; i++) M32(x + o[i]) = c->r[i]; M32(x + 0xb8) = eip; }
API(RaiseException, 4) {
    LOG("RaiseException %x", a[0]); uint32_t ret = M32(c->r[4]), sp = c->r[4]; c->r[4] -= 0x400; uint32_t rec = c->r[4], ctx = rec + 0x60, disp = rec + 0x50; M32(rec) = a[0]; M32(rec + 4) = a[1] & 1; M32(rec + 8) = 0; M32(rec + 12) = ret; uint32_t n = a[3] ? a[2] : 0; if (n > 15) n = 15; M32(rec + 16) = n; for (uint32_t i = 0; i < n; i++) M32(rec + 20 + i * 4) = M32(a[3] + i * 4);
    ctx_save(c, ctx, ret); M32(ctx + 0xc4) = sp + 20;
    for (uint32_t f = M32(c->fs); f != 0xffffffff; f = M32(f)) if (guest_call(c, M32(f + 4), 4, rec, f, ctx, disp) == 0) { c->r[4] = sp; return 0; }
    trap(c, ret, "unhandled exception");
}
API(RtlUnwind, 4) {
    uint32_t sp = c->r[4]; c->r[4] -= 0x400; uint32_t rec = a[2], ctx = c->r[4] + 0x60, disp = c->r[4] + 0x50; if (!rec) { rec = c->r[4]; memset(MEM + rec, 0, 0x50); M32(rec) = 0xc0000027; } M32(rec + 4) |= a[0] ? 2 : 6; ctx_save(c, ctx, M32(sp));
    while (M32(c->fs) != 0xffffffff && M32(c->fs) != a[0]) { uint32_t f = M32(c->fs); guest_call(c, M32(f + 4), 4, rec, f, ctx, disp); if (M32(c->fs) == f) M32(c->fs) = M32(f); }
    c->r[4] = sp; if (a[1]) M32(sp) = a[1]; return a[3];
}
STUB(UnhandledExceptionFilter, 1, 0) STUB(SetUnhandledExceptionFilter, 1, 0)
// ---- start
extern void ui_init(void); extern void test_init(void);
int main(int argc, char **argv) {
    if (getenv("ROBY_LOG")) verbose = atoi(getenv("ROBY_LOG")); mainth = pthread_self();
    if (mmap(MEM, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_NORESERVE | MAP_FIXED, -1, 0) != MEM) { perror("mmap"); return 1; }
    mprotect(MEM, 0x10000, PROT_NONE);
    struct sigaction sa = {0}; sa.sa_sigaction = on_segv; sa.sa_flags = SA_SIGINFO; sigaction(SIGSEGV, &sa, 0); sigaction(SIGBUS, &sa, 0);
    ui_init();
    char data[1024], save[1024]; const char *e = getenv("ROBY_DATA"); char *b = SDL_GetBasePath(); if (e) strlcpy(data, e, sizeof data); else snprintf(data, sizeof data, "%sgame", b);
    e = getenv("ROBY_SAVE"); if (e) strlcpy(save, e, sizeof save); else { char *p = SDL_GetPrefPath("", "Novy Robinson"); strlcpy(save, p, sizeof save); }
    paths_init(data, save);
    gil_lock(); CPU *c = me = cpu_new(0);
    for (int i = 0; i < 4; i++) load(&mods[i]);
    for (int i = 0; i < 4; i++) link_imports(&mods[i]);
    static const int order[] = {1, 3, 2}; for (int i = 0; i < 3; i++) if (!guest_call(c, mods[order[i]].entry, 3, mods[order[i]].base, 1, 1)) fatal("%s did not initialise", mods[order[i]].file);
    test_init(); LOG("starting"); guest_call(c, mods[0].entry, 0); return 0;
}
