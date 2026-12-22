// SPDX-License-Identifier: GPL-3.0-or-later

#include "direct-display.h"
#include "panel-wayland-client.h"
#include "../kernel/display_link.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QLibrary>
#include <QSocketNotifier>
#include <QTimer>
#include <QUuid>
#include <QWindow>
#include <qpa/qplatformnativeinterface.h>

#include <cerrno>
#include <cstddef>
#include <cstring>
#include <dlfcn.h>
#include <limits>
#include <map>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

// NDK android/hardware_buffer.h and AOSP libcutils cutils/native_handle.h.
struct AHardwareBuffer;
struct BufferDescription {
    uint32_t width, height, layers, format;
    uint64_t usage;
    uint32_t stride, reserved;
    uint64_t reserved64;
};
struct NativeHandle {
    int version, numFds, numInts;
};
static_assert(sizeof(BufferDescription) == 40 && sizeof(NativeHandle) == 12, "Android buffer ABI");

constexpr uint32_t rgba8888 = 1;
constexpr uint32_t rgbx8888 = 2;
constexpr uint32_t maxDimension = 4096;

class AndroidBuffers {
public:
    bool load() {
        hybris.setFileNameAndVersion(QStringLiteral("hybris-common"), 1);
        hybris.setLoadHints(QLibrary::PreventUnloadHint);
        const auto open = reinterpret_cast<void* (*)(const char*, int)>(hybris.resolve("hybris_dlopen"));
        const auto symbol = reinterpret_cast<void* (*)(void*, const char*)>(hybris.resolve("hybris_dlsym"));
        void* lib = open && symbol ? open("/system/lib64/libnativewindow.so", RTLD_NOW) : nullptr;
        if (!lib) return false;
        receive = reinterpret_cast<decltype(receive)>(symbol(lib, "AHardwareBuffer_recvHandleFromUnixSocket"));
        describe = reinterpret_cast<decltype(describe)>(symbol(lib, "AHardwareBuffer_describe"));
        nativeHandle = reinterpret_cast<decltype(nativeHandle)>(symbol(lib, "AHardwareBuffer_getNativeHandle"));
        release = reinterpret_cast<decltype(release)>(symbol(lib, "AHardwareBuffer_release"));
        return receive && describe && nativeHandle && release;
    }

    wl_buffer* import(int fd, const DisplayPacket& metadata, android_wlegl* wlegl) {
        AHardwareBuffer* buffer = nullptr;
        if (receive(fd, &buffer) != 0 || !buffer) return nullptr;
        BufferDescription description{};
        describe(buffer, &description);
        const NativeHandle* handle = nativeHandle(buffer);
        wl_buffer* imported = nullptr;
        if (handle && handle->version == sizeof(NativeHandle)
            && handle->numFds > 0 && handle->numFds <= 64 && handle->numInts >= 0 && handle->numInts <= 1024
            && description.width == metadata.c && description.height == metadata.d
            && description.width > 0 && description.height > 0
            && description.width <= maxDimension && description.height <= maxDimension
            && description.stride >= description.width && description.stride <= maxDimension
            && description.layers == 1 && (description.format == rgba8888 || description.format == rgbx8888)
            && description.usage <= std::numeric_limits<uint32_t>::max()) {
            auto* data = reinterpret_cast<const int*>(handle + 1);
            const size_t size = handle->numInts * sizeof(int);
            wl_array ints{size, size, const_cast<int*>(data + handle->numFds)};
            auto* remote = android_wlegl_create_handle(wlegl, handle->numFds, &ints);
            if (remote) {
                for (int i = 0; i < handle->numFds; ++i) android_wlegl_handle_add_fd(remote, data[i]);
                imported = android_wlegl_create_buffer(wlegl, description.width, description.height,
                                                       description.stride, description.format,
                                                       static_cast<int32_t>(description.usage), remote);
                android_wlegl_handle_destroy(remote);
            }
        }
        release(buffer);
        return imported;
    }

private:
    QLibrary hybris;
    int (*receive)(int, AHardwareBuffer**) = nullptr;
    void (*describe)(const AHardwareBuffer*, BufferDescription*) = nullptr;
    const NativeHandle* (*nativeHandle)(const AHardwareBuffer*) = nullptr;
    void (*release)(AHardwareBuffer*) = nullptr;
};

