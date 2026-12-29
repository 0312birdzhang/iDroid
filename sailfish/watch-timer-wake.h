// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QProcess>
#include <QTimer>
#include <functional>

// Observe watchOS only. The panel decides whether to send a guest HID wake.
class WatchTimerWake : public QObject {
public:
    ~WatchTimerWake() override;
    bool start(const QString& root, const QString& fwprep, std::function<void()> wake);
private:
    void changed();
    void check();
    int fd = -1;
    QString path, tool;
    std::function<void()> callback;
    QTimer debounce, timeout;
    QProcess parser;
    qint64 last = 0;
    bool pending = false;
};
