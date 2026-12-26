/* The Metal backend of the hardware renderer (macOS). The shaders are the same
 * six as in r_gl.c, written in Metal's language and compiled at start. Frames
 * are drawn into a texture of our own, which can be copied and read back, and
 * copied to the window at the end. Built with automatic reference counting. */
#ifdef __APPLE__
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <string.h>
#include "gpu.h"

/* from platform.h and console.h, which are not read here */
void *plat_metal_layer(bool *vsync);
void con_printf(const char *fmt, ...);

#define FRAMES 3                    /* how far the CPU may run ahead */
#define ARENA_SIZE (4 << 20)        /* per frame, more are added when needed */

static const char *const SHADERS =
    "#include <metal_stdlib>\n"
    "using namespace metal;\n"
    "\n"
    "struct U {\n"
    "    float4x4 clip;\n"
    "    float4 eye, scale, offset, dir;\n"
    "    float2 size, grid;\n"
    "    float time, blend, snap, ambient, direct, color, key, fullbright;\n"
    "    int nlights, sky, mode, unused;\n"
    "    float4 lights[32];\n"
    "    float styles[68];\n"
    "};\n"
    "struct WorldVertex { packed_float3 pos; packed_float2 tex; packed_float2 light; uchar4 styles; };\n"
    "struct PoseVertex { packed_float3 pos; packed_float3 normal; };\n"
    "struct Vertex { packed_float3 pos; packed_float2 tex; };\n"
    "\n"
    "constexpr sampler tiled(address::repeat, filter::nearest, mip_filter::nearest);\n"
    "constexpr sampler clamped(address::clamp_to_edge, filter::nearest);\n"
    "constexpr sampler smooth(address::clamp_to_edge, filter::linear);\n"
    "\n"
    "struct V {\n"
    "    float4 pos [[position]];\n"
    "    float2 tex, light;\n"
    "    float4 scale;\n"
    "    float3 world;\n"
    "    float shade;\n"
    "};\n"
    "\n"
    "/* OpenGL's depth runs from -1 to 1, Metal's from 0 to 1 */\n"
    "static float4 depth01(float4 p) { p.z = (p.z + p.w) * 0.5; return p; }\n"
    "\n"
    "static float4 lookup(texture2d<float> shades, float i, float row) {\n"
    "    return shades.sample(clamped, float2((i * 255.0 + 0.5) / 256.0, (row + 0.5) / 65.0));\n"
    "}\n"
    "static float4 pal(texture2d<float> shades, float i) { return lookup(shades, i, 64.0); }\n"
    "static float4 lit(texture2d<float> shades, float i, float light) {\n"
    "    return lookup(shades, i, floor(clamp((1.0 - light) * 63.75, 0.0, 63.0)));\n"
    "}\n"
    "\n"
    "vertex V world_vs(uint id [[vertex_id]], const device WorldVertex *verts [[buffer(0)]], constant U &u [[buffer(1)]]) {\n"
    "    const device WorldVertex &a = verts[id];\n"
    "    V o = {};\n"
    "    o.tex = float2(a.tex);\n"
    "    o.light = float2(a.light);\n"
    "    o.world = float3(a.pos);\n"
    "    uchar4 s = a.styles;\n"
    "    o.scale = float4(u.styles[s.x], u.styles[s.y], u.styles[s.z], u.styles[s.w]);\n"
    "    o.pos = depth01(u.clip * float4(o.world, 1.0));\n"
    "    return o;\n"
    "}\n"
    "\n"
    "fragment float4 world_fs(V in [[stage_in]], constant U &u [[buffer(1)]], texture2d<float> tex [[texture(0)]],\n"
    "                         texture2d<float> shades [[texture(2)]], texture2d<float> lightmap [[texture(3)]]) {\n"
    "    float2 dx = dfdx(in.tex), dy = dfdy(in.tex);\n"
    "    float a = max(dot(dx, dx), 1e-12), b = max(dot(dy, dy), 1e-12);\n"
    "    float mip = max(0.5 * log2(min(a, b) / max(a, b)), -3.0) - 0.5;\n"
    "    float light = dot(lightmap.sample(smooth, in.light), in.scale) + u.fullbright;\n"
    "    for (int i = 0; i < u.nlights; i++)\n"
    "        light += max(0.0, u.lights[i].w - distance(u.lights[i].xyz, in.world)) / 255.0;\n"
    "    float index = tex.sample(tiled, in.tex, bias(mip)).r;\n"
    "    if (u.key > 0.5 && index > 254.5 / 255.0) discard_fragment();\n"
    "    return lit(shades, index, min(light, 1.0));\n"
    "}\n"
    "\n"
    "vertex V flat_vs(uint id [[vertex_id]], const device Vertex *verts [[buffer(0)]], constant U &u [[buffer(1)]]) {\n"
    "    V o = {};\n"
    "    o.tex = float2(verts[id].tex);\n"
    "    o.pos = depth01(u.clip * float4(float3(verts[id].pos), 1.0));\n"
    "    return o;\n"
    "}\n"
    "\n"
    "/* sky and liquids take the map's vertices */\n"
    "vertex V special_vs(uint id [[vertex_id]], const device WorldVertex *verts [[buffer(0)]], constant U &u [[buffer(1)]]) {\n"
    "    V o = {};\n"
    "    o.tex = float2(verts[id].tex);\n"
    "    o.world = float3(verts[id].pos);\n"
    "    o.pos = depth01(u.clip * float4(o.world, 1.0));\n"
    "    return o;\n"
    "}\n"
    "\n"
    "static float2 wrap(float2 x, float y) { return x - y * floor(x / y); }\n"
    "\n"
    "fragment float4 special_fs(V in [[stage_in]], constant U &u [[buffer(1)]], texture2d<float> tex [[texture(0)]],\n"
    "                           texture2d<float> shades [[texture(2)]]) {\n"
    "    float index;\n"
    "    if (u.sky != 0) {\n"
    "        float3 dir = in.world - u.eye.xyz;\n"
    "        dir.z *= 3.0;\n"
    "        float2 at = dir.xy * (378.0 / length(dir));\n"
    "        float2 front = wrap(at + u.time * 16.0, 128.0), back = wrap(at + u.time * 8.0, 128.0);\n"
    "        index = tex.sample(tiled, front / float2(256.0, 128.0), level(0)).r;\n"
    "        if (index < 0.5 / 255.0)\n"
    "            index = tex.sample(tiled, (back + float2(128.0, 0.0)) / float2(256.0, 128.0), level(0)).r;\n"
    "    } else {\n"
    "        float2 st = in.tex * u.size;\n"
    "        float2 wave = 8.0 + 8.0 * sin((floor(st.yx) + floor(u.time * 20.0)) * 6.2831853 / 128.0);\n"
    "        index = tex.sample(tiled, (st + wave) / u.size).r;\n"
    "    }\n"
    "    return pal(shades, index);\n"
    "}\n"
    "\n"
    "vertex V alias_vs(uint id [[vertex_id]], const device PoseVertex *to [[buffer(0)]], constant U &u [[buffer(1)]],\n"
    "                  const device PoseVertex *from [[buffer(2)]], const device packed_float2 *texels [[buffer(3)]]) {\n"
    "    float3 a = float3(to[id].pos), b = float3(from[id].pos);\n"
    "    float f = length((a - b) * u.scale.xyz) > u.snap ? 1.0 : u.blend;\n"
    "    float3 normal = mix(float3(from[id].normal), float3(to[id].normal), f);\n"
    "    V o = {};\n"
    "    o.tex = float2(texels[id]);\n"
    "    o.shade = (u.ambient + u.direct * max(0.0, -dot(normal, u.dir.xyz))) / 255.0;\n"
    "    o.pos = depth01(u.clip * float4(mix(b, a, f) * u.scale.xyz + u.offset.xyz, 1.0));\n"
    "    return o;\n"
    "}\n"
    "\n"
    "fragment float4 alias_fs(V in [[stage_in]], texture2d<float> tex [[texture(0)]], texture2d<float> shades [[texture(2)]]) {\n"
    "    return lit(shades, tex.sample(clamped, in.tex).r, min(in.shade, 1.0));\n"
    "}\n"
    "\n"
    "fragment float4 sprite_fs(V in [[stage_in]], constant U &u [[buffer(1)]], texture2d<float> tex [[texture(0)]],\n"
    "                          texture2d<float> shades [[texture(2)]]) {\n"
    "    if (u.color >= 0.0) return pal(shades, u.color);\n"
    "    float index = tex.sample(clamped, in.tex).r;\n"
    "    if (index > 254.5 / 255.0) discard_fragment();\n"
    "    return pal(shades, index);\n"
    "}\n"
    "\n"
    "fragment float4 draw_fs(V in [[stage_in]], constant U &u [[buffer(1)]], texture2d<float> tex [[texture(0)]],\n"
    "                        texture2d<float> shades [[texture(2)]]) {\n"
    "    if (u.mode == 2) return float4(0.0, 0.0, 0.0, 0.375);\n"
    "    float index = u.mode == 1 ? u.color : tex.sample(clamped, in.tex).r;\n"
    "    if (u.mode == 0 && abs(index * 255.0 - u.key) < 0.5) discard_fragment();\n"
    "    return pal(shades, index);\n"
    "}\n"
    "\n"
    "/* here the copied view has its top row first, unlike in OpenGL */\n"
    "fragment float4 warp_fs(V in [[stage_in]], constant U &u [[buffer(1)]], texture2d<float> tex [[texture(0)]]) {\n"
    "    float2 p = float2(in.tex.x, 1.0 - in.tex.y) * u.grid;\n"
    "    float2 q = p * u.grid / (u.grid + 6.0) + 3.0 + 3.0 * sin((p.yx + u.time * 20.0) * 6.2831853 / 128.0);\n"
    "    return tex.sample(smooth, q / u.grid);\n"
    "}\n";

