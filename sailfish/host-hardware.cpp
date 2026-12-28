// SPDX-License-Identifier: GPL-3.0-or-later

#include "host-hardware.h"
#include "cellular-report.h"

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>

#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cstdlib>
#include <functional>
#include <memory>
#include <limits>

namespace {

constexpr quint32 batteryMagic = 0x54424449;  // IDBT, kernel/hostlink.h.
constexpr float gravity = 9.80665f;
constexpr float radiansPerDegree = 0.01745329252f;
const QString mce = QStringLiteral("com.nokia.mce");
const QString profiled = QStringLiteral("com.nokia.profiled");

QString readText(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromLatin1(file.readAll()).trimmed() : QString();
}

QString systemBattery() {
    const QDir supplies(QStringLiteral("/sys/class/power_supply"));
    for (const QFileInfo& entry : supplies.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString path = entry.absoluteFilePath() + QLatin1Char('/');
        if (readText(path + QStringLiteral("type")) == QStringLiteral("Battery")
            && readText(path + QStringLiteral("scope")) != QStringLiteral("Device")
            && !readText(path + QStringLiteral("capacity")).isEmpty())
            return path;
    }
    return {};
}

int batteryStatus(QString state) {
    // The upstream battery wire format uses BatteryManager's status numbers.
    state = state.toLower().replace(QLatin1Char(' '), QLatin1Char('-'));
    if (state == QStringLiteral("charging")) return 2;
    if (state == QStringLiteral("discharging")) return 3;
    if (state == QStringLiteral("not-charging")) return 4;
    if (state == QStringLiteral("full")) return 5;
    return 1;
}

void request(const QDBusConnection& bus, const QDBusMessage& call, QObject* owner,
             const std::function<void(const QVariant&)>& handle) {
    auto* watcher = new QDBusPendingCallWatcher(bus.asyncCall(call, 2000), owner);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, owner, [watcher, handle] {
        const QDBusMessage reply = watcher->reply();
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty())
            handle(reply.arguments().constFirst());
        watcher->deleteLater();
    });
}

} // namespace

