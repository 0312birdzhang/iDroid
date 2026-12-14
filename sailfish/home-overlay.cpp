// SPDX-License-Identifier: GPL-3.0-or-later
#include "home-overlay.h"

#include <QGuiApplication>
#include <QPlatformSurfaceEvent>
#include <QQmlContext>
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
    view.setSource(QUrl(QStringLiteral("qrc:/setup/HomeOverlay.qml")));
    connect(panel, &QWindow::activeChanged, this, &HomeOverlay::updateVisibility);
    connect(panel, &QWindow::visibilityChanged, this, &HomeOverlay::updateVisibility);
    connect(panel, &QWindow::screenChanged, this, &HomeOverlay::updateVisibility);
}

void HomeOverlay::setEnabled(bool value) {
    enabled = value;
    updateVisibility();
}

void HomeOverlay::updateVisibility() {
    const bool show = enabled && panel->isActive() && panel->isVisible()
        && panel->visibility() != QWindow::Minimized && view.status() == QQuickView::Ready;
    if (show) {
        view.setScreen(panel->screen());
        view.setGeometry(panel->screen()->geometry());
        view.show();
        applyRegions();
    } else {
        view.hide();
    }
}

void HomeOverlay::setButtonRect(qreal homeX, qreal y, qreal size) {
    QRegion region(QRectF(homeX, y, size, size).toAlignedRect(), QRegion::Ellipse);
    if (region == view.mask()) return;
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