uint64_t bufferId(const DisplayPacket& packet) {
    return (uint64_t(packet.b) << 32) | packet.a;
}

// The handle following IDBF is read by libnativewindow. Here only IDBF and
// IDFR are read, and IDFR may carry a single acquire fence.
ssize_t readPacket(int socket, DisplayPacket& packet, int& fence) {
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))]{};
    iovec iov{&packet, sizeof packet};
    msghdr message{};
    message.msg_iov = &iov;
    message.msg_iovlen = 1;
    message.msg_control = control;
    message.msg_controllen = sizeof control;
    ssize_t size;
    do size = recvmsg(socket, &message, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
    while (size < 0 && errno == EINTR);
    if (size < 0) return errno == EAGAIN || errno == EWOULDBLOCK ? -1 : 0;

    bool moreFds = false;
    for (auto* cmsg = CMSG_FIRSTHDR(&message); cmsg; cmsg = CMSG_NXTHDR(&message, cmsg)) {
        if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS) continue;
        for (size_t i = 0; i < (cmsg->cmsg_len - CMSG_LEN(0)) / sizeof(int); ++i) {
            int fd;
            std::memcpy(&fd, CMSG_DATA(cmsg) + i * sizeof fd, sizeof fd);
            if (fence < 0) fence = fd;
            else {
                close(fd);
                moreFds = true;
            }
        }
    }
    return moreFds || (message.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ? 0 : size;
}

}  // namespace

struct DirectDisplay::State {
    enum class Use { Idle, Waiting, Ready, Attached };
    struct Buffer {
        State* state = nullptr;
        wl_buffer* object = nullptr;
        QSize size;
        Use use = Use::Idle;
        uint32_t sequence = 0;
        uint64_t order = 0;
        int fence = -1;
        QSocketNotifier* wake = nullptr;
    };

    explicit State(DirectDisplay* owner, QWindow* window) : owner(owner), window(window) {}

    QByteArray setup() {
        if (!QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) return {};
        native = QGuiApplication::platformNativeInterface();
        display = static_cast<wl_display*>(native->nativeResourceForIntegration("wl_display"));
        compositor = static_cast<wl_compositor*>(native->nativeResourceForIntegration("compositor"));
        if (!display || !compositor || !android.load()) return {};

        const wl_registry_listener globals{global, [](void*, wl_registry*, uint32_t) {}};
        auto* registry = wl_display_get_registry(display);
        wl_registry_add_listener(registry, &globals, this);
        const int result = wl_display_roundtrip(display);
        wl_registry_destroy(registry);
        if (result < 0 || !wlegl || !subcompositor || !viewporter) return {};

        const QByteArray name = "idroid-sailfish-" + QUuid::createUuid().toRfc4122().toHex();
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::memcpy(address.sun_path + 1, name.constData(), name.size());
        listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (listener < 0 || bind(listener, reinterpret_cast<sockaddr*>(&address),
                                 offsetof(sockaddr_un, sun_path) + 1 + name.size()) < 0
            || ::listen(listener, 1) < 0) return {};

        acceptWake = new QSocketNotifier(listener, QSocketNotifier::Read, owner);
        QObject::connect(acceptWake, &QSocketNotifier::activated, owner, [this] { acceptRelay(); });
        return name;
    }

    static void global(void* data, wl_registry* registry, uint32_t name, const char* interface, uint32_t) {
        auto& self = *static_cast<State*>(data);
        if (!std::strcmp(interface, android_wlegl_interface.name))
            self.wlegl = static_cast<android_wlegl*>(wl_registry_bind(registry, name, &android_wlegl_interface, 1));
        else if (!std::strcmp(interface, wl_subcompositor_interface.name))
            self.subcompositor = static_cast<wl_subcompositor*>(wl_registry_bind(registry, name, &wl_subcompositor_interface, 1));
        else if (!std::strcmp(interface, wp_viewporter_interface.name))
            self.viewporter = static_cast<wp_viewporter*>(wl_registry_bind(registry, name, &wp_viewporter_interface, 1));
    }

