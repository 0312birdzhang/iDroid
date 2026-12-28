// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "share-batch.h"
#include <QFileSystemWatcher>
#include <QQuickView>
#include <QSet>
#include <QTimer>
#include <memory>

class AirDropLink : public QObject {
    Q_OBJECT
public:
    bool start(const QString& root, const QString& cache);
    void setActive(bool value) { active = value; }
    Q_INVOKABLE void dismiss();
private:
    void collect();
    void open();
    QFileSystemWatcher watcher;
    QString inbox, cacheDir;
    QSet<QString> ignored;
    std::unique_ptr<ShareBatch> batch;
    std::unique_ptr<QQuickView> view;
    QTimer activation;
    bool active = false, pending = false;
};