static id<MTLDevice> device;
static id<MTLCommandQueue> queue;
static id<MTLRenderPipelineState> pipelines[GPU_PROGRAMS];
static id<MTLDepthStencilState> depth_on, depth_off;
static id<MTLTexture> target, depth, warp_tex, shade_tex[FRAMES];
static id<MTLCommandBuffer> cmd;
static id<MTLRenderCommandEncoder> enc;
static NSMutableArray<id<MTLBuffer>> *arenas[FRAMES];
static dispatch_semaphore_t free_frames;    /* never released: handlers may still signal it */
static CAMetalLayer *layer;
static int slot, arena_index;
static size_t arena_used;
static bool frame_waited;                   /* this frame has a slot still to be given back */
static int screen_w, screen_h, view_x, view_y, view_w, view_h;

/* ---- textures and buffers ------------------------------------------------- */

static id<MTLTexture> new_texture(MTLPixelFormat format, int w, int h, int levels, MTLTextureUsage usage, bool private_)
{
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                width:(NSUInteger)w
                                                                               height:(NSUInteger)h
                                                                            mipmapped:NO];
    d.mipmapLevelCount = (NSUInteger)levels;
    d.usage = usage;
    if (private_) d.storageMode = MTLStorageModePrivate;
    return [device newTextureWithDescriptor:d];
}

