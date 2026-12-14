// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QProcess>
#include <QTimer>

class IpaInstaller : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
public:
    IpaInstaller();
    QString status() const { return message; }
    bool busy() const { return root.isEmpty() || process.state() != QProcess::NotRunning; }
    void setRoot(const QString& directory);
    Q_INVOKABLE void installIpa(const QString& path);

signals:
    void changed();

private:
    void pollResult();
    void report(const QString& text);
    QProcess process;
    QTimer timer;
    QString root, name, job, message;
};
