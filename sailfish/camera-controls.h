// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QIODevice>
#include <QRect>
#include <QtEndian>
#include <cstring>

namespace CameraControls {
// Stream framing from guest/camera/provider.m and CameraLink.java. Leave incomplete
// crop, frame rate and zoom commands in the socket for the next readyRead.
inline QByteArray next(QIODevice& peer, bool zoom = false) {
    const auto first = peer.peek(1);
    if (first.isEmpty()) return {};
    const auto op = uchar(first[0]);
    const int length = (zoom || op >= 128) ? 5 : op == 6 ? 3 : 1;
    if (peer.bytesAvailable() < length) return {};
    return peer.read(length);
}

inline QByteArray encodeZoom(float value) {
    quint32 bits;
    std::memcpy(&bits, &value, sizeof bits);
    bits = qToLittleEndian(bits);
    return QByteArray(reinterpret_cast<const char*>(&bits), sizeof bits);
}

inline float decodeZoom(const QByteArray& packet) {
    const auto bits = qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(packet.constData() + 1));
    float value;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// Like CameraMetering.java, first locate the even-centred crop in the delivered
// image. Reverse copyPlane's rotation to address the unrotated viewfinder.
inline QRect region(QSize frame, int angle, const QByteArray& command) {
    if (command.size() != 5 || !frame.isValid()) return {};
    const auto* p = reinterpret_cast<const uchar*>(command.constData());
    const int w = qMin(frame.width(), int(qFromBigEndian<quint16>(p + 1)));
    const int h = qMin(frame.height(), int(qFromBigEndian<quint16>(p + 3)));
    if (!w || !h) return {};
    const int side = qMin(qMin(w, h), qMax(1, qMin(frame.width(), frame.height()) / 8));
    int x = (((frame.width() - w) / 2) & ~1) + qBound(0, qRound(w * ((p[0] >> 3) & 15) / 15.0 - side / 2.), w - side);
    int y = (((frame.height() - h) / 2) & ~1) + qBound(0, qRound(h * (p[0] & 7) / 7.0 - side / 2.), h - side);
    for (; angle > 0; angle -= 90) {
        const int oldX = x;
        x = y;
        y = frame.width() - oldX - side;
        frame.transpose();
    }
    return QRect(x, y, side, side);
}
} // namespace CameraControls
