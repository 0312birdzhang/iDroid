// SPDX-License-Identifier: GPL-3.0-or-later
#include "airdrop-link.h"
#include <QQmlContext>
#include <QScreen>

bool AirDropLink::start(const QString& root, const QString& cache) {
    const auto base = QDir(root).canonicalPath();
    const auto parent = QDir(base + "/private/var/mobile/Library/Caches").canonicalPath();
    if (base.isEmpty() || !parent.startsWith(base + '/')) return false;
    inbox = parent + "/dev.idroid.airdrop";
    cacheDir = cache;
    if (::mkdir(QFile::encodeName(inbox), 0700) && errno != EEXIST) return false;
    if (QDir(inbox).canonicalPath() != inbox || !watcher.addPath(inbox)) return false;
    // Only handle shares exported by this boot. Leave pre-existing files alone.
    for (const auto& key : QDir(inbox).entryList({"send-*"}, QDir::Dirs)) ignored.insert(key);
    connect(&watcher, &QFileSystemWatcher::directoryChanged, this, &AirDropLink::collect);
    activation.setSingleShot(true);
    connect(&activation, &QTimer::timeout, this, &AirDropLink::dismiss);
    return true;
}

void AirDropLink::collect() {
    if (QDir(inbox).canonicalPath() != inbox) return;
    for (const auto& key : QDir(inbox).entryList({"send-*"}, QDir::Dirs | QDir::NoSymLinks)) {
        if (ignored.contains(key)) continue;
        std::unique_ptr<ShareBatch> next(new ShareBatch(cacheDir));
        if (!next->claim(inbox, key) || batch || !active ||
            !QFileInfo::exists("/usr/share/dbus-1/services/org.sailfishos.QuickShare.service")) {
            ignored.insert(key);
            next->answer(false);
            continue;
        }
        batch = std::move(next);
        pending = true;
        open();
    }
}

void AirDropLink::open() {
    view.reset(new QQuickView);
    view->setTitle(QStringLiteral("Quick Share"));
    view->setFlags(Qt::Window | Qt::FramelessWindowHint);
    view->setResizeMode(QQuickView::SizeRootObjectToView);
    view->rootContext()->setContextProperty("shareBridge", this);
    view->rootContext()->setContextProperty("shareFiles", batch->files);
    view->setSource(QUrl("qrc:/setup/QuickShare.qml"));
    if (view->status() != QQuickView::Ready) return dismiss();
    connect(view.get(), &QWindow::activeChanged, this, [this] {
        if (!view || !view->isActive() || !pending) return;
        activation.stop();
        if (!batch->answer(true)) return dismiss();
        pending = false;
    });
    connect(view.get(), &QWindow::visibleChanged, this, [this](bool visible) {
        if (!visible && batch) dismiss();
    });
    activation.start(4000);
    view->showFullScreen();
    if (view) view->requestActivate();
}

void AirDropLink::dismiss() {
    activation.stop();
    if (!batch) return;
    if (pending) batch->answer(false);
    pending = false;
    if (view) {
        auto* page = view.release();
        page->disconnect(this);
        page->hide();
        page->deleteLater();
    }
    batch.reset();
}
