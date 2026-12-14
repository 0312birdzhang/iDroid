// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QTimer>
#include <QVariantMap>

class WlanLink : public QObject {
public:
    void start(const QString& firmware);
    void stop();
    static QByteArray snapshot(const QVariantMap& service);
private:
    void refresh();
    QTimer timer;
    QString path;
    unsigned generation = 0;
};