static gpu_tex_t mt_texture_new(int w, int h, int format, const uint8_t *const *levels, int num_levels, int sampling)
{
    @autoreleasepool {
        int texel = format == GPU_R8 ? 1 : 4, i, most = 1;
        id<MTLTexture> t;
        while ((w >> most) > 0 || (h >> most) > 0) most++;
        if (num_levels > most) num_levels = most;
        t = new_texture(format == GPU_R8 ? MTLPixelFormatR8Unorm : MTLPixelFormatRGBA8Unorm, w, h, num_levels,
                        MTLTextureUsageShaderRead, false);
        for (i = 0; i < num_levels; i++) {
            int lw = w >> i > 0 ? w >> i : 1, lh = h >> i > 0 ? h >> i : 1;
            [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)lw, (NSUInteger)lh)
                 mipmapLevel:(NSUInteger)i
                   withBytes:levels[i]
                 bytesPerRow:(NSUInteger)(lw * texel)];
        }
        return (__bridge_retained void *)t;
    }
}

/* a command buffer holds on to what it uses, so this is safe at any time */
static void mt_release(void *p)
{
    if (p) CFRelease(p);
}

static int mt_max_texture_size(void) { return 16384; }

static gpu_buf_t mt_buffer_new(const void *data, size_t size)
{
    @autoreleasepool {
        id<MTLBuffer> b = [device newBufferWithBytes:data length:size options:MTLResourceStorageModeShared];
        return (__bridge_retained void *)b;
    }
}