HostHardware::HostHardware(QObject* parent) : QObject(parent) {
    batteryPoll.setInterval(10000);
    batteryRetry.setInterval(150);
    connect(&batteryPoll, &QTimer::timeout, this, &HostHardware::refreshBattery);
    connect(&batteryPoll, &QTimer::timeout, this, &HostHardware::refreshCellular);
    connect(&batteryRetry, &QTimer::timeout, this, &HostHardware::connectBattery);
    connect(&batterySocket, &QLocalSocket::connected, this, [this] {
        ucred peer{};
        socklen_t size = sizeof peer;
        if (getsockopt(batterySocket.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0
            || peer.uid != getuid()) {
            batterySocket.abort();
            return;
        }
        batteryRetry.stop();
        sendBattery();
        if (!cellularReport.isEmpty()) batterySocket.write(cellularReport);
    });
    connect(&batterySocket, &QLocalSocket::disconnected, this, [this] {
        if (!batteryPath.isEmpty()) batteryRetry.start();
    });

    auto bus = QDBusConnection::systemBus();
    const QString signalPath = QStringLiteral("/com/nokia/mce/signal");
    const QString signalInterface = QStringLiteral("com.nokia.mce.signal");
    bus.connect(mce, signalPath, signalInterface, QStringLiteral("display_status_ind"), this, SLOT(setDisplayState(QString)));
    bus.connect(mce, signalPath, signalInterface, QStringLiteral("battery_level_ind"), this, SLOT(setBatteryLevel(int)));
    bus.connect(mce, signalPath, signalInterface, QStringLiteral("battery_state_ind"), this, SLOT(setBatteryState(QString)));
    bus.connect(mce, signalPath, signalInterface, QStringLiteral("charger_state_ind"), this, SLOT(setChargerState(QString)));
    QDBusConnection::sessionBus().connect(profiled, QStringLiteral("/com/nokia/profiled"), profiled,
        QStringLiteral("profile_changed"), this, SLOT(refreshProfile()));

    connect(&accelerometer, &QSensor::readingChanged, this, [this] {
        const auto* r = accelerometer.reading();
        if (r) emit sensorSample(1, -r->x() / gravity, -r->y() / gravity, -r->z() / gravity);
    });
    connect(&gyroscope, &QSensor::readingChanged, this, [this] {
        const auto* r = gyroscope.reading();
        if (r) emit sensorSample(2, r->x() * radiansPerDegree, r->y() * radiansPerDegree, r->z() * radiansPerDegree);
    });
    connect(&magnetometer, &QSensor::readingChanged, this, [this] {
        const auto* r = magnetometer.reading();
        if (r) emit sensorSample(3, r->x() * 1e6, r->y() * 1e6, r->z() * 1e6);
    });
    connect(&light, &QSensor::readingChanged, this, [this] {
        const auto* r = light.reading();
        if (!r || !qIsFinite(r->lux())) return;
        // D65 white point when the device provides illuminance alone, as in AmbientLight.java.
        const float lux = qMax(0.f, float(r->lux()));
        emit sensorSample(6, 0.95047f * lux, lux, 1.08883f * lux);
    });
    connect(&orientation, &QSensor::readingChanged, this, [this] {
        const auto* r = orientation.reading();
        if (!r) return;
        switch (r->orientation()) {
        case QOrientationReading::TopUp: emit sensorSample(5, 1, 0, 0); break;
        case QOrientationReading::TopDown: emit sensorSample(5, 2, 0, 0); break;
        case QOrientationReading::RightUp: emit sensorSample(5, 3, 0, 0); break;
        case QOrientationReading::LeftUp: emit sensorSample(5, 4, 0, 0); break;
        case QOrientationReading::FaceUp: emit sensorSample(5, 5, 0, 0); break;
        case QOrientationReading::FaceDown: emit sensorSample(5, 6, 0, 0); break;
        default: break;
        }
    });
}

void HostHardware::start(const QString& socketPath, bool watch, bool cellular) {
    onWrist = watch;
    cellularEnabled = cellular && !watch;
    cellularReport = watch ? QByteArray() : CellularReport::empty();
    batteryPath = socketPath;
    powerSupply = systemBattery();
    if (!batteryPath.isEmpty()) {
        const auto bus = QDBusConnection::systemBus();
        const auto call = [](const char* method) {
            return QDBusMessage::createMethodCall(mce, QStringLiteral("/com/nokia/mce/request"),
                QStringLiteral("com.nokia.mce.request"), QString::fromLatin1(method));
        };
        request(bus, call("get_display_status"), this, [this](const QVariant& value) {
            if (!displayKnown) setDisplayState(value.toString());
        });
        request(bus, call("get_battery_level"), this, [this](const QVariant& value) { setBatteryLevel(value.toInt()); });
        request(bus, call("get_battery_state"), this, [this](const QVariant& value) { setBatteryState(value.toString()); });
        request(bus, call("get_charger_state"), this, [this](const QVariant& value) { setChargerState(value.toString()); });
        refreshBattery();
        refreshCellular();
        batteryPoll.start();
        batteryRetry.start();
        connectBattery();
    }
    refreshProfile();
}

void HostHardware::setDisplayState(const QString& state) {
    if (state != "on" && state != "dim" && state != "off") return;
    displayKnown = true;
    emit displayAwake(state != "off");
}

void HostHardware::stop() {
    ++cellularRequest;
    cellularEnabled = false;
    cellularReport.clear();
    batteryPath.clear();
    batteryPoll.stop();
    batteryRetry.stop();
    batterySocket.abort();
    batteryReport.clear();
    ++profileRequest;
    stopSensors();
}

void HostHardware::setBatteryLevel(int percent) {
    batteryLevel = percent;
    refreshBattery();
}

void HostHardware::setBatteryState(const QString& state) {
    batteryState = state;
    refreshBattery();
}

void HostHardware::setChargerState(const QString& state) {
    chargerState = state;
    refreshBattery();
}

void HostHardware::refreshBattery() {
    if (batteryPath.isEmpty()) return;
    const auto read = [this](const char* key) {
        return powerSupply.isEmpty() ? QString() : readText(powerSupply + QString::fromLatin1(key));
    };
    const auto number = [&read](const char* key, qint64 missing) {
        bool ok = false;
        const qint64 value = read(key).toLongLong(&ok);
        return ok ? value : missing;
    };

    const qint64 percent = batteryLevel >= 0 && batteryLevel <= 100 ? batteryLevel : number("capacity", -1);
    if (percent < 0 || percent > 100) return;
    const int mceStatus = batteryStatus(batteryState);
    // Match BatteryLink.java. Reporting the host charger puts a watch in Nightstand mode.
    const int status = onWrist ? 3 : (mceStatus == 1 ? batteryStatus(read("status")) : mceStatus);
    const bool plugged = !onWrist && (chargerState == QStringLiteral("on")
        || (chargerState != QStringLiteral("off") && (status == 2 || status == 4 || status == 5)));
    const qint32 current = qMin<qint64>(100000, std::abs(number("current_now", 0) / 1000));
    qint64 charge = number("charge_now", -1);
    if (charge < 0) {
        const qint64 full = number("charge_full", -1);
        if (full > 0) charge = (full / 100) * percent;
    }
    const auto unsignedField = [](qint64 value) {
        return qint32(qBound<qint64>(-1, value, std::numeric_limits<qint32>::max()));
    };
    const std::array<qint32, 10> fields = {{
        batteryMagic, qint32(percent), status, plugged ? 1 : 0, number("present", 1) != 0,
        qint32(qBound<qint64>(-2731, number("temp", 0), 2000)),
        qint32(qBound<qint64>(0, number("voltage_now", 0) / 1000, 100000)),
        status == 2 ? current : -current, unsignedField(charge < 0 ? -1 : charge / 1000),
        unsignedField(number("cycle_count", -1))
    }};
    QByteArray report(sizeof(fields), '\0');
    auto* bytes = reinterpret_cast<uchar*>(report.data());
    for (size_t i = 0; i < fields.size(); ++i) qToLittleEndian(fields[i], bytes + i * sizeof(qint32));
    if (batteryReport == report) return;
    batteryReport = report;
    sendBattery();
}

void HostHardware::sendBattery() {
    if (batterySocket.state() == QLocalSocket::ConnectedState && !batteryReport.isEmpty())
        batterySocket.write(batteryReport);
}

void HostHardware::publishCellular(const QByteArray& report) {
    if (cellularReport == report) return;
    cellularReport = report;
    if (batterySocket.state() == QLocalSocket::ConnectedState) batterySocket.write(report);
}

void HostHardware::refreshCellular() {
    if (!cellularEnabled) return;
    const auto generation = ++cellularRequest;
    const auto bus = QDBusConnection::systemBus();
    const auto call = QDBusMessage::createMethodCall("org.ofono", "/", "org.ofono.Manager", "GetModems");
    auto* query = new QDBusPendingCallWatcher(bus.asyncCall(call, 2000), this);
    connect(query, &QDBusPendingCallWatcher::finished, this, [this, bus, generation, query] {
        query->deleteLater();
        if (generation != cellularRequest) return;
        const auto reply = query->reply();
        QStringList paths;
        if (reply.signature() == "a(oa{sv})") {
            const auto a = reply.arguments().first().value<QDBusArgument>();
            a.beginArray();
            while (!a.atEnd()) {
                QDBusObjectPath path;
                QVariantMap props;
                a.beginStructure();
                a >> path >> props;
                a.endStructure();
                if (props.value("Online").toBool() && props.value("Interfaces").toStringList()
                        .contains("org.ofono.NetworkRegistration")) paths << path.path();
            }
            a.endArray();
        }
        if (paths.isEmpty()) { publishCellular(CellularReport::empty()); return; }
        paths.sort();
        // Publish a single snapshot even if the second modem replies first.
        struct Snapshot { QByteArray data = CellularReport::empty(); int remaining = 0; };
        auto snapshot = std::make_shared<Snapshot>();
        const int count = snapshot->remaining = qMin(2, paths.size());
        for (int slot = 0; slot < count; ++slot) {
            const auto get = QDBusMessage::createMethodCall("org.ofono", paths.at(slot),
                "org.ofono.NetworkRegistration", "GetProperties");
            auto* req = new QDBusPendingCallWatcher(bus.asyncCall(get, 2000), this);
            connect(req, &QDBusPendingCallWatcher::finished, this, [this, generation, snapshot, slot, req] {
                req->deleteLater();
                if (generation != cellularRequest) return;
                const auto r = req->reply();
                if (r.signature() == "a{sv}")
                    CellularReport::set(snapshot->data, slot, qdbus_cast<QVariantMap>(r.arguments().first()));
                if (--snapshot->remaining == 0) publishCellular(snapshot->data);
            });
        }
    });
}

void HostHardware::connectBattery() {
    if (!batteryPath.isEmpty() && batterySocket.state() == QLocalSocket::UnconnectedState)
        batterySocket.connectToServer(batteryPath);
}

void HostHardware::refreshProfile() {
    const quint64 generation = ++profileRequest;
    const QString path = QStringLiteral("/com/nokia/profiled");
    const auto bus = QDBusConnection::sessionBus();
    const auto setMode = [this, generation](bool ringing) {
        if (profileRequest != generation || ringer == int(ringing)) return;
        ringer = ringing;
        sendRinger();
    };
    request(bus, QDBusMessage::createMethodCall(profiled, path, profiled, QStringLiteral("get_profile")),
        this, [this, path, bus, setMode, generation](const QVariant& value) {
        if (profileRequest != generation || value.toString().isEmpty()) return;
        if (value.toString() == QStringLiteral("silent")) {
            setMode(false);
            return;
        }
        auto call = QDBusMessage::createMethodCall(profiled, path, profiled, QStringLiteral("get_value"));
        call << value.toString() << QStringLiteral("ringing.alert.volume");
        request(bus, call, this, [setMode](const QVariant& volume) {
            bool ok = false;
            const int level = volume.toInt(&ok);
            if (ok) setMode(level > 0);
        });
    });
}

void HostHardware::sendLocation(const QByteArray& report) {
    if (capturing && report.size() == 48 && report.startsWith("IDLC") &&
        batterySocket.state() == QLocalSocket::ConnectedState && batterySocket.bytesToWrite() < 4096)
        batterySocket.write(report);
}

void HostHardware::sendRinger() {
    if (ringer >= 0) emit ringerChanged(ringer != 0);
}

void HostHardware::setSensorInterval(quint32 sensor, quint32 microseconds) {
    if (sensor >= periods.size() || periods[sensor] == microseconds) return;
    periods[sensor] = microseconds;
    applySensor(sensor);
}

void HostHardware::applySensor(quint32 sensor) {
    const std::array<QSensor*, 7> inputs = {{nullptr, &accelerometer, &gyroscope, &magnetometer, nullptr, &orientation, &light}};
    if (!inputs[sensor]) return;
    QSensor& input = *inputs[sensor];
    input.stop();
    if (!capturing || !periods[sensor]) return;
    if (sensor != 5) input.setDataRate(qBound(1u, 1000000u / periods[sensor], sensor == 6 ? 20u : 200u));
    if (!input.start()) qWarning("iOS sensor %u is unavailable on this Sailfish device", sensor);
}

void HostHardware::stopSensors() {
    for (quint32 sensor = 1; sensor < periods.size(); ++sensor) setSensorInterval(sensor, 0);
}
