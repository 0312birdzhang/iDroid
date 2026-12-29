// SPDX-License-Identifier: GPL-3.0-or-later
#include "home-overlay.h"
#include "firmware-setup.h"

#include <QGuiApplication>
#include <QtDBus>
#include <QDir>
#include <QSaveFile>
#include <QStandardPaths>
#include <fcntl.h>
#include <sys/stat.h>
#include <signal.h>
#include <unistd.h>
#include <QColor>
#include <QPlatformSurfaceEvent>
#include <QQmlContext>
#include <QQuickItem>
#include <QRegion>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <QTouchEvent>
#include <qpa/qplatformnativeinterface.h>
#include <wayland-client.h>

HomeOverlay::HomeOverlay(QWindow* panel) : QObject(panel), panel(panel) {
    view.setTitle(QStringLiteral("iFish"));
    view.setFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus);
    view.setColor(Qt::transparent);
    view.setResizeMode(QQuickView::SizeRootObjectToView);
    view.installEventFilter(this);
    view.rootContext()->setContextProperty(QStringLiteral("homeOverlay"), this);
    const QSettings settings;
    view.rootContext()->setContextProperty(QStringLiteral("savedHomeX"),
        settings.value(QStringLiteral("homeOverlay/x"), 0.9).toDouble());
    view.rootContext()->setContextProperty(QStringLiteral("savedHomeY"),
        settings.value(QStringLiteral("homeOverlay/y"), 0.3).toDouble());
    view.rootContext()->setContextProperty(QStringLiteral("ipaInstaller"), &ipaInstaller);
    view.rootContext()->setContextProperty(QStringLiteral("ipaAction"),
        QCoreApplication::translate("iFish", "Install IPA"));
    view.rootContext()->setContextProperty(QStringLiteral("ipaAvailable"), false);
    view.rootContext()->setContextProperty("overlayVisible", false);
    view.rootContext()->setContextProperty("guestPlaying", false);
    setWatchAvailable(false);
    connect(&view, &QWindow::visibleChanged, this, [this](bool visible) {
        view.rootContext()->setContextProperty("overlayVisible", visible);
    });
    setConnected(false);
    view.rootContext()->setContextProperty("managedSession", qgetenv("IDROID_MANAGED") == "1");
    view.setSource(QUrl(QStringLiteral("qrc:/setup/HomeOverlay.qml")));
    connect(panel, &QWindow::activeChanged, this, &HomeOverlay::updateVisibility);
    connect(panel, &QWindow::visibilityChanged, this, &HomeOverlay::updateVisibility);
    connect(panel, &QWindow::screenChanged, this, &HomeOverlay::updateVisibility);
}

HomeOverlay::~HomeOverlay() { delete ipaPickerView; }

void HomeOverlay::setPlaying(bool playing) {
    view.rootContext()->setContextProperty("guestPlaying", playing);
}

void HomeOverlay::setEnabled(bool value) {
    enabled = value;
    if (!enabled) closeIpaPicker();
    updateVisibility();
}

void HomeOverlay::setExternalActive(bool active) {
    const bool returning = active && !externalActive;
    externalActive = active;
    // Switching back to SDL from the task switcher can leave the picker
    // mapped in the background without delivering a close event.
    if (returning && ipaPickerOpen && !pickerActivation.isActive() && !ipaPickerView->isActive())
        closeIpaPicker();
    else
        updateVisibility();
    emit externalChanged(active);
}

void HomeOverlay::updateVisibility() {
    const bool show = enabled && !ipaPickerOpen && (externalActive || (panel->isActive() && panel->isVisible()
        && panel->visibility() != QWindow::Minimized)) && view.status() == QQuickView::Ready;
    if (show) {
        view.setScreen(panel->screen());
        view.setGeometry(panel->screen()->geometry());
        view.show();
        applyRegions();
    } else {
        if (view.rootObject()) view.rootObject()->setProperty("expanded", false);
        view.hide();
    }
}