/* Copies data that changes every frame somewhere the GPU can read it. */
static id<MTLBuffer> scratch(const void *data, size_t size, NSUInteger *offset)
{
    NSMutableArray<id<MTLBuffer>> *arena = arenas[slot];
    size_t at = (arena_used + 255) & ~(size_t)255;
    while (arena_index < (int)arena.count && at + size > arena[(NSUInteger)arena_index].length) {
        arena_index++;
        at = 0;
    }
    if (arena_index >= (int)arena.count) {
        [arena addObject:[device newBufferWithLength:size > ARENA_SIZE ? size : ARENA_SIZE
                                             options:MTLResourceStorageModeShared]];
        at = 0;
    }
    memcpy((char *)arena[(NSUInteger)arena_index].contents + at, data, size);
    arena_used = at + size;
    *offset = at;
    return arena[(NSUInteger)arena_index];
}

/* ---- passes --------------------------------------------------------------- */

static void end_pass(void)
{
    [enc endEncoding];
    enc = nil;
}

static void begin_pass(bool clear_color, bool clear_depth)
{
    MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
    end_pass();
    p.colorAttachments[0].texture = target;
    p.colorAttachments[0].loadAction = clear_color ? MTLLoadActionClear : MTLLoadActionLoad;
    p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
    p.colorAttachments[0].storeAction = MTLStoreActionStore;
    p.depthAttachment.texture = depth;
    p.depthAttachment.loadAction = clear_depth ? MTLLoadActionClear : MTLLoadActionLoad;
    p.depthAttachment.clearDepth = 1;
    p.depthAttachment.storeAction = MTLStoreActionStore;
    enc = [cmd renderCommandEncoderWithDescriptor:p];
    [enc setFragmentTexture:shade_tex[slot] atIndex:2];
    [enc setFrontFacingWinding:MTLWindingClockwise];
}

static void set_viewport(int x, int y, int w, int h, double far_depth)
{
    MTLViewport v = { x, y, w, h, 0, far_depth };
    MTLScissorRect s = { (NSUInteger)x, (NSUInteger)y, (NSUInteger)w, (NSUInteger)h };
    [enc setViewport:v];
    [enc setScissorRect:s];
}

static void use(int program, const gpu_uniforms_t *u)
{
    [enc setRenderPipelineState:pipelines[program]];
    [enc setVertexBytes:u length:sizeof(*u) atIndex:1];
    [enc setFragmentBytes:u length:sizeof(*u) atIndex:1];
}

/* ---- drawing -------------------------------------------------------------- */

static void mt_begin_frame(int width, int height, const uint8_t *shades)
{
    @autoreleasepool {
        if (width < 1) width = 1;
        if (height < 1) height = 1;
        if (cmd) {                  /* the last frame was never shown */
            end_pass();
            [cmd commit];
            cmd = nil;
        }
        if (!frame_waited) dispatch_semaphore_wait(free_frames, DISPATCH_TIME_FOREVER);
        frame_waited = true;
        slot = (slot + 1) % FRAMES;
        arena_index = 0;
        arena_used = 0;
        if (width != screen_w || height != screen_h || !target) {
            screen_w = width;
            screen_h = height;
            target = new_texture(MTLPixelFormatBGRA8Unorm, width, height, 1,
                                 MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead, true);
            depth = new_texture(MTLPixelFormatDepth32Float, width, height, 1, MTLTextureUsageRenderTarget, true);
        }
        [shade_tex[slot] replaceRegion:MTLRegionMake2D(0, 0, 256, GPU_SHADE_ROWS)
                           mipmapLevel:0
                             withBytes:shades
                           bytesPerRow:256 * 4];
        cmd = [queue commandBuffer];
        begin_pass(true, true);
    }
}

