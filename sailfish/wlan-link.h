// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <functional>
#include <QLocalSocket>
#include <QTimer>
#include <QVariantMap>

class WlanLink : public QObject {
public:
    WlanLink();
    void start(const QString& firmware, std::function<void()> ready = {}, const QString& socket = {});
    void stop();
    static QByteArray snapshot(const QVariantMap& service);
    static QByteArray snapshot(const QVariantMap& service, const QByteArray& wirelessState);
private:
    std::function<void()> firstReply;
    void refresh();
    void connectWifi();
    void publish();
    QLocalSocket wifi;
    QTimer reconnect;
    QByteArray report;
    QString endpoint;
    quint32 sequence = 0;
    bool refreshing = false;
    QTimer timer;
    QString path;
    unsigned generation = 0;
};