    void acceptRelay() {
        int fd = accept4(listener, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) return;
        ucred peer{};
        socklen_t size = sizeof peer;
        if (link >= 0 || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 || peer.uid != getuid()) {
            close(fd);
            return;
        }
        link = fd;
        readWake = new QSocketNotifier(link, QSocketNotifier::Read, owner);
        QObject::connect(readWake, &QSocketNotifier::activated, owner, [this] { read(); });
        updateShowing();
    }

    void read() {
        for (int i = 0; i < 32; ++i) {
            if (metadata.magic == kDisplayBuffer) {
                // The two packets can arrive in different Qt event iterations.
                char byte;
                ssize_t n;
                do n = recv(link, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
                while (n < 0 && errno == EINTR);
                if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
                if (n <= 0 || !import()) return lost("Android buffer import failed");
                metadata = {};
                continue;
            }
            DisplayPacket packet{};
            int fence = -1;
            const auto size = readPacket(link, packet, fence);
            if (size < 0) break;
            if (size == sizeof packet) {
                if (packet.magic == kDisplayBuffer && fence < 0) {
                    metadata = packet;
                    continue;
                }
                if (packet.magic == kDisplayFrame && !bufferId(packet) && !packet.c && !packet.d && fence < 0) {
                    // Ignore earlier frames whose fences signal after this hide.
                    committed = received;
                    clearPicture();
                    continue;
                }
                if (packet.magic == kDisplayFrame && packet.d == uint32_t(fence >= 0) && queue(packet, fence))
                    continue;
            }
            if (fence >= 0) close(fence);
            return lost("display relay disconnected or sent an invalid packet");
        }
        presentReady();
    }

    bool import() {
        const uint64_t id = bufferId(metadata);
        const auto found = buffers.find(id);
        if (found != buffers.end() && found->second.use != Use::Idle) return false;
        if (found == buffers.end() && buffers.size() >= 64) return false;
        wl_buffer* object = android.import(link, metadata, wlegl);
        if (!object) return false;
        Buffer& buffer = buffers[id];
        if (buffer.object) wl_buffer_destroy(buffer.object);
        buffer.state = this;
        buffer.object = object;
        buffer.size = QSize(metadata.c, metadata.d);
        static const wl_buffer_listener listener{released};
        wl_buffer_add_listener(object, &listener, &buffer);
        return true;
    }

    bool queue(const DisplayPacket& packet, int fence) {
        auto found = buffers.find(bufferId(packet));
        if (found == buffers.end() || found->second.use != Use::Idle) return false;
        Buffer& buffer = found->second;
        buffer.sequence = packet.c;
        buffer.order = ++received;
        buffer.fence = fence;
        buffer.use = fence < 0 ? Use::Ready : Use::Waiting;
        if (fence >= 0) {
            buffer.wake = new QSocketNotifier(fence, QSocketNotifier::Read, owner);
            QObject::connect(buffer.wake, &QSocketNotifier::activated, owner, [this, &buffer] {
                pollfd item{buffer.fence, POLLIN, 0};
                if (poll(&item, 1, 0) <= 0) return;
                if (item.revents & (POLLERR | POLLNVAL | POLLHUP)) return lost("GPU acquire fence failed");
                if (!(item.revents & POLLIN)) return;
                closeFence(buffer);
                buffer.use = Use::Ready;
                presentReady();
            });
        }
        return true;
    }

    static void stopNotifier(QSocketNotifier*& notifier) {
        if (!notifier) return;
        notifier->setEnabled(false);
        notifier->deleteLater();
        notifier = nullptr;
    }

    static void closeFence(Buffer& buffer) {
        stopNotifier(buffer.wake);
        if (buffer.fence >= 0) close(buffer.fence);
        buffer.fence = -1;
    }

    void send(const DisplayPacket& packet) {
        ssize_t size;
        do size = ::send(link, &packet, sizeof packet, MSG_DONTWAIT | MSG_NOSIGNAL);
        while (size < 0 && errno == EINTR);
        if (size != sizeof packet && !sendFailed) {
            sendFailed = true;
            // Defer cleanup until the current buffer iteration is finished.
            QTimer::singleShot(0, owner, [this] {
                if (sendFailed) lost("could not reply to the display relay");
            });
        }
    }

    static void released(void* data, wl_buffer*) {
        auto& buffer = *static_cast<Buffer*>(data);
        if (buffer.use != Use::Attached) return;
        auto* self = buffer.state;
        self->release(buffer);
        self->updateShowing();
    }

    void release(Buffer& buffer) {
        buffer.use = Use::Idle;
        send({kDisplayReleased, buffer.sequence, 0, 0, 0});
    }

    void updateShowing() {
        if (link < 0 || showing == visible) return;
        // v1 retains outstanding images when hidden. Attached buffers are
        // acknowledged at wl_buffer.release, without a release fence.
        showing = visible;
        send({kDisplayShowing, showing ? 1u : 0u, 0, kDisplayVersion,
              showing ? 0u : uint32_t(kDisplayShowingHidden)});
    }

    void presentReady() {
        Buffer* latest = nullptr;
        for (auto& entry : buffers) {
            Buffer& buffer = entry.second;
            if (buffer.use == Use::Ready && buffer.order > committed && (!latest || buffer.order > latest->order))
                latest = &buffer;
        }
        if (visible && latest && !callback) {
            size = latest->size;
            layout();
            callback = wl_surface_frame(surface);
            static const wl_callback_listener listener{done};
            wl_callback_add_listener(callback, &listener, this);
            wl_surface_attach(surface, latest->object, 0, 0);
            wl_surface_damage(surface, 0, 0, rectangle.width(), rectangle.height());
            wl_surface_commit(surface);
            latest->use = Use::Attached;
            committed = latest->order;
        }
        // Keep at most the newest ready frame while the compositor is busy.
        for (auto& entry : buffers) {
            Buffer& buffer = entry.second;
            if (buffer.use == Use::Ready && (!visible || &buffer != latest)) release(buffer);
        }
        updateShowing();
        wl_display_flush(display);
    }

    static void done(void* data, wl_callback* callback, uint32_t) {
        auto& self = *static_cast<State*>(data);
        wl_callback_destroy(callback);
        self.callback = nullptr;
        if (self.visible) {
            self.lastFrame.start();
            if (!self.active) {
                self.active = true;
                qInfo("iOS panel: Wayland direct %dx%d", self.size.width(), self.size.height());
                emit self.owner->activeChanged();
            }
            emit self.owner->frameDone();
        }
        self.presentReady();
    }

    void layout() {
        if (size.isEmpty() || area.isEmpty()) return;
        const QSize fitted = size.scaled(area.size(), Qt::KeepAspectRatio);
        const QRect next(QPoint(area.x() + (area.width() - fitted.width()) / 2,
                                area.y() + (area.height() - fitted.height()) / 2), fitted);
        if (next == rectangle) return;
        rectangle = next;
        wl_subsurface_set_position(subsurface, rectangle.x(), rectangle.y());
        wp_viewport_set_destination(viewport, rectangle.width(), rectangle.height());
        auto* region = wl_compositor_create_region(compositor);
        wl_region_add(region, 0, 0, rectangle.width(), rectangle.height());
        wl_surface_set_opaque_region(surface, region);
        wl_region_destroy(region);
        wl_surface_commit(surface);
        window->requestUpdate();
    }

    bool makeSurface() {
        if (surface) return true;
        if (!window->handle()) return false;
        auto* parent = static_cast<wl_surface*>(native->nativeResourceForWindow("surface", window));
        if (!parent) return false;
        surface = wl_compositor_create_surface(compositor);
        subsurface = wl_subcompositor_get_subsurface(subcompositor, surface, parent);
        viewport = wp_viewporter_get_viewport(viewporter, surface);
        wl_subsurface_set_desync(subsurface);
        auto* empty = wl_compositor_create_region(compositor);
        wl_surface_set_input_region(surface, empty);
        wl_region_destroy(empty);
        return true;
    }

    void clearPicture() {
        if (callback) wl_callback_destroy(callback);
        callback = nullptr;
        if (surface) {
            wl_surface_attach(surface, nullptr, 0, 0);
            wl_surface_commit(surface);
        }
        if (!active) return;
        active = false;
        emit owner->activeChanged();
    }

    void destroySurface() {
        visible = false;
        clearPicture();
        if (viewport) wp_viewport_destroy(viewport);
        if (subsurface) wl_subsurface_destroy(subsurface);
        if (surface) wl_surface_destroy(surface);
        viewport = nullptr;
        subsurface = nullptr;
        surface = nullptr;
        size = {};
        rectangle = {};
    }

    void lost(const char* reason) {
        qWarning("iOS panel: %s; using copied display", reason);
        owner->stop();
        emit owner->linkLost();
    }

    void disconnect() {
        stopNotifier(readWake);
        if (link >= 0) close(link);
        link = -1;
        destroySurface();
        for (auto& entry : buffers) {
            closeFence(entry.second);
            wl_buffer_destroy(entry.second.object);
        }
        buffers.clear();
        showing = -1;
        sendFailed = false;
        received = committed = 0;
        metadata = {};
        if (display) wl_display_flush(display);
    }

    DirectDisplay* owner;
    QWindow* window;
    QPlatformNativeInterface* native = nullptr;
    AndroidBuffers android;
    wl_display* display = nullptr;
    wl_compositor* compositor = nullptr;
    wl_subcompositor* subcompositor = nullptr;
    wp_viewporter* viewporter = nullptr;
    android_wlegl* wlegl = nullptr;
    wl_surface* surface = nullptr;
    wl_subsurface* subsurface = nullptr;
    wp_viewport* viewport = nullptr;
    wl_callback* callback = nullptr;
    QSocketNotifier* acceptWake = nullptr;
    QSocketNotifier* readWake = nullptr;
    int listener = -1;
    int link = -1;
    bool visible = false;
    int showing = -1;
    bool active = false;
    bool sendFailed = false;
    uint64_t received = 0, committed = 0;
    DisplayPacket metadata{};
    std::map<uint64_t, Buffer> buffers;
    QSize size;
    QRect area;
    QRect rectangle;
    QElapsedTimer lastFrame;
};

DirectDisplay::DirectDisplay(QWindow* window) : state(new State(this, window)) {}
DirectDisplay::~DirectDisplay() { stop(); }

QByteArray DirectDisplay::listen() {
    const auto name = state->setup();
    if (name.isEmpty()) stop();
    return name;
}

void DirectDisplay::stop() {
    state->disconnect();
    State::stopNotifier(state->acceptWake);
    if (state->listener >= 0) close(state->listener);
    state->listener = -1;
    if (state->wlegl) android_wlegl_destroy(state->wlegl);
    if (state->viewporter) wp_viewporter_destroy(state->viewporter);
    if (state->subcompositor) wl_subcompositor_destroy(state->subcompositor);
    state->wlegl = nullptr;
    state->viewporter = nullptr;
    state->subcompositor = nullptr;
}

void DirectDisplay::update(bool visible, const QRect& area) {
    if (state->listener < 0) return;
    state->area = area;
    const bool wasVisible = state->visible;
    state->visible = visible && !area.isEmpty() && state->makeSurface();
    if (state->visible) state->layout();
    else if (wasVisible) state->clearPicture();
    state->presentReady();
}

void DirectDisplay::surfaceDestroyed() {
    if (!state->surface) return;
    state->destroySurface();
    state->presentReady();
}

void DirectDisplay::copiedFrame() {
    // An in-flight copied frame can arrive just after IDNP. If only copied
    // frames keep arriving, allow the underlying picture to become visible.
    if (state->active && state->lastFrame.elapsed() > 250) state->clearPicture();
}

bool DirectDisplay::active() const { return state->active; }
QRect DirectDisplay::pictureRect() const { return state->rectangle; }
