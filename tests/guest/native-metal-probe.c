// SPDX-License-Identifier: GPL-3.0-or-later
// SDK-independent Metal integration probe. Types/selectors follow the public
// Metal and Objective-C runtime APIs. Shader inputs are reims-vgpu's own tests.
typedef unsigned long usize;
typedef unsigned int u32;
typedef void *Id;
typedef void *Sel;
typedef struct { usize width, height, depth; } Size;
typedef struct { usize x, y, z; } Origin;
typedef struct { double r, g, b, a; } Color;
// IOSurface public C API, as used by metalsurf.m.
extern Id const kIOSurfaceWidth, kIOSurfaceHeight, kIOSurfaceBytesPerElement, kIOSurfacePixelFormat;
extern Id IOSurfaceCreate(Id);
extern int IOSurfaceLock(Id, u32, u32 *);
extern int IOSurfaceUnlock(Id, u32, u32 *);
extern void *IOSurfaceGetBaseAddress(Id);
extern usize IOSurfaceGetBytesPerRow(Id);
extern Id MTLCreateSystemDefaultDevice(void);
extern void objc_msgSend(void);
extern Sel sel_registerName(const char *);
extern Id objc_getClass(const char *);
extern void *objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(void *);
extern int printf(const char *, ...);
extern int open(const char *, int, ...);
extern long read(int, void *, usize);
extern long lseek(int, long, int);
extern int close(int);
extern void *malloc(usize);
extern void free(void *);
extern void *memset(void *, int, usize);
extern Id dispatch_data_create(const void *, usize, Id, Id);

#define M0(t,o,s) ((t (*)(Id,Sel))objc_msgSend)((o),sel_registerName(s))
#define M1(t,o,s,t1,a) ((t (*)(Id,Sel,t1))objc_msgSend)((o),sel_registerName(s),(a))
#define M2(t,o,s,t1,a,t2,b) ((t (*)(Id,Sel,t1,t2))objc_msgSend)((o),sel_registerName(s),(a),(b))
#define M3(t,o,s,t1,a,t2,b,t3,c) ((t (*)(Id,Sel,t1,t2,t3))objc_msgSend)((o),sel_registerName(s),(a),(b),(c))

static int fail(const char *where, Id error) {
    Id description = M0(Id, error, "localizedDescription");
    const char *text = M0(const char *, description, "UTF8String");
    printf("native-metal: FAIL %s: %s\n", where, text ? text : "no error detail");
    return 1;
}

static Id string(const char *s) {
    return M1(Id, objc_getClass("NSString"), "stringWithUTF8String:", const char *, s);
}

static int equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int copy_buffer(Id queue, Id from, Id to) {
    Id command = M0(Id, queue, "commandBuffer");
    Id encoder = M0(Id, command, "blitCommandEncoder");
    ((void (*)(Id,Sel,Id,usize,Id,usize,usize))objc_msgSend)(encoder,
        sel_registerName("copyFromBuffer:sourceOffset:toBuffer:destinationOffset:size:"),
        from, 0, to, 0, 256);
    M0(void, encoder, "endEncoding");
    M0(void, command, "commit");
    M0(void, command, "waitUntilCompleted");
    return M0(usize, command, "status") == 4 ? 0 : fail("buffer copy", M0(Id, command, "error"));
}

static Id library(Id device, const char *path) {
    int fd = open(path, 0);
    if (fd < 0) return 0;
    long length = lseek(fd, 0, 2);
    lseek(fd, 0, 0);
    if (length <= 0 || length > 1048576) { close(fd); return 0; }
    void *bytes = malloc((usize)length);
    long at = 0;
    while (at < length) {
        long n = read(fd, (char *)bytes + at, (usize)(length - at));
        if (n <= 0) break;
        at += n;
    }
    close(fd);
    if (at != length) { free(bytes); return 0; }
    Id data = dispatch_data_create(bytes, (usize)length, 0, 0);
    free(bytes);
    Id error = 0;
    Id result = M2(Id, device, "newLibraryWithData:error:", Id, data, Id *, &error);
    if (!result) fail("library", error);
    return result;
}

