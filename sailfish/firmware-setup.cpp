// SPDX-License-Identifier: GPL-3.0-or-later

#include "firmware-setup.h"
#include "package-records.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QSysInfo>
#include <QVersionNumber>
#include <QTimer>
#include <QSettings>

#include <asm/hwcap.h>
#include <sys/auxv.h>
#include <sys/prctl.h>

namespace {

const QString runtimePath = QStringLiteral("/usr/libexec/harbour-guest-panel/");
const QStringList models = {QStringLiteral("iPhone14,7"), QStringLiteral("iPad14,1"), QStringLiteral("Watch7,1")};

bool hasLaunchd(const QDir& directory) {
    return QFileInfo(directory.filePath(QStringLiteral("root/sbin/launchd"))).isFile();
}

QString gigabytes(qint64 bytes) {
    return QLocale().toString(bytes / 1e9, 'f', 1) + QStringLiteral(" GB");
}

QString checkHost() {
    const auto features = getauxval(AT_HWCAP);
    if (!(features & HWCAP_ATOMICS))
        return localized("iDroid requires an ARM64 processor with LSE atomics.", "iDroid 需要支持 LSE 原子指令的 ARM64 处理器。");
    const QString kernel = QSysInfo::kernelVersion();
    // Before MAP_FIXED_NOREPLACE, vm::reserve_all still checks the exact mmap
    // return address. PAC hosts must also pass the key-control probe below.
    if (QVersionNumber::fromString(kernel) < QVersionNumber(4, 9))
        return localized("iDroid needs Linux 4.9 or newer. This device uses Linux %1.",
                         "iDroid 需要 Linux 4.9 或更高版本。当前设备使用 Linux %1。").arg(kernel);
    constexpr int setPAuthKeys = 60;  // PR_PAC_SET_ENABLED_KEYS.
    if ((features & HWCAP_PACA) && prctl(setPAuthKeys, 0UL, 0UL, 0UL, 0UL) != 0)
        return localized("This kernel lacks the required ARM pointer authentication controls.",
                         "当前内核缺少运行 iDroid 所需的 ARM 指针认证控制。");
    return {};
}

}  // namespace

QString localized(const char* english, const char* chinese) {
    return QString::fromUtf8(QLocale::system().language() == QLocale::Chinese ? chinese : english);
}

QString preparedDirectory(const QString& directory) {
    const QDir home(directory);
    if (hasLaunchd(home) && QFileInfo(home.filePath(QStringLiteral("ikernel"))).isExecutable())
        return home.absolutePath();
    const QDir installed(home.filePath(QStringLiteral("system")));
    if (hasLaunchd(installed)
        && QFileInfo(installed.filePath(QStringLiteral("root/.system-volume"))).isFile()
        && QFileInfo(installed.filePath(QStringLiteral("root/private/var/.data-volume"))).isFile()
        && QFileInfo(installed.filePath(QStringLiteral("disks/disk0s1"))).isFile())
        return installed.absolutePath();
    return {};
}

QString packagedKernel() { return runtimePath + QStringLiteral("ikernel"); }
QString packagedFwprep() { return runtimePath + QStringLiteral("fwprep"); }

FirmwareSetup::FirmwareSetup(const QString& path, int device)
    : customDirectory(path), deviceIndex(device), hostError(checkHost()) {
    directory = firmwareDirectory();
    connect(&process, &QProcess::readyReadStandardOutput, this, &FirmwareSetup::updateFromOutput);
    connect(&process, static_cast<void(QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
            this, &FirmwareSetup::finish);
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) fail(process.errorString());
    });
}

FirmwareSetup::~FirmwareSetup() {
    if (process.state() == QProcess::NotRunning) return;
    process.disconnect(this);
    process.terminate();
    if (!process.waitForFinished(1500)) {
        process.kill();
        process.waitForFinished(1500);
    }
}

int FirmwareSetup::indexForModel(const QString& model) {
    return models.indexOf(model);
}

QString FirmwareSetup::deviceModel() const {
    return models.at(deviceIndex);
}

QString FirmwareSetup::selectedSystem() const {
    const QString prepared = preparedDirectory(directory);
    if (prepared.isEmpty()) return {};
    // Only iPhone roots can omit the identity file.
    QFile identity(QDir(prepared).filePath(QStringLiteral("root/System/Library/Caches/idroid/identity")));
    QString installedModel;
    if (!identity.exists()) installedModel = models.at(Phone);
    else if (identity.open(QIODevice::ReadOnly)) {
        for (const auto& line : identity.readAll().split('\n'))
            if (line.startsWith("machine=")) installedModel = QString::fromUtf8(line.mid(8));
    }
    return installedModel == deviceModel() ? prepared : QString();
}

QVariantMap FirmwareSetup::packageRecords() const {
    const auto home = selectedSystem();
    if (home.isEmpty() || isWatch()) return {};
    return PackageRecords::read(home + "/root");
}

