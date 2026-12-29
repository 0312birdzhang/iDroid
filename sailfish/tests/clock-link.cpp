// SPDX-License-Identifier: GPL-3.0-or-later
#include "../clock-link.h"
#include "../clock-pair.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QLocalSocket>
#include <QLocalServer>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <cassert>

// Feed real Qt local sockets. The mock phone changes only after both reads of
// the idle state. The watch confirms the command, then the connection is lost.
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    assert(dir.isValid());
    QLocalServer server[2];
    QString homes[2] = {dir.path() + "/phone", dir.path() + "/watch"};
    int reads[2]{};
    int writes = 0;
    using ClockPair::Countdown;
    Countdown running;
    running.state = 3;
    running.value = QDateTime::currentMSecsSinceEpoch() / 1000. - 978307200 + 60;
    running.high = 42;
    running.duration = 60;
    for (int i = 0; i < 2; ++i) {
        const auto path = homes[i] + "/private/var/tmp";
        assert(QDir().mkpath(path));
        assert(server[i].listen(path + "/idroid-countdown.sock"));
        QObject::connect(&server[i], &QLocalServer::newConnection, [&, i] {
            auto* socket = server[i].nextPendingConnection();
            QObject::connect(socket, &QLocalSocket::readyRead, [&, i, socket] {
                if (socket->bytesAvailable() < qint64(sizeof(Countdown))) return;
                Countdown request, response;
                assert(socket->read(reinterpret_cast<char*>(&request), sizeof request) == sizeof request);
                if (!request.change) {
                    if (++reads[i] > 1 && i == 0) response = running;
                } else {
                    assert(i == 1 && request.state == 0 && request.change == 3 && request.desired == running.value);
                    assert(++writes == 1);
                    response = running;
                    response.high = 123;
                }
                const QByteArray bytes(reinterpret_cast<const char*>(&response), sizeof response);
                socket->write(bytes.left(12));
                QTimer::singleShot(15, socket, [socket, bytes] { socket->write(bytes.mid(12)); });
            });
        });
    }
    ClockLink link;
    link.follow(homes[0], homes[1], ClockLink::Countdown);
    for (int i = 0; i < 200 && !writes; ++i) QTest::qWait(10);
    assert(writes == 1);
    QTest::qWait(80);
    for (auto* peer : server[1].findChildren<QLocalSocket*>()) peer->abort();
    QTest::qWait(2400);
    assert(reads[1] > 2 && writes == 1);
}
