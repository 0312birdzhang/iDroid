// SPDX-License-Identifier: GPL-3.0-or-later
#include "../wlan-link.h"
#include "../../kernel/wlan_state.h"
#include "../../kernel/wifi_ioctl.h"
#include <QtEndian>
#include <QTemporaryDir>
#include <QFile>
#include <net/if.h>
#include <cassert>

static QByteArray guestRoot;
namespace idroid::path { const char* root() { return guestRoot.constData(); } }

int main() {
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
}
