// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>
#include <QTimer>
#include <QVariantMap>

class WlanLink : public QObject {
public:
    void start(const QString& firmware, std::function<void()> ready = {});
    void stop();
    static QByteArray snapshot(const QVariantMap& service);
    static QByteArray snapshot(const QVariantMap& service, const QByteArray& wirelessState);
private:
    std::function<void()> firstReply;
    void refresh();
    QTimer timer;
    QString path;
    unsigned generation = 0;
};
