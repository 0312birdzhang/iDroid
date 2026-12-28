// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QSize>
#include <QSet>

#include <array>

class QLocalServer;
class QLocalSocket;
class QTimer;
struct _GstElement;
struct _GstBus;

class CameraLink : public QObject {
public:
    CameraLink();
    ~CameraLink() override;

    QJsonObject discover();
    bool listen(const QString& path);
    void setVisible(bool visible);

private:
    struct Lens {
        int index = -1;
        int rotation = 0;
    };

    void acceptConnections();
    void readRequest(QLocalSocket* peer);
    bool startStream(const Lens& lens);
    void stopStream();
    void sendFrame();
    void meter(const QByteArray& command);
    void readZoom(QLocalSocket* peer);

    QLocalServer* server;
    QTimer* frameTimer;
    QLocalSocket* client = nullptr;
    std::array<Lens, 2> lenses;
    _GstElement* pipeline = nullptr;
    _GstElement* source = nullptr;
    QSet<QLocalSocket*> zoomPeers;
    bool rear = false;
    float maxZoom = 1;
    _GstElement* sink = nullptr;
    _GstBus* bus = nullptr;
    QElapsedTimer frameDeadline;
    QSize streamSize;
    int rotation = 0;
    int pendingPhotos = 0;
    unsigned previews = 0;
    unsigned photos = 0;
    bool visible = true;
};
