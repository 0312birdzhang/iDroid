// SPDX-License-Identifier: GPL-3.0-or-later
#include "../alarm-pair.h"
#include "../clock-link.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <cassert>

using namespace Alarms;

// Two synthetic roots. Confirm a split reply, then change the source during
// the removal grace period. No delete or reverse write may survive reconnect.
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    assert(dir.isValid());
    QString home[2] = {dir.path() + "/p", dir.path() + "/w"};
    QLocalServer servers[2];
    int connections[2]{}, reads[2]{}, writes = 0;
    List state[2];
    QElapsedTimer grace;
    for (int i = 0; i < 2; ++i) {
        const auto path = home[i] + "/private/var/tmp";
        assert(QDir().mkpath(path));
        assert(servers[i].listen(path + "/idroid-alarm.sock"));
        QObject::connect(&servers[i], &QLocalServer::newConnection, [&, i] {
            auto* socket = servers[i].nextPendingConnection();
            ++connections[i];
            QObject::connect(socket, &QLocalSocket::readyRead, [&, i, socket] {
                if (socket->bytesAvailable() < qint64(sizeof(Request))) return;
                Request q;
                assert(socket->read(reinterpret_cast<char*>(&q), sizeof q) == sizeof q);
                assert(q.magic == Magic);
                auto& list = state[i];
                if (q.op == Read) {
                    const int n = ++reads[i];
                    if (i == 0 && n == 2) {
                        list.count = 1;
                        list.rows[0].id.low = 101;
                        list.rows[0].value = 530;
                    } else if (i == 0 && n == 4) {
                        list.count = 0;
                        grace.start();
                    } else if (i == 0 && n == 5) {
                        assert(grace.isValid() && grace.elapsed() >= 290);
                        list.count = 1;
                    } else if (i == 1 && connections[i] > 1 && n > 4) {
                        list.count = 0;
                    }
                } else {
                    const double now = QDateTime::currentMSecsSinceEpoch() / 1000. - 978307200.;
                    assert(i == 1 && ++writes == 1 && q.op == Add && reads[0] == 3);
                    assert(q.deadline >= now && q.deadline <= now + 1.1 && q.desired == 530);
                    list.count = 1;
                    list.rows[0].id.low = 202;
                    list.rows[0].value = q.desired;
                }
                const QByteArray bytes(reinterpret_cast<const char*>(&list), sizeof list);
                socket->write(bytes.left(12));
                QTimer::singleShot(10, socket, [socket, bytes] { socket->write(bytes.mid(12)); });
            });
        });
    }
    ClockLink link;
    link.follow(home[0], home[1], ClockLink::Alarm);
    for (int n = 0; n < 700 && reads[1] < 6; ++n) QTest::qWait(10);
    assert(connections[0] >= 2 && connections[1] >= 2 && reads[1] >= 6 && writes == 1);
    link.requestInterruption();
    QTest::qWait(50);
}
