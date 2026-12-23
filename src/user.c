// Windows, messages, input and presentation on top of SDL2.
#include "ui.h"
#include <SDL.h>
#include <ctype.h>
static int intro; static uint32_t intro_t; // 1: pictures are being prepared, not shown; 2: shown
uint32_t screen[SW * SH]; bool screen_dirty = true;
static SDL_Window *sw;
// the 640x480 picture is centred in the window, as large as fits
static float fit(float *ox, float *oy) { int w, h; SDL_GetWindowSize(sw, &w, &h); float s = SDL_min((float)w / SW, (float)h / SH); if (s <= 0) s = 1; *ox = (w - SW * s) / 2; *oy = (h - SH * s) / 2; return s; }
static uint32_t capture, focus, active; static int mx = 320, my = 240, mbuttons; static bool quitting; static uint32_t quitcode;
// ---- windows
#define NW 64
static Win wins[NW]; static int ztop;
#define H(w) (0x10010u + (uint32_t)((w) - wins) * 16)
Win *win(uint32_t h) { uint32_t i = (h - 0x10010) / 16; return h >= 0x10010 && i < NW && wins[i].used ? &wins[i] : 0; }
typedef struct { bool used; char name[80]; uint32_t style, proc, cbw, inst, icon, cursor, brush, menu; } Cls; static Cls cls[128];
void client_origin(Win *w, int *x, int *y) { *x = w->x; *y = w->y; if (!(w->style & 0x40000000)) { if (*x < 0) *x = 0; if (*y < 0) *y = 0; } }
static void client_size(Win *w, int *cw, int *ch) { int x, y; client_origin(w, &x, &y); *cw = w->w - (x - w->x); *ch = w->h - (y - w->y); if (!(w->style & 0x40000000)) { if (*cw > SW - x) *cw = SW - x; if (*ch > SH - y) *ch = SH - y; } if (*cw < 0) *cw = 0; if (*ch < 0) *ch = 0; }
uint32_t send(CPU *c, uint32_t h, uint32_t m, uint32_t wp, uint32_t lp) { Win *w = win(h); return w ? guest_call(c, w->proc, 4, h, m, wp, lp) : 0; }
static Cls *findcls(uint32_t n) { for (int i = 1; i < 128; i++) if (cls[i].used && (n >> 16 ? !strcasecmp(cls[i].name, PSTR(n)) : n == 0xC100u + i)) return &cls[i]; return 0; }
API(RegisterClassA, 1) { uint32_t p = a[0]; if (findcls(M32(p + 36))) { last_error = 1410; return 0; } int i = 1; while (cls[i].used) i++; Cls *k = &cls[i]; k->used = true; strlcpy(k->name, PSTR(M32(p + 36)), 80); k->style = M32(p); k->proc = M32(p + 4); k->cbw = M32(p + 12); k->inst = M32(p + 16); k->icon = M32(p + 20); k->cursor = M32(p + 24); k->brush = M32(p + 28); k->menu = M32(p + 32); return 0xC100 + i; }
API(UnregisterClassA, 2) { Cls *k = findcls(a[0]); if (k) k->used = false; return k != 0; }
API(GetClassInfoA, 3) { Cls *k = findcls(a[1]); uint32_t p = a[2]; if (!k) { last_error = 1411; return 0; } M32(p) = k->style; M32(p + 4) = k->proc; M32(p + 8) = 0; M32(p + 12) = k->cbw; M32(p + 16) = k->inst; M32(p + 20) = k->icon; M32(p + 24) = k->cursor; M32(p + 28) = k->brush; M32(p + 32) = k->menu; M32(p + 36) = a[1]; return 1; }
API(GetClassNameA, 3) { Win *w = win(a[0]); if (!w) return 0; strlcpy(PSTR(a[1]), cls[w->cls].name, a[2]); return strlen(PSTR(a[1])); }
API(GetClassLongA, 2) { Win *w = win(a[0]); if (!w) return 0; Cls *k = &cls[w->cls]; switch ((int)a[1]) { case -10: return k->brush; case -12: return k->cursor; case -14: return k->icon; case -26: return k->style; case -24: return k->proc; } return 0; }
static struct { int id; uint32_t fn; } hooks[16];
API(SetWindowsHookExA, 4) { for (int i = 0; i < 16; i++) if (!hooks[i].fn) { hooks[i].id = (int)a[0]; hooks[i].fn = a[1]; return 0x9000 + i; } return 0; } API(UnhookWindowsHookEx, 1) { if (a[0] - 0x9000 < 16) hooks[a[0] - 0x9000].fn = 0; return 1; } STUB(CallNextHookEx, 4, 0)
static void activate(CPU *c, uint32_t h) { if (active == h) return; uint32_t o = active; active = h; if (o && win(o)) { send(c, o, 0x86, 0, 0); send(c, o, 6, 0, h); } else send(c, h, 0x1c, 1, 0); if (win(h)) { send(c, h, 0x86, 1, 0); send(c, h, 6, 1, o); } }
static void setfocus(CPU *c, uint32_t h) { if (focus == h) return; uint32_t o = focus; focus = h; if (o && win(o)) send(c, o, 8, h, 0); if (win(h)) send(c, h, 7, o, 0); }
static void sized(CPU *c, uint32_t h) { Win *w = win(h); int cw, ch; client_size(w, &cw, &ch); send(c, h, 5, 0, (ch << 16) | cw); }
static void show(CPU *c, uint32_t h, bool v) { Win *w = win(h); if (!w || w->visible == v) return; send(c, h, 0x18, v, 0); if (!(w = win(h))) return; w->visible = v; if (v) w->style |= 0x10000000, w->dirty = true; else w->style &= ~0x10000000; if (v && !(w->style & 0x40000000)) { activate(c, h); if (!focus) setfocus(c, h); } if (v) sized(c, h); }
API(CreateWindowExA, 12) {
    Cls *k = findcls(a[1]); LOG("CreateWindow %s '%s' style %x %d,%d %dx%d", a[1] >> 16 ? PSTR(a[1]) : "#", a[2] ? PSTR(a[2]) : "", a[3], a[4], a[5], a[6], a[7]); if (!k) { LOG("no class"); last_error = 1407; return 0; }
    Win *w = wins; while (w < wins + NW && w->used) w++; if (w == wins + NW) return 0; memset(w, 0, sizeof *w); w->used = w->enabled = true; w->proc = k->proc; w->cls = k - cls; w->style = a[3] & ~0x10000000; w->ex = a[0]; w->parent = a[8]; w->inst = a[10]; w->z = ++ztop; if (a[3] & 0x40000000) w->id = a[9]; else w->menu = a[9]; if (a[3] & 0x08000000) w->enabled = false; if (a[2]) strlcpy(w->text, PSTR(a[2]), 128);
    w->x = a[4] == 0x80000000 ? 0 : (int)a[4]; w->y = a[4] == 0x80000000 || a[5] == 0x80000000 ? 0 : (int)a[5]; w->w = a[6] == 0x80000000 ? SW : (int)a[6]; w->h = a[6] == 0x80000000 || a[7] == 0x80000000 ? SH : (int)a[7];
    uint32_t h = H(w); if (a[3] & 0x40000000 && win(a[8])) { int x, y; client_origin(win(a[8]), &x, &y); w->x += x; w->y += y; }
    uint32_t sp = c->r[4]; c->r[4] -= 64; uint32_t cs = c->r[4]; M32(cs) = a[11]; M32(cs + 4) = a[10]; M32(cs + 8) = a[9]; M32(cs + 12) = a[8]; M32(cs + 16) = w->h; M32(cs + 20) = w->w; M32(cs + 24) = a[5]; M32(cs + 28) = a[4]; M32(cs + 32) = a[3]; M32(cs + 36) = a[2]; M32(cs + 40) = a[1]; M32(cs + 44) = a[0]; M32(cs + 48) = cs; M32(cs + 52) = 0;
    for (int i = 15; i >= 0; i--) if (hooks[i].fn && hooks[i].id == 5) guest_call(c, hooks[i].fn, 3, 3, h, cs + 48);
    bool ok = send(c, h, 0x81, 0, cs) && (int)send(c, h, 1, 0, cs) != -1; c->r[4] = sp; if (!ok) { LOG("window refused"); w->used = false; return 0; }
    sized(c, h); send(c, h, 3, 0, 0); if (a[3] & 0x10000000) show(c, h, true); return h;
}
API(DestroyWindow, 1) { Win *w = win(a[0]); if (!w || w->dying) return 0; w->dying = true; if (active == a[0]) { send(c, a[0], 0x86, 0, 0); send(c, a[0], 6, 0, 0); active = 0; } if (focus == a[0]) focus = 0; w->visible = false; send(c, a[0], 2, 0, 0); for (int i = 0; i < NW; i++) if (wins[i].used && wins[i].parent == a[0] && !wins[i].dying) { uint32_t t[1] = {H(&wins[i])}; h_DestroyWindow(c, t); } send(c, a[0], 0x82, 0, 0); w->used = false; if (capture == a[0]) capture = 0; return 1; }
API(DefWindowProcA, 4) {
    Win *w = win(a[0]); if (!w) return 0;
    switch (a[1]) {
    case 0x81: return 1; case 0x10: { uint32_t t[1] = {a[0]}; h_DestroyWindow(c, t); return 0; } case 0x84: return 1; case 0x0c: strlcpy(w->text, a[3] ? PSTR(a[3]) : "", 128); return 1; case 0x0d: strlcpy(PSTR(a[3]), w->text, a[2]); return strlen(PSTR(a[3])); case 0x0e: return strlen(w->text);
    case 0x0f: w->dirty = false; return 0; case 0x14: { int cw, ch; client_size(w, &cw, &ch); if (cls[w->cls].brush) fill_brush(a[2], 0, 0, cw, ch, cls[w->cls].brush); return 1; }
    case 0x20: if (w->parent && w->style & 0x40000000 && send(c, w->parent, 0x20, a[2], a[3])) return 1; if (cls[w->cls].cursor) { extern uint32_t cur; cur = cls[w->cls].cursor; } return 0; case 0x86: return 1; case 0x112: if ((a[2] & 0xfff0) == 0xf060) send(c, a[0], 0x10, 0, 0); return 0; case 0x11: return 1;
    } return 0;
}
API(CallWindowProcA, 5) { return guest_call(c, a[0], 4, a[1], a[2], a[3], a[4]); }
API(SendMessageA, 4) { return send(c, a[0], a[1], a[2], a[3]); }
API(ShowWindow, 2) { Win *w = win(a[0]); if (!w) return 0; bool v = w->visible; show(c, a[0], a[1] != 0); return v; } API(IsWindow, 1) { return win(a[0]) != 0; }
API(IsWindowVisible, 1) { Win *w = win(a[0]); while (w) { if (!w->visible) return 0; w = w->style & 0x40000000 ? win(w->parent) : 0; } return win(a[0]) != 0; } STUB(IsIconic, 1, 0) STUB(IsZoomed, 1, 0)
API(IsWindowEnabled, 1) { Win *w = win(a[0]); return w && w->enabled; } API(EnableWindow, 2) { Win *w = win(a[0]); if (!w) return 0; bool o = !w->enabled; w->enabled = a[1]; send(c, a[0], 10, a[1], 0); return o; }
API(IsChild, 2) { Win *w = win(a[1]); while (w && w->style & 0x40000000) { if (w->parent == a[0]) return 1; w = win(w->parent); } return 0; }
API(GetParent, 1) { Win *w = win(a[0]); return w ? w->parent : 0; } API(GetDesktopWindow, 0) { return 0x10000; } API(GetTopWindow, 1) { return 0; }
API(GetWindow, 2) { Win *w = win(a[0]); if (!w) return 0; if (a[1] == 4) return w->style & 0x40000000 ? 0 : w->parent; if (a[1] == 5) { Win *b = 0; for (int i = 0; i < NW; i++) if (wins[i].used && wins[i].parent == a[0] && wins[i].style & 0x40000000 && (!b || wins[i].z > b->z)) b = &wins[i]; return b ? H(b) : 0; } if (a[1] == 2) { Win *b = 0; for (int i = 0; i < NW; i++) if (wins[i].used && wins[i].parent == w->parent && &wins[i] != w && wins[i].z < w->z && (!b || wins[i].z > b->z)) b = &wins[i]; return b ? H(b) : 0; } return 0; }
API(GetWindowLongA, 2) { Win *w = win(a[0]); if (!w) return 0; int i = a[1]; switch (i) { case -4: return w->proc; case -16: return w->style; case -20: return w->ex; case -12: return w->id; case -21: return w->user; case -8: return w->parent; case -6: return w->inst; } return i >= 0 && i < 64 ? w->extra[i / 4] : 0; }
API(SetWindowLongA, 3) { Win *w = win(a[0]); if (!w) return 0; int i = a[1]; uint32_t *p; switch (i) { case -4: p = &w->proc; break; case -16: p = &w->style; break; case -20: p = &w->ex; break; case -12: p = &w->id; break; case -21: p = &w->user; break; case -8: p = &w->parent; break; case -6: p = &w->inst; break; default: if (i < 0 || i >= 64) return 0; p = &w->extra[i / 4]; } uint32_t o = *p; *p = a[2]; return o; }
API(GetWindowTextA, 3) { Win *w = win(a[0]); if (!w) return 0; strlcpy(PSTR(a[1]), w->text, a[2]); return strlen(PSTR(a[1])); } API(GetWindowTextLengthA, 1) { Win *w = win(a[0]); return w ? strlen(w->text) : 0; } API(SetWindowTextA, 2) { return send(c, a[0], 0x0c, 0, a[1]); }
API(SetPropA, 3) { Win *w = win(a[0]); char b[48]; if (!w) return 0; if (a[1] >> 16) strlcpy(b, PSTR(a[1]), 48); else sprintf(b, "#%x", a[1]); int e = -1; for (int i = 0; i < 8; i++) { if (!strcmp(w->prop[i].k, b)) { w->prop[i].v = a[2]; return 1; } if (!w->prop[i].k[0] && e < 0) e = i; } if (e < 0) return 0; strcpy(w->prop[e].k, b); w->prop[e].v = a[2]; return 1; }
API(GetPropA, 2) { Win *w = win(a[0]); char b[48]; if (!w) return 0; if (a[1] >> 16) strlcpy(b, PSTR(a[1]), 48); else sprintf(b, "#%x", a[1]); for (int i = 0; i < 8; i++) if (!strcmp(w->prop[i].k, b)) return w->prop[i].v; return 0; } API(RemovePropA, 2) { Win *w = win(a[0]); char b[48]; if (!w) return 0; if (a[1] >> 16) strlcpy(b, PSTR(a[1]), 48); else sprintf(b, "#%x", a[1]); for (int i = 0; i < 8; i++) if (!strcmp(w->prop[i].k, b)) { w->prop[i].k[0] = 0; return w->prop[i].v; } return 0; }
static void place(CPU *c, uint32_t h, int x, int y, int cx, int cy, bool mv, bool sz) { Win *w = win(h); if (mv && w->style & 0x40000000 && win(w->parent)) { int ox, oy; client_origin(win(w->parent), &ox, &oy); x += ox; y += oy; } bool s = sz && (w->w != cx || w->h != cy); if (mv) { int dx = x - w->x, dy = y - w->y; w->x = x; w->y = y; if (dx || dy) for (int i = 0; i < NW; i++) if (wins[i].used && wins[i].parent == h && wins[i].style & 0x40000000) wins[i].x += dx, wins[i].y += dy; } if (sz) w->w = cx, w->h = cy; w->dirty = true; if (s) sized(c, h); }
API(SetWindowPos, 7) { Win *w = win(a[0]); if (!w) return 0; LOG("SetWindowPos %x %d,%d %dx%d flags %x", a[0], a[2], a[3], a[4], a[5], a[6]); if (!(a[6] & 4) && (int)a[1] <= 0) w->z = ++ztop; place(c, a[0], a[2], a[3], a[4], a[5], !(a[6] & 2), !(a[6] & 1)); if (a[6] & 0x40) show(c, a[0], true); if (a[6] & 0x80) show(c, a[0], false); return 1; }
API(MoveWindow, 6) { if (!win(a[0])) return 0; place(c, a[0], a[1], a[2], a[3], a[4], true, true); return 1; } API(BringWindowToTop, 1) { Win *w = win(a[0]); if (w) w->z = ++ztop; return 1; }
API(BeginDeferWindowPos, 1) { return 0x9100; } API(DeferWindowPos, 8) { uint32_t t[7]; memcpy(t, a + 1, 28); h_SetWindowPos(c, t); return a[0]; } STUB(EndDeferWindowPos, 1, 1)
static void rect(uint32_t p, int l, int t, int r, int b) { M32(p) = l; M32(p + 4) = t; M32(p + 8) = r; M32(p + 12) = b; }
API(GetClientRect, 2) { Win *w = win(a[0]); int cw = SW, ch = SH; if (w) client_size(w, &cw, &ch); else if (a[0] != 0x10000) return 0; rect(a[1], 0, 0, cw, ch); return 1; } API(GetWindowRect, 2) { Win *w = win(a[0]); if (w) rect(a[1], w->x, w->y, w->x + w->w, w->y + w->h); else if (a[0] == 0x10000) rect(a[1], 0, 0, SW, SH); else return 0; return 1; }
API(GetWindowPlacement, 2) { Win *w = win(a[0]); if (!w) return 0; M32(a[1]) = 44; M32(a[1] + 4) = 0; M32(a[1] + 8) = 1; for (int i = 12; i < 28; i += 4) M32(a[1] + i) = 0; rect(a[1] + 28, w->x, w->y, w->x + w->w, w->y + w->h); return 1; } API(SetWindowPlacement, 2) { if (!win(a[0])) return 0; uint32_t p = a[1] + 28; place(c, a[0], M32(p), M32(p + 4), M32(p + 8) - M32(p), M32(p + 12) - M32(p + 4), true, true); show(c, a[0], M32(a[1] + 8) != 0); return 1; }
API(AdjustWindowRectEx, 4) { return 1; }
API(ClientToScreen, 2) { Win *w = win(a[0]); int x = 0, y = 0; if (w) client_origin(w, &x, &y); M32(a[1]) += x; M32(a[1] + 4) += y; return 1; } API(ScreenToClient, 2) { Win *w = win(a[0]); int x = 0, y = 0; if (w) client_origin(w, &x, &y); M32(a[1]) -= x; M32(a[1] + 4) -= y; return 1; }
API(MapWindowPoints, 4) { int x = 0, y = 0, u = 0, v = 0; if (win(a[0])) client_origin(win(a[0]), &x, &y); if (win(a[1])) client_origin(win(a[1]), &u, &v); for (uint32_t i = 0; i < a[3]; i++) { M32(a[2] + i * 8) += x - u; M32(a[2] + i * 8 + 4) += y - v; } return 0; }
static uint32_t at(int x, int y) { Win *b = 0; for (int i = 0; i < NW; i++) { Win *w = &wins[i]; if (!w->used || !w->visible || x < w->x || y < w->y || x >= w->x + w->w || y >= w->y + w->h) continue; if (!b || w->z > b->z) b = w; } return b ? H(b) : 0; }
API(WindowFromPoint, 2) { return at(a[0], a[1]); }
API(GetActiveWindow, 0) { return active; } API(GetForegroundWindow, 0) { return active; } API(SetForegroundWindow, 1) { if (win(a[0])) activate(c, a[0]); return 1; } API(SetActiveWindow, 1) { uint32_t o = active; if (win(a[0])) activate(c, a[0]); return o; } API(GetFocus, 0) { return focus; } API(SetFocus, 1) { uint32_t o = focus; setfocus(c, a[0]); return o; } API(GetLastActivePopup, 1) { return a[0]; }
API(GetCapture, 0) { return capture; } API(SetCapture, 1) { uint32_t o = capture; capture = a[0]; return o; } API(ReleaseCapture, 0) { capture = 0; return 1; }
API(FindWindowA, 2) { for (int i = 0; i < NW; i++) if (wins[i].used && !(wins[i].style & 0x40000000) && (!a[0] || (a[0] >> 16 && !strcasecmp(cls[wins[i].cls].name, PSTR(a[0])))) && (!a[1] || !strcmp(wins[i].text, PSTR(a[1])))) return H(&wins[i]); return 0; }
API(GetDlgItem, 2) { for (int i = 0; i < NW; i++) if (wins[i].used && wins[i].parent == a[0] && wins[i].style & 0x40000000 && wins[i].id == a[1]) return H(&wins[i]); return 0; } API(GetDlgCtrlID, 1) { Win *w = win(a[0]); return w ? w->id : 0; }
API(InvalidateRect, 3) { Win *w = win(a[0]); if (w) w->dirty = true; return 1; } API(ValidateRect, 2) { Win *w = win(a[0]); if (w) w->dirty = false; return 1; } API(UpdateWindow, 1) { Win *w = win(a[0]); if (w && w->dirty && w->visible) send(c, a[0], 0x0f, 0, 0); return 1; } API(RedrawWindow, 4) { Win *w = win(a[0]); if (w && a[3] & 1) w->dirty = true; return 1; }
API(BeginPaint, 2) { Win *w = win(a[0]); uint32_t dc = dc_for_window(a[0]); if (!w) return 0; w->dirty = false; uint32_t er = send(c, a[0], 0x14, dc, 0); int cw, ch; client_size(w, &cw, &ch); memset(MEM + a[1], 0, 64); M32(a[1]) = dc; M32(a[1] + 4) = !er; rect(a[1] + 8, 0, 0, cw, ch); return dc; } API(EndPaint, 2) { dc_free(M32(a[1])); return 1; }
API(GetDC, 1) { return dc_for_window(a[0]); } API(GetWindowDC, 1) { return dc_for_window(a[0]); } API(ReleaseDC, 2) { dc_free(a[1]); return 1; }
STUB(ShowOwnedPopups, 2, 1) STUB(GetMenu, 1, 0) STUB(SetMenu, 2, 1) STUB(LoadMenuA, 2, 0) STUB(DestroyMenu, 1, 1) STUB(GetSubMenu, 2, 0) STUB(GetMenuItemCount, 1, 0) STUB(GetMenuItemID, 2, -1) STUB(LoadAcceleratorsA, 2, 0) STUB(TranslateAcceleratorA, 3, 0) STUB(GetMenuCheckMarkDimensions, 0, 0x000d000d) STUB(IsDialogMessageA, 2, 0) STUB(WinHelpA, 4, 0) STUB(EnableMenuItem, 3, 0) STUB(CheckMenuItem, 3, 0) STUB(GetNextDlgTabItem, 3, 0)
API(GetSystemMetrics, 1) { switch (a[0]) { case 0: return SW; case 1: return SH; case 2: case 3: return 16; case 4: return 19; case 5: case 6: return 1; case 7: case 8: return 3; case 11: case 12: case 13: case 14: return 32; case 15: return 19; case 16: return SW; case 17: return SH; case 19: return 1; case 32: case 33: return 4; case 43: return 3; } return 0; }
API(GetSysColor, 1) { static const uint32_t t[] = {0xc0c0c0, 0x808000, 0x800000, 0x808080, 0xc0c0c0, 0xffffff, 0, 0, 0, 0xffffff, 0xc0c0c0, 0xc0c0c0, 0x808080, 0x800000, 0xffffff, 0xc0c0c0, 0x808080, 0x808080, 0, 0xc0c0c0, 0xffffff}; return a[0] < 21 ? t[a[0]] : 0; } STUB(SystemParametersInfoA, 4, 1) STUB(MessageBeep, 1, 1)
API(RegisterWindowMessageA, 1) { static char n[64][64]; static int k; for (int i = 0; i < k; i++) if (!strcmp(n[i], PSTR(a[0]))) return 0xC200 + i; if (k == 64) return 0; strlcpy(n[k], PSTR(a[0]), 64); return 0xC200 + k++; }
API(LoadStringA, 4) { uint32_t r = res_find(a[0], 6, a[1] / 16 + 1); if (!r) { if (a[3]) M8(a[2]) = 0; return 0; } uint32_t p = (a[0] ? a[0] : 0x400000) + M32(r); for (uint32_t i = a[1] % 16; i; i--) p += 2 + M16(p) * 2; uint32_t n = M16(p), i; extern uint8_t from_uni(uint32_t); for (i = 0; i < n && i + 1 < a[3]; i++) M8(a[2] + i) = from_uni(M16(p + 2 + i * 2)); M8(a[2] + i) = 0; return i; }
char *to_utf8(const char *s) { extern uint16_t to_uni(uint8_t); static char b[2][2048]; static int k; char *o = b[k ^= 1], *p = o; for (; *s && p < o + 2040; s++) { uint16_t u = to_uni(*s); if (u < 128) *p++ = u; else if (u < 2048) *p++ = 0xc0 | u >> 6, *p++ = 0x80 | (u & 63); else *p++ = 0xe0 | u >> 12, *p++ = 0x80 | ((u >> 6) & 63), *p++ = 0x80 | (u & 63); } *p = 0; return o; }
API(MessageBoxA, 4) {
    LOG("MessageBox: %s: %s (%x)", a[2] ? to_utf8(PSTR(a[2])) : "", a[1] ? to_utf8(PSTR(a[1])) : "", a[3]); static const struct { const char *t[3]; int r[3]; } k[] = {{{"OK"}, {1}}, {{"OK", "Zrušit"}, {1, 2}}, {{"Přerušit", "Opakovat", "Ignorovat"}, {3, 4, 5}}, {{"Ano", "Ne", "Zrušit"}, {6, 7, 2}}, {{"Ano", "Ne"}, {6, 7}}, {{"Opakovat", "Zrušit"}, {4, 2}}}; int t = a[3] & 15; if (t > 5) t = 0; if (getenv("ROBY_TEST")) return k[t].r[0];
    SDL_MessageBoxButtonData bt[3]; int n = 0; for (; n < 3 && k[t].t[n]; n++) bt[n] = (SDL_MessageBoxButtonData){n == 0 ? SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : 0, k[t].r[n], k[t].t[n]}; SDL_MessageBoxData d = {SDL_MESSAGEBOX_INFORMATION, sw, a[2] ? to_utf8(PSTR(a[2])) : "Robinson", a[1] ? to_utf8(PSTR(a[1])) : "", n, bt, 0}; int r = k[t].r[0]; SDL_ShowMessageBox(&d, &r); return r;
}
// ---- rectangles
#define R(p, i) ((int32_t)M32((p) + (i) * 4))
API(PtInRect, 3) { int x = a[1], y = a[2]; return x >= R(a[0], 0) && x < R(a[0], 2) && y >= R(a[0], 1) && y < R(a[0], 3); } API(IsRectEmpty, 1) { return R(a[0], 2) <= R(a[0], 0) || R(a[0], 3) <= R(a[0], 1); } API(SetRectEmpty, 1) { rect(a[0], 0, 0, 0, 0); return 1; } API(CopyRect, 2) { rect(a[0], R(a[1], 0), R(a[1], 1), R(a[1], 2), R(a[1], 3)); return 1; } API(EqualRect, 2) { return !memcmp(MEM + a[0], MEM + a[1], 16); }
API(OffsetRect, 3) { M32(a[0]) += a[1]; M32(a[0] + 8) += a[1]; M32(a[0] + 4) += a[2]; M32(a[0] + 12) += a[2]; return 1; } API(InflateRect, 3) { M32(a[0]) -= a[1]; M32(a[0] + 8) += a[1]; M32(a[0] + 4) -= a[2]; M32(a[0] + 12) += a[2]; return 1; }
API(IntersectRect, 3) { int l = SDL_max(R(a[1], 0), R(a[2], 0)), t = SDL_max(R(a[1], 1), R(a[2], 1)), r = SDL_min(R(a[1], 2), R(a[2], 2)), b = SDL_min(R(a[1], 3), R(a[2], 3)); if (l >= r || t >= b) { rect(a[0], 0, 0, 0, 0); return 0; } rect(a[0], l, t, r, b); return 1; }
// ---- cursors
typedef struct { int hx, hy, w, h; uint8_t and[64 * 64]; uint32_t xor[64 * 64]; uint32_t mod, name; } Cursor; static Cursor curs[128]; static int ncur; uint32_t cur; static int curshow = 0;
API(LoadCursorA, 2) {
    char nm[64] = ""; if (a[1] >> 16) strlcpy(nm, PSTR(a[1]), 64); uint32_t key = a[1]; if (nm[0]) { key = 5381; for (char *p = nm; *p; p++) key = key * 33 + (uint8_t)toupper(*p); key |= 0x80000000; } for (int i = 0; i < ncur; i++) if (curs[i].mod == a[0] && curs[i].name == key) return 0x3000 + i; if (ncur == 128) return 0; Cursor *k = &curs[ncur]; memset(k, 0, sizeof *k); k->mod = a[0]; k->name = key;
    if (!a[0]) { static const char *arrow[] = {"X", "XX", "X.X", "X..X", "X...X", "X....X", "X.....X", "X......X", "X.......X", "X........X", "X.....XXXXX", "X..X..X", "X.X X..X", "XX  X..X", "X    X..X", "     X..X", "      XX"}; k->w = k->h = 32; memset(k->and, 1, sizeof k->and); for (int y = 0; y < 17; y++) for (int x = 0; arrow[y][x]; x++) if (arrow[y][x] != ' ') k->and[y * 64 + x] = 0, k->xor[y * 64 + x] = arrow[y][x] == '.' ? 0xffffff : 0; return 0x3000 + ncur++; }
    uint32_t g = res_find(a[0], 12, a[1]); if (!g) { LOG("no cursor %s", nm); return 0; } g = a[0] + M32(g); uint32_t r = res_find(a[0], 1, M16(g + 6 + 12)); if (!r) return 0; uint32_t p = a[0] + M32(r); k->hx = M16(p); k->hy = M16(p + 2); p += 4; int w = M32(p + 4), h = M32(p + 8) / 2, bpp = M16(p + 14); if (w > 64 || h > 64) return 0; k->w = w; k->h = h; uint32_t pal = p + M32(p), nc = bpp <= 8 ? (M32(p + 32) ? M32(p + 32) : 1u << bpp) : 0, bits = pal + nc * 4; int st = (w * bpp + 31) / 32 * 4, sa = (w + 31) / 32 * 4;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint32_t s = bits + (h - 1 - y) * st, v; if (bpp <= 8) { int per = 8 / bpp; v = (M8(s + x / per) >> ((per - 1 - x % per) * bpp)) & ((1 << bpp) - 1); v = M32(pal + v * 4) & 0xffffff; } else v = bpp == 24 ? M32(s + x * 3) & 0xffffff : M32(s + x * 4) & 0xffffff; k->xor[y * 64 + x] = v; k->and[y * 64 + x] = (M8(bits + h * st + (h - 1 - y) * sa + x / 8) >> (7 - x % 8)) & 1; }
    return 0x3000 + ncur++;
}
API(SetCursor, 1) { uint32_t o = cur; if (cur != a[0]) screen_dirty = true; cur = a[0]; return o; } API(ShowCursor, 1) { curshow += a[0] ? 1 : -1; screen_dirty = true; return curshow; } API(LoadIconA, 2) { return 0x3f00; }
API(GetCursorPos, 1) { M32(a[0]) = mx; M32(a[0] + 4) = my; return 1; } API(SetCursorPos, 2) { mx = (int)a[0]; my = (int)a[1]; if (mx < 0) mx = 0; if (my < 0) my = 0; if (mx >= SW) mx = SW - 1; if (my >= SH) my = SH - 1; if (sw && SDL_GetKeyboardFocus() == sw && !getenv("ROBY_TEST")) { float ox, oy, s = fit(&ox, &oy); SDL_WarpMouseInWindow(sw, ox + (mx + .5f) * s, oy + (my + .5f) * s); } return 1; }
static void pointer(Pointer *q) { // the same as a picture of its own
    memset(q, 0, sizeof *q); uint32_t i = cur - 0x3000; if (curshow < 0 || i >= (uint32_t)ncur) return; Cursor *k = &curs[i]; q->x = mx - k->hx; q->y = my - k->hy;
    for (int y = 0; y < k->h; y++) for (int x = 0; x < k->w; x++) if (!k->and[y * 64 + x]) q->px[y * 64 + x] = 0xff000000 | k->xor[y * 64 + x];
}
void draw_cursor(uint32_t *px) { if (intro) return; uint32_t i = cur - 0x3000; if (curshow < 0 || i >= (uint32_t)ncur) return; Cursor *k = &curs[i]; for (int y = 0; y < k->h; y++) for (int x = 0; x < k->w; x++) { int X = mx - k->hx + x, Y = my - k->hy + y; if (X < 0 || Y < 0 || X >= SW || Y >= SH) continue; uint32_t *d = &px[Y * SW + X]; *d = ((k->and[y * 64 + x] ? *d : 0) ^ k->xor[y * 64 + x]) & 0xffffff; } }
// ---- moving the view (called from the patched places in tools/recompile.py)
uint32_t scroll_now; // pixels to move in this pass
uint32_t scroll_step(int room) { // pointer at the edge: 120 pixels a second times the factor that the speed slider gives the characters (1 to 6)
    static uint32_t last; static float acc; uint32_t t = now_ms(), d = t - last; last = t; if (d > 100) d = 0, acc = 0;
    acc += d * .12f * MF32(0x46db28 + M32(0x46d90c) * 4); int n = (int)acc; acc -= n; return scroll_now = SDL_clamp(n, 0, SDL_max(room, 0));
}
int glide_due(void) { static uint32_t last; uint32_t t = now_ms(); if (t - last < 20) return 0; last = t; return 1; } // 50 steps a second
// ---- message queue
typedef struct { uint32_t h, m, wp, lp, t; int x, y; } Msg; static Msg q[512]; static int qh, qt; static Msg lastm; static uint8_t keys[256];
static void put(uint32_t h, uint32_t m, uint32_t wp, uint32_t lp) { if (m == 0x200 && qh != qt) { Msg *l = &q[(qt + 511) % 512]; if (l->m == 0x200 && l->h == h) { l->lp = lp; l->wp = wp; l->x = mx; l->y = my; l->t = now_ms(); return; } } int n = (qt + 1) % 512; if (n == qh) return; q[qt] = (Msg){h, m, wp, lp, now_ms(), mx, my}; qt = n; }
API(PostMessageA, 4) { put(a[0], a[1], a[2], a[3]); return 1; } API(PostThreadMessageA, 4) { put(0, a[1], a[2], a[3]); return 1; } API(PostQuitMessage, 1) { quitting = true; quitcode = a[0]; return 0; }
static uint32_t mk(void) { return mbuttons | (keys[16] ? 4 : 0) | (keys[17] ? 8 : 0); }
static void mouse(uint32_t m) { uint32_t h = capture ? capture : at(mx, my); Win *w = win(h); if (!w) return; if (!w->enabled) return; int x, y; client_origin(w, &x, &y); if (m == 0x201 || m == 0x204) { static uint32_t lt, lm; static int lx, ly; uint32_t t = now_ms(); if (lm == m && t - lt < 500 && abs(mx - lx) < 4 && abs(my - ly) < 4 && cls[w->cls].style & 8) { lm = 0; m += 2; } else lm = m, lt = t, lx = mx, ly = my; } put(h, m, mk(), ((my - y) & 0xffff) << 16 | ((mx - x) & 0xffff)); }
static int vk(SDL_Keycode k) { if (k >= 'a' && k <= 'z') return k - 32; if ((k >= '0' && k <= '9') || k == ' ' || k == 27 || k == 8 || k == 9 || k == 13) return k; if (k >= SDLK_F1 && k <= SDLK_F12) return 0x70 + k - SDLK_F1; switch (k) { case SDLK_KP_ENTER: return 13; case SDLK_LEFT: return 37; case SDLK_UP: return 38; case SDLK_RIGHT: return 39; case SDLK_DOWN: return 40; case SDLK_PAGEUP: return 33; case SDLK_PAGEDOWN: return 34; case SDLK_END: return 35; case SDLK_HOME: return 36; case SDLK_INSERT: return 45; case SDLK_DELETE: return 46; case SDLK_LSHIFT: case SDLK_RSHIFT: return 16; case SDLK_LCTRL: case SDLK_RCTRL: return 17; case SDLK_LALT: case SDLK_RALT: return 18; case SDLK_PAUSE: return 19; case SDLK_KP_PLUS: return 107; case SDLK_KP_MINUS: return 109; } return 0; }
static void key(int v, bool down, SDL_Scancode sc) { if (!v) return; bool was = keys[v]; keys[v] = down; put(focus ? focus : active, down ? 0x100 : 0x101, v, 1 | (sc & 0xff) << 16 | (was ? 1u << 30 : 0) | (down ? 0 : 1u << 31)); if (down && (v == 13 || v == 27 || v == 8 || v == 9)) put(focus ? focus : active, 0x102, v, 1); }
void quit_now(int code) { LOG("exit %d", code); SDL_Quit(); _Exit(code); }
static void fullscreen(void) { SDL_SetWindowFullscreen(sw, SDL_GetWindowFlags(sw) & SDL_WINDOW_FULLSCREEN_DESKTOP ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP); screen_dirty = true; }
// ---- scripted runs: ROBY_TEST="3000 click 330 77;5000 shot out.bmp;9000 quit"
static char *script; static uint32_t t0;
void test_init(void) { char *s = getenv("ROBY_TEST"); if (s) script = strdup(s); t0 = now_ms(); }
static int fuzz; static uint32_t fuzzt;
static void script_step(void) {
    if (fuzz && now_ms() - fuzzt > 350) { fuzzt = now_ms(); mx = rand() % SW; my = rand() % (rand() % 6 ? 400 : 474); if (my > 400 && mx > 560) mx = 300; mouse(0x200); int right = rand() % 9 == 0; mbuttons |= right ? 2 : 1; mouse(right ? 0x204 : 0x201); mbuttons = 0; mouse(right ? 0x205 : 0x202); }
    while (script && *script) { int t, x = 0, y = 0; char cmd[32], arg[512] = ""; char *e = strchr(script, ';'); if (sscanf(script, "%d %31[^ ;] %511[^;]", &t, cmd, arg) < 2) { script = 0; return; } if ((int)(now_ms() - t0) < t) return; sscanf(arg, "%d %d", &x, &y); LOG("test: %d %s %s", t, cmd, arg);
        if (!strcmp(cmd, "mini")) { script = e ? e + 1 : 0; uint32_t d = import_addr("SetCurrentDirectoryA"), root; gstrdup("C:\\", &root); guest_call(me, d, 1, root); M32(0x473630) = 1; M32(0x473b64) = 0; uint32_t r = guest_call(me, 0x423580, 6, x, M32(0x473b60), M32(0x473b58), M32(0x4730f8), y, -1000); LOG("mini-game %d returned %d", x, r); M32(0x473b64) = 1; M32(0x473630) = 0; return; }
        if (!strcmp(cmd, "quit")) quit_now(0); if (!strcmp(cmd, "shot") || !strcmp(cmd, "raw")) { uint32_t *b = malloc(sizeof screen); memcpy(b, screen, sizeof screen); if (*cmd == 's') draw_cursor(b); SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(b, SW, SH, 32, SW * 4, SDL_PIXELFORMAT_RGB888); SDL_SaveBMP(s, arg); SDL_FreeSurface(s); free(b); }
        if (!strcmp(cmd, "move") || !strcmp(cmd, "click") || !strcmp(cmd, "rclick")) { mx = x; my = y; mouse(0x200); if (*cmd == 'c') { mbuttons |= 1; mouse(0x201); mbuttons &= ~1; mouse(0x202); } if (*cmd == 'r') { mbuttons |= 2; mouse(0x204); mbuttons &= ~2; mouse(0x205); } }
        if (!strcmp(cmd, "down")) { mx = x; my = y; mouse(0x200); mbuttons |= 1; mouse(0x201); } if (!strcmp(cmd, "up")) { mx = x; my = y; mouse(0x200); mbuttons &= ~1; mouse(0x202); }
        extern void real_mouse(double, double, int), real_key(int, int), real_info(void); if (!strcmp(cmd, "rmove") || !strcmp(cmd, "rpress")) real_mouse((x + .5) / SW, (y + .5) / SH, cmd[1] == 'p'); if (!strcmp(cmd, "size")) SDL_SetWindowSize(sw, x, y); if (!strcmp(cmd, "rkey")) real_key(x, y); if (!strcmp(cmd, "info")) { real_info(); uint32_t v = M32(0x473264); fprintf(stderr, "game mouse %d,%d", mx, my); if (v) fprintf(stderr, " scene %d of %d speed %d at %u ms", M32(v + 0x50), M32(v + 0x48) - 640, M32(0x46d90c), now_ms() - t0); fputc('\n', stderr); } if (!strcmp(cmd, "fuzz")) { fuzz = x; srand(x); } if (!strcmp(cmd, "key")) { key(x, true, 0); key(x, false, 0); } if (!strcmp(cmd, "text")) for (char *p = arg; *p; p++) put(focus ? focus : active, 0x102, (uint8_t)*p, 1); if (!strcmp(cmd, "log")) verbose = x; script = e ? e + 1 : 0; }
}
void pump(void) {
    if (!is_main()) return; script_step(); static uint32_t lt; uint32_t t = now_ms(); if (t - lt < 2) return; lt = t; SDL_Event e; float fx, fy; bool test = getenv("ROBY_TEST") && !getenv("ROBY_REAL");
    while (SDL_PollEvent(&e)) { if (intro && (e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP || e.type == SDL_TEXTINPUT || (e.type == SDL_KEYDOWN && !(e.key.keysym.mod & (KMOD_GUI | KMOD_ALT))))) continue; // a click on the title must not press a menu button
        if (getenv("ROBY_REAL") && (e.type == SDL_MOUSEMOTION || e.type == SDL_MOUSEBUTTONDOWN || e.type == SDL_MOUSEBUTTONUP || e.type == SDL_KEYDOWN)) LOG("event %x at %d,%d key %x", e.type, e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x, e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y, e.type == SDL_KEYDOWN ? e.key.keysym.sym : 0); switch (e.type) {
        case SDL_QUIT: quit_now(0); break;
        case SDL_WINDOWEVENT: screen_dirty = true; if (e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) for (int i = 0; i < 256; i++) if (keys[i]) key(i, false, 0); break;
        case SDL_MOUSEMOTION: case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP: { if (test) break; fx = e.type == SDL_MOUSEMOTION ? e.motion.x : e.button.x; fy = e.type == SDL_MOUSEMOTION ? e.motion.y : e.button.y; { float ox, oy, s = fit(&ox, &oy); fx = (fx - ox) / s; fy = (fy - oy) / s; } mx = SDL_clamp((int)fx, 0, SW - 1); my = SDL_clamp((int)fy, 0, SH - 1); screen_dirty = true; if (e.type == SDL_MOUSEMOTION) mouse(0x200); else { int b = e.button.button, f = b == 1 ? 1 : b == 3 ? 2 : b == 2 ? 16 : 0; bool d = e.type == SDL_MOUSEBUTTONDOWN; if (b == 1 && d && SDL_GetModState() & KMOD_CTRL) b = 3, f = 2; if (b == 1 && !d && !(mbuttons & 1) && mbuttons & 2) b = 3, f = 2; if (!f) break; if (d) mbuttons |= f; else mbuttons &= ~f; mouse((b == 1 ? 0x201 : b == 3 ? 0x204 : 0x207) + !d); } break; }
        case SDL_KEYDOWN: case SDL_KEYUP: { bool d = e.type == SDL_KEYDOWN; SDL_Keycode k = e.key.keysym.sym; int m = e.key.keysym.mod; if (d && ((k == SDLK_RETURN && m & KMOD_ALT) || (k == SDLK_f && m & KMOD_GUI))) { if (!e.key.repeat) fullscreen(); break; } if (m & KMOD_GUI) break; key(vk(k), d, e.key.keysym.scancode); break; }
        case SDL_TEXTINPUT: { extern uint8_t from_uni(uint32_t); const uint8_t *p = (uint8_t *)e.text.text; while (*p) { uint32_t u = *p++; if (u >= 0xe0) u = (u & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63), p += 2; else if (u >= 0xc0) u = (u & 31) << 6 | (*p++ & 63); put(focus ? focus : active, 0x102, from_uni(u), 1); } break; }
    } }
}
static bool get(CPU *c, uint32_t p, uint32_t h, uint32_t lo, uint32_t hi, bool rm) {
    pump(); if (!lo && !hi) hi = 0xffffffff;
    for (int i = qh; i != qt; i = (i + 1) % 512) { Msg m = q[i]; if (m.m < lo || m.m > hi || (h && m.h != h)) continue; if (m.h && !win(m.h)) { for (int j = i; (j + 1) % 512 != qt; j = (j + 1) % 512) q[j] = q[(j + 1) % 512]; qt = (qt + 511) % 512; i = (i + 511) % 512; continue; }
        if (rm) { for (int j = i; (j + 1) % 512 != qt; j = (j + 1) % 512) q[j] = q[(j + 1) % 512]; qt = (qt + 511) % 512; if (m.m == 0x200) send(c, m.h, 0x20, m.h, 0x02000001); } lastm = m; M32(p) = m.h; M32(p + 4) = m.m; M32(p + 8) = m.wp; M32(p + 12) = m.lp; M32(p + 16) = m.t; M32(p + 20) = m.x; M32(p + 24) = m.y; return true; }
    if (quitting && qh == qt) { M32(p) = 0; M32(p + 4) = 0x12; M32(p + 8) = quitcode; M32(p + 12) = 0; if (rm) quitting = false; return true; }
    if (lo <= 0xf && hi >= 0xf) for (int i = 0; i < NW; i++) if (wins[i].used && wins[i].dirty && wins[i].visible && (!h || h == H(&wins[i]))) { M32(p) = H(&wins[i]); M32(p + 4) = 0xf; M32(p + 8) = M32(p + 12) = 0; M32(p + 16) = now_ms(); M32(p + 20) = mx; M32(p + 24) = my; return true; }
    return false;
}
API(PeekMessageA, 5) { if (get(c, a[0], a[1], a[2], a[3], a[4] & 1)) return 1; present(false); nap(100); return 0; }
API(GetMessageA, 4) { while (!get(c, a[0], a[1], a[2], a[3], true)) { present(false); nap(1000); } return M32(a[0] + 4) != 0x12; }
API(WaitMessage, 0) { while (qh == qt && !quitting) { pump(); present(false); nap(1000); } return 1; } STUB(TranslateMessage, 1, 1)
API(DispatchMessageA, 1) { return send(c, M32(a[0]), M32(a[0] + 4), M32(a[0] + 8), M32(a[0] + 12)); } API(GetMessagePos, 0) { return lastm.y << 16 | (lastm.x & 0xffff); } API(GetMessageTime, 0) { return lastm.t; }
API(GetKeyState, 1) { switch (a[0] & 255) { case 1: return mbuttons & 1 ? 0xffff8000 : 0; case 2: return mbuttons & 2 ? 0xffff8000 : 0; } return keys[a[0] & 255] ? 0xffff8000 : 0; } API(GetAsyncKeyState, 1) { pump(); return h_GetKeyState(c, a); }
// ---- presentation
// Start: the game draws the publisher's logo, then the title. Both are combined into one picture, which stays for INTRO_MS or until loading ends.
#define INTRO_MS 1000
void intro_begin(void) { intro = 1; }
void intro_end(void) { intro = 0; screen_dirty = true; }
int intro_picture(int i) { // picture i is complete on the screen; 1: the intro is ready
    static uint32_t logo[SW * SH]; if (!i) { memcpy(logo, screen, sizeof logo); return 0; }
    for (int y = 0; y < SH / 2 && y + 295 < SH; y++) for (int x = 0; x < SW / 2; x++) { // logo at half size, centred below the title
        uint32_t *o = &screen[(y + 295) * SW + x + SW / 4], *p = &logo[y * 2 * SW + x * 2], v = 0;
        for (int s = 0; s < 24; s += 8) { uint32_t l = ((p[0] >> s & 255) + (p[1] >> s & 255) + (p[SW] >> s & 255) + (p[SW + 1] >> s & 255)) / 4, t = *o >> s & 255; v |= (l > t ? l : t) << s; }
        *o = v; }
    intro = 2; screen_dirty = true; present(true); intro_t = now_ms(); return 1;
}
void intro_hold(void) { if (intro != 2 || !is_main()) return; while (now_ms() - intro_t < INTRO_MS) { present(false); nap(1000); } intro = 0; }
// The menu (with its load and save pages) is shown in high resolution, see menu.m. Its last picture stays until the game draws another one, and until then it counts as the menu.
static int menu; static uint32_t menu_last[SW * SH]; // 1: open; 2: closed, last picture still shown
void menu_begin(void) { menu_scene(screen); menu = 1; LOG("menu open"); }
void menu_end(void) { menu = 2; memcpy(menu_last, screen, sizeof screen); LOG("menu closed"); }
static bool menu_shown(void) { if (menu == 2 && memcmp(menu_last, screen, sizeof screen)) menu = 0; return menu; }
void ui_init(void) {
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1"); SDL_SetHint(SDL_HINT_MAC_CTRL_CLICK_EMULATE_RIGHT_CLICK, "0"); if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) fatal("SDL: %s", SDL_GetError());
    SDL_Rect r = {0, 0, 1280, 960}; SDL_GetDisplayUsableBounds(0, &r); int k = 2; if (r.w < 1280 || r.h < 990) k = 1; int w = SW * k, h = SH * k; if (k == 1 && r.h > 780) w = 960, h = 720;
    sw = SDL_CreateWindow("Nový Robinson", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, w, h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_METAL); SDL_MetalView mv = sw ? SDL_Metal_CreateView(sw) : 0; if (!mv) fatal("SDL: %s", SDL_GetError());
    SDL_SetWindowMinimumSize(sw, SW, SH); view_init(SDL_Metal_GetLayer(mv)); SDL_ShowCursor(SDL_DISABLE); SDL_StartTextInput(); if (getenv("ROBY_FULLSCREEN")) fullscreen();
}
void present(bool force) { // at most 60 times a second; view.m draws it
    static uint32_t last; if (!is_main()) return; script_step(); uint32_t t = now_ms(); if (t - last < 16 && !force) return; static uint32_t lp; if (t - lp > 100) { lp = t; pump(); } if (!screen_dirty || intro == 1) return; last = t; screen_dirty = false;
    static uint32_t b[SW * SH]; memcpy(b, screen, sizeof b); static Pointer q; bool m = menu_shown() && menu_ready(); if (m) pointer(&q); else draw_cursor(b); view_show(b, m ? &q : 0);
}
