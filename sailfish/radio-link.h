// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "iap-mux.h"
#include <QtDBus>
#include <QLocalSocket>

class RadioLink : public QObject, protected QDBusContext {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.bluez.Profile1")
public:
    ~RadioLink() { stop(); }
    bool start(QProcessEnvironment& env);
    void stop();
public slots:
    void Release();
    void RequestDisconnection(const QDBusObjectPath& device);
    void NewConnection(const QDBusObjectPath& device, const QDBusUnixFileDescriptor& socket,
                       const QVariantMap& properties);
private:
    bool fromBluez();
    bool registerProfile();
    void acceptController();
    void readCommands();
    void send(const QByteArray& event);
    void drain();
    void disconnectPeer(int reason = 19);
    void reset();
    bool secure();
    int server = -1, rf = -1, keySize = 0, securityLevel = 0, securityError = 0;
    quint64 receivedBytes = 0, guestPackets = 0;
    QSocketNotifier *listener = nullptr, *reader = nullptr, *writer = nullptr;
    QLocalSocket* controller = nullptr;
    QTimer timeout;
    QString adapter, devicePath;
    QByteArray input, peer, token;
    bool registered = false, accepted = false;
    IapMux mux;
};
