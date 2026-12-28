// SPDX-License-Identifier: GPL-3.0-or-later
#include "../camera-controls.h"
#include <QBuffer>
#include <cassert>

int main() {
    using namespace CameraControls;
    const QByteArray point = QByteArray::fromHex("80050002d0");
    const QByteArray zoom = QByteArray::fromHex("0100002040");
    assert(encodeZoom(2.5f) == zoom.mid(1));
    assert(decodeZoom(zoom) == 2.5f);
    QBuffer socket;
    assert(socket.open(QIODevice::ReadOnly));
    socket.buffer().append(QByteArray::fromHex("05060f"));
    assert(next(socket).toHex() == "05");
    assert(next(socket).isEmpty());
    socket.buffer().append(char(30)).append(point.left(3));
    assert(next(socket).toHex() == "060f1e");
    assert(next(socket).isEmpty());
    socket.buffer().append(point.mid(3) + QByteArray::fromHex("0260010304") + zoom.left(4));
    assert(next(socket) == point);
    for (auto c : QByteArray::fromHex("0260010304")) assert(next(socket) == QByteArray(1, c));
    assert(next(socket, true).isEmpty());
    socket.buffer().append(zoom.right(1));
    assert(next(socket, true) == zoom);
    assert(region({1280,720}, 0, point) == QRect(0,0,90,90));
    assert(region({1280,720}, 90, point) == QRect(0,1190,90,90));
    assert(region({1280,720}, 180, point) == QRect(1190,630,90,90));
    assert(region({1280,720}, 270, point) == QRect(630,0,90,90));
    assert(region({1280,720}, 0, QByteArray::fromHex("ff02800168")) == QRect(870,450,90,90));
}
