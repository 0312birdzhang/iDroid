// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QLocalServer>

class QGeoPositionInfo;
class QGeoPositionInfoSource;
class QGeoSatelliteInfoSource;
class QLocalSocket;

class LocationLink : public QObject {
public:
    LocationLink();
    ~LocationLink() override;

    bool listen(const QString& path);
    void close();
    void setActive(bool value);

private:
    void acceptConnections();
    void updateReceiver();
    void sendPosition(const QGeoPositionInfo& position);

    QLocalServer server;
    QLocalSocket* client = nullptr;
    QGeoPositionInfoSource* receiver = nullptr;
    QGeoSatelliteInfoSource* satellites = nullptr;
    int satellitesInUse = 0;
    qint64 lastTimestamp = 0;
    bool active = false;
    bool receiving = false;
};
