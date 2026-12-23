// Shows finished pictures from a thread of its own: macOS can hold a window's next drawable back while it composes other windows, and the game must not wait for that.
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include "ui.h"
#include <pthread.h>
static CAMetalLayer *layer; static id<MTLDevice> dev; static id<MTLCommandQueue> cq; static id<MTLRenderPipelineState> pso, menu_pso, pointer_pso; static id<MTLTexture> tex[3], menu_tex;
static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t cv = PTHREAD_COND_INITIALIZER; static uint32_t next[SW * SH]; static Pointer next_pointer; static bool fresh, next_menu;
static dispatch_semaphore_t inflight; // one permit per texture, so none is overwritten while the GPU reads it
static NSString *const shader = @"#include <metal_stdlib>\nusing namespace metal; struct V { float4 p [[position]]; float2 t; };\n"
"vertex V vs(uint i [[vertex_id]]) { float2 t = float2(i & 1, i >> 1); V v; v.p = float4(t.x * 2 - 1, 1 - t.y * 2, 0, 1); v.t = t; return v; }\n"
// the same as whole-pixel enlargement k times followed by a smooth fit
"fragment float4 fs(V v [[stage_in]], texture2d<float> x [[texture(0)]], constant float &k [[buffer(0)]]) { constexpr sampler s(filter::linear, address::clamp_to_edge); float2 z = float2(x.get_width(), x.get_height()), p = v.t * z, c = fract(p) - 0.5; float r = 0.5 - 0.5 / k; float2 f = (c - clamp(c, -r, r)) * k + 0.5; return float4(x.sample(s, (floor(p) + f) / z).rgb, 1); }\n"
// the menu in high resolution, averaged over each pixel of the window
"fragment float4 fmenu(V v [[stage_in]], texture2d<float> x [[texture(0)]]) { constexpr sampler s(filter::linear, address::clamp_to_edge); float2 a = dfdx(v.t) / 4, b = dfdy(v.t) / 4; return float4((x.sample(s, v.t + a + b).rgb + x.sample(s, v.t + a - b).rgb + x.sample(s, v.t - a + b).rgb + x.sample(s, v.t - a - b).rgb) / 4, 1); }\n"
// the mouse pointer in the menu, with smooth outlines; k: enlargement
"fragment float4 fpointer(V v [[stage_in]], constant uint *x [[buffer(1)]], constant float &k [[buffer(0)]]) { float2 p = v.t * 64 - 0.5; int2 o = int2(floor(p)); float4 c = 0; float n = 0; for (int j = -1; j < 3; j++) for (int i = -1; i < 3; i++) { int2 q = o + int2(i, j); float2 d = float2(q) - p; float w = exp(-dot(d, d) * 1.6); uint u = all(q >= 0) && all(q < 64) ? x[q.y * 64 + q.x] : 0; c += w * float4(u >> 16 & 255, u >> 8 & 255, u & 255, u >> 24) / 255; n += w; }\n"
"  float e = clamp(0.5 / k, 0.08, 0.4), a = smoothstep(0.42 - e, 0.42 + e, c.a / n); float3 f = c.rgb / max(c.a, 0.001); return float4(smoothstep(0.5 - e, 0.5 + e, f) * a, a); }\n";
static void put(int x, int y, int w, int h, const uint32_t *p, int stride) { [menu_tex replaceRegion:MTLRegionMake2D(x, y, w, h) mipmapLevel:0 withBytes:p bytesPerRow:stride * 4]; }
static void draw(const uint32_t *px, const Pointer *q, int n) { // q: the menu
    dispatch_semaphore_wait(inflight, DISPATCH_TIME_FOREVER);
    id<CAMetalDrawable> d = [layer nextDrawable]; if (!d) { dispatch_semaphore_signal(inflight); pthread_mutex_lock(&mu); if (!fresh) { memcpy(next, px, sizeof next); if ((next_menu = q)) next_pointer = *q; fresh = true; } pthread_mutex_unlock(&mu); usleep(20000); return; } // window hidden: try again
    if (q) menu_picture(px, put); else [tex[n] replaceRegion:MTLRegionMake2D(0, 0, SW, SH) mipmapLevel:0 withBytes:px bytesPerRow:SW * 4];
    double w = d.texture.width, h = d.texture.height, s = MIN(w / SW, h / SH); float k = ceil(s); k = k < 1 ? 1 : k > 8 ? 8 : k;
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor]; p.colorAttachments[0].texture = d.texture; p.colorAttachments[0].loadAction = MTLLoadActionClear; p.colorAttachments[0].storeAction = MTLStoreActionStore; p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    id<MTLCommandBuffer> b = [cq commandBuffer]; id<MTLRenderCommandEncoder> e = [b renderCommandEncoderWithDescriptor:p];
    [e setRenderPipelineState:q ? menu_pso : pso]; [e setViewport:(MTLViewport){floor((w - SW * s) / 2), floor((h - SH * s) / 2), SW * s, SH * s, 0, 1}]; [e setFragmentTexture:q ? menu_tex : tex[n] atIndex:0]; [e setFragmentBytes:&k length:4 atIndex:0]; [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    if (q) { float z = s; [e setRenderPipelineState:pointer_pso]; [e setScissorRect:(MTLScissorRect){floor((w - SW * s) / 2), floor((h - SH * s) / 2), floor(SW * s), floor(SH * s)}]; [e setViewport:(MTLViewport){floor((w - SW * s) / 2) + q->x * s, floor((h - SH * s) / 2) + q->y * s, 64 * s, 64 * s, 0, 1}]; [e setFragmentBytes:&z length:4 atIndex:0]; [e setFragmentBuffer:[[dev newBufferWithBytes:q->px length:sizeof q->px options:0] autorelease] offset:0 atIndex:1]; [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4]; }
    [e endEncoding];
    [b presentDrawable:d]; [b addCompletedHandler:^(id<MTLCommandBuffer> x) { dispatch_semaphore_signal(inflight); }]; [b commit];
}
static void *loop(void *u) {
    static uint32_t px[SW * SH]; static Pointer q; pthread_setname_np("picture"); pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
    for (int n = 0;; n = (n + 1) % 3) { pthread_mutex_lock(&mu); while (!fresh) pthread_cond_wait(&cv, &mu); memcpy(px, next, sizeof px); bool m = next_menu; if (m) q = next_pointer; fresh = false; pthread_mutex_unlock(&mu); @autoreleasepool { draw(px, m ? &q : 0, n); } }
}
void view_init(void *l) {
    layer = [(__bridge CAMetalLayer *)l retain]; dev = MTLCreateSystemDefaultDevice(); if (!dev) fatal("Metal is not available"); layer.device = dev; layer.pixelFormat = MTLPixelFormatBGRA8Unorm; layer.framebufferOnly = YES; layer.opaque = YES; cq = [dev newCommandQueue]; inflight = dispatch_semaphore_create(3);
    NSError *err = nil; id<MTLLibrary> lib = [dev newLibraryWithSource:shader options:nil error:&err]; if (!lib) fatal("Metal: %s", err.localizedDescription.UTF8String);
    MTLRenderPipelineDescriptor *q = [[MTLRenderPipelineDescriptor new] autorelease]; q.vertexFunction = [[lib newFunctionWithName:@"vs"] autorelease]; q.fragmentFunction = [[lib newFunctionWithName:@"fs"] autorelease]; q.colorAttachments[0].pixelFormat = layer.pixelFormat; pso = [dev newRenderPipelineStateWithDescriptor:q error:&err]; if (!pso) fatal("Metal: %s", err.localizedDescription.UTF8String);
    q.fragmentFunction = [[lib newFunctionWithName:@"fmenu"] autorelease]; menu_pso = [dev newRenderPipelineStateWithDescriptor:q error:&err]; q.fragmentFunction = [[lib newFunctionWithName:@"fpointer"] autorelease]; q.colorAttachments[0].blendingEnabled = YES; q.colorAttachments[0].destinationRGBBlendFactor = q.colorAttachments[0].destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha; pointer_pso = [dev newRenderPipelineStateWithDescriptor:q error:&err]; if (!menu_pso || !pointer_pso) fatal("Metal: %s", err.localizedDescription.UTF8String);
    MTLTextureDescriptor *t = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:SW height:SH mipmapped:NO]; for (int i = 0; i < 3; i++) tex[i] = [dev newTextureWithDescriptor:t]; t.width = SW * BIG; t.height = SH * BIG; menu_tex = [dev newTextureWithDescriptor:t]; menu_init();
    pthread_t th; if (pthread_create(&th, 0, loop, 0)) fatal("no picture thread");
}
void view_show(const uint32_t *px, const Pointer *menu) { pthread_mutex_lock(&mu); memcpy(next, px, sizeof next); if ((next_menu = menu)) next_pointer = *menu; fresh = true; pthread_cond_signal(&cv); pthread_mutex_unlock(&mu); }
