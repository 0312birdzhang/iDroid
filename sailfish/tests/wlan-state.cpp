// SPDX-License-Identifier: GPL-3.0-or-later
#include "../wlan-link.h"
#include "../../kernel/wlan_state.h"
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
                      {"IPv4", QVariantMap{{"Address", "127.0.0.1"}}}};
    QFile file(dir.path() + "/wlan-state");
    assert(file.open(QIODevice::WriteOnly));
    assert(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
    assert(file.write(WlanLink::snapshot(props)) == 64);
    file.close();
    const auto link = idroid::trap::wlan_state();
    assert(link.connected && link.power == 1 && link.index == if_nametoindex("lo"));
    assert(link.ipv4 == htonl(INADDR_LOOPBACK) && link.ssid_len == 4 && !memcmp(link.ssid, "Test", 4));
    props["State"] = "idle";
    assert(!WlanLink::snapshot(props).at(4));
    props["State"] = "online";
    props["Type"] = "cellular";
    assert(!WlanLink::snapshot(props).at(4));
    props["Type"] = "wifi";
    props["IPv4"] = QVariantMap{{"Address", "192.0.2.1"}};
    assert(!WlanLink::snapshot(props).at(4));
}
