// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio-link.h"
#include <QDebug>
#include <QtEndian>
#include <algorithm>
#include <sys/socket.h>
#include <unistd.h>

AudioLink::AudioLink(const QString& executable) : program(executable) {
    socket.setReadBufferSize(128 * 1024);
    retry.setInterval(1000);
    idle.setSingleShot(true);
    idle.setInterval(1500);
    connect(&retry, &QTimer::timeout, this, &AudioLink::connectSpeaker);
    connect(&idle, &QTimer::timeout, this, &AudioLink::silence);
    connect(&socket, &QLocalSocket::connected, this, [this] {
        ucred peer{};
        socklen_t length = sizeof peer;
        if (getsockopt(socket.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &peer, &length) || peer.uid != getuid()) {
            socket.abort();
            return;
        }
        retry.stop();
        rate = 0;
        pending.clear();
    });
    connect(&socket, &QLocalSocket::readyRead, this, &AudioLink::receive);
    connect(&socket, &QLocalSocket::disconnected, this, [this] {
        silence();
        if (!endpoint.isEmpty()) retry.start();
    });
}

AudioLink::~AudioLink() { stop(); }

void AudioLink::start(const QString& path, bool background) {
    stop();
    endpoint = path;
    allowBackground = background;
    if (!endpoint.isEmpty()) {
        retry.start();
        connectSpeaker();
    }
}

void AudioLink::stop() {
    endpoint.clear();
    retry.stop();
    socket.abort();
    silence();
}

void AudioLink::connectSpeaker() {
    if (socket.state() == QLocalSocket::UnconnectedState) socket.connectToServer(endpoint, QIODevice::ReadOnly);
}

void AudioLink::foreground(bool active) {
    inFront = active;
    if (!active && !allowBackground) silence();
}

void AudioLink::silence() {
    idle.stop();
    if (player) {
        auto* old = player;
        player = nullptr;
        old->closeWriteChannel();
        QTimer::singleShot(150, old, &QProcess::kill);
    }
    setPlaying(false);
}

void AudioLink::setPlaying(bool value) {
    if (playing == value) return;
    playing = value;
    emit playingChanged(value);
}

void AudioLink::receive() {
    // IDAU in kernel/hostlink.h. The socket is a byte stream, including the header.
    if (!rate) {
        if (socket.bytesAvailable() < 16) return;
        const QByteArray header = socket.read(16);
        const auto* bytes = reinterpret_cast<const uchar*>(header.constData());
        if (header.size() != 16 || !header.startsWith("IDAU")) { socket.abort(); return; }
        rate = int(qFromLittleEndian<quint32>(bytes + 4));
        channels = int(qFromLittleEndian<quint32>(bytes + 8));
        bits = int(qFromLittleEndian<quint32>(bytes + 12));
        if (rate < 8000 || rate > 192000 || channels < 1 || channels > 2 || (bits != 16 && bits != 32)) {
            socket.abort();
            return;
        }
        qInfo() << "iFish speaker Hz, channels, bits" << rate << channels << bits;
    }
    pending += socket.readAll();
    const int frame = channels * bits / 8;
    const int count = pending.size() / frame * frame;
    if (!count) return;
    const QByteArray pcm = pending.left(count);
    pending.remove(0, count);
    if (!inFront && !allowBackground) return;
    // Keep draining while muted. Drop whole sample frames above 150 ms of backlog.
    if (player && player->bytesToWrite() > rate * frame * 15 / 100) return;
    const bool sound = std::any_of(pcm.cbegin(), pcm.cend(), [](char b) { return b != 0; });
    if (!player) {
        if (!sound) return;
        auto* output = new QProcess(this);
        player = output;
        output->setProcessChannelMode(QProcess::ForwardedErrorChannel);
        connect(output, &QProcess::started, this, [this, output] {
            if (output == player && idle.isActive()) setPlaying(true);
        });
        connect(output, &QProcess::errorOccurred, this, [output] {
            qWarning() << "iFish audio" << output->errorString();
        });
        connect(output, &QProcess::stateChanged, this, [this, output](QProcess::ProcessState state) {
            if (state != QProcess::NotRunning) return;
            output->deleteLater();
            if (output == player) {
                player = nullptr;
                silence();
            }
        });
        output->start(program, {"--playback", "--raw", "--client-name=iFish", "--stream-name=iOS",
            "--property=media.role=music", "--latency-msec=60", "--rate=" + QString::number(rate),
            "--channels=" + QString::number(channels), bits == 16 ? "--format=s16le" : "--format=float32le"},
            QIODevice::WriteOnly);
    }
    if (!player || player->write(pcm) < 0) return;
    if (sound) {
        if (player->state() == QProcess::Running) setPlaying(true);
        idle.start();
    }
}
