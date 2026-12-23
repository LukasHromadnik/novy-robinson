#pragma once
#include "rt.h"
#define SW 640
#define SH 480
extern uint32_t screen[SW * SH]; extern bool screen_dirty;
typedef struct Win { bool used, visible, enabled, dirty, dying; uint32_t proc, style, ex, parent, id, user, inst, menu, cls, extra[16]; int x, y, w, h, z; char text[128]; struct { char k[48]; uint32_t v; } prop[8]; } Win;
Win *win(uint32_t h);
void client_origin(Win *w, int *x, int *y);
uint32_t dc_for_window(uint32_t hwnd); void dc_free(uint32_t dc);
void intro_hold(void); // before anything is drawn on the screen
void draw_cursor(uint32_t *px);
uint32_t send(CPU *c, uint32_t h, uint32_t m, uint32_t wp, uint32_t lp);
void fill_brush(uint32_t dc, int x, int y, int w, int h, uint32_t br);
typedef struct { int x, y; uint32_t px[64 * 64]; } Pointer; // 0xAARRGGBB
void view_init(void *metal_layer); void view_show(const uint32_t *px, const Pointer *menu); // menu: px is the menu without the mouse pointer
#define BIG 4 // enlargement of the menu pictures
void menu_scene(const uint32_t *px); // the game as it looks before the menu covers it
void menu_init(void); bool menu_ready(void); void menu_picture(const uint32_t *px, void (*put)(int x, int y, int w, int h, const uint32_t *p, int stride));
