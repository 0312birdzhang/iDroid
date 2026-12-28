// SPDX-License-Identifier: GPL-3.0-or-later
#include "../wlan-link.h"
#include "../wifi-report.h"
#include "../../kernel/wlan_state.h"
#include "../../kernel/wifi_ioctl.h"
#include <QtEndian>
#include <QTemporaryDir>
#include <QFile>
#include <QCoreApplication>
#include <QLocalServer>
#include <QTest>
#include <net/if.h>
#include <cassert>

static QByteArray guestRoot;
namespace idroid::path { const char* root() { return guestRoot.constData(); } }

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    assert(dir.isValid());
    guestRoot = dir.path().toUtf8() + "/root";
    assert(QDir().mkdir(guestRoot));
    QVariantMap props{{"Type", "wifi"}, {"State", "ready"}, {"Name", "Test"},
                      {"Ethernet", QVariantMap{{"Interface", "lo"}}},
                      {"IPv4", QVariantMap{{"Address", "127.0.0.1"}}},
                      {"BSSID", "02:11:22:33:44:55"}, {"Frequency", 2412},
                      {"Security", QStringList{"psk"}}};
    const QByteArray wireless("Inter-| sta\n face | Quality\n lo: 0000 70. -54. -256 0 0 0 0 0 0 0\n");
    const auto data = WlanLink::snapshot(props, wireless);
    assert(data.size() == 192);
    const auto wire = WifiReport::encode(data, 0xffffff00u, 0xc0000201u, 3, true, 7);
    assert(wire.size() == 664 && wire.startsWith("IDWF"));
    assert(wire.mid(4, 16).toHex() == "0100000001000000caffffff6c090000");
    assert(wire.mid(24, 12).toHex() == "7f000001ffffff00c0000201");
    assert(wire[36] == 4 && wire.mid(40, 4) == "Test");
    assert(wire.mid(72, 7).toHex() == "02112233445503");
    assert(wire.mid(80, 8) == QByteArray(8, 0));
    assert(wire.mid(88, 12).toHex() == "494457530700000001000000");
    assert(wire.mid(100, 8) == wire.mid(12, 8) && wire.mid(110, 6).toHex() == "030454657374");
    assert(wire.mid(144, 6) == wire.mid(72, 6));
    auto offline = WifiReport::encode({}, 0, 0, 0, false, 8);
    assert(offline.size() == 100 && offline.mid(4, 84) == QByteArray(84, 0));
    assert(WifiReport::encode(data.left(64), 0, 0, 0, true, 9).size() == 100);
    QFile file(dir.path() + "/wlan-state");
    assert(file.open(QIODevice::WriteOnly));
    assert(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
    assert(file.write(data) == data.size());
    file.close();
    uint8_t scan[idroid::trap::wifi::kMaxScan][4096]{};
    unsigned count = 0;
    const auto link = idroid::trap::wlan_state(scan, &count);
    assert(link.connected && link.power == 1 && link.index == if_nametoindex("lo"));
    assert(link.ipv4 == htonl(INADDR_LOOPBACK) && link.ssid_len == 4 && !memcmp(link.ssid, "Test", 4));
    assert(link.frequency == 2412 && link.rssi == -54 && count == 1);
    assert(!memcmp(link.bssid, "\x02\x11\x22\x33\x44\x55", 6));
    idroid::trap::wifi::ScanEntry row;
    assert(idroid::trap::wifi::decode_scan(scan[0], row));
    assert(row.ch.number == 1 && row.rssi == -54 && row.security == 1);
    idroid::trap::wifi::Reply reply;
    assert(!idroid::trap::wifi::query({103, 0, 2280, 0, 0}, link, true, reply,
                                      scan[0], count));
    props["State"] = "idle";
    assert(!WlanLink::snapshot(props).at(4));
    props["State"] = "online";
    props["Type"] = "cellular";
    assert(!WlanLink::snapshot(props).at(4));
    props["Type"] = "wifi";
    props["IPv4"] = QVariantMap{{"Address", "192.0.2.1"}};
    assert(!WlanLink::snapshot(props).at(4));
    props["IPv4"] = QVariantMap{{"Address", "127.0.0.1"}};
    props["BSSID"] = "01:11:22:33:44:55";
    assert(WlanLink::snapshot(props, wireless).size() == 64);
    props["BSSID"] = "02:11:22:33:44:55";
    const QByteArray wrapped("Inter-| sta\n face | Quality\n lo: 0000 70. 202. -256 0 0 0 0 0 0 0\n");
    const auto unsignedRssi = WlanLink::snapshot(props, wrapped);
    assert(unsignedRssi.size() == 192 && qFromBigEndian<qint32>(
        reinterpret_cast<const uchar*>(unsignedRssi.constData() + 48)) == -54);

    // Use a missing system bus to force the offline reply without contacting ConnMan.
    qputenv("DBUS_SYSTEM_BUS_ADDRESS", "unix:path=" + dir.path().toUtf8() + "/missing");
    QLocalServer server;
    assert(server.listen(dir.path() + "/wifi.sock"));
    WlanLink bridge;
    bool started = false;
    bridge.start(dir.path(), [&] { started = true; }, server.fullServerName());
    for (int n = 0; !server.hasPendingConnections() && n < 200; ++n) QTest::qWait(10);
    auto* peer = server.nextPendingConnection();
    assert(peer && started);
    auto read = [](QLocalSocket* socket) {
        for (int n = 0; socket->bytesAvailable() < 100 && n < 200; ++n) QTest::qWait(10);
        auto packet = socket->readAll();
        assert(packet.size() == 100 && packet.startsWith("IDWF") && packet.mid(88, 4) == "IDWS");
        return packet;
    };
    auto first = read(peer);
    peer->write("IDWC", 4);
    QTest::qWait(50);
    assert(!peer->bytesAvailable());
    peer->write(QByteArray::fromHex("010000000100000000000000"));
    auto second = read(peer);
    assert(first[92] != second[92]);
    peer->abort();
    for (int n = 0; !server.hasPendingConnections() && n < 200; ++n) QTest::qWait(10);
    peer = server.nextPendingConnection();
    assert(peer && read(peer) == second);
    bridge.stop();
    assert(file.exists());
}
