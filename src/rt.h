#pragma once
#include "cpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#define HOST 0xF0000000u
#define MAGIC 0xEFFFFFF0u
#define PSTR(a) ((char *)(MEM + (uint32_t)(a)))
typedef uint32_t (*ApiFn)(CPU *c, uint32_t *a);
void api_register(const char *name, ApiFn f, int nargs);
// API(name, n): n stdcall arguments; n < 0 is cdecl
#define API(name, n) static uint32_t h_##name(CPU *c, uint32_t *a); __attribute__((constructor)) static void r_##name(void) { api_register(#name, h_##name, n); } \
    static uint32_t h_##name(CPU *c, uint32_t *a)
#define STUB(name, n, v) API(name, n) { return (uint32_t)(v); }
uint32_t api_addr(const char *name);          // address of a host function in game memory, 0 if unknown
uint32_t import_addr(const char *name);       // same, but unknown names get a slot that traps
uint32_t guest_call(CPU *c, uint32_t fn, int n, ...);
CPU *cpu_new(uint32_t stack);
void gil_lock(void); void gil_unlock(void); void gil_yield(void);
void nap(int us);                             // sleep with the lock released
uint32_t galloc(uint32_t n); uint32_t gcalloc(uint32_t n); void gfree(uint32_t p); uint32_t gsize(uint32_t p);
extern __thread CPU *me;
extern uint32_t last_error;
extern int verbose;
#define LOG(...) do { if (verbose) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)
void fatal(const char *fmt, ...) __attribute__((noreturn));
uint32_t now_ms(void);
char *gstrdup(const char *s, uint32_t *addr);
uint32_t res_find(uint32_t mod, uint32_t type, uint32_t name); // -> address of the data entry
void pump(void); void present(bool force);
void paths_init(const char *data, const char *save);
bool is_main(void);
extern uint32_t vtick;
