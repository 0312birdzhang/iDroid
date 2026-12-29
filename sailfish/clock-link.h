// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QThread>

class ClockLink : public QThread {
public:
    ~ClockLink() override;
    void follow(const QString& phoneRoot, const QString& watchRoot, bool countdown);
private:
    void run() override;
    QString paths[2];
    bool countdown = false;
};
