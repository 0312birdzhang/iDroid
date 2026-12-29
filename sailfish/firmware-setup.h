// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QObject>
#include <QProcess>
#include <QVariantMap>

QString localized(const char* english, const char* chinese);
QString preparedDirectory(const QString& directory);
QString packagedKernel();
QString packagedFwprep();

class FirmwareSetup : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString title READ title NOTIFY changed)
    Q_PROPERTY(QString description READ description NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)
    Q_PROPERTY(QString action READ action NOTIFY changed)
    Q_PROPERTY(QString importAction READ importAction CONSTANT)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(bool hostSupported READ hostSupported CONSTANT)
    Q_PROPERTY(bool actionEnabled READ actionEnabled NOTIFY changed)
    Q_PROPERTY(bool hasPackageRecords READ hasPackageRecords NOTIFY changed)

    Q_PROPERTY(int selectedDevice READ selectedDevice WRITE selectDevice NOTIFY changed)
    Q_PROPERTY(bool canSelectDevice READ canSelectDevice CONSTANT)
public:
    enum Device { Phone, Pad, Watch };
    static int indexForModel(const QString& model);
    bool isWatch() const { return deviceIndex == Watch; }
    int selectedDevice() const { return deviceIndex; }
    bool canSelectDevice() const { return customDirectory.isEmpty(); }
    void selectDevice(int index);
    QString firmwareDirectory() const;
    QString deviceModel() const;
    QString selectedSystem() const;
    explicit FirmwareSetup(const QString& directory, int device);
    ~FirmwareSetup() override;

    QString title() const;
    QString description() const;
    QString status() const;
    QString detail() const { return hostSupported() ? detailText : hostError; }
    QString action() const;
    QString importAction() const;
    double progress() const { return progressValue; }
    bool busy() const { return phase != Phase::Idle; }
    bool downloading() const { return phase == Phase::Download; }
    bool hostSupported() const { return hostError.isEmpty(); }
    bool actionEnabled() const;

    Q_INVOKABLE void trigger();
    bool hasPackageRecords() const { return !busy() && !isWatch() && !selectedSystem().isEmpty(); }
    Q_INVOKABLE QVariantMap packageRecords() const;
    Q_INVOKABLE void importArchive(const QString& path);

signals:
    void changed();
    void installed();

private:
    enum class Phase { Idle, Checking, Download, Verify, System, Cryptex, Cache, Registry, Data, Finish, Pausing };

    void start(const QString& archive);
    void updateFromOutput();
    void finish(int code, QProcess::ExitStatus status);
    void fail(const QString& detail);

    QProcess process;
    QString directory;
    QString customDirectory;
    int deviceIndex = 0;
    const QString hostError;
    QString detailText;
    QString lastError;
    Phase phase = Phase::Idle;
    double progressValue = -1;
    bool failed = false;
    bool paused = false;
    bool importing = false;
};
