// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QProcess>

class IpaInstaller : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
public:
    IpaInstaller();
    QString status() const { return message; }
    bool available() const { return !root.isEmpty(); }
    bool busy() const { return process.state() != QProcess::NotRunning; }
    void setRoot(const QString& directory);
    Q_INVOKABLE void installIpa(const QString& path);

signals:
    void changed();

private:
    void pollResult();
    void report(const QString& text);
    QProcess process;
    QString root, name, job, message;
};