void HomeOverlay::setButtonRects(const QVariantList& rects) {
    // Sailfish serializes MOUSE_REGION in one Wayland message (4096 bytes).
    // Three rasterized ellipses exceed that limit on a Jolla Phone.
    QRegion region;
    for (const QVariant& value : rects)
        region |= value.toRectF().toAlignedRect();
    if (region.isEmpty() || region == view.mask()) return;
    view.setMask(region);
    applyRegions();
}

void HomeOverlay::savePosition(qreal x, qreal y) {
    QSettings settings;
    settings.setValue(QStringLiteral("homeOverlay/x"), qBound(0.0, x, 1.0));
    settings.setValue(QStringLiteral("homeOverlay/y"), qBound(0.0, y, 1.0));
}

void HomeOverlay::goHome() {
    emit homeRequested();
}

void HomeOverlay::setConnected(bool connected) {
    view.rootContext()->setContextProperty("panelConnected", connected);
}

bool HomeOverlay::guestAction(const QString& command) {
    // On 24B156 both AX center requests can report failure, even when
    // Control Center opens. Use the guest's native top-edge gestures.
    if (command == "back" || command == "switcher" || command == "C" || command == "N") {
        emit swipeRequested(command);
        return true;
    }
    if (ipaRoot.isEmpty() || command.size() != 1 || !QStringLiteral("EWL").contains(command)) return false;
    const char byte = command.at(0).toLatin1();
    const auto path = QFile::encodeName(QFileInfo(ipaRoot).dir().filePath("quick-actions.fifo"));
    // Open only the installer's private FIFO. Never wait for a reader during boot.
    const int fd = open(path.constData(), O_WRONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY);
    if (fd < 0) return false;
    struct stat st;
    // A reader can disappear between open and write. Keep SIGPIPE local to this call.
    sigset_t pipes, previous;
    sigemptyset(&pipes);
    sigaddset(&pipes, SIGPIPE);
    const bool blocked = pthread_sigmask(SIG_BLOCK, &pipes, &previous) == 0;
    const bool sent = blocked && !fstat(fd, &st) && S_ISFIFO(st.st_mode) && st.st_uid == getuid()
        && !(st.st_mode & 0077) && write(fd, &byte, 1) == 1;
    if (blocked) {
        const timespec now = {};
        if (!sent && errno == EPIPE && !sigismember(&previous, SIGPIPE)) sigtimedwait(&pipes, nullptr, &now);
        pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    }
    close(fd);
    return sent;
}

void HomeOverlay::refreshNetwork() {
    auto request = QDBusMessage::createMethodCall("net.connman", "/", "net.connman.Manager", "GetServices");
    auto call = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(request, 1800), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call] {
        call->deleteLater();
        const auto reply = call->reply();
        if (reply.signature() != "a(oa{sv})") return emit networkChanged(QCoreApplication::translate("iFish", "Unknown"));
        const auto args = reply.arguments().first().value<QDBusArgument>();
        QString transport, state;
        bool vpn = false;
        args.beginArray();
        while (!args.atEnd()) {
            QDBusObjectPath path;
            QVariantMap props;
            args.beginStructure();
            args >> path >> props;
            args.endStructure();
            const auto status = props.value("State").toString();
            if (status != "online" && status != "ready") continue;
            const auto type = props.value("Type").toString();
            if (type == "vpn") vpn = true;
            else if (transport.isEmpty()) {
                transport = type == "wifi" ? QStringLiteral("Wi-Fi") : type == "cellular" ? QCoreApplication::translate("iFish", "Mobile")
                    : type == "ethernet" ? QCoreApplication::translate("iFish", "Ethernet") : type;
                state = status == "online" ? QCoreApplication::translate("iFish", "Online") : QCoreApplication::translate("iFish", "Connected");
            }
        }
        args.endArray();
        if (vpn) transport += QStringLiteral(" · VPN");
        emit networkChanged(transport.isEmpty() ? QCoreApplication::translate("iFish", "Offline") : transport + QStringLiteral(" · ") + state);
    });
}

