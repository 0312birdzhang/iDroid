// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QLocalServer>
#include "location-report.h"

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
    void setDemand(int level);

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
    LocationReport::Filter filter;
    bool unified = false;
    int demand = 0;
    bool receiving = false;
};
