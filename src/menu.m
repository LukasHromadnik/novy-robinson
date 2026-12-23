// The menu in high resolution. The game draws it at 640x480 in 256 dithered colours; menu/ (made by tools/enlarge.py) holds the same pages enlarged by a neural network.
// Where the game's picture equals a known page, the enlarged page is shown. The knobs are pictures of their own. The picture of a saved game is the screenshot at the end of its .ngb file; without one the original pixels are shown.
#define send socket_send // the game has a function of this name
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>
#undef send
#include "ui.h"
#include <SDL.h>
#include <pthread.h>
#include <unistd.h>
#include <sys/stat.h>
#define PAGES 8
#define LOADPAGE 3
#define SAVEPAGE 5
#define LITPAGE 7 // empty places as they look when chosen
#define TILE 16
#define BW (SW * BIG)
#define BH (SH * BIG)
#define TW 128 // picture of a saved game
#define TH 96
#define NGB (16 + TW * TH) // .ngb file: header (place in the menu), the original picture, then a PNG of the scene, which the game ignores
#define SCENE 400 // height of the scene; below it is the bar
static uint32_t *page, *big[PAGES], *canvas; static struct { int w, h, y[3]; } knob; static uint32_t *knob_px, *knob_big; static _Atomic int ready;
static uint32_t scene[SW * SCENE], *shot[12]; static uint64_t shot_no[12]; static double shot_light[12]; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static NSString *dir;
static NSString *folder(void) { char *b = SDL_GetBasePath(); NSString *s = [NSString stringWithUTF8String:b]; SDL_free(b); for (NSString *p in @[@"menu", @"../menu"]) { NSString *f = [s stringByAppendingPathComponent:p]; if ([NSFileManager.defaultManager fileExistsAtPath:[f stringByAppendingPathComponent:@"pages.bin"]]) return f; } return nil; }
static bool setup(NSString *f) {
    NSData *d = [NSData dataWithContentsOfFile:[f stringByAppendingPathComponent:@"pages.bin"]], *k = [NSData dataWithContentsOfFile:[f stringByAppendingPathComponent:@"knob.bin"]]; if (d.length != PAGES * SW * SH * 4 || k.length < sizeof knob) return false;
    memcpy(&knob, k.bytes, sizeof knob); size_t n = knob.w * knob.h * 4; if (k.length != sizeof knob + n * (1 + BIG * BIG)) return false; page = malloc(d.length); memcpy(page, d.bytes, d.length); knob_px = malloc(n); memcpy(knob_px, (char *)k.bytes + sizeof knob, n); knob_big = malloc(n * BIG * BIG); memcpy(knob_big, (char *)k.bytes + sizeof knob + n, n * BIG * BIG);
    CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); __block bool ok = true;
    dispatch_apply(PAGES, dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t i) { @autoreleasepool {
        CGImageSourceRef s = CGImageSourceCreateWithURL((__bridge CFURLRef)[NSURL fileURLWithPath:[f stringByAppendingPathComponent:[NSString stringWithFormat:@"page%zu.jpg", i]]], NULL); CGImageRef m = s ? CGImageSourceCreateImageAtIndex(s, 0, NULL) : NULL; big[i] = malloc(BW * BH * 4);
        if (m && CGImageGetWidth(m) == BW && CGImageGetHeight(m) == BH) { CGContextRef c = CGBitmapContextCreate(big[i], BW, BH, 8, BW * 4, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little); CGContextDrawImage(c, CGRectMake(0, 0, BW, BH), m); CGContextRelease(c); } else ok = false;
        if (m) CGImageRelease(m); if (s) CFRelease(s); } });
    CGColorSpaceRelease(cs); canvas = calloc(BW * BH, 4); return ok;
}
void menu_init(void) {
    NSString *f = dir = [folder() retain]; if (!f) { LOG("no high-resolution menu"); return; }
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ @autoreleasepool { if (!setup(f)) { LOG("high-resolution menu is damaged"); return; } ready = 1; extern bool screen_dirty; screen_dirty = true; } });
}
bool menu_ready(void) { return ready; }
// ---- pictures of saved games
static void shot_set(int i, NSData *png) { // no picture: the original one is shown
    uint32_t *o = NULL; CGImageSourceRef s = png ? CGImageSourceCreateWithData((__bridge CFDataRef)png, NULL) : NULL; CGImageRef m = s ? CGImageSourceCreateImageAtIndex(s, 0, NULL) : NULL;
    if (m) { CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); o = calloc(TW * TH * BIG * BIG, 4); CGContextRef c = CGBitmapContextCreate(o, TW * BIG, TH * BIG, 8, TW * BIG * 4, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little); CGContextSetInterpolationQuality(c, kCGInterpolationHigh); CGContextDrawImage(c, CGRectMake(0, 0, TW * BIG, TH * BIG), m); CGContextRelease(c); CGColorSpaceRelease(cs); CGImageRelease(m); } if (s) CFRelease(s);
    double l = 0; for (int k = 0; o && k < TW * TH * BIG * BIG; k++) l += (o[k] & 255) + (o[k] >> 8 & 255) + (o[k] >> 16 & 255);
    static uint64_t no; pthread_mutex_lock(&mu); shot_light[i] = l / (TW * TH * BIG * BIG); free(shot[i]); shot[i] = o; shot_no[i] = o ? ++no : 0; pthread_mutex_unlock(&mu);
}
void menu_shot_read(int i, int fd, bool original) { @autoreleasepool { // the game reads the picture of place i; original: one of the games delivered on the CD
    struct stat st; NSMutableData *d = nil; if (!fstat(fd, &st) && st.st_size > NGB && st.st_size < NGB + (16 << 20)) { d = [NSMutableData dataWithLength:st.st_size - NGB]; if (pread(fd, d.mutableBytes, d.length, NGB) != d.length) d = nil; }
    shot_set(i, d ? d : original && dir ? [NSData dataWithContentsOfFile:[dir stringByAppendingPathComponent:[NSString stringWithFormat:@"shot%d.png", i]]] : nil); } }