static void mt_view_begin(int x, int y, int width, int height)
{
    @autoreleasepool {
        view_x = x < 0 ? 0 : x;
        view_y = y < 0 ? 0 : y;
        view_w = view_x + width > screen_w ? screen_w - view_x : width;
        view_h = view_y + height > screen_h ? screen_h - view_y : height;
        begin_pass(false, true);
        set_viewport(view_x, view_y, view_w, view_h, 1);
        [enc setDepthStencilState:depth_on];
    }
}

static void mt_view_state(bool cull, float far_depth)
{
    set_viewport(view_x, view_y, view_w, view_h, far_depth);
    [enc setCullMode:cull ? MTLCullModeBack : MTLCullModeNone];
}

static void mt_draw(const gpu_uniforms_t *u, int program, gpu_tex_t tex, const gpu_vert_t *verts, int count)
{
    @autoreleasepool {
        NSUInteger at;
        id<MTLBuffer> b = scratch(verts, (size_t)count * sizeof(*verts), &at);
        use(program, u);
        [enc setVertexBuffer:b offset:at atIndex:0];
        if (tex) [enc setFragmentTexture:(__bridge id<MTLTexture>)tex atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:(NSUInteger)count];
    }
}

static void mt_warp(const gpu_uniforms_t *u)
{
    static const gpu_vert_t quad[6] = {
        { { 0, 0, 0 }, { 0, 0 } }, { { 1, 0, 0 }, { 1, 0 } }, { { 1, 1, 0 }, { 1, 1 } },
        { { 0, 0, 0 }, { 0, 0 } }, { { 1, 1, 0 }, { 1, 1 } }, { { 0, 1, 0 }, { 0, 1 } },
    };
    @autoreleasepool {
        gpu_uniforms_t w = *u;
        id<MTLBlitCommandEncoder> blit;
        if (!warp_tex || (int)warp_tex.width != view_w || (int)warp_tex.height != view_h)
            warp_tex = new_texture(MTLPixelFormatBGRA8Unorm, view_w, view_h, 1, MTLTextureUsageShaderRead, true);
        end_pass();
        blit = [cmd blitCommandEncoder];
        [blit copyFromTexture:target
                  sourceSlice:0
                  sourceLevel:0
                 sourceOrigin:MTLOriginMake((NSUInteger)view_x, (NSUInteger)view_y, 0)
                   sourceSize:MTLSizeMake((NSUInteger)view_w, (NSUInteger)view_h, 1)
                    toTexture:warp_tex
             destinationSlice:0
             destinationLevel:0
            destinationOrigin:MTLOriginMake(0, 0, 0)];
        [blit endEncoding];
        begin_pass(false, false);
        set_viewport(view_x, view_y, view_w, view_h, 1);
        [enc setDepthStencilState:depth_off];
        memset(w.clip, 0, sizeof(w.clip));
        w.clip[0] = w.clip[5] = 2;
        w.clip[12] = w.clip[13] = -1;
        w.clip[10] = w.clip[15] = 1;
        mt_draw(&w, GPU_WARP, (__bridge void *)warp_tex, quad, 6);
    }
}

static void mt_overlay(void)
{
    set_viewport(0, 0, screen_w, screen_h, 1);
    [enc setDepthStencilState:depth_off];
    [enc setCullMode:MTLCullModeNone];
}

