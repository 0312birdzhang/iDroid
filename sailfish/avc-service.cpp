// SPDX-License-Identifier: GPL-3.0-or-later
#include "../kernel/avc_protocol.h"
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <linux/memfd.h>
#include <fcntl.h>
#include <signal.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <vector>
#include <dlfcn.h>

namespace {
using namespace idroid::avc;

// AArch64 C ABI from sailfishos/droidmedia droidmedia.h and droidmediacodec.h
// (05f1439). Sailfish exports the hybris wrappers in libgstdroid-1.0.so.0.
struct Format {
    const char *mime;
    int width, height, fps, channels, rate, halFormat, flags, stride, sliceHeight;
};
struct Metadata {
    Format format;
    int color, bitrate, metadata, pitch, rows, capacity, mode;
    int profile, level, prepend;
};
struct Buffer {
    void *bytes;
    ssize_t size;
    int64_t time, decodeTime;
    bool sync, config;
};
struct Hooks {
    void (*eos)(void *);
    void (*error)(void *, int);
    int (*resize)(void *, int, int);
};
struct Output { void (*receive)(void *, Buffer *); };
struct Owner { void (*ref)(void *); void (*release)(void *); void *data; };
static_assert(offsetof(Metadata, color) == 48 && sizeof(Metadata) == 88 && sizeof(Buffer) == 40, "droidmedia ABI");

struct Media {
    bool (*init)();
    void *(*create_encoder)(Metadata *);
    void (*set_callbacks)(void *, Hooks *, void *);
    void (*set_data_callbacks)(void *, Output *, void *);
    bool (*start)(void *);
    void (*queue)(void *, Buffer *, Owner *);
    void (*stop)(void *);
    void (*destroy)(void *);

    bool load() {
        void *lib = dlopen("libgstdroid-1.0.so.0", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return false;
        init = reinterpret_cast<decltype(init)>(dlsym(lib, "droid_media_init"));
#define LOAD(name) name = reinterpret_cast<decltype(name)>(dlsym(lib, "droid_media_codec_" #name)); if (!name) return false
        LOAD(create_encoder);
        LOAD(set_callbacks);
        LOAD(set_data_callbacks);
        LOAD(start);
        LOAD(queue);
        LOAD(stop);
        LOAD(destroy);
#undef LOAD
        return init && init();
    }
} media;

class Codec {
    void *handle = nullptr;
    uint32_t width = 0, height = 0;
    std::mutex mutex;
    std::condition_variable changed;
    bool failed = false, ready = false, needIdr = false;
    int64_t expected = 0;
    std::vector<uint8_t> headers, picture;

