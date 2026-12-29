// SPDX-License-Identifier: GPL-3.0-or-later
#include "../watch-timer-wake.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTest>
#include <cassert>

// Use the real fwprep parser on synthetic data without opening a guest root.
int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    assert(argc == 2);
    QTemporaryDir dir;
    const auto prefs = dir.path() + "/private/var/mobile/Library/Preferences";
    assert(dir.isValid() && QDir().mkpath(prefs));
    const auto path = prefs + "/com.apple.mobiletimerd.plist";
    WatchTimerWake wake;
    int calls = 0;
    assert(wake.start(dir.path(), QString::fromLocal8Bit(argv[1]), [&] { ++calls; }));
    const auto write = [&](QDateTime date, bool dismissed, bool replace) {
        const auto timestamp = "<date>" + date.toString(Qt::ISODate) + "</date>";
        const auto data = ("<?xml version=\"1.0\"?><plist version=\"1.0\"><dict>"
            "<key>MTAlarmLastTriggerDate</key>" + timestamp +
            "<key>MTAlarms</key><dict><key>MTAlarms</key><array><dict><key>$MTAlarm</key>"
            "<dict><key>MTAlarmFireDate</key>" + timestamp +
            (dismissed ? "<key>MTAlarmDismissDate</key>" + timestamp : QString()) +
            "</dict></dict></array></dict></dict></plist>").toUtf8();
        if (replace) {
            QSaveFile file(path);
            assert(file.open(QIODevice::WriteOnly) && file.write(data) == data.size() && file.commit());
        } else {
            QFile file(path);
            assert(file.open(QIODevice::WriteOnly) && file.write(data) == data.size());
        }
        QTest::qWait(450);
    };
    write(QDateTime::currentDateTimeUtc().addSecs(-60), false, false);
    write(QDateTime::currentDateTimeUtc().addSecs(60), false, true);
    write(QDateTime::currentDateTimeUtc(), true, true);
    assert(!calls);
    const auto event = QDateTime::currentDateTimeUtc();
    write(event, false, true);
    assert(calls == 1);
    write(event, false, false);
    assert(calls == 1);
    QTest::qWait(300);
    write(QDateTime::currentDateTimeUtc(), false, false);
    assert(calls == 2);
}
