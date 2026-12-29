// SPDX-License-Identifier: GPL-3.0-or-later
#include "clock-link.h"
#include "clock-pair.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QLocalSocket>
#include <sys/socket.h>
#include <unistd.h>

namespace {
double now() { return QDateTime::currentMSecsSinceEpoch() / 1000.0 - 978307200.; }

bool attach(QLocalSocket& socket, const QString& path) {
    if (QFileInfo(path).canonicalFilePath() != path) return false;
    socket.setReadBufferSize(2048);
    socket.connectToServer(path);
    if (!socket.waitForConnected(300)) return false;
    ucred peer{};
    socklen_t len = sizeof peer;
    return !getsockopt(socket.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &peer, &len) && peer.uid == getuid();
}

template<class T> bool exchange(QLocalSocket& socket, const T& request, T& response) {
    QElapsedTimer elapsed;
    elapsed.start();
    const int bytes = sizeof request;
    if (socket.write(reinterpret_cast<const char*>(&request), bytes) != bytes) return false;
    while (socket.bytesAvailable() < bytes) {
        const int left = 450 - int(elapsed.elapsed());
        if (left <= 0 || !socket.waitForReadyRead(left)) return false;
    }
    return socket.read(reinterpret_cast<char*>(&response), bytes) == bytes;
}

template<class T> void relay(QLocalSocket (&socket)[2], int interval) {
    ClockPair::Pair<T> pair;
    auto* thread = QThread::currentThread();
    while (!thread->isInterruptionRequested()) {
        T samples[2];
        QElapsedTimer age;
        age.start();
        if (!exchange(socket[0], T{}, samples[0]) || !exchange(socket[1], T{}, samples[1]) || age.elapsed() > 950) return;
        const int to = pair.target(samples, now());
        if (to >= 0 && !thread->isInterruptionRequested()) {
            T reply;
            const auto request = samples[to].request(samples[1 - to], now());
            if (!exchange(socket[to], request, reply) || !pair.confirm(samples, to, reply, now())) return;
        }
        QThread::msleep(interval);
    }
}
} // namespace

ClockLink::~ClockLink() {
    requestInterruption();
    wait();
}

void ClockLink::follow(const QString& phoneRoot, const QString& watchRoot, bool timer) {
    countdown = timer;
    const QString suffix = timer ? "/private/var/tmp/idroid-countdown.sock" : "/private/var/tmp/idroid-native-clock.sock";
    paths[0] = phoneRoot + suffix;
    paths[1] = watchRoot + suffix;
    start();
}

void ClockLink::run() {
    while (!isInterruptionRequested()) {
        if (QFileInfo::exists(paths[0]) && QFileInfo::exists(paths[1])) {
            QLocalSocket sockets[2];
            if (attach(sockets[0], paths[0]) && attach(sockets[1], paths[1])) {
                if (countdown) relay<ClockPair::Countdown>(sockets, 500);
                else relay<ClockPair::Stopwatch>(sockets, 100);
            }
        }
        for (int i = 0; i < 10 && !isInterruptionRequested(); ++i) msleep(100);
    }
}
