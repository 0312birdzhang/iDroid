// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QByteArray>
#include <QtEndian>
#include <cstring>

// Packed IDLC from kernel/sensors.h. Keep QGeoPositionInfo out of the wire format.
namespace LocationReport {
inline int demand(bool active, quint32 requested) {
    return active ? int(qMin(2u, requested)) : 0;
}

struct Fix {
    double latitude, longitude;
    float altitude, horizontal, vertical, speed, course;
    qint64 whenMs;
};

struct Filter {
    qint64 lastMs = 0, preciseMs = 0;
    QByteArray encode(const Fix& fix, qint64 nowMs, qint64 uptimeNs) {
        const auto age = nowMs - fix.whenMs;
        if (fix.whenMs <= lastMs || age < -5000 || age > 10000 ||
            !qIsFinite(fix.latitude) || !qIsFinite(fix.longitude) || qAbs(fix.latitude) > 90 ||
            qAbs(fix.longitude) > 180 || !qIsFinite(fix.horizontal) || fix.horizontal <= 0 ||
            (preciseMs && fix.whenMs - preciseMs <= 3000 && fix.horizontal > 60)) return {};
        const qint64 timestamp = uptimeNs - qMax<qint64>(age, 0) * 1000000;
        if (timestamp <= 0) return {};
        lastMs = fix.whenMs;
        if (fix.horizontal <= 25) preciseMs = lastMs;
        QByteArray out("IDLC", 4);
        auto appendFloat = [&](float f) {
            quint32 bits;
            std::memcpy(&bits, &f, sizeof bits);
            bits = qToLittleEndian(bits);
            out.append(reinterpret_cast<const char*>(&bits), sizeof bits);
        };
        for (double d : {fix.latitude, fix.longitude}) {
            quint64 bits;
            std::memcpy(&bits, &d, sizeof bits);
            bits = qToLittleEndian(bits);
            out.append(reinterpret_cast<const char*>(&bits), sizeof bits);
        }
        appendFloat(qIsFinite(fix.altitude) ? fix.altitude : float(qQNaN()));
        appendFloat(fix.horizontal);
        appendFloat(qIsFinite(fix.vertical) && fix.vertical >= 0 ? fix.vertical : -1);
        appendFloat(qIsFinite(fix.speed) && fix.speed >= 0 ? fix.speed : -1);
        appendFloat(qIsFinite(fix.course) && fix.course >= 0 && fix.course < 360 ? fix.course : -1);
        const auto stamp = qToLittleEndian(timestamp);
        out.append(reinterpret_cast<const char*>(&stamp), sizeof stamp);
        return out;
    }
};
} // namespace LocationReport
