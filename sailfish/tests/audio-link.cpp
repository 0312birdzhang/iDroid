// SPDX-License-Identifier: GPL-3.0-or-later
#include "../audio-link.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QLocalServer>
#include <QFile>
#include <QTest>
#include <cassert>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (app.arguments().contains("--playback")) {
        QFile input, output(qgetenv("IFISH_TEST_PCM"));
        if (!input.open(stdin, QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly | QIODevice::Append)) return 1;
        output.write(input.readAll());
        return 0;
    }
    QTemporaryDir tmp;
    assert(tmp.isValid());
    QFile result(tmp.path() + "/pcm");
    qputenv("IFISH_TEST_PCM", result.fileName().toUtf8());
    QLocalServer server;
    assert(server.listen(tmp.path() + "/socket"));
    AudioLink link(app.applicationFilePath());
    int changes = 0;
    QObject::connect(&link, &AudioLink::playingChanged, [&](bool on) { assert(on == (++changes % 2 != 0)); });
    const auto header = QByteArray::fromHex("4944415580bb00000200000010000000");
    const auto frame = QByteArray::fromHex("11223344");
    for (bool background : {false, true}) {
        link.start(server.fullServerName(), background);
        assert(server.waitForNewConnection(1000));
        auto* peer = server.nextPendingConnection();
        const int before = changes;
        peer->write(header.left(6));
        QTest::qWait(20);
        peer->write(header.mid(6) + QByteArray(8, 0) + frame.left(3));
        QTest::qWait(20);
        assert(changes == before);
        link.foreground(true);
        peer->write(frame.right(1));
        for (int i = 0; changes == before && i < 100; ++i) QTest::qWait(10);
        assert(changes == before + 1);
        link.foreground(false);
        peer->write(frame);
        QTest::qWait(30);
        assert(changes == before + (background ? 1 : 2));
        peer->disconnectFromServer();
        QTest::qWait(100);
        assert(changes == before + 2);
        link.stop();
    }
    assert(result.open(QIODevice::ReadOnly));
    assert(result.readAll() == frame.repeated(3));
}
