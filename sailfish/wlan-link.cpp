// SPDX-License-Identifier: GPL-3.0-or-later
#include "wlan-link.h"
#include "wifi-report.h"
#include <sys/socket.h>
#include <unistd.h>
#include <QtDBus>
#include <QFile>
#include <QRegularExpression>
#include <QNetworkInterface>
#include <QSaveFile>
#include <QtEndian>

// Wireless Extensions reports dBm either signed or wrapped in an unsigned byte.
static int signalLevel(const QString& iface, const QByteArray& wirelessState) {
    for (const auto& line : wirelessState.split('\n')) {
        auto fields = line.simplified().split(' ');
        if (fields.size() < 4 || fields[0] != iface.toUtf8() + ':') continue;
        auto value = fields[3];
        if (value.endsWith('.')) value.chop(1);
        int level = value.toInt();
        if (level >= 130 && level <= 255) level -= 256;
        if (level > -127 && level < 0) return level;
    }
    return 0;
}

// WIF1 layout in kernel/wlan_state.h. Leave unknown radio measurements unset.
QByteArray WlanLink::snapshot(const QVariantMap& service) {
    QFile file("/proc/net/wireless");
    return snapshot(service, file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray());
}

QByteArray WlanLink::snapshot(const QVariantMap& service, const QByteArray& wirelessState) {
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
    const auto address = service.value("BSSID").toString();
    static const QRegularExpression mac("^([0-9a-fA-F]{2}:){5}[0-9a-fA-F]{2}$");
    if (!mac.match(address).hasMatch()) return data;
    const auto bssid = QByteArray::fromHex(address.toLatin1());
    if ((bssid.at(0) & 1) || bssid == QByteArray(6, 0) || bssid == QByteArray::fromHex("020000000000")) return data;
    data.replace(38, 6, bssid);
    const auto frequency = service.value("Frequency").toUInt();
    if (frequency < 2400 || frequency > 7125) return data;
    const int level = signalLevel(iface.name(), wirelessState);
    bytes = reinterpret_cast<uchar*>(data.data());
    qToBigEndian<quint32>(frequency, bytes + 44);
    if (!level) return data;
    qToBigEndian<quint32>(quint32(level), bytes + 48);
    // CURRENT_NETWORK matches the associated BSS against a WIF1 scan row.
    // No inferred neighbours or fabricated RSN information elements.
    const auto security = service.value("Security").toStringList();
    const quint32 kind = security.contains("none") ? 0 : security.contains("sae") ? 2 :
                         security.contains("psk") ? 1 : 3;
    auto row = data;
    qToBigEndian<quint32>(kind, reinterpret_cast<uchar*>(row.data()) + 60);
    return data + row + QByteArray(64, 0);
}

WlanLink::WlanLink() {
    reconnect.setInterval(500);
    wifi.setReadBufferSize(1024);
    connect(&reconnect, &QTimer::timeout, this, &WlanLink::connectWifi);
    connect(&wifi, &QLocalSocket::connected, this, [this] {
        ucred peer{};
        socklen_t len = sizeof peer;
        if (getsockopt(wifi.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &peer, &len) || peer.uid != getuid()) {
            wifi.abort();
            return;
        }
        reconnect.stop();
        publish();
    });
    connect(&wifi, &QLocalSocket::disconnected, this, [this] {
        if (!endpoint.isEmpty()) reconnect.start();
    });
    connect(&wifi, &QLocalSocket::readyRead, this, [this] {
        while (wifi.bytesAvailable() >= 16) {
            const auto command = wifi.read(16);
            if (!command.startsWith("IDWC")) { wifi.abort(); return; }
            const auto* bytes = reinterpret_cast<const uchar*>(command.constData());
            if (qFromLittleEndian<quint32>(bytes + 8) == 1) refresh();
        }
    });
}

void WlanLink::connectWifi() {
    if (wifi.state() == QLocalSocket::UnconnectedState && !endpoint.isEmpty()) wifi.connectToServer(endpoint);
}

void WlanLink::publish() {
    if (wifi.state() == QLocalSocket::ConnectedState && !report.isEmpty() && wifi.bytesToWrite() < 4096)
        wifi.write(report);
}

void WlanLink::refresh() {
    if (refreshing) return;
    refreshing = true;
    const auto request = QDBusMessage::createMethodCall("net.connman", "/", "net.connman.Manager", "GetServices");
    auto watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(request, 2500), this);
    const auto epoch = ++generation;
    const auto finish = [this, epoch](QDBusPendingCallWatcher* call) {
        call->deleteLater();
        if (epoch != generation || !refreshing) return;
        refreshing = false;
        const auto reply = call->reply();
        auto data = snapshot({});
        QVariantMap associated;
        bool powered = false;
        if (reply.signature() == "a(oa{sv})") {
            const auto args = reply.arguments().first().value<QDBusArgument>();
            args.beginArray();
            while (!args.atEnd()) {
                QDBusObjectPath object;
                QVariantMap props;
                args.beginStructure();
                args >> object >> props;
                args.endStructure();
                if (props.value("Type").toString() != "wifi") continue;
                powered = true;
                if (!data.at(4)) {
                    data = snapshot(props);
                    if (data.at(4)) associated = props;
                }
            }
            args.endArray();
        }
        if (!endpoint.isEmpty()) {
            const auto ip = qdbus_cast<QVariantMap>(associated.value("IPv4"));
            const auto security = associated.value("Security").toStringList();
            const uchar mode = security.contains("sae") ? 4 : security.contains("psk") ? 3 :
                security.contains("ieee8021x") ? 5 : security.contains("wep") ? 2 : security.contains("none") ? 1 : 0;
            report = WifiReport::encode(data, QHostAddress(ip.value("Netmask").toString()).toIPv4Address(),
                QHostAddress(ip.value("Gateway").toString()).toIPv4Address(), mode, powered, ++sequence);
            publish();
        } else {
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner) ||
                file.write(data) != data.size() || !file.commit()) qWarning("Cannot publish guest Wi-Fi state");
        }
        // Even an offline reply or the 2.5 s D-Bus timeout must allow boot.
        std::function<void()> ready;
        ready.swap(firstReply);
        if (ready) ready();
    };
    connect(watcher, &QDBusPendingCallWatcher::finished, this, finish);
    // Qt may finish a call synchronously when there is no system bus.
    if (watcher->isFinished()) finish(watcher);
}

void WlanLink::start(const QString& firmware, std::function<void()> ready, const QString& socket) {
    stop();
    firstReply.swap(ready);
    endpoint = socket;
    if (endpoint.isEmpty()) {
        path = firmware + "/wlan-state";
        QFile::remove(path);
    } else reconnect.start();
    connect(&timer, &QTimer::timeout, this, &WlanLink::refresh, Qt::UniqueConnection);
    refresh();
    timer.start(5000);
}

void WlanLink::stop() {
    reconnect.stop();
    endpoint.clear();
    wifi.abort();
    report.clear();
    refreshing = false;
    firstReply = {};
    ++generation;
    timer.stop();
    if (!path.isEmpty()) QFile::remove(path);
    path.clear();
}
