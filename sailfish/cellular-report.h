// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QVariantMap>

// kernel/cellular.h and CellularMapping.java. IDCL is followed by two 64-byte
// records. Never pass subscriber numbers, SIM identifiers or modem paths.
namespace CellularReport {
inline QByteArray empty() { return QByteArray("IDCL") + QByteArray(128, 0); }

inline void set(QByteArray& data, int slot, const QVariantMap& network) {
    if (slot < 0 || slot >= 2 || data.size() != 132) return;
    const int start = 4 + 64 * slot;
    data.replace(start, 64, QByteArray(64, 0));
    const QString status = network.value("Status").toString();
    if (status.isEmpty()) return;
    if (status != "registered" && status != "roaming") {
        data[start] = 2;
        return;
    }
    data[start] = 5;
    bool ok;
    const int strength = network.value("Strength").toInt(&ok);
    if (ok && strength >= 0 && strength <= 100) data[start + 1] = char((strength + 24) / 25);
    const QString tech = network.value("Technology").toString().toLower();
    if (tech == "nr" || tech == "5g" || tech == "nr5g") data[start + 2] = 10;
    else if (tech == "lte" || tech == "lte_ca") data[start + 2] = 6;
    else if (tech == "umts" || tech.startsWith("hs") || tech == "wcdma") data[start + 2] = 4;
    else if (tech == "edge") data[start + 2] = 3;
    else if (tech == "gsm" || tech == "gprs") data[start + 2] = 2;
    const QByteArray name = network.value("Name").toString().trimmed().toUtf8();
    int length = qMin(60, name.size());
    while (length && length < name.size() && (name.at(length) & 0xc0) == 0x80) --length;
    data.replace(start + 3, length, name.left(length));
}
} // namespace CellularReport
