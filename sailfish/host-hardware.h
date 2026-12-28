// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QAccelerometer>
#include <QByteArray>
#include <QGyroscope>
#include <QLightSensor>
#include <QLocalSocket>
#include <QMagnetometer>
#include <QObject>
#include <QOrientationSensor>
#include <QTimer>

#include <array>

class HostHardware : public QObject {
    Q_OBJECT

public:
    explicit HostHardware(QObject* parent = nullptr);
    void start(const QString& socketPath, bool watch, bool cellular = false);
    void stop();
    void setSensorInterval(quint32 sensor, quint32 microseconds);
    void stopSensors();
    void setCaptureActive(bool active) {
        if (capturing == active) return;
        capturing = active;
        for (quint32 i = 1; i < periods.size(); ++i) applySensor(i);
        emit captureChanged(active);
    }
    void sendRinger();
    void sendLocation(const QByteArray& report);

signals:
    void captureChanged(bool active);
    void sensorSample(quint32 sensor, float x, float y, float z);
    void displayAwake(bool awake);
    void ringerChanged(bool ringing);

private slots:
    void setDisplayState(const QString& state);
    void setBatteryLevel(int percent);
    void setBatteryState(const QString& state);
    void setChargerState(const QString& state);
    void refreshProfile();

private:
    void applySensor(quint32 sensor);
    void refreshBattery();
    void sendBattery();
    void refreshCellular();
    void publishCellular(const QByteArray& report);
    void connectBattery();

    QString batteryPath;
    bool capturing = false;
    bool onWrist = false;
    QString powerSupply;
    QString batteryState;
    QString chargerState;
    bool displayKnown = false;
    int batteryLevel = -1;
    QByteArray batteryReport;
    QByteArray cellularReport;
    bool cellularEnabled = false;
    quint64 cellularRequest = 0;
    QLocalSocket batterySocket;
    QTimer batteryPoll;
    QTimer batteryRetry;
    int ringer = -1;
    quint64 profileRequest = 0;
    QAccelerometer accelerometer;
    QGyroscope gyroscope;
    QMagnetometer magnetometer;
    QOrientationSensor orientation;
    QLightSensor light;
    std::array<quint32, 7> periods{};
};
