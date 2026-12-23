// Runtime support for the translated game code.
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#define MEM ((uint8_t *)0x200000000000ull)   // the 32-bit address space of the game
typedef uint16_t __attribute__((aligned(1), may_alias)) u16u;
typedef uint32_t __attribute__((aligned(1), may_alias)) u32u;
typedef uint64_t __attribute__((aligned(1), may_alias)) u64u;
typedef float __attribute__((aligned(1), may_alias)) f32u;
typedef double __attribute__((aligned(1), may_alias)) f64u;
#define M8(a) (*(uint8_t *)(MEM + (uint32_t)(a)))
#define M16(a) (*(u16u *)(MEM + (uint32_t)(a)))
#define M32(a) (*(u32u *)(MEM + (uint32_t)(a)))
#define M64(a) (*(u64u *)(MEM + (uint32_t)(a)))
#define MF32(a) (*(f32u *)(MEM + (uint32_t)(a)))
#define MF64(a) (*(f64u *)(MEM + (uint32_t)(a)))
typedef struct { double d; int64_t i; int raw; } FReg; // raw: i holds the exact 64-bit integer that was loaded
typedef struct CPU {
    uint32_t r[8]; // eax ecx edx ebx esp ebp esi edi
    uint8_t cf, zf, sf, of, pf;
    int df;
    uint32_t fs;
    FReg fp[8];
    uint32_t top;
    uint16_t cw, sw;
    void *thread;
    uint32_t lastpc[16]; uint32_t lastn;
} CPU;
typedef uint32_t (*Chunk)(CPU *, uint32_t);
void trap(CPU *c, uint32_t pc, const char *what) __attribute__((noreturn, cold));
void op_cpuid(CPU *c);
void op_rdtsc(CPU *c);
static inline int parity(uint32_t v) { return !(__builtin_popcount(v & 255) & 1); }
// ---- x87
#define ST(n) (c->fp[(c->top + (n)) & 7])
static inline void fpush(CPU *c, double d) { c->top = (c->top - 1) & 7; ST(0).d = d; ST(0).raw = 0; }
static inline void fpushr(CPU *c, FReg r) { c->top = (c->top - 1) & 7; ST(0) = r; }
static inline void fpushi(CPU *c, int64_t i) { c->top = (c->top - 1) & 7; ST(0).d = (double)i; ST(0).i = i; ST(0).raw = 1; }
static inline void fpop(CPU *c) { c->top = (c->top + 1) & 7; }
static inline void fset(CPU *c, int n, double d) { ST(n).d = d; ST(n).raw = 0; }
static inline void fcmp(CPU *c, double a, double b) {
    c->sw &= ~0x4700;
    if (a != a || b != b) c->sw |= 0x4500; else if (a < b) c->sw |= 0x100; else if (a == b) c->sw |= 0x4000;
}
static inline uint16_t fsw(CPU *c) { return (uint16_t)((c->sw & ~0x3800) | (c->top << 11)); }
static inline double fround(CPU *c, double d) {
    switch ((c->cw >> 10) & 3) { case 0: return rint(d); case 1: return floor(d); case 2: return ceil(d); default: return trunc(d); }
}
static inline int64_t fint(CPU *c, int bits) {
    if (ST(0).raw && bits == 64) return ST(0).i;
    double d = fround(c, ST(0).d), lim = bits == 64 ? 9223372036854775808.0 : bits == 32 ? 2147483648.0 : 32768.0;
    if (!(d >= -lim && d < lim)) return bits == 64 ? INT64_MIN : bits == 32 ? INT32_MIN : INT16_MIN;
    return (int64_t)d;
}
double fld80(uint32_t a);
void fst80(uint32_t a, double d);
void fxam(CPU *c);
void fprem(CPU *c, int ieee);
// ---- string instructions
#define ESI c->r[6]
#define EDI c->r[7]
#define ECX c->r[1]
static inline void s_movs(CPU *c, int n, int rep) {
    uint32_t k = rep ? ECX : 1, s = ESI, d = EDI;
    if (rep) ECX = 0;
    if (!k) return;
    uint32_t bytes = k * n;
    if (c->df > 0) {
        if (d - s >= bytes && s - d >= bytes) memcpy(MEM + d, MEM + s, bytes);
        else if (d - s >= bytes) memmove(MEM + d, MEM + s, bytes);
        else for (uint32_t i = 0; i < bytes; i += n) { if (n == 4) M32(d + i) = M32(s + i); else if (n == 2) M16(d + i) = M16(s + i); else M8(d + i) = M8(s + i); }
        ESI = s + bytes; EDI = d + bytes;
    } else {
        for (uint32_t i = 0; i < bytes; i += n) { if (n == 4) M32(d - i) = M32(s - i); else if (n == 2) M16(d - i) = M16(s - i); else M8(d - i) = M8(s - i); }
        ESI = s - bytes; EDI = d - bytes;
    }
}
static inline void s_stos(CPU *c, int n, int rep) {
    uint32_t k = rep ? ECX : 1, d = EDI, v = c->r[0]; int st = c->df * n;
    if (rep) ECX = 0;
    for (; k; k--, d += st) { if (n == 4) M32(d) = v; else if (n == 2) M16(d) = (uint16_t)v; else M8(d) = (uint8_t)v; }
    EDI = d;
}
static inline void s_lods(CPU *c, int n, int rep) {
    uint32_t k = rep ? ECX : 1; if (rep) ECX = 0;
    for (; k; k--) {
        if (n == 4) c->r[0] = M32(ESI); else if (n == 2) c->r[0] = (c->r[0] & 0xffff0000) | M16(ESI); else c->r[0] = (c->r[0] & 0xffffff00) | M8(ESI);
        ESI += c->df * n;
    }
}
static inline uint32_t rdn(uint32_t a, int n) { return n == 4 ? M32(a) : n == 2 ? M16(a) : M8(a); }
static inline void s_flags(CPU *c, uint32_t a, uint32_t b, int n) {
    int sh = 32 - n * 8; a <<= sh; b <<= sh; uint32_t r = a - b;
    c->cf = a < b; c->zf = r == 0; c->sf = r >> 31; c->of = ((a ^ b) & (a ^ r)) >> 31; c->pf = parity(r >> sh);
}
// rep: 0 none, 1 repe, 2 repne
static inline void s_scas(CPU *c, int n, int rep) {
    uint32_t mask = n == 4 ? ~0u : (1u << (n * 8)) - 1;
    if (!rep) { s_flags(c, c->r[0] & mask, rdn(EDI, n), n); EDI += c->df * n; return; }
    while (ECX) { uint32_t v = rdn(EDI, n); EDI += c->df * n; ECX--; s_flags(c, c->r[0] & mask, v, n); if (c->zf != (rep == 1)) break; }
}
static inline void s_cmps(CPU *c, int n, int rep) {
    if (!rep) { s_flags(c, rdn(ESI, n), rdn(EDI, n), n); ESI += c->df * n; EDI += c->df * n; return; }
    while (ECX) { uint32_t a = rdn(ESI, n), b = rdn(EDI, n); ESI += c->df * n; EDI += c->df * n; ECX--; s_flags(c, a, b, n); if (c->zf != (rep == 1)) break; }
}
#undef ESI
#undef EDI
#undef ECX
