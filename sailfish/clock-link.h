// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QThread>

class ClockLink : public QThread {
public:
    ~ClockLink() override;
    enum Kind { Stopwatch, Countdown, Alarm };
    void follow(const QString& phoneRoot, const QString& watchRoot, Kind kind);
private:
    void run() override;
    QString paths[2];
    Kind kind = Stopwatch;
};
