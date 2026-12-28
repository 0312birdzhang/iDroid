// SPDX-License-Identifier: GPL-3.0-or-later

#include "location-link.h"

#include <QDateTime>
#include <QGeoPositionInfoSource>
#include <QGeoSatelliteInfo>
#include <QGeoSatelliteInfoSource>
#include <QLocalSocket>
#include <QtMath>

#include <sys/socket.h>
#include <unistd.h>
#include <time.h>

namespace {

QByteArray coordinate(double value, int degreeDigits) {
    // Keep rounding at the minute boundary from emitting a value of 60 minutes.
    const auto minutes = qRound64(qAbs(value) * 600000);
    const auto degrees = QByteArray::number(minutes / 600000).rightJustified(degreeDigits, '0');
    return degrees + QByteArray::number(minutes / 10000 % 60).rightJustified(2, '0')
        + '.' + QByteArray::number(minutes % 10000).rightJustified(4, '0');
}

QByteArray sentence(const QByteArray& body) {
    unsigned char checksum = 0;
    for (const char ch : body) checksum ^= static_cast<unsigned char>(ch);
    return '$' + body + '*' + QByteArray::number(checksum, 16).rightJustified(2, '0').toUpper() + "\r\n";
}

} // namespace

LocationLink::LocationLink() {
    server.setSocketOptions(QLocalServer::UserAccessOption);
    connect(&server, &QLocalServer::newConnection, this, &LocationLink::acceptConnections);
}

LocationLink::~LocationLink() {
    close();
}

bool LocationLink::listen(const QString& path) {
    unified = path == "--idlc";
    if (!receiver) {
        receiver = QGeoPositionInfoSource::createDefaultSource(this);
        if (!receiver) return false;
        receiver->setPreferredPositioningMethods(QGeoPositionInfoSource::SatellitePositioningMethods);
        receiver->setUpdateInterval(qMax(1000, receiver->minimumUpdateInterval()));
        connect(receiver, &QGeoPositionInfoSource::positionUpdated, this, &LocationLink::sendPosition);
        if (unified) return true;
        satellites = QGeoSatelliteInfoSource::createDefaultSource(this);
        if (satellites) {
            connect(satellites, &QGeoSatelliteInfoSource::satellitesInUseUpdated, this,
                [this](const QList<QGeoSatelliteInfo>& info) { satellitesInUse = info.size(); });
        }
    }
    return server.listen(path);
}

void LocationLink::close() {
    demand = 0;
    server.close();
    QLocalSocket* old = client;
    client = nullptr;
    if (old) old->abort();
    updateReceiver();
}

void LocationLink::setDemand(int level) {
    if (level == demand) return;
    demand = level;
    if (unified && demand) {
        const auto methods = receiver->supportedPositioningMethods();
        const auto preferred = demand == 1 ? QGeoPositionInfoSource::NonSatellitePositioningMethods
                                           : QGeoPositionInfoSource::SatellitePositioningMethods;
        receiver->setPreferredPositioningMethods(methods & preferred ? preferred : QGeoPositionInfoSource::AllPositioningMethods);
    }
    updateReceiver();
}

void LocationLink::acceptConnections() {
    while (auto* peer = server.nextPendingConnection()) {
        ucred credentials{};
        socklen_t size = sizeof credentials;
        if (client || getsockopt(peer->socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &credentials, &size) != 0
            || credentials.uid != getuid()) {
            peer->abort();
            peer->deleteLater();
            continue;
        }
        client = peer;
        connect(peer, &QLocalSocket::disconnected, this, [this, peer] {
            if (client == peer) {
                client = nullptr;
                updateReceiver();
            }
            peer->deleteLater();
        });
        // This is a read-only stream from the guest's point of view.
        connect(peer, &QLocalSocket::readyRead, peer, &QLocalSocket::abort);
        updateReceiver();
    }
}

void LocationLink::updateReceiver() {
    if (!receiver) return;
    const bool wanted = demand && (unified || client);
    if (receiving == wanted) return;
    receiving = wanted;
    if (wanted) {
        if (satellites) satellites->startUpdates();
        receiver->startUpdates();
    } else {
        receiver->stopUpdates();
        if (satellites) satellites->stopUpdates();
        satellitesInUse = 0;
        lastTimestamp = 0;
        filter = LocationReport::Filter{};
    }
}

void LocationLink::sendPosition(const QGeoPositionInfo& position) {
    if (!receiving || !position.isValid()) return;
    if (unified) {
        timespec now{};
        if (clock_gettime(CLOCK_BOOTTIME, &now)) return;
        const auto point = position.coordinate();
        const LocationReport::Fix fix{point.latitude(), point.longitude(), float(point.altitude()),
            float(position.attribute(QGeoPositionInfo::HorizontalAccuracy)),
            float(position.attribute(QGeoPositionInfo::VerticalAccuracy)),
            float(position.attribute(QGeoPositionInfo::GroundSpeed)),
            float(position.attribute(QGeoPositionInfo::Direction)), position.timestamp().toMSecsSinceEpoch()};
        const auto record = filter.encode(fix, QDateTime::currentMSecsSinceEpoch(),
            qint64(now.tv_sec) * 1000000000 + now.tv_nsec);
        // One atomic pipe write. The parent checks foreground status again before forwarding.
        if (!record.isEmpty() && write(STDOUT_FILENO, record.constData(), record.size()) != record.size())
            setDemand(0);
        return;
    }
    if (!client || client->bytesToWrite()) return;
    const auto utc = position.timestamp().toUTC();
    const auto timestamp = utc.toMSecsSinceEpoch();
    const auto age = timestamp - QDateTime::currentMSecsSinceEpoch();
    if (age > 5000 || age < -10000 || timestamp <= lastTimestamp) return;
    const auto fix = position.coordinate();
    const QByteArray time = utc.toString(QStringLiteral("hhmmss.zzz")).toLatin1();
    const QByteArray date = utc.toString(QStringLiteral("ddMMyy")).toLatin1();
    const QByteArray point = coordinate(fix.latitude(), 2) + (fix.latitude() < 0 ? ",S," : ",N,")
        + coordinate(fix.longitude(), 3) + (fix.longitude() < 0 ? ",W" : ",E");
    QByteArray report;
    if (fix.type() == QGeoCoordinate::Coordinate3D) {
        const QByteArray used = satellitesInUse > 0 ? QByteArray::number(qMin(satellitesInUse, 99)) : QByteArray();
        report = sentence("GPGGA," + time + ',' + point + ",1," + used + ",,"
            + QByteArray::number(fix.altitude(), 'f', 2) + ",M,,M,,");
    }
    const double speed = position.attribute(QGeoPositionInfo::GroundSpeed);
    const double direction = position.attribute(QGeoPositionInfo::Direction);
    const auto knots = qIsFinite(speed) && speed >= 0 ? QByteArray::number(speed * 3600 / 1852, 'f', 2) : QByteArray();
    const auto course = qIsFinite(direction) && direction >= 0 && direction < 360
        ? QByteArray::number(direction, 'f', 2) : QByteArray();
    report += sentence("GPRMC," + time + ",A," + point + ',' + knots + ',' + course + ',' + date + ",,,A");
    if (client->write(report) == report.size()) lastTimestamp = timestamp;
}
