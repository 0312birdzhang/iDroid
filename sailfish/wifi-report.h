// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QtEndian>

// kernel/wifi.h. Reuse only the checked, currently associated ConnMan service.
// No CarPlay route is reported until a separate, scoped session is negotiated.
namespace WifiReport {
inline void put(QByteArray& into, int offset, quint32 value) {
    const auto word = qToLittleEndian(value);
    into.replace(offset, sizeof word, reinterpret_cast<const char*>(&word), sizeof word);
}
inline QByteArray encode(const QByteArray& snapshot, quint32 mask, quint32 gateway, uchar security,
                         bool powered, quint32 sequence) {
    QByteArray out(100, 0);
    out.replace(0, 4, "IDWF");
    out.replace(88, 4, "IDWS");
    put(out, 92, sequence);
    const bool associated = snapshot.size() >= 64 && snapshot[4] == 1 &&
        uchar(snapshot[5]) > 0 && uchar(snapshot[5]) <= 32;
    put(out, 4, powered || associated);
    if (!associated) return out;
    const auto* row = reinterpret_cast<const uchar*>(snapshot.constData());
    put(out, 8, 1);
    put(out, 12, qFromBigEndian<quint32>(row + 48));
    put(out, 16, qFromBigEndian<quint32>(row + 44));
    out.replace(24, 4, snapshot.mid(56, 4));
    put(out, 28, qbswap(mask));
    put(out, 32, qbswap(gateway));
    put(out, 36, row[5]);
    out.replace(40, 38, snapshot.mid(6, 38));
    out[78] = char(security);
    if (snapshot.size() < 192) return out;
    put(out, 96, 1);
    QByteArray entry(564, 0);
    entry.replace(0, 8, out.mid(12, 8));
    entry[10] = char(security);
    entry[11] = snapshot[5];
    entry.replace(12, 38, snapshot.mid(6, 38));
    return out + entry;
}
} // namespace WifiReport