static QDBusMessage routeRequest(const char* method) {
    return QDBusMessage::createMethodCall("org.nemomobile.Route.Manager", "/org/nemomobile/Route/Manager",
                                          "org.nemomobile.Route.Manager", method);
}

void HomeOverlay::refreshOutputs() {
    auto call = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(routeRequest("Routes"), 1500), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call] {
        call->deleteLater();
        const auto reply = call->reply();
        QVariantList outputs;
        if (reply.signature() == "a(su)") {
            const auto args = reply.arguments().first().value<QDBusArgument>();
            args.beginArray();
            while (!args.atEnd()) {
                QString name;
                uint flags;
                args.beginStructure();
                args >> name >> flags;
                args.endStructure();
                // OHM Route.Manager v3: output, available and active.
                if (!(flags & 1) || !(flags & (1u << 25)) || name == "null" || name == "incompatible") continue;
                outputs.append(QVariantMap{{"name", name}, {"active", bool(flags & (1u << 27))}});
            }
            args.endArray();
        }
        emit outputsChanged(outputs);
    });
}

void HomeOverlay::preferOutput(const QString& name) {
    // ohm-plugin-route handle_prefer consumes suu despite the introspection XML saying sub.
    auto request = routeRequest("Prefer");
    request << name << 1u << 1u;
    auto call = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(request, 1500), this);
    connect(call, &QDBusPendingCallWatcher::finished, this, [this, call] {
        call->deleteLater();
        if (call->isError()) emit outputFailed();
        refreshOutputs();
    });
}

void HomeOverlay::setWatchAvailable(bool available) {
    view.rootContext()->setContextProperty("watchAvailable", available);
}

bool HomeOverlay::startWatch() {
    // A separate service keeps both the guest process group and stop timeout independent.
    auto request = QDBusMessage::createMethodCall("org.freedesktop.systemd1", "/org/freedesktop/systemd1",
        "org.freedesktop.systemd1.Manager", "StartUnit");
    request << QStringLiteral("harbour-guest-watch.service") << QStringLiteral("replace");
    return QDBusConnection::sessionBus().call(request, QDBus::Block, 1500).type() == QDBusMessage::ReplyMessage;
}

