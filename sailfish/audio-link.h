// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QLocalSocket>
#include <QProcess>
#include <QTimer>

class AudioLink : public QObject {
    Q_OBJECT
public:
    explicit AudioLink(const QString& executable = QStringLiteral("/usr/bin/pacat"));
    ~AudioLink() override;
    void start(const QString& path, bool background);
    void stop();
    void foreground(bool active);
signals:
    void playingChanged(bool playing);
private:
    void connectSpeaker();
    void receive();
    void silence();
    QLocalSocket socket;
    void setPlaying(bool value);
    QProcess* player = nullptr;
    const QString program;
    bool playing = false;
    QTimer retry, idle;
    QString endpoint;
    bool inFront = false, allowBackground = false;
    int rate = 0, channels = 0, bits = 0;
    QByteArray pending;
};