QString FirmwareSetup::firmwareDirectory() const {
    if (!customDirectory.isEmpty()) return QDir(customDirectory).absolutePath();
    const QString version = isWatch() ? QStringLiteral("_27.2_24S118") : QStringLiteral("_27.2.1_24B156");
    return QDir::home().filePath(QStringLiteral("iDroid/") + deviceModel() + version);
}

void FirmwareSetup::selectDevice(int index) {
    if (busy() || !canSelectDevice() || index < 0 || index >= models.size() || index == deviceIndex) return;
    deviceIndex = index;
    directory = firmwareDirectory();
    failed = paused = importing = false;
    detailText.clear();
    lastError.clear();
    progressValue = -1;
    QSettings().setValue(QStringLiteral("firmware/device"), deviceModel());
    emit changed();
}

QString FirmwareSetup::title() const {
    if (isWatch()) return localized("Set up watchOS", "初始化 watchOS");
    if (deviceIndex == Pad) return localized("Set up iPadOS", "初始化 iPadOS");
    return localized("Set up iOS", "初始化 iOS");
}

QString FirmwareSetup::description() const {
    if (isWatch()) return localized(
        "Apple Watch Series 9 (41 mm), watchOS 27.2 (24S118). Experimental. Allow 25 GB free for a 5.6 GB download and setup, or 19 GB for import. Tap the crown to go Home or drag it to scroll.",
        "Apple Watch Series 9（41 毫米），watchOS 27.2（24S118），实验性支持。下载约 5.6 GB，含安装需预留 25 GB，导入需 19 GB。轻点表冠返回主屏幕，上下拖动可以滚动。");
    if (deviceIndex == Pad) return localized(
        "iPad mini (6th generation), iPadOS 27.2.1. Download: 11.1 GB; allow 51 GB free (39 GB when importing). Stored separately from iPhone. Boot has not yet been verified on Sailfish.",
        "iPad mini 6，iPadOS 27.2.1。下载约 11.1 GB，需约 51 GB 可用空间（导入需约 39 GB）。与 iPhone 分开保存，尚未验证 Sailfish 上的实际启动。");
    return localized(
        "Set up iOS 27.2.1 for iPhone 14. Downloading from Apple takes about 11.4 GB and needs about 51 GB of free space. Importing an IPSW needs about 39 GB.",
        "初始化 iPhone 14 的 iOS 27.2.1。从苹果下载约 11.4 GB，需约 51 GB 可用空间。导入已有 IPSW 需约 39 GB。");
}

QString FirmwareSetup::status() const {
    if (!hostSupported()) return localized("This device cannot run the selected system", "此设备无法运行所选系统");
    switch (phase) {
    case Phase::Checking: return localized("Checking storage…", "正在检查存储空间…");
    case Phase::Download: return localized("Downloading from Apple…", "正在从苹果下载固件…");
    case Phase::Verify: return localized("Verifying the IPSW…", "正在校验 IPSW…");
    case Phase::System: return localized("Unpacking the system…", "正在解包系统…");
    case Phase::Cryptex: return localized("Unpacking system libraries…", "正在解包系统组件…");
    case Phase::Cache: return localized("Preparing system libraries…", "正在准备系统库…");
    case Phase::Registry: return localized("Setting up the device…", "正在准备设备信息…");
    case Phase::Data: return localized("Preparing the data volume…", "正在准备数据卷…");
    case Phase::Finish: return localized("Finishing setup…", "正在完成初始化…");
    case Phase::Pausing:
        return importing ? localized("Cancelling…", "正在取消…") : localized("Pausing…", "正在暂停…");
    case Phase::Idle:
        if (failed) return localized("Setup failed", "初始化失败");
        if (paused)
            return importing ? localized("Import cancelled", "已取消导入") : localized("Download paused", "下载已暂停");
        return {};
    }
    return {};
}

QString FirmwareSetup::action() const {
    if (phase == Phase::Download || phase == Phase::Verify)
        return importing ? localized("Cancel", "取消") : localized("Pause", "暂停");
    if (busy()) return {};
    if (failed && !importing) return localized("Retry", "重试");
    if (!preparedDirectory(directory).isEmpty()) return localized("Start", "启动");
    const QString name = isWatch() ? QStringLiteral("Watch7,1_27.2_24S118_Restore.ipsw")
        : deviceIndex == Pad ? QStringLiteral("iPad_Fall_2021_27.2.1_24B156_Restore.ipsw")
        : QStringLiteral("iPhone14,7_27.2.1_24B156_Restore.ipsw");
    const auto archive = QDir(directory).filePath(name);
    if (QFileInfo(archive).isFile())
        return localized("Prepare and start", "准备并启动");
    if ((paused && !importing) || QFileInfo(archive + QStringLiteral(".part")).isFile())
        return localized("Resume download", "继续下载");
    return localized("Download and start", "下载并启动");
}

