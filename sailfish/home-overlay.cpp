// SPDX-License-Identifier: GPL-3.0-or-later
#include "home-overlay.h"
#include "firmware-setup.h"

#include <QGuiApplication>
#include <QColor>
#include <QPlatformSurfaceEvent>
#include <QQmlContext>
#include <QQuickItem>
#include <QRegion>
#include <QScreen>
#include <QSettings>
#include <QTimer>
#include <qpa/qplatformnativeinterface.h>
#include <wayland-client.h>

HomeOverlay::HomeOverlay(QWindow* panel) : QObject(panel), panel(panel) {
    view.setTitle(QStringLiteral("iOS Panel Home"));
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
        localized("Install IPA", "安装 IPA"));
    view.rootContext()->setContextProperty(QStringLiteral("ipaAvailable"), false);
    view.setSource(QUrl(QStringLiteral("qrc:/setup/HomeOverlay.qml")));
    connect(panel, &QWindow::activeChanged, this, &HomeOverlay::updateVisibility);
    connect(panel, &QWindow::visibilityChanged, this, &HomeOverlay::updateVisibility);
    connect(panel, &QWindow::screenChanged, this, &HomeOverlay::updateVisibility);
}

HomeOverlay::~HomeOverlay() { delete ipaPickerView; }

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

void HomeOverlay::setIpaRoot(const QString& root) {
    ipaRoot = root;
    view.rootContext()->setContextProperty(QStringLiteral("ipaAvailable"), !root.isEmpty());
}

void HomeOverlay::ensureIpaPicker() {
    if (ipaPickerView) return;
    ipaPickerView = new QQuickView();
    ipaPickerView->setTitle(QStringLiteral("Install IPA"));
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
        localized("Install IPA", "安装 IPA"));
    ipaPickerView->rootContext()->setContextProperty("returnAction", localized("Return to iOS", "返回 iOS"));
    ipaPickerView->rootContext()->setContextProperty("selectAction", localized("Choose IPA", "选择 IPA 文件"));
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