bool HomeOverlay::relaunch(bool restart) {
    if (qgetenv("IDROID_MANAGED") != "1") return false;
    if (restart) {
        QSaveFile file(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/harbour-guest-panel.restart");
        if (!file.open(QIODevice::WriteOnly) || file.write(qgetenv("IDROID_IAP_IN") == "1" ? "1" : "0", 1) != 1
            || !file.commit()) return false;
    }
    // RestartForceExitStatus waits for systemd to drain the old guest cgroup.
    QCoreApplication::exit(75);
    return true;
}

void HomeOverlay::setIpaRoot(const QString& root) {
    ipaRoot = root;
    view.rootContext()->setContextProperty(QStringLiteral("ipaAvailable"), !root.isEmpty());
}

void HomeOverlay::ensureIpaPicker() {
    if (ipaPickerView) return;
    ipaPickerView = new QQuickView();
    ipaPickerView->setTitle(QCoreApplication::translate("iFish", "Install IPA"));
    ipaPickerView->setFlags(Qt::Window | Qt::FramelessWindowHint);
    ipaPickerView->installEventFilter(this);
    pickerActivation.setSingleShot(true);
    connect(&pickerActivation, &QTimer::timeout, this, [this] {
        if (!ipaPickerOpen || ipaPickerView->isActive()) return;
        qWarning("IPA picker failed to gain focus, restoring overlay");
        closeIpaPicker();
    });
    connect(ipaPickerView, &QWindow::activeChanged, this, [this] {
        qInfo() << "IPA picker active" << ipaPickerView->isActive();
        if (ipaPickerView->isActive()) pickerActivation.stop();
    });
    ipaPickerView->setColor(QColor(QStringLiteral("#000000")));
    ipaPickerView->setResizeMode(QQuickView::SizeRootObjectToView);
    ipaPickerView->rootContext()->setContextProperty(QStringLiteral("homeOverlay"), this);
    ipaPickerView->rootContext()->setContextProperty(QStringLiteral("ipaInstaller"), &ipaInstaller);
    ipaPickerView->rootContext()->setContextProperty(QStringLiteral("ipaAction"),
        QCoreApplication::translate("iFish", "Install IPA"));
    ipaPickerView->rootContext()->setContextProperty("returnAction", QCoreApplication::translate("iFish", "Return to iOS"));
    ipaPickerView->rootContext()->setContextProperty("selectAction", QCoreApplication::translate("iFish", "Choose IPA"));
    ipaPickerView->setSource(QUrl(QStringLiteral("qrc:/setup/IpaPicker.qml")));
}

void HomeOverlay::openIpaPicker() {
    if (ipaRoot.isEmpty() || ipaPickerOpen || !panel->screen()) return;
    ipaInstaller.setRoot(ipaRoot);
    ensureIpaPicker();
    if (!ipaPickerView || ipaPickerView->status() != QQuickView::Ready) return;
    ipaPickerOpen = true;
    view.hide();
    ipaPickerView->setScreen(panel->screen());
    ipaPickerView->setGeometry(panel->screen()->geometry());
    // SDL owns a separate Wayland surface. Lipstick cannot activate
    // a transient of the hidden Qt panel in that mode.
    ipaPickerView->setTransientParent(panel->isVisible() ? panel : nullptr);
    pickerActivation.start(3000);
    ipaPickerView->showFullScreen();
    QMetaObject::invokeMethod(ipaPickerView->rootObject(), "beginSelection");
    ipaPickerView->requestActivate();
}

void HomeOverlay::closeIpaPicker() {
    if (!ipaPickerOpen) return;
    pickerActivation.stop();
    ipaPickerOpen = false;
    ipaPickerView->hide();
    if (panel->isVisible()) panel->requestActivate();
    updateVisibility();
}

void HomeOverlay::applyRegions() {
    auto* native = QGuiApplication::platformNativeInterface();
    if (!native || !view.handle()) return;
    native->setWindowProperty(view.handle(), QStringLiteral("MOUSE_REGION"), QVariant::fromValue(view.mask()));
    auto* compositor = static_cast<wl_compositor*>(native->nativeResourceForIntegration("compositor"));
    auto* surface = static_cast<wl_surface*>(native->nativeResourceForWindow("surface", &view));
    if (!compositor || !surface) return;
    wl_region* input = wl_compositor_create_region(compositor);
    for (const QRect& rect : view.mask().rects())
        wl_region_add(input, rect.x(), rect.y(), rect.width(), rect.height());
    wl_surface_set_input_region(surface, input);
    wl_region_destroy(input);
    wl_region* opaque = wl_compositor_create_region(compositor);
    wl_surface_set_opaque_region(surface, opaque);
    wl_region_destroy(opaque);
    wl_surface_commit(surface);
}

bool HomeOverlay::eventFilter(QObject* object, QEvent* event) {
    // A second finger or a cancelled touch must abort a pending restart.
    if (object == &view && view.rootObject() && (event->type() == QEvent::TouchCancel
        || (event->type() == QEvent::TouchUpdate && static_cast<QTouchEvent*>(event)->touchPoints().size() > 1)))
        view.rootObject()->setProperty("expanded", false);
    if (object == ipaPickerView && event->type() == QEvent::Close && ipaPickerOpen) {
        event->ignore();
        closeIpaPicker();
        return true;
    }
    if (object == &view && event->type() == QEvent::PlatformSurface
        && static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceCreated) {
        if (auto* native = QGuiApplication::platformNativeInterface())
            native->setWindowProperty(view.handle(), QStringLiteral("CATEGORY"), QStringLiteral("notification"));
        applyRegions();
        // Qt may finish initializing the surface's region after this event.
        QTimer::singleShot(0, this, &HomeOverlay::applyRegions);
    }
    return QObject::eventFilter(object, event);
}