void menu_scene(const uint32_t *px) { memcpy(scene, px, sizeof scene); }
void menu_shot_write(int i, int fd) { @autoreleasepool { // the game has written the picture of place i
    struct stat st; if (fstat(fd, &st) || st.st_size != NGB) return; CGColorSpaceRef cs = CGColorSpaceCreateWithName(kCGColorSpaceSRGB); CGContextRef c = CGBitmapContextCreate(scene, SW, SCENE, 8, SW * 4, cs, kCGImageAlphaNoneSkipFirst | kCGBitmapByteOrder32Little); CGImageRef m = CGBitmapContextCreateImage(c); NSMutableData *d = [NSMutableData data];
    CGImageDestinationRef o = CGImageDestinationCreateWithData((__bridge CFMutableDataRef)d, CFSTR("public.png"), 1, NULL); CGImageDestinationAddImage(o, m, NULL); bool ok = CGImageDestinationFinalize(o); CFRelease(o); CGImageRelease(m); CGContextRelease(c); CGColorSpaceRelease(cs);
    if (ok && pwrite(fd, d.bytes, d.length, NGB) != d.length) { ftruncate(fd, NGB); ok = false; } shot_set(i, ok ? d : nil); LOG("screenshot of place %d: %d bytes", i, ok ? (int)d.length : 0); } }
