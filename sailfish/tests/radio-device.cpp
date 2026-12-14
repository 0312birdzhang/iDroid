// SPDX-License-Identifier: GPL-3.0-or-later
#include "../radio-link.h"
#include "../wlan-link.h"
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    QProcessEnvironment env;
    RadioLink radio;
    WlanLink wlan;
    if (!dir.isValid() || !radio.start(env)) return 1;
    wlan.start(dir.path());
    for (int pass = 0; pass < 2; ++pass) {
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        int n = snprintf(addr.sun_path+1, sizeof(addr.sun_path)-1, "dev.idroid.panel.radio.%u", getuid());
        int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (connect(fd, reinterpret_cast<sockaddr*>(&addr), offsetof(sockaddr_un,sun_path)+1+n)) return 2;
        // Enable incoming iAP, then exercise a fragmented outbound request (unsupported).
        if (write(fd, "\015\007", 2) != 2) return 3;
        QTimer::singleShot(300, &app, &QCoreApplication::quit);
        app.exec();
        if (send(fd, "abcdef", 6, MSG_NOSIGNAL) != 6) return 4;
        QTimer::singleShot(500, &app, &QCoreApplication::quit);
        app.exec();
        char reply[14];
        if (recv(fd, reply, sizeof reply, MSG_DONTWAIT) != 14 ||
            QByteArray(reply,14) != QByteArray::fromHex("04030b0401006162636465660100")) return 5;
        close(fd);
        QTimer::singleShot(300, &app, &QCoreApplication::quit);
        app.exec();
        qInfo("Radio cycle passed");
    }
    QFile state(dir.path()+"/wlan-state");
    if (!state.open(QIODevice::ReadOnly)) return 6;
    auto data = state.readAll();
    wlan.stop();
    radio.stop();
    if ((data.size() != 64 && data.size() != 192) || !data.startsWith("WIF1") || !data.at(4) || state.exists()) return 7;
    qInfo("Connected WIF1 and cleanup passed");
}