static void mt_draw_world(const gpu_uniforms_t *u, int program, gpu_tex_t tex, gpu_tex_t lightmap,
                          gpu_buf_t verts, const uint32_t *indices, int count)
{
    @autoreleasepool {
        NSUInteger at;
        id<MTLBuffer> b = scratch(indices, (size_t)count * sizeof(*indices), &at);
        use(program, u);
        [enc setVertexBuffer:(__bridge id<MTLBuffer>)verts offset:0 atIndex:0];
        [enc setFragmentTexture:(__bridge id<MTLTexture>)tex atIndex:0];
        [enc setFragmentTexture:(__bridge id<MTLTexture>)lightmap atIndex:3];
        [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle
                        indexCount:(NSUInteger)count
                         indexType:MTLIndexTypeUInt32
                       indexBuffer:b
                 indexBufferOffset:at];
    }
}

static void mt_draw_alias(const gpu_uniforms_t *u, gpu_tex_t skin, gpu_buf_t poses, size_t to, size_t from,
                          gpu_buf_t texels, int count)
{
    use(GPU_ALIAS, u);
    [enc setVertexBuffer:(__bridge id<MTLBuffer>)poses offset:to atIndex:0];
    [enc setVertexBuffer:(__bridge id<MTLBuffer>)poses offset:from atIndex:2];
    [enc setVertexBuffer:(__bridge id<MTLBuffer>)texels offset:0 atIndex:3];
    [enc setFragmentTexture:(__bridge id<MTLTexture>)skin atIndex:0];
    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:(NSUInteger)count];
}

/* ---- showing the frame ---------------------------------------------------- */

static void give_back_when_done(id<MTLCommandBuffer> buffer)
{
    if (!frame_waited) return;
    [buffer addCompletedHandler:^(id<MTLCommandBuffer> done) { dispatch_semaphore_signal(free_frames); }];
    frame_waited = false;
}

static void mt_end_frame(void)
{
    @autoreleasepool { end_pass(); }
}

static void mt_present(void)
{
    @autoreleasepool {
        bool vsync = false;
        id<CAMetalDrawable> drawable;
        if (!cmd) return;
        end_pass();
        layer = (__bridge CAMetalLayer *)plat_metal_layer(&vsync);
        layer.displaySyncEnabled = vsync;
        layer.drawableSize = CGSizeMake(screen_w, screen_h);
        drawable = [layer nextDrawable];
        if (drawable) {
            id<MTLBlitCommandEncoder> blit = [cmd blitCommandEncoder];
            NSUInteger w = drawable.texture.width, h = drawable.texture.height;
            if (w > (NSUInteger)screen_w) w = (NSUInteger)screen_w;
            if (h > (NSUInteger)screen_h) h = (NSUInteger)screen_h;
            [blit copyFromTexture:target
                      sourceSlice:0
                      sourceLevel:0
                     sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(w, h, 1)
                        toTexture:drawable.texture
                 destinationSlice:0
                 destinationLevel:0
                destinationOrigin:MTLOriginMake(0, 0, 0)];
            [blit endEncoding];
            [cmd presentDrawable:drawable];
        }
        give_back_when_done(cmd);
        [cmd commit];
        cmd = nil;
    }
}

/* between end_frame and present; the bytes of BGRA are 0xAARRGGBB as they are */
static bool mt_read_pixels(uint32_t *out, int width, int height)
{
    @autoreleasepool {
        id<MTLBuffer> copy;
        id<MTLBlitCommandEncoder> blit;
        if (!cmd || width != screen_w || height != screen_h) return false;
        end_pass();
        copy = [device newBufferWithLength:(NSUInteger)width * (NSUInteger)height * 4
                                   options:MTLResourceStorageModeShared];
        blit = [cmd blitCommandEncoder];
        [blit copyFromTexture:target
                     sourceSlice:0
                     sourceLevel:0
                    sourceOrigin:MTLOriginMake(0, 0, 0)
                      sourceSize:MTLSizeMake((NSUInteger)width, (NSUInteger)height, 1)
                        toBuffer:copy
               destinationOffset:0
          destinationBytesPerRow:(NSUInteger)width * 4
        destinationBytesPerImage:(NSUInteger)width * (NSUInteger)height * 4];
        [blit endEncoding];
        give_back_when_done(cmd);
        [cmd commit];
        [cmd waitUntilCompleted];
        memcpy(out, copy.contents, (size_t)width * (size_t)height * 4);
        cmd = [queue commandBuffer];    /* for present */
        return true;
    }
}

