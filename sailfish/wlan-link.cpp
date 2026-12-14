// SPDX-License-Identifier: GPL-3.0-or-later
#include "wlan-link.h"
#include <QtDBus>
#include <QNetworkInterface>
#include <QSaveFile>
#include <QtEndian>

// WIF1 layout in kernel/wlan_state.h. Leave unknown radio measurements unset.
QByteArray WlanLink::snapshot(const QVariantMap& service) {
    QByteArray data(64, '\0');
    data.replace(0, 4, "WIF1");
    const QString state = service.value("State").toString();
    if (service.value("Type") != "wifi" || (state != "ready" && state != "online")) return data;
    const auto ethernet = qdbus_cast<QVariantMap>(service.value("Ethernet"));
    const auto ipv4 = qdbus_cast<QVariantMap>(service.value("IPv4"));
    const auto iface = QNetworkInterface::interfaceFromName(ethernet.value("Interface").toString());
    const QHostAddress ip(ipv4.value("Address").toString());
    const auto name = service.value("Name").toString().toUtf8();
    if (!iface.isValid() || !iface.flags().testFlag(QNetworkInterface::IsUp) ||
        !ip.toIPv4Address() || name.isEmpty() || name.size() > 32) return data;
    bool assigned = false;
    for (const auto& entry : iface.addressEntries()) assigned |= entry.ip() == ip;
    if (!assigned) return data;
    data[4] = data[60] = 1;
    data[5] = char(name.size());
    data.replace(6, name.size(), name);
    auto bytes = reinterpret_cast<uchar*>(data.data());
    qToBigEndian<quint32>(iface.index(), bytes + 52);
    qToBigEndian<quint32>(ip.toIPv4Address(), bytes + 56);
    return data;
}

void WlanLink::refresh() {
    const auto request = QDBusMessage::createMethodCall("net.connman", "/", "net.connman.Manager", "GetServices");
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(request, 2500), this);
    const auto epoch = ++generation;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, epoch](QDBusPendingCallWatcher* call) {
        call->deleteLater();
        if (epoch != generation) return;
        const auto reply = call->reply();
        auto data = snapshot({});
        if (reply.signature() == "a(oa{sv})") {
            const auto args = reply.arguments().first().value<QDBusArgument>();
            args.beginArray();
            while (!args.atEnd()) {
                QDBusObjectPath object;
                QVariantMap props;
                args.beginStructure();
                args >> object >> props;
                args.endStructure();
                if (!data.at(4)) data = snapshot(props);
            }
            args.endArray();
        }
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
            file.write(data) != data.size() || !file.commit()) qWarning("Cannot publish guest Wi-Fi state");
    });
}

void WlanLink::start(const QString& firmware) {
    stop();
    path = firmware + "/wlan-state";
    QFile::remove(path);
    connect(&timer, &QTimer::timeout, this, &WlanLink::refresh, Qt::UniqueConnection);
    refresh();
    timer.start(5000);
}

void WlanLink::stop() {
    ++generation;
    timer.stop();
    if (!path.isEmpty()) QFile::remove(path);
    path.clear();
}