    static void fail(void *context) {
        auto &self = *static_cast<Codec *>(context);
        std::lock_guard<std::mutex> guard(self.mutex);
        self.failed = true;
        self.changed.notify_one();
    }
    static void receive(void *context, Buffer *b) {
        auto &self = *static_cast<Codec *>(context);
        std::lock_guard<std::mutex> guard(self.mutex);
        auto *p = static_cast<const uint8_t *>(b->bytes);
        // Some HALs deliver a separate SPS/PPS buffer with no config flag.
        unsigned types = 0;
        if (p && b->size > 0 && size_t(b->size) <= kOutput - self.headers.size()) {
            for (ssize_t i = 3; i < b->size; ++i)
                if (!p[i-3] && !p[i-2] && p[i-1] == 1) types |= 1u << (p[i] & 31);
        }
        if (!types) {
            self.failed = true;
        } else if (!(types & ((1u << 1) | (1u << 5)))) {
            self.headers.insert(self.headers.end(), p, p + b->size);
            return;
        } else if (self.ready || b->time != self.expected || (self.needIdr && !(types & (1u << 5)))) {
            fprintf(stderr, "AVC: unexpected output pts %lld expected %lld\n", (long long)b->time, (long long)self.expected);
            self.failed = true;
        } else {
            self.picture.swap(self.headers);
            self.picture.insert(self.picture.end(), p, p + b->size);
            self.ready = true;
        }
        self.changed.notify_one();
    }
    void close() {
        if (!handle) return;
        media.stop(handle);
        media.destroy(handle);
        handle = nullptr;
    }
    bool open(const Frame &f) {
        close();
        headers.clear();
        failed = false;
        width = f.width;
        height = f.height;
        Metadata meta{};
        meta.format.mime = "video/avc";
        meta.format.flags = 2; // DROID_MEDIA_CODEC_HW_ONLY
        meta.format.width = meta.pitch = width;
        meta.format.height = meta.rows = height;
        meta.format.fps = 60;
        meta.color = 21; // OMX_COLOR_FormatYUV420SemiPlanar
        meta.capacity = width * height * 3 / 2;
        meta.bitrate = 12000000;
        meta.mode = 1; // VBR
        meta.profile = 1; // AVC Baseline, no B frames
        meta.level = 0x2000; // Level 4.2
        handle = media.create_encoder(&meta);
        if (!handle) { fprintf(stderr, "AVC: create failed\n"); return false; }
        static Hooks events{fail, [](void *p, int) { fail(p); }, [](void *, int, int) { return 0; }};
        static Output output{receive};
        media.set_callbacks(handle, &events, this);
        media.set_data_callbacks(handle, &output, this);
        if (media.start(handle)) return true;
        fprintf(stderr, "AVC: start failed\n");
        media.destroy(handle);
        handle = nullptr;
        return false;
    }
public:
    ~Codec() { close(); }
    size_t encode(const Frame &f, uint8_t *base) {
        // droidmedia has no force-IDR method. Restart for a new reference chain.
        bool restart = f.idr || width != f.width || height != f.height;
        if (restart && !open(f)) return 0;
        {
            std::lock_guard<std::mutex> guard(mutex);
            needIdr = restart;
            expected = f.pts * 1000; // queue takes us, callback reports ns
            ready = false;
            picture.clear();
        }
        Buffer input{};
        input.size = width * height * 3 / 2;
        input.time = f.pts;
        // The encoder may retain the planes beyond its output callback.
        input.bytes = malloc(input.size);
        if (!input.bytes) return 0;
        memcpy(input.bytes, base, input.size);
        Owner owner{[](void *) {}, free, input.bytes};
        media.queue(handle, &input, &owner);
        std::unique_lock<std::mutex> guard(mutex);
        changed.wait_for(guard, std::chrono::milliseconds(restart ? 600 : 150),
                         [&] { return ready || failed; });
        if (!ready || failed) { fprintf(stderr, "AVC: timeout or error=%d\n", failed); return 0; }
        memcpy(base + kInput, picture.data(), picture.size());
        return picture.size();
    }
};

bool offer(int sock, int fd) {
    char version = 1;
    iovec io{&version, 1};
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(fd))]{};
    msghdr msg{};
    msg.msg_iov = &io;
    msg.msg_iovlen = 1;
    msg.msg_control = control;
    msg.msg_controllen = sizeof(control);
    cmsghdr *c = CMSG_FIRSTHDR(&msg);
    c->cmsg_level = SOL_SOCKET;
    c->cmsg_type = SCM_RIGHTS;
    c->cmsg_len = CMSG_LEN(sizeof(fd));
    memcpy(CMSG_DATA(c), &fd, sizeof(fd));
    return sendmsg(sock, &msg, MSG_NOSIGNAL) == 1;
}

void serve(int sock) {
    int fd = syscall(SYS_memfd_create, "idroid-avc", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) return;
    void *mapping = MAP_FAILED;
    if (!ftruncate(fd, kSize) && !fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL))
        mapping = mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    bool ready = mapping != MAP_FAILED && offer(sock, fd);
    close(fd);
    Codec codec;
    while (ready) {
        Frame f{};
        ssize_t n = recv(sock, &f, sizeof(f), MSG_TRUNC);
        if (n < 0 && errno == EINTR) continue;
        if (n != sizeof(f) || !valid(f.width, f.height) || f.pts < 0 ||
            f.pts > INT64_MAX / 1000) break;
        size_t bytes = codec.encode(f, static_cast<uint8_t *>(mapping));
        Reply r{uint32_t(bytes), f.sequence};
        if (!bytes || send(sock, &r, sizeof(r), MSG_NOSIGNAL) != sizeof(r)) break;
    }
    if (mapping != MAP_FAILED) munmap(mapping, kSize);
}
} // namespace

int runAvcService(const char *endpoint) {
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) || getppid() == 1) return 1;
    sockaddr_un addr{};
    auto len = idroid::avc::address(addr, endpoint);
    int listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (!len || listener < 0 || bind(listener, reinterpret_cast<sockaddr *>(&addr), len) ||
        listen(listener, 1)) return 1;
    if (!media.load()) { fprintf(stderr, "AVC: droidmedia unavailable\n"); return 1; }
    if (write(STDOUT_FILENO, "OK\n", 3) != 3) return 1;
    for (;;) {
        int sock = accept4(listener, nullptr, nullptr, SOCK_CLOEXEC);
        if (sock < 0 && errno == EINTR) continue;
        if (sock < 0) return 1;
        if (idroid::avc::same_uid(sock)) serve(sock);
        close(sock);
    }
}
