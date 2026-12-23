// SPDX-License-Identifier: GPL-3.0-or-later
// Keep SDL's Wayland event loop and EGL context isolated from Qt.
#include <SDL.h>
#include "../kernel/panel_frames.h"
#include <sys/un.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <cerrno>
#include <netinet/in.h>
#include <poll.h>
#include <sys/prctl.h>
#include <signal.h>
#include <unistd.h>

namespace {
constexpr Uint32 bgra = 0x47424449, rgba = 0x42464449;
struct Display {
    panel_frames::Mapping mapping;
    unsigned front = 2;
    bool local = false;
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* texture = nullptr;
    SDL_Rect rect{};
    int width = 0, height = 0, ow = 0, oh = 0;
    Uint32 format = 0;
    bool on = true, ready = false, dirty = false;
    const bool stats = SDL_getenv("IDROID_DISPLAY_STATS") != nullptr;
    Uint32 start = 0, last = 0;
    std::vector<Uint32> intervals;

    ~Display() {
        if (texture) SDL_DestroyTexture(texture);
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }
    bool init() {
        SDL_setenv("EGL_PLATFORM", "wayland", 1);
        SDL_setenv("SDL_VIDEODRIVER", "wayland", 1);
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
        SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
        SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1");
        if (SDL_Init(SDL_INIT_VIDEO) < 0) return false;
        window = SDL_CreateWindow("iOS Panel", 0, 0, 780, 1688,
            SDL_WINDOW_HIDDEN | SDL_WINDOW_OPENGL | SDL_WINDOW_FULLSCREEN_DESKTOP);
        if (!window) return false;
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED);
        SDL_RendererInfo info{};
        if (!renderer || SDL_GetRendererInfo(renderer, &info) < 0 || strcmp(info.name, "opengles2"))
            return false;
        auto getString = reinterpret_cast<const char* (*)(unsigned)>(SDL_GL_GetProcAddress("glGetString"));
        fprintf(stderr, "SDL video=%s renderer=%s GPU=%s\n", SDL_GetCurrentVideoDriver(), info.name,
                getString ? getString(0x1f01) : "unknown");
        SDL_ShowCursor(SDL_DISABLE);
        return true;
    }
    bool upload(int w, int h, Uint32 kind, const void* pixels) {
        if (!texture || width != w || height != h || format != kind) {
            if (texture) SDL_DestroyTexture(texture);
            width = w;
            height = h;
            format = kind;
            texture = SDL_CreateTexture(renderer, kind == bgra ? SDL_PIXELFORMAT_ARGB8888 : SDL_PIXELFORMAT_ABGR8888,
                                        SDL_TEXTUREACCESS_STREAMING, w, h);
            if (!texture || SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE) < 0) return false;
            fprintf(stderr, "SDL texture %dx%d %s\n", w, h, kind == bgra ? "BGRA" : "RGBA");
        }
        dirty = true;
        return SDL_UpdateTexture(texture, nullptr, pixels, w * 4) == 0;
    }
    bool draw(bool frame) {
        if (!dirty || !texture) return true;
        if (!ready) SDL_ShowWindow(window);
        if (SDL_GetRendererOutputSize(renderer, &ow, &oh) < 0 || ow <= 16 || oh <= 16) return false;
        const double scale = std::min((ow - 16.) / width, (oh - 16.) / height);
        const int w = int(width * scale + .5), h = int(height * scale + .5);
        rect = {(ow-w)/2, (oh-h)/2, w, h};
        if (SDL_RenderClear(renderer) < 0 || (on && SDL_RenderCopy(renderer, texture, nullptr, &rect) < 0)) return false;
        SDL_RenderPresent(renderer);
        dirty = false;
        if (!ready) {
            fprintf(stderr, "SDL output %dx%d picture %dx%d\n", ow, oh, w, h);
            puts("ready");
            ready = true;
        }
        if (stats && frame && on) {
            Uint32 now = SDL_GetTicks();
            if (!last || now - last > 500) {
                intervals.clear();
                start = now;
            } else intervals.push_back(now - last);
            last = now;
            if (now - start >= 2000 && !intervals.empty()) {
                std::sort(intervals.begin(), intervals.end());
                fprintf(stderr, "SDL presents %.1f fps p95 %u ms (%zu intervals)\n",
                        1000. * intervals.size() / (now - start), intervals[(intervals.size()*95-1)/100], intervals.size());
                intervals.clear();
                start = now;
            }
        }
        return true;
    }
    bool pictures(int fd, bool enabled) {
        const char* pref = SDL_getenv("IDROID_PANEL_BGRA");
        Uint32 request[] = {0x504e4449, enabled ? 0u : 2u, pref && !strcmp(pref, "0") ? 0u : bgra,
                            local ? panel_frames::magic : 0, 0};
        return send(fd, request, sizeof(request), MSG_NOSIGNAL) == sizeof(request);
    }
    // The mapping descriptor accompanies the first byte of the IDSH header.
    ssize_t receiveHeader(int fd, unsigned char* data, size_t length) {
        iovec io{data, length};
        alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))]{};
        msghdr msg{};
        msg.msg_iov = &io;
        msg.msg_iovlen = 1;
        msg.msg_control = control;
        msg.msg_controllen = sizeof control;
        ssize_t n = recvmsg(fd, &msg, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
        if (n <= 0) return n;
        auto* c = CMSG_FIRSTHDR(&msg);
        if (c && c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS &&
            c->cmsg_len == CMSG_LEN(sizeof(int))) {
            int mem;
            memcpy(&mem, CMSG_DATA(c), sizeof mem);
            bool ok = !mapping.frames && mapping.attach(mem);
            close(mem);
            if (!ok) return 0;
        }
        return n;
    }
    bool run(int fd) {
        if (!pictures(fd, true)) return false;
        bool paused = false, resuming = false;
        Uint32 resumed = 0;
        Uint32 hdr[4]{};
        size_t have = 0, total = sizeof(hdr);
        std::vector<unsigned char> pixels;
        bool body = false;
        for (;;) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) { puts("quit"); return true; }
                if (e.type == SDL_WINDOWEVENT) {
                    switch (e.window.event) {
                    case SDL_WINDOWEVENT_FOCUS_GAINED: puts("active 1"); break;
                    case SDL_WINDOWEVENT_FOCUS_LOST:
                    case SDL_WINDOWEVENT_MINIMIZED: puts("active 0"); break;
                    case SDL_WINDOWEVENT_EXPOSED:
                    case SDL_WINDOWEVENT_SIZE_CHANGED:
                    case SDL_WINDOWEVENT_RESTORED: dirty = true; break;
                    }
                } else if (ready && (e.type == SDL_FINGERDOWN || e.type == SDL_FINGERMOTION || e.type == SDL_FINGERUP)) {
                    printf("touch %d %d %.7f %.7f %d\n", int(e.tfinger.fingerId),
                           e.type == SDL_FINGERDOWN ? 0 : e.type == SDL_FINGERUP ? 2 : 1,
                           (e.tfinger.x*ow-rect.x)/rect.w, (e.tfinger.y*oh-rect.y)/rect.h, rect.h);
                } else if (e.type == SDL_RENDER_DEVICE_RESET || e.type == SDL_RENDER_TARGETS_RESET) return false;
            }
            // Qt combines MCE display state and Wayland focus. Drain any partial
            // frame while paused so the writer cannot block on an invisible surface.
            pollfd p[] = {{fd, POLLIN, 0}, {STDIN_FILENO, POLLIN, 0}};
            int n = poll(p, 2, paused ? 40 : 4);
            if (n < 0 && errno != EINTR) return false;
            if (n < 0) continue;
            if (p[1].revents) {
                char state[64];
                ssize_t len = read(STDIN_FILENO, state, sizeof(state));
                if (len <= 0) return false;
                const bool pause = state[len - 1] == '0';
                if (pause != paused) {
                    if (!pictures(fd, !pause)) return false;
                    paused = pause;
                    dirty = false;
                    resuming = !pause;
                    resumed = SDL_GetTicks();
                    last = 0;
                    fprintf(stderr, "SDL pictures %s\n", pause ? "paused" : "resumed");
                }
            }
            if (!paused && !resuming && !draw(false)) return false;
            if (!p[0].revents) continue;
            auto* dest = body ? pixels.data() : reinterpret_cast<unsigned char*>(hdr);
            ssize_t count = local && !body && !have && !mapping.frames
                ? receiveHeader(fd, dest, total) : recv(fd, dest + have, total - have, MSG_DONTWAIT);
            if (count < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (count <= 0) return false;
            have += count;
            if (have < total) continue;
            have = 0;
            if (body || hdr[0] == panel_frames::magic) {
                const void* data = pixels.data();
                if (!body) {
                    if (!mapping.frames) return false;
                    if (hdr[1]) {
                        if (hdr[1] != sizeof(panel_frames::Frames)) return false;
                        fprintf(stderr, "SDL shared frames connected\n");
                        continue;
                    }
                    const auto* slot = mapping.frames->take(front);
                    if (!slot) return false;
                    hdr[0] = slot->format;
                    hdr[1] = slot->width;
                    hdr[2] = slot->height;
                    if ((hdr[0] != bgra && hdr[0] != rgba) || !hdr[1] || !hdr[2] ||
                        hdr[1] > 4096 || hdr[2] > 4096 || hdr[1]*hdr[2]*4 > panel_frames::capacity) return false;
                    data = slot->pixels;
                }
                if (!paused) {
                    if (!upload(hdr[1], hdr[2], hdr[0], data) || !draw(true)) return false;
                    if (resuming) fprintf(stderr, "SDL resume present %u ms\n", SDL_GetTicks() - resumed);
                    resuming = false;
                }
                body = false;
                total = sizeof(hdr);
            } else if (hdr[0] == 0x57504449) { // IDPW
                on = hdr[1] != 0;
                dirty = true;
            } else if (hdr[0] != 0x52534449) { // IDSR goes to the control client
                if ((hdr[0] != rgba && hdr[0] != bgra) || !hdr[1] || !hdr[2] || hdr[1] > 4096 || hdr[2] > 4096)
                    return false;
                body = true;
                total = hdr[1] * hdr[2] * 4;
                pixels.resize(total);
            }
        }
    }
};
}

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) return 1;
    setvbuf(stdout, nullptr, _IOLBF, 0);
    prctl(PR_SET_PDEATHSIG, SIGKILL);
    Display display;
    if (display.init()) {
        if (argc == 3 && *argv[2] && strlen(argv[2]) < sizeof(sockaddr_un{}.sun_path)) {
            int link = socket(AF_UNIX, SOCK_STREAM, 0);
            sockaddr_un path{};
            path.sun_family = AF_UNIX;
            strcpy(path.sun_path, argv[2]);
            if (link >= 0 && connect(link, reinterpret_cast<sockaddr*>(&path), sizeof path) == 0) {
                display.local = true;
                return display.run(link) ? 0 : 1;
            }
            if (link >= 0) close(link);
        }
        fprintf(stderr, "SDL TCP frames\n");
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = htons(atoi(argv[1]));
        if (fd >= 0 && connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 &&
            display.run(fd)) return 0;
    }
    fprintf(stderr, "SDL display stopped: %s\n", SDL_GetError());
    return 1;
}