/* ---- life cycle ----------------------------------------------------------- */

static bool mt_init(void)
{
    static const char *const names[GPU_PROGRAMS][2] = {
        { "world_vs", "world_fs" }, { "special_vs", "special_fs" }, { "alias_vs", "alias_fs" },
        { "flat_vs", "sprite_fs" }, { "flat_vs", "draw_fs" }, { "flat_vs", "warp_fs" },
    };
    static dispatch_once_t once;
    @autoreleasepool {
        NSError *error = nil;
        bool vsync;
        id<MTLLibrary> library;
        int i;
        layer = (__bridge CAMetalLayer *)plat_metal_layer(&vsync);
        device = MTLCreateSystemDefaultDevice();
        if (!layer || !device) return false;
        layer.device = device;
        layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
        layer.framebufferOnly = NO;
        queue = [device newCommandQueue];
        library = [device newLibraryWithSource:@(SHADERS) options:nil error:&error];
        if (!library) {
            con_printf("Metal: shaders failed to compile:\n%s\n", error.localizedDescription.UTF8String);
            return false;
        }
        for (i = 0; i < GPU_PROGRAMS; i++) {
            MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
            d.vertexFunction = [library newFunctionWithName:@(names[i][0])];
            d.fragmentFunction = [library newFunctionWithName:@(names[i][1])];
            d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
            d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
            if (i == GPU_DRAW) {            /* only the darkening is see-through */
                d.colorAttachments[0].blendingEnabled = YES;
                d.colorAttachments[0].sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
                d.colorAttachments[0].destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
            }
            pipelines[i] = [device newRenderPipelineStateWithDescriptor:d error:&error];
            if (!pipelines[i]) {
                con_printf("Metal: %s\n", error.localizedDescription.UTF8String);
                return false;
            }
        }
        {
            MTLDepthStencilDescriptor *d = [MTLDepthStencilDescriptor new];
            d.depthCompareFunction = MTLCompareFunctionLessEqual;
            d.depthWriteEnabled = YES;
            depth_on = [device newDepthStencilStateWithDescriptor:d];
            d.depthCompareFunction = MTLCompareFunctionAlways;
            d.depthWriteEnabled = NO;
            depth_off = [device newDepthStencilStateWithDescriptor:d];
        }
        for (i = 0; i < FRAMES; i++) {
            shade_tex[i] = new_texture(MTLPixelFormatRGBA8Unorm, 256, GPU_SHADE_ROWS, 1, MTLTextureUsageShaderRead, false);
            arenas[i] = [NSMutableArray new];
        }
        dispatch_once(&once, ^{ free_frames = dispatch_semaphore_create(FRAMES); });
        return true;
    }
}

static void mt_shutdown(void)
{
    int i;
    @autoreleasepool {
        if (cmd) {
            end_pass();
            give_back_when_done(cmd);
            [cmd commit];
            [cmd waitUntilCompleted];
            cmd = nil;
        }
        if (frame_waited) dispatch_semaphore_signal(free_frames);
        frame_waited = false;
        for (i = 0; i < GPU_PROGRAMS; i++) pipelines[i] = nil;
        for (i = 0; i < FRAMES; i++) {
            shade_tex[i] = nil;
            arenas[i] = nil;
        }
        target = depth = warp_tex = nil;
        depth_on = depth_off = nil;
        screen_w = screen_h = 0;
        queue = nil;
        device = nil;
        layer = nil;
    }
}

const gpu_t gpu_metal = {
    mt_init, mt_shutdown, mt_texture_new, mt_release, mt_max_texture_size, mt_buffer_new, mt_release,
    mt_begin_frame, mt_view_begin, mt_view_state, mt_warp, mt_overlay, mt_draw_world, mt_draw_alias, mt_draw,
    mt_end_frame, mt_present, mt_read_pixels
};
#endif