static int run(int argc, char **argv) {
    int private_address = argc == 4 && equal(argv[3], "private-address");
    int render_only = argc == 4 && equal(argv[3], "render-only");
    int surface_test = argc == 4 && equal(argv[3], "surface");
    if (argc != 3 && !surface_test && !private_address && !render_only) {
        printf("usage: native-metal-probe reach.metallib vertex_ids.metallib [render-only|private-address|surface]\n"); return 2;
    }
    Id device = MTLCreateSystemDefaultDevice();
    if (!device) return fail("device", 0);
    printf("native-metal: device %s\n", M0(const char *, M0(Id, device, "name"), "UTF8String"));
    Id queue = M0(Id, device, "newCommandQueue");
    if (!queue) return fail("queue", 0);
    Id source = M2(Id, device, "newBufferWithLength:options:", usize, 256, usize,
        private_address ? 2u << 4 : 0); // MTLResourceStorageModePrivate
    Id addresses = M2(Id, device, "newBufferWithLength:options:", usize, 256, usize, 0);
    Id words = M2(Id, device, "newBufferWithLength:options:", usize, 256, usize, 0);
    if (!source || !addresses || !words) return fail("buffers", 0);
    Id staging = private_address ? M2(Id, device, "newBufferWithLength:options:", usize, 256, usize, 0) : source;
    if (!staging) return fail("staging buffer", 0);
    u32 *src = M0(u32 *, staging, "contents");
    u32 *out = M0(u32 *, words, "contents");
    src[0] = 0x12345678; src[1] = 0;
    if (private_address && copy_buffer(queue, staging, source)) return 1;
    out[0] = 0; out[1] = 0x5a6b7c8d;
    usize *address = M0(usize *, addresses, "contents");
    address[0] = M0(usize, source, "gpuAddress");
    printf("native-metal: %s source address 0x%lx\n", private_address ? "Private" : "Shared", address[0]);
    Id lib = library(device, argv[1]);
    if (!lib) return 1;
    Id function = M1(Id, lib, "newFunctionWithName:", Id, string("reach"));
    Id error = 0;
    Id pipeline = M2(Id, device, "newComputePipelineStateWithFunction:error:", Id, function, Id *, &error);
    if (!pipeline) return fail("compute pipeline", error);
    Id command;
    Id encoder;
    if (!render_only) {
    command = M0(Id, queue, "commandBuffer");
    encoder = M0(Id, command, "computeCommandEncoder");
    M1(void, encoder, "setComputePipelineState:", Id, pipeline);
    M3(void, encoder, "setBuffer:offset:atIndex:", Id, addresses, usize, 0, usize, 0);
    M3(void, encoder, "setBuffer:offset:atIndex:", Id, words, usize, 0, usize, 1);
    M2(void, encoder, "useResource:usage:", Id, source, usize, 3);
    Size one = {1, 1, 1};
    M2(void, encoder, "dispatchThreads:threadsPerThreadgroup:", Size, one, Size, one);
    M0(void, encoder, "endEncoding");
    M0(void, command, "commit");
    M0(void, command, "waitUntilCompleted");
    if (M0(usize, command, "status") != 4) return fail("compute completion", M0(Id, command, "error"));
    if (private_address && copy_buffer(queue, source, staging)) return 1;
    if (out[0] != 0x12345678 || src[1] != 0x5a6b7c8d) {
        printf("native-metal: FAIL compute readback %08x %08x\n", out[0], src[1]); return 1;
    }
    printf("native-metal: compute address read/write PASS\n");
    }

    lib = library(device, argv[2]);
    if (!lib) return 1;
    Id vertex = M1(Id, lib, "newFunctionWithName:", Id, string("ids_vertex"));
    Id fragment = M1(Id, lib, "newFunctionWithName:", Id, string("plain_fragment"));
    Id pd = M0(Id, objc_getClass("MTLRenderPipelineDescriptor"), "new");
    M1(void, pd, "setVertexFunction:", Id, vertex);
    M1(void, pd, "setFragmentFunction:", Id, fragment);
    Id attachment = M1(Id, M0(Id, pd, "colorAttachments"), "objectAtIndexedSubscript:", usize, 0);
    M1(void, attachment, "setPixelFormat:", usize, 80); // MTLPixelFormatBGRA8Unorm
    pipeline = M2(Id, device, "newRenderPipelineStateWithDescriptor:error:", Id, pd, Id *, &error);
    if (!pipeline) return fail("render pipeline", error);
    Id td = ((Id (*)(Id, Sel, usize, usize, usize, unsigned char))objc_msgSend)(
        objc_getClass("MTLTextureDescriptor"), sel_registerName("texture2DDescriptorWithPixelFormat:width:height:mipmapped:"), 80, 64, 64, 0);
    Id surface = 0;
    if (surface_test) {
        Id keys[] = {kIOSurfaceWidth, kIOSurfaceHeight, kIOSurfaceBytesPerElement, kIOSurfacePixelFormat};
        u32 values[] = {64, 64, 4, 0x42475241};
        Id props = M0(Id, objc_getClass("NSMutableDictionary"), "new");
        for (int i = 0; i < 4; ++i) {
            Id n = M1(Id, objc_getClass("NSNumber"), "numberWithUnsignedInt:", u32, values[i]);
            M2(void, props, "setObject:forKey:", Id, n, Id, keys[i]);
        }
        surface = IOSurfaceCreate(props);
        if (!surface || IOSurfaceGetBytesPerRow(surface) < 256) return fail("IOSurface", 0);
    }
    M1(void, td, "setStorageMode:", usize, surface ? 0 : 2);
    M1(void, td, "setUsage:", usize, 5); // ShaderRead | RenderTarget
    Id texture = surface ? M3(Id, device, "newTextureWithDescriptor:iosurface:plane:", Id, td, Id, surface, usize, 0)
                         : M1(Id, device, "newTextureWithDescriptor:", Id, td);
    Id pixels = M2(Id, device, "newBufferWithLength:options:", usize, 64 * 64 * 4, usize, 0);
    if (!texture || !pixels) return fail("render resources", 0);
    float corners[12] = {-1,-1,0,1, 1,-1,0,1, -1,1,0,1};
    Id positions = M3(Id, device, "newBufferWithBytes:length:options:", const void *, corners, usize, sizeof(corners), usize, 0);
    Id pass = M0(Id, objc_getClass("MTLRenderPassDescriptor"), "renderPassDescriptor");
    attachment = M1(Id, M0(Id, pass, "colorAttachments"), "objectAtIndexedSubscript:", usize, 0);
    M1(void, attachment, "setTexture:", Id, texture);
    M1(void, attachment, "setLoadAction:", usize, 2);
    M1(void, attachment, "setStoreAction:", usize, 1);
    Color blue = {0,0,1,1};
    M1(void, attachment, "setClearColor:", Color, blue);
    command = M0(Id, queue, "commandBuffer");
    encoder = M1(Id, command, "renderCommandEncoderWithDescriptor:", Id, pass);
    M1(void, encoder, "setRenderPipelineState:", Id, pipeline);
    M3(void, encoder, "setVertexBuffer:offset:atIndex:", Id, positions, usize, 0, usize, 0);
    M3(void, encoder, "drawPrimitives:vertexStart:vertexCount:", usize, 3, usize, 0, usize, 3);
    M0(void, encoder, "endEncoding");
    encoder = M0(Id, command, "blitCommandEncoder");
    Origin zero = {0,0,0}; Size size = {64,64,1};
    ((void (*)(Id,Sel,Id,usize,usize,Origin,Size,Id,usize,usize,usize))objc_msgSend)(encoder,
        sel_registerName("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
        texture,0,0,zero,size,pixels,0,64*4,64*64*4);
    M0(void, encoder, "endEncoding");
    M0(void, command, "commit");
    M0(void, command, "waitUntilCompleted");
    if (M0(usize, command, "status") != 4) return fail("render completion", M0(Id, command, "error"));
    unsigned char *image = M0(unsigned char *, pixels, "contents");
    u32 wrong = 0, checked = 0;
    for (u32 y=0; y<64; ++y) for (u32 x=0; x<64; ++x) {
        if ((int)x-(int)y >= -2 && (int)x-(int)y <= 2) continue;
        unsigned char *p = image + (y*64+x)*4;
        int inside = x < y;
        if (p[0] != 255 || p[1] != (inside ? 255 : 0) || p[2] != (inside ? 255 : 0) || p[3] != 255) ++wrong;
        ++checked;
    }
    printf("native-metal: triangle %u pixels checked, %u wrong\n", checked, wrong);
    if (surface) {
        if (IOSurfaceLock(surface, 0, 0)) return fail("surface lock", 0);
        unsigned char *base = IOSurfaceGetBaseAddress(surface);
        usize stride = IOSurfaceGetBytesPerRow(surface);
        u32 mismatch = 0;
        for (usize y = 0; y < 64; ++y) for (usize x = 0; x < 256; ++x) {
            mismatch += base[y*stride+x] != image[y*256+x];
            base[y*stride+x] = (unsigned char)(y*17+x);
        }
        if (IOSurfaceUnlock(surface, 0, 0)) return fail("surface unlock", 0);
        printf("native-metal: IOSurface GPU to CPU %u wrong bytes\n", mismatch);
        wrong += mismatch;
        command = M0(Id, queue, "commandBuffer");
        encoder = M0(Id, command, "blitCommandEncoder");
        ((void (*)(Id,Sel,Id,usize,usize,Origin,Size,Id,usize,usize,usize))objc_msgSend)(encoder,
            sel_registerName("copyFromTexture:sourceSlice:sourceLevel:sourceOrigin:sourceSize:toBuffer:destinationOffset:destinationBytesPerRow:destinationBytesPerImage:"),
            texture,0,0,zero,size,pixels,0,64*4,64*64*4);
        M0(void, encoder, "endEncoding");
        M0(void, command, "commit");
        M0(void, command, "waitUntilCompleted");
        if (M0(usize, command, "status") != 4) return fail("surface read", M0(Id, command, "error"));
        mismatch = 0;
        for (usize y = 0; y < 64; ++y) for (usize x = 0; x < 256; ++x)
            mismatch += image[y*256+x] != (unsigned char)(y*17+x);
        printf("native-metal: IOSurface CPU to GPU %u wrong bytes\n", mismatch);
        wrong += mismatch;
    }
    return wrong ? 1 : 0;
}

int main(int argc, char **argv) {
    void *pool = objc_autoreleasePoolPush();
    int result = run(argc, argv);
    objc_autoreleasePoolPop(pool);
    return result;
}