// ---- composition
static bool same(const uint32_t *a, const uint32_t *b, int x, int y, int w, int h) { if (x < 0) w += x, x = 0; if (y < 0) h += y, y = 0; if (x + w > SW) w = SW - x; if (y + h > SH) h = SH - y; for (int j = y; j < y + h; j++) if (memcmp(a + j * SW + x, b + j * SW + x, w * 4)) return false; return true; }
static void copy(uint32_t *a, const uint32_t *b, int x, int y, int w, int h) { for (int j = y; j < y + h; j++) memcpy(a + j * SW + x, b + j * SW + x, w * 4); }
static bool knob_at(const uint32_t *px, int x, int y) { for (int j = 0; j < knob.h; j++) for (int i = 0; i < knob.w; i++) { uint32_t k = knob_px[j * knob.w + i]; if (k >> 24 && (px[(y + j) * SW + x + i] ^ k) & 0xffffff) return false; } return true; }
static bool framed(const uint32_t *px, const uint32_t *p, int x, int y) { return same(px, p, x - 4, y - 4, TW + 8, 4) && same(px, p, x - 4, y, 4, TH); }
void menu_picture(const uint32_t *px, void (*put)(int, int, int, int, const uint32_t *, int)) { // calls put for each part that changed since the last call
    static uint32_t low[SW * SH]; static uint64_t shown[SH / TILE][SW / TILE]; int kx[3]; struct { int x, y; uint64_t key; const uint32_t *px; int stride, light; } slot[12]; int n = 0; memcpy(low, px, sizeof low); pthread_mutex_lock(&mu);
    // take the knobs and the pictures of saved games out, so that the rest equals a known page
    for (int i = 0; i < 3; i++) { kx[i] = -1; for (int x = 205; x + knob.w < 458 && kx[i] < 0; x++) if (knob_at(px, x, knob.y[i])) { kx[i] = x; copy(low, page, x, knob.y[i], knob.w, knob.h); } }
    // the first 5 come with the game; an empty place is enlarged like the page
    for (int i = 0; i < 12; i++) { int x = 16 + i % 4 * 160, y = 50 + i / 4 * 130; const uint32_t *p = page + LOADPAGE * SW * SH; if (!(framed(px, p, x, y) || framed(px, page + SAVEPAGE * SW * SH, x, y)) || (i >= 5 && same(px, p, x, y, TW, TH))) continue;
        slot[n].x = x; slot[n].y = y; uint64_t h = 1469598103934665603ull; for (int j = 0; j < TH; j++) for (int k = 0; k < TW; k++) h = (h ^ px[(y + j) * SW + x + k]) * 1099511628211ull; slot[n].px = shot[i]; slot[n].stride = TW * BIG; slot[n].light = 256;
        // the game shows the chosen place in full light and the others at 60 %
        if (shot[i]) { double l = 0; for (int j = 0; j < TH; j++) for (int k = 0; k < TW; k++) { uint32_t v = px[(y + j) * SW + x + k]; l += (v & 255) + (v >> 8 & 255) + (v >> 16 & 255); } if (l / (TW * TH) < shot_light[i] * .8) slot[n].light = 154; }
        else if (i >= 5 && same(px, page + LITPAGE * SW * SH, x, y, TW, TH)) { slot[n].px = big[LITPAGE] + y * BIG * BW + x * BIG; slot[n].stride = BW; }
        slot[n].key = (h + shot_no[i]) * 512 + slot[n].light; copy(low, p, x, y, TW, TH); n++; }
    for (int ty = 0; ty < SH / TILE; ty++) for (int tx = 0; tx < SW / TILE; tx++) {
        int x = tx * TILE, y = ty * TILE, p = 0; while (p < PAGES && !same(low, page + p * SW * SH, x - 2, y - 2, TILE + 4, TILE + 4)) p++; uint64_t key = p + 1;
        if (p == PAGES) for (int j = 0; j < TILE; j++) for (int i = 0; i < TILE; i++) key = (key ^ low[(y + j) * SW + x + i]) * 1099511628211ull;
        for (int i = 0; i < 3; i++) if (kx[i] >= 0 && kx[i] < x + TILE && kx[i] + knob.w > x && knob.y[i] < y + TILE && knob.y[i] + knob.h > y) key = key * 31 + kx[i] + 1000 * i + 1;
        for (int i = 0; i < n; i++) if (slot[i].x < x + TILE && slot[i].x + TW > x && slot[i].y < y + TILE && slot[i].y + TH > y) key = key * 31 + slot[i].key;
        if (key == shown[ty][tx]) continue; shown[ty][tx] = key; int X = x * BIG, Y = y * BIG, T = TILE * BIG;
        for (int j = Y; j < Y + T; j++) { uint32_t *o = canvas + j * BW; if (p < PAGES) memcpy(o + X, big[p] + j * BW + X, T * 4); else for (int i = X; i < X + T; i++) o[i] = low[j / BIG * SW + i / BIG]; }
        for (int q = 0; q < 3; q++) if (kx[q] >= 0) for (int j = SDL_max(Y, knob.y[q] * BIG); j < SDL_min(Y + T, (knob.y[q] + knob.h) * BIG); j++) for (int i = SDL_max(X, kx[q] * BIG); i < SDL_min(X + T, (kx[q] + knob.w) * BIG); i++) {
            uint32_t s = knob_big[(j - knob.y[q] * BIG) * knob.w * BIG + i - kx[q] * BIG], a = 255 - (s >> 24), *d = &canvas[j * BW + i], v = 0; for (int k = 0; k < 24; k += 8) { uint32_t c = (s >> k & 255) + ((*d >> k & 255) * a + 127) / 255; v |= (c > 255 ? 255 : c) << k; } *d = v; }
        for (int q = 0; q < n; q++) for (int j = SDL_max(Y, slot[q].y * BIG); j < SDL_min(Y + T, (slot[q].y + TH) * BIG); j++) for (int i = SDL_max(X, slot[q].x * BIG); i < SDL_min(X + T, (slot[q].x + TW) * BIG); i++) { if (!slot[q].px) { canvas[j * BW + i] = px[j / BIG * SW + i / BIG]; continue; } uint32_t v = slot[q].px[(j - slot[q].y * BIG) * slot[q].stride + i - slot[q].x * BIG], l = slot[q].light; canvas[j * BW + i] = ((v & 0xff00ff) * l >> 8 & 0xff00ff) | ((v & 0xff00) * l >> 8 & 0xff00); }
        put(X, Y, T, T, canvas + Y * BW + X, BW);
    }
    pthread_mutex_unlock(&mu);
}