QString FirmwareSetup::importAction() const {
    return localized("Import IPSW", "导入 IPSW");
}

bool FirmwareSetup::actionEnabled() const {
    return hostSupported() && (!busy() || phase == Phase::Download || phase == Phase::Verify);
}

void FirmwareSetup::trigger() {
    if (!actionEnabled()) return;
    QSettings().setValue(QStringLiteral("firmware/device"), deviceModel());
    if (busy()) {
        phase = Phase::Pausing;
        emit changed();
        process.terminate();
        QTimer::singleShot(2500, this, [this] {
            if (phase == Phase::Pausing && process.state() != QProcess::NotRunning) process.kill();
        });
        return;
    }

    const QString prepared = preparedDirectory(directory);
    if (!prepared.isEmpty()) {
        if (selectedSystem().isEmpty()) {
            fail(localized("The prepared system belongs to another device.", "已准备的系统属于另一种设备。"));
            return;
        }
        emit installed();
        return;
    }
    start(QString());
}

void FirmwareSetup::importArchive(const QString& path) {
    if (!hostSupported() || busy()) return;
    const QFileInfo selected(path);
    const QString archive = selected.canonicalFilePath();
    if (archive.isEmpty() || !selected.isFile() || !selected.isReadable()) {
        importing = true;
        fail(localized("Could not read the selected IPSW.", "无法读取选中的 IPSW。"));
        return;
    }
    start(archive);
}

void FirmwareSetup::start(const QString& archive) {
    importing = !archive.isEmpty();
    const QString helper = packagedFwprep();
    if (!QFileInfo(helper).isExecutable() || !QFileInfo(packagedKernel()).isExecutable()) {
        fail(localized("The firmware preparation tools are missing.", "缺少固件准备工具。"));
        return;
    }
    if (!QDir().mkpath(directory)) {
        fail(localized("Could not create %1.", "无法创建 %1。").arg(directory));
        return;
    }
    paused = false;
    failed = false;
    lastError.clear();
    detailText.clear();
    progressValue = -1;
    phase = Phase::Checking;
    process.setWorkingDirectory(directory);
    process.setStandardErrorFile(QDir(directory).filePath(QStringLiteral("setup.log")));
    QStringList arguments{QStringLiteral("setup"), QStringLiteral("-directory"), directory,
                          QStringLiteral("-ikernel"), packagedKernel(),
                          QStringLiteral("-device"), deviceModel()};
    if (importing) arguments << QStringLiteral("-ipsw") << archive;
    process.start(helper, arguments, QIODevice::ReadOnly);
    emit changed();
}

void FirmwareSetup::updateFromOutput() {
    while (process.canReadLine()) {
        const QByteArray line = process.readLine().trimmed();
        if (line.startsWith("error ")) {
            lastError = QString::fromUtf8(line.mid(6));
            continue;
        }
        if (phase == Phase::Pausing) continue;
        if (line.startsWith("step ")) {
            const auto name = line.mid(5);
            if (name == "checking") phase = Phase::Checking;
            else if (name == "download") phase = Phase::Download;
            else if (name == "verify") phase = Phase::Verify;
            else if (name == "system") phase = Phase::System;
            else if (name == "cryptex") phase = Phase::Cryptex;
            else if (name == "cache") phase = Phase::Cache;
            else if (name == "registry") phase = Phase::Registry;
            else if (name == "data") phase = Phase::Data;
            else if (name == "done" || name == "ready") phase = Phase::Finish;
            detailText.clear();
            progressValue = -1;
        } else if (line.startsWith("progress ")) {
            const auto fields = line.split(' ');
            if (fields.size() != 3) continue;
            const qint64 done = fields[1].toLongLong();
            const qint64 total = fields[2].toLongLong();
            if (phase == Phase::Download || phase == Phase::Verify)
                detailText = gigabytes(done) + QStringLiteral(" / ") + gigabytes(total);
            if (phase == Phase::System || phase == Phase::Cryptex)
                detailText = localized("%1 unpacked", "已解包 %1").arg(gigabytes(done));
            else if (total > 0)
                progressValue = qBound(0.0, double(done) / total, 1.0);
        }
    }
    emit changed();
}

void FirmwareSetup::finish(int code, QProcess::ExitStatus status) {
    updateFromOutput();
    if (code == 0 && status == QProcess::NormalExit && !selectedSystem().isEmpty()) {
        phase = Phase::Idle;
        emit changed();
        emit installed();
        return;
    }
    if (phase == Phase::Pausing) {
        paused = true;
        phase = Phase::Idle;
        emit changed();
    } else {
        fail(lastError.isEmpty()
             ? localized("Firmware preparation exited (%1). See setup.log.", "固件准备已退出（%1）。请查看 setup.log。").arg(code)
             : lastError);
    }
}

void FirmwareSetup::fail(const QString& detail) {
    phase = Phase::Idle;
    failed = true;
    detailText = detail;
    progressValue = -1;
    emit changed();
}
