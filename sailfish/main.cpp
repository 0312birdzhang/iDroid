// SPDX-License-Identifier: GPL-3.0-or-later

#include "camera-link.h"
#include "audio-link.h"
#include "airdrop-link.h"
#include "clock-link.h"
#include "wlan-link.h"
#include "radio-link.h"
#include "direct-display.h"
#include "firmware-setup.h"
#include "host-hardware.h"
#include "home-overlay.h"
#include "location-link.h"
#include "watch-panel.h"
#include "watch-timer-wake.h"
#include "phone-display.h"
#include "guest-lock.h"

#include <QBackingStore>
#include <QCommandLineParser>
#include <QDebug>
#include <QCryptographicHash>
#include <QUuid>
#include <QDir>
#include <QDateTime>
#include <QElapsedTimer>
#include <QExposeEvent>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSettings>
#include <QImage>
#include <QJsonDocument>
#include <QJsonArray>
#include <QLockFile>
#include <QMouseEvent>
#include <QPainter>
#include <QPlatformSurfaceEvent>
#include <QProcess>
#include <QProcessEnvironment>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickView>
#include <QSaveFile>
#include <QSocketNotifier>
#include <sys/eventfd.h>
#include <sys/prctl.h>
#include <signal.h>
#include <QScreen>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>
#include <QTimeZone>
#include <QTimer>
#include <QTouchEvent>
#include <QUuid>
#include <QWindow>
#include <QtEndian>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <memory>
#include <vector>
#include <unistd.h>

namespace {

// systemd first signals just the panel. Wake Qt so that normal teardown stops
// the guest's private process group, releases its lock and removes the sockets.
volatile sig_atomic_t quitEvent = -1;
void requestShutdown(int) {
    const int saved = errno;
    const quint64 one = 1;
    const auto written = ::write(quitEvent, &one, sizeof one);
    (void)written;
    errno = saved;
}

class ManagedShutdown {
public:
    ManagedShutdown() {
        if (qgetenv("IDROID_MANAGED") != "1" && qgetenv("IDROID_COMPANION") != "1") return;
        const int fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (fd < 0) return;
        quitEvent = fd;
        input.reset(new QSocketNotifier(fd, QSocketNotifier::Read));
        QObject::connect(input.get(), &QSocketNotifier::activated, input.get(), [this](int) {
            input->setEnabled(false);
            QCoreApplication::quit();
        });
        struct sigaction action{};
        action.sa_handler = requestShutdown;
        sigemptyset(&action.sa_mask);
        action.sa_flags = SA_RESTART;
        installed = !sigaction(SIGTERM, &action, &previous);
    }
    ~ManagedShutdown() {
        if (installed) sigaction(SIGTERM, &previous, nullptr);
        input.reset();
        if (quitEvent >= 0) ::close(quitEvent);
        quitEvent = -1;
    }
private:
    bool installed = false;
    struct sigaction previous{};
    std::unique_ptr<QSocketNotifier> input;
};

constexpr quint32 bgraFrameMagic = 0x47424449;  // IDBG, opaque BGRA on little-endian Sailfish
constexpr quint32 frameMagic = 0x42464449;
constexpr quint32 powerMagic = 0x57504449;
constexpr quint32 sensorRateMagic = 0x52534449;
constexpr quint32 sensorMagic = 0x4e534449;
constexpr quint32 timeMagic = 0x4d544449;
constexpr quint32 touchMagic = 0x43544449;
constexpr quint32 keyMagic = 0x594b4449;
constexpr quint32 wheelMagic = 0x52434449;  // PanelLink.IDCR
constexpr quint32 noPicturesMagic = 0x504e4449;
constexpr int maxPanelSize = 4096;
constexpr int mouseContact = -1;
constexpr int unusedContact = -2;

enum TouchPhase : quint32 { Down, Move, Up, Cancel };
enum class Renderer { Stopped, StartingGpu, Gpu, Cpu };
enum class GpuAttempt { Full, Small, Adapt, Turnip };
enum class RenderMode { Auto, GpuCopy, Cpu };

const QList<int> interfaceWidths{-1, 0, 320, 346, 360, 390, 406, 460, 520};
const QStringList islandModes{"off", "activities", "always"};
const QList<int> refreshLimits{0, 60, 30};

int savedRefreshLimit() {
    const QSettings settings;
    const int old = settings.value("display/fast", true).toBool() ? 60 : 30;
    const int limit = settings.value("display/refresh", old).toInt();
    return refreshLimits.contains(limit) ? limit : old;
}

QRect cameraCutout() {
    QProcess config;
    config.start("/usr/bin/dconf", {"read", "/desktop/sailfish/silica/cutouts"});
    if (!config.waitForFinished(500)) return {};
    const QJsonArray holes = QJsonDocument::fromJson(config.readAllStandardOutput()).array();
    if (holes.size() != 1) return {};
    const QJsonArray rect = holes.at(0).toArray();
    if (rect.size() != 4) return {};
    for (const auto& n : rect) if (n.toInt(-1) < 0 || n.toInt() > 16384) return {};
    return QRect(rect.at(0).toInt(), rect.at(1).toInt(), rect.at(2).toInt(), rect.at(3).toInt());
}

const QString gpuPath = QStringLiteral("/usr/libexec/droid-hybris/system/bin/harbour-guest-panel");
const QString nativeGpuPath = QStringLiteral("/usr/libexec/harbour-guest-panel/native-gpu");
const QString displayRelay = QStringLiteral("/usr/libexec/harbour-guest-panel/display-relay");
const QString guestDaemon = QStringLiteral("/usr/share/harbour-guest-panel/guest/idroid-daemon");
const QString cameraProvider = QStringLiteral("/usr/share/harbour-guest-panel/guest/ISP.mediacapture");
const QString locationProvider = QStringLiteral("/usr/share/harbour-guest-panel/guest/idroid-gps.dylib");

quint32 floatBits(float value) {
    quint32 bits;
    static_assert(sizeof(bits) == sizeof(value), "panel coordinates are 32-bit floats");
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

bool sameFileContents(const QString& source, const QString& destination) {
    QFile input(source);
    QFile output(destination);
    return !QFileInfo(destination).isSymLink()
        && input.open(QIODevice::ReadOnly) && output.open(QIODevice::ReadOnly)
        && input.size() == output.size() && input.readAll() == output.readAll()
        && input.error() == QFile::NoError && output.error() == QFile::NoError;
}

bool installGpuBundle(const QString& root, bool watch) {
    const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
    const QDir extensions(root + QStringLiteral("/System/Library/Extensions"));
    if (canonicalRoot.isEmpty() || !extensions.canonicalPath().startsWith(canonicalRoot + QLatin1Char('/')))
        return false;

    const QString name = QStringLiteral("reims-graphics.bundle");
    const QDir source(gpuPath + (watch ? QStringLiteral("/watch/") : QStringLiteral("/")) + name);
    const QString destination = extensions.filePath(name);
    const QStringList members = {QStringLiteral("reims-graphics"), QStringLiteral("Info.plist"),
                                 QStringLiteral("wire-version-3"), QStringLiteral("_CodeSignature/CodeResources")};
    const QFileInfo existing(destination);
    bool current = existing.isDir() && !existing.isSymLink()
        && !QFileInfo(QDir(destination).filePath(QStringLiteral("_CodeSignature"))).isSymLink();
    for (const QString& member : members) {
        if (!current) break;
        current = sameFileContents(source.filePath(member), QDir(destination).filePath(member));
    }
    if (current) return true;

    QTemporaryDir staged(extensions.filePath(QStringLiteral(".guest-panel-bundle-XXXXXX")));
    if (!staged.isValid()) return false;
    const QDir bundle(staged.path());
    if (!bundle.mkdir(QStringLiteral("_CodeSignature"))) return false;
    for (const QString& member : members) {
        if (!QFile::copy(source.filePath(member), bundle.filePath(member))) return false;
    }

    QString backup;
    if (existing.exists() || existing.isSymLink()) {
        backup = extensions.filePath(QStringLiteral(".guest-panel-previous-bundle-") + QUuid::createUuid().toString());
        if (!QDir().rename(destination, backup)) return false;
    }
    if (!QDir().rename(staged.path(), destination)) {
        if (!backup.isEmpty()) QDir().rename(backup, destination);
        return false;
    }
    staged.setAutoRemove(false);
    return true;
}

void stopProcess(QProcess& process, int timeout) {
    if (process.state() == QProcess::NotRunning) return;
    process.terminate();
    if (!process.waitForFinished(timeout)) {
        process.kill();
        process.waitForFinished(1000);
    }
}

class GuestProcess final : public QProcess {
public:
    void stop() {
        // Terminating launchd alone leaves forked guests behind until systemd's
        // stop timeout. Only signal the private session started by this child.
        const pid_t leader = processId();
        if (state() != Running || leader <= 1 || ::getsid(leader) != leader ||
            ::kill(-leader, SIGTERM) != 0) {
            stopProcess(*this, 1000);
            return;
        }
        // Keep launchd unreaped during the grace period so its PID (and thus
        // the process group ID) cannot be reused before the last signal.
        QThread::msleep(1000);
        ::kill(-leader, SIGKILL);
        waitForFinished(1000);
    }

protected:
    void setupChildProcess() override {
        ::setsid();
    }
};

QString runFwprep(const QStringList& arguments, int timeout = 10000) {
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(packagedFwprep(), arguments, QIODevice::ReadOnly);
    if (!process.waitForFinished(timeout)) {
        const QString error = process.errorString();
        stopProcess(process, 500);
        return error;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        const QString error = QString::fromLocal8Bit(process.readAll()).trimmed();
        return error.isEmpty() ? QStringLiteral("fwprep %1 exited with status %2").arg(arguments.first()).arg(process.exitCode()) : error;
    }
    return {};
}

QString prepareDaemon(const QString& root, const QString& source, const QString& subdir = QStringLiteral("usr/libexec")) {
    const QString canonicalRoot = QDir(root).canonicalPath();
    if (canonicalRoot.isEmpty()) return QStringLiteral("Missing guest root");
    QDir libexec(canonicalRoot);
    for (const QString& component : subdir.split('/')) {
        if (component.isEmpty() || component == "." || component == ".." ||
            (!libexec.exists(component) && !libexec.mkdir(component)) || !libexec.cd(component) ||
            !libexec.canonicalPath().startsWith(canonicalRoot + QLatin1Char('/')))
            return QStringLiteral("Cannot prepare guest directory %1").arg(subdir);
    }

    const QString destination = libexec.filePath(QFileInfo(source).fileName());
    if (QFileInfo(destination).isSymLink()) return QStringLiteral("Unexpected daemon link");
    const bool executable = !source.endsWith(".plist");
    if (QFileInfo(destination).isExecutable() != executable || !sameFileContents(source, destination)) {
        QFile input(source);
        if (!input.open(QIODevice::ReadOnly)) return input.errorString();
        const QByteArray bytes = input.readAll();
        if (bytes.isEmpty() || input.error() != QFile::NoError)
            return QStringLiteral("Cannot read %1").arg(source);
        QSaveFile output(destination);
        auto mode = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther;
        if (executable) mode |= QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther;
        if (!output.open(QIODevice::WriteOnly) || output.write(bytes) != bytes.size()
            || !output.setPermissions(mode)
            || !output.commit())
            return output.errorString();
    }

    return {};
}

void syncGuestTimezone(const QString& root) {
    const QString zone = QString::fromUtf8(QTimeZone::systemTimeZoneId());
    if (zone.isEmpty() || QDir::isAbsolutePath(zone) || zone.split(QLatin1Char('/')).contains(QStringLiteral(".."))
        || !QFileInfo(QDir(root).filePath(QStringLiteral("usr/share/zoneinfo.default/") + zone)).isFile())
        return;
    const QDir directory(QDir(root).filePath(QStringLiteral("private/var/db/timezone")));
    const QString canonical = QDir(root).canonicalPath();
    if (canonical.isEmpty() || !directory.canonicalPath().startsWith(canonical + QLatin1Char('/')))
        return;
    const QString target = QStringLiteral("/var/db/timezone/zoneinfo/") + zone;
    const QString localtime = directory.filePath(QStringLiteral("localtime"));
    if (QFileInfo(localtime).symLinkTarget() == target) return;
    const QByteArray pending = QFile::encodeName(directory.filePath(QStringLiteral(".idroid-timezone-") + QUuid::createUuid().toString()));
    if (::symlink(QFile::encodeName(target).constData(), pending.constData()) != 0) {
        qWarning("Could not stage the Sailfish time zone in iOS");
        return;
    }
    if (::rename(pending.constData(), QFile::encodeName(localtime).constData()) != 0) {
        ::unlink(pending.constData());
        qWarning("Could not set the iOS time zone");
    }
}

class PanelWindow : public QWindow {
public:
    explicit PanelWindow(bool isWatch) : watch(isWatch), homeOverlay(this), backingStore(this), direct(this) {
        setTitle(QGuiApplication::applicationDisplayName());
        setSurfaceType(QSurface::RasterSurface);
        lockClock.start();
        lockFocus.setSingleShot(true);
        lockFocus.setInterval(300);
        lockRetry.setInterval(500);
        connect(&lockFocus, &QTimer::timeout, this, [this] {
            if (!lockEnabled || (useSdl && !sdlReady)) return;
            const bool foreground = displayAwake && (useSdl ? sdlActive : isActive() && isExposed());
            if (foreground == lockForeground) return;
            lockForeground = foreground;
            lockGate.want(foreground, lockClock.elapsed());
            reconcileLock(false);
        });
        connect(&lockRetry, &QTimer::timeout, this, [this] { reconcileLock(false); });
        connect(this, &QWindow::activeChanged, this, [this] { if (lockEnabled && !useSdl) lockFocus.start(); });
        connect(&homeOverlay, &HomeOverlay::homeRequested, this, [this] {
            if (socket.state() != QAbstractSocket::ConnectedState) return;
            releaseContacts();
            // Same consumer-page Home press/release as Android PanelLink.USAGE_HOME.
            packet({keyMagic, 0x0c, 0x40, 1, 0});
            packet({keyMagic, 0x0c, 0x40, 0, 0});
        });
        connect(&homeOverlay, &HomeOverlay::swipeRequested, this, &PanelWindow::swipe);
        connect(&homeOverlay, &HomeOverlay::mediaKey, this, [this](int usage) {
            packet({keyMagic, 0x0c, quint32(usage), 1, 0});
            packet({keyMagic, 0x0c, quint32(usage), 0, 0});
        });
        if (collectStats || traceCopy) statsClock.start();
        sdl.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        connect(&sdl, &QProcess::readyReadStandardOutput, this, &PanelWindow::readSdl);
        connect(&sdl, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
            if (e == QProcess::FailedToStart) fallbackSdl();
        });
        connect(&sdl, static_cast<void(QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
                this, [this](int, QProcess::ExitStatus) { readSdl(); fallbackSdl(); });
        socket.setReadBufferSize(1024 * 1024);
        connect(&socket, &QTcpSocket::readyRead, this, &PanelWindow::receive);
        connect(&socket, &QTcpSocket::connected, this, [this] {
            homeOverlay.setConnected(true);
            selectPictures();
            hardware.sendRinger();
            if (useSdl && sdl.state() == QProcess::NotRunning) {
                sdl.start(QStringLiteral("/usr/libexec/harbour-guest-panel/sdl-panel"), QStringList{QString::number(port), panelSocket});
                QTimer::singleShot(20000, this, [this] { if (!sdlReady) fallbackSdl(); });
            }
            updateHostActivity();
        });
        connect(&socket, &QTcpSocket::disconnected, this, [this] {
            homeOverlay.setConnected(false);
            ++swipeGeneration;
            hardware.stopSensors();
            locationDemand = 0;
            frame = QImage();
            incoming = QImage();
            headerBytes = pixelBytes = 0;
            copyPending = false;
            panelOn = true;
            powerKnown = false;
            ++powerGeneration;
            powerHeld = false;
            contacts.fill(Contact());
            watchInput.reset();
            updateHostActivity();
            requestUpdate();
        });
        connect(this, &QWindow::activeChanged, this, &PanelWindow::updateHostActivity);
        connect(&hardware, &HostHardware::displayAwake, this, [this](bool awake) {
            if (watch || displayAwake == awake) return;
            displayAwake = awake;
            updateHostActivity();
            if (lockEnabled) lockFocus.start();
            qInfo("Host display awake=%d", int(awake));
            if (!awake) releaseContacts();
            if (useSdl) {
                if (sdlReady) setSdlActive(sdlFocused);
            } else {
                selectPictures();
                if (awake) requestUpdate();
            }
        });
        connect(&hardware, &HostHardware::ringerChanged, this, [this](bool ringing) {
            packet({keyMagic, 0x0b, 0x2e, ringing ? 1u : 0u, 0});
        });
        connect(&hardware, &HostHardware::sensorSample, this, &PanelWindow::sendSensor);
        connect(&direct, &DirectDisplay::activeChanged, this, [this] {
            selectPictures();
            requestUpdate();
        });
        connect(&direct, &DirectDisplay::linkLost, this, [this] {
            gpuProbe.stop();
            // A new TCP client gets the current picture even if iOS is idle.
            releaseContacts();
            socket.abort();
        });
        connect(&direct, &DirectDisplay::frameDone, this, [this] { recordFrame("Wayland callbacks"); });
        connect(&retry, &QTimer::timeout, this, [this] {
            if (guest.state() == QProcess::Running && socket.state() == QAbstractSocket::UnconnectedState)
                socket.connectToHost(QHostAddress::LocalHost, port);
        });
        connect(&guest, &QProcess::started, this, [this] { retry.start(300); });
        connect(&guest, &QProcess::errorOccurred, this, [this](QProcess::ProcessError reason) {
            if (reason == QProcess::FailedToStart && renderer != Renderer::Stopped) fail(guest.errorString());
        });
        connect(&guest, static_cast<void(QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
                this, [this](int status, QProcess::ExitStatus reason) {
            if (renderer == Renderer::Stopped) return;
            fail(localized("Guest system stopped (%1).", "来宾系统已退出（%1）。")
                 .arg(reason == QProcess::CrashExit ? QStringLiteral("signal") : QString::number(status)));
        });
        connect(&gpuProbe, &QTimer::timeout, this, &PanelWindow::checkGpu);
        connect(&gpuHost, &QProcess::errorOccurred, this, [this](QProcess::ProcessError reason) {
            if (reason == QProcess::FailedToStart) gpuFailed(gpuHost.errorString());
        });
        connect(&gpuHost, static_cast<void(QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
                this, [this](int code, QProcess::ExitStatus) {
            gpuFailed(localized("GPU renderer exited (%1).", "GPU 渲染进程已退出（%1）。").arg(code));
        });
    }

    ~PanelWindow() override {
        alarms.requestInterruption();
        stopwatch.requestInterruption();
        countdown.requestInterruption();
        // The socket outlives the frame images and hardware. Its destructor can
        // emit disconnected() and run the reset handler on destroyed members.
        socket.disconnect(this);
        socket.abort();
        stopSdl();
        renderer = Renderer::Stopped;
        audio.stop();
        hardware.stop();
        stopProcess(location, 500);
        gpuProbe.stop();
        retry.stop();
        guest.stop();
        stopProcess(avc, 500);
        radio.stop();
        wlan.stop();
        cameraThread.quit();
        cameraThread.wait();
        stopProcess(gpuHost, 3000);
        direct.stop();
    }

    void start(const QString& directory, const QString& installed, RenderMode mode, bool isPhone) {
        phone = isPhone;
        useSdl = phone && (qEnvironmentVariableIsSet("IDROID_SDL") ? qgetenv("IDROID_SDL") == "1"
                           : QSettings().value("display/sdl", false).toBool());
        if (phone) {
            const QSettings settings;
            refreshHz = qEnvironmentVariableIsSet("IDROID_60HZ") ? (qgetenv("IDROID_60HZ") == "1" ? 60 : 30)
                : PhoneDisplay::refresh(savedRefreshLimit(), screen()->refreshRate());
            qInfo() << "Sailfish screen Hz" << screen()->refreshRate() << "guest Hz" << refreshHz;
            const bool reduced = qEnvironmentVariableIsSet("IDROID_2X") ? qgetenv("IDROID_2X") == "1"
                : settings.value("display/reduced", false).toBool();
            const QSize pixels = screen()->size() * screen()->devicePixelRatio();
            display = PhoneDisplay::fit(pixels, settings.value("display/points", -1).toInt(), reduced,
                                        settings.value("display/immersive", false).toBool());
            island = settings.value("display/island", "off").toString();
            lockEnabled = settings.value("display/lock", false).toBool();
            if (!islandModes.contains(island)) island = "off";
            qInfo() << "iPhone display" << display.spec() << "host" << pixels << "island" << island;
        }
        bootClock.start();
        homeOverlay.setEnabled(!watch);
        const QDir firmwareDir(installed);
        firmware = firmwareDir.absolutePath();
        root = firmwareDir.filePath(QStringLiteral("root"));
        kernel = packagedKernel();
        if (!QFileInfo(kernel).isExecutable()) kernel = firmwareDir.filePath(QStringLiteral("ikernel"));
        if (!QFileInfo(kernel).isExecutable()) {
            fail(localized("Could not find ikernel.", "找不到 ikernel。"));
            return;
        }
        sessionLock.reset(new QLockFile(QDir(directory).filePath(QStringLiteral(".guest-panel.lock"))));
        sessionLock->setStaleLockTime(0);
        if (!sessionLock->tryLock(0)) {
            fail(localized("Could not lock the prepared system.", "无法独占当前系统。"));
            return;
        }
        if (qgetenv("IDROID_IAP_IN") == "1") {
            const QDir cacheDir(root + QStringLiteral("/private/preboot/Cryptexes/OS/System/Library/Caches/com.apple.dyld"));
            if (!cacheDir.canonicalPath().startsWith(QDir(root).canonicalPath() + QLatin1Char('/'))) {
                fail(localized("Invalid screen cache directory.", "屏幕缓存目录无效。"));
                return;
            }
            if (!QFileInfo(cacheDir.filePath(QStringLiteral("idroid-screen-v6"))).isFile()) {
                const QString error = runFwprep({QStringLiteral("cache"), QStringLiteral("-screen-only"), cacheDir.path()}, -1);
                if (!error.isEmpty()) { fail(error); return; }
            }
        }
        // On iOS and iPadOS the unified daemon owns both DNS and IPA installation.
        const QString daemonError = watch ? QString() : prepareDaemon(root, guestDaemon);
        if (!watch) {
            const QString driver = QStringLiteral("iDroidAudio.driver/");
            const QDir source = QFileInfo(guestDaemon).dir();
            for (const char* name : {"iDroidAudio", "Info.plist"}) {
                const QString error = prepareDaemon(root, source.filePath(driver + QString::fromLatin1(name)),
                    QStringLiteral("Library/Audio/Plug-Ins/HAL/iDroidAudio.driver"));
                if (!error.isEmpty()) { qWarning() << "Guest audio driver" << error; break; }
            }
        }
        if (phone) {
            const QDir source = QFileInfo(guestDaemon).dir();
            for (const char* module : {"status-bar", "map-snapshot", "camera-zoom", "sensors"}) {
                const QString file = QStringLiteral("idroid-%1.dylib").arg(QString::fromLatin1(module));
                const QString error = prepareDaemon(root, source.filePath(file));
                if (!error.isEmpty()) { fail(file + QStringLiteral(": ") + error); return; }
            }
        }
        QStringList jobArgs{QStringLiteral("job"), QStringLiteral("-root"), root};
        if (phone) jobArgs << "-island-fill" << (island == "always" ? "yes" : "no");
        if (phone) jobArgs << "-lockscreen" << (lockEnabled ? "yes" : "no");
        if (!watch && qgetenv("IDROID_IAP_IN") == "1") jobArgs << QStringLiteral("-carplay");
        const QString jobError = runFwprep(jobArgs, watch ? -1 : 60000);
        if (!jobError.isEmpty() && (phone || watch || qgetenv("IDROID_IAP_IN") == "1")) { fail(jobError); return; }
        if (!watch) {
            if (daemonError.isEmpty() && jobError.isEmpty()) homeOverlay.setIpaRoot(root);
            else qWarning() << "Guest DNS and IPA installer unavailable" << daemonError << jobError;
        }
        const QString registryError = runFwprep({QStringLiteral("registry"), QStringLiteral("-root"), root});
        if (!registryError.isEmpty()) qWarning("Could not update the iOS hardware registry: %s", qPrintable(registryError));
        syncGuestTimezone(root);
        const QString sessionId = QString::fromLatin1(QCryptographicHash::hash(
            directory.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
        const QDir cache(QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
            .filePath(QStringLiteral("systems/") + sessionId));
        if (!QDir().mkpath(cache.absolutePath())) {
            fail(localized("Could not create %1.", "无法创建 %1。").arg(cache.absolutePath()));
            return;
        }
        // Keep kernel shared arenas distinct across prepared systems.
        scratch = cache.filePath(QStringLiteral("scratch"));
        if (!QDir().mkpath(scratch)) {
            fail(localized("Could not create %1.", "无法创建 %1。").arg(scratch));
            return;
        }
        const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        if (!runtime.isEmpty())
            runtimeDirectory.reset(new QTemporaryDir(QDir(runtime).filePath(QStringLiteral("idroid-XXXXXX"))));
        if (!watch) {
            prepareCamera();
            prepareLocation(daemonError.isEmpty() && jobError.isEmpty() && qgetenv("IDROID_GPS_NMEA") != "1");
        }
        if (phone && QFileInfo::exists("/usr/share/dbus-1/services/org.sailfishos.QuickShare.service") &&
            airDrop.start(root, cache.path())) {
            const auto module = QFileInfo(guestDaemon).dir().filePath("idroid-airdrop.dylib");
            const auto error = prepareDaemon(root, module);
            if (!error.isEmpty()) qWarning() << "Quick Share adapter" << error;
        }
        if (phone || (watch && qgetenv("IDROID_COMPANION") == "1")) prepareCompanion();
        if (watch && !timerWake.start(root, packagedFwprep(), [this] {
                if (panelOn || !displayAwake || !isExposed() || !isActive() || !failure.isEmpty()) return;
                packet({keyMagic, 1, 0x83, 1, 0});
                packet({keyMagic, 1, 0x83, 0, 0});
            })) qWarning("Cannot watch for watchOS timer events");
        QTcpServer reservation;
        if (!reservation.listen(QHostAddress::LocalHost) || reservation.serverPort() == std::numeric_limits<quint16>::max()) {
            fail(localized("Could not allocate a local display port.", "无法分配本地显示端口。"));
            return;
        }
        port = reservation.serverPort();
        reservation.close();
        log = cache.filePath(QStringLiteral("ikernel.log"));
        gpuLog = cache.filePath(QStringLiteral("gpu-host.log"));
        if (phone && !prepareScale()) {
            fail(localized("Cannot update the display scale.", "无法更新显示缩放比例。"));
            return;
        }
        if (mode == RenderMode::Cpu) {
            renderer = Renderer::Cpu;
            startup = localized("Starting the system on the CPU…", "正在用 CPU 启动系统…");
            startGuest();
        } else {
            startGpu(cache.filePath(QStringLiteral("gpu")), mode == RenderMode::Auto);
        }
    }

protected:
    bool event(QEvent* event) override {
        if (event->type() == QEvent::UpdateRequest) {
            draw();
            return true;
        }
        if (event->type() == QEvent::WindowDeactivate) releaseContacts();
        if (event->type() == QEvent::PlatformSurface
            && static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
            direct.surfaceDestroyed();
        return QWindow::event(event);
    }

    void exposeEvent(QExposeEvent*) override {
        if (lockEnabled && !useSdl) lockFocus.start();
        updateHostActivity();
        draw();
    }
    void resizeEvent(QResizeEvent*) override {
        releaseContacts();
        requestUpdate();
    }

    void touchEvent(QTouchEvent* event) override {
        event->accept();
        if (event->type() == QEvent::TouchCancel) {
            releaseContacts();
            return;
        }
        for (const auto& point : event->touchPoints()) {
            switch (point.state()) {
            case Qt::TouchPointPressed: forwardTouch(point.id(), Down, point.pos()); break;
            case Qt::TouchPointMoved: forwardTouch(point.id(), Move, point.pos()); break;
            case Qt::TouchPointReleased: forwardTouch(point.id(), Up, point.pos()); break;
            default: break;
            }
        }
    }

    void mousePressEvent(QMouseEvent* event) override {
        if (event->source() == Qt::MouseEventNotSynthesized && event->button() == Qt::LeftButton)
            forwardTouch(mouseContact, Down, event->localPos());
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        if (event->source() == Qt::MouseEventNotSynthesized && event->buttons().testFlag(Qt::LeftButton))
            forwardTouch(mouseContact, Move, event->localPos());
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->source() == Qt::MouseEventNotSynthesized && event->button() == Qt::LeftButton)
            forwardTouch(mouseContact, Up, event->localPos());
    }

private:
    struct Contact {
        int id = unusedContact;
        float x = 0;
        float y = 0;
    };

    void startGpu(const QString& workDir, bool allowDirect) {
        renderer = Renderer::StartingGpu;
        startup = localized("Starting the GPU…", "正在启动 GPU…");
        nativeGpu = !QFileInfo(QStringLiteral("/system/bin/linker64")).isExecutable();
        // On the native backend only, Auto keeps QuartzCore software compositing.
        // The full Metal compositor remains selectable with --renderer gpu-copy.
        appsOnlyGpu = nativeGpu && allowDirect;
        const QString executable = gpuExecutable();
        if (!QFileInfo(executable).isExecutable() || !QDir().mkpath(workDir) || !installGpuBundle(root, watch)) {
            QFile output(gpuLog);
            if (output.open(QIODevice::WriteOnly | QIODevice::Truncate))
                output.write("Could not prepare the Vulkan renderer or the Metal bundle.\n");
            gpuFailed(localized("Could not prepare GPU support.", "无法准备 GPU 支持。"));
            return;
        }
        gpuWorkDir = workDir;
        gpuAttempt = GpuAttempt::Full;
        QFile(gpuLog).open(QIODevice::WriteOnly | QIODevice::Truncate);
        // On phones the v1 relay can stall after its first present, before a
        // Wayland callback. Keep Metal compositing but skip relay setup entirely.
        const bool useRelay = !phone || qgetenv("IDROID_DIRECT_DISPLAY") == "1";
        if (!useSdl && !nativeGpu && allowDirect && useRelay && QFileInfo(displayRelay).isExecutable()) {
            displaySocket = direct.listen();
            if (displaySocket.isEmpty()) qInfo("iOS panel: native Wayland display unavailable; using copied display");
        }
        launchGpu();
    }

    QString gpuExecutable() const {
        return nativeGpu ? nativeGpuPath + QStringLiteral("/gpu-host") : gpuPath + QStringLiteral("/libgpuhost.so");
    }

    // Full Sailfish boots use --scratch, so ikernel skips its normal
    // MobileGestalt cache invalidation. Include geometry and island capability
    // as in identity::sync_mobilegestalt_mode. Recognize earlier scale-only boots.
    bool prepareScale() {
        const QString marker = root + QStringLiteral(".sailfish-scale");
        QFile previous(marker);
        const QByteArray scale = display.spec().toLatin1() + (island == "off" ? "" : " island");
        const QByteArray old = previous.open(QIODevice::ReadOnly) ? previous.read(96) : QByteArray();
        if (old == scale || ((old == "3" || !previous.exists()) && scale == "1170x2532@3") ||
            (old == "2" && scale == "780x1688@2")) return true;
        const QFileInfo cache(root + QStringLiteral("/private/var/containers/Shared/SystemGroup/"
            "systemgroup.com.apple.mobilegestaltcache/Library/Caches/com.apple.MobileGestalt.plist"));
        const QString base = QFileInfo(root).canonicalFilePath();
        if (base.isEmpty() || (cache.exists() && (!cache.canonicalFilePath().startsWith(base + '/')
                                || !QFile::remove(cache.filePath())))) return false;
        QSaveFile out(marker);
        return out.open(QIODevice::WriteOnly) && out.write(scale) == scale.size() && out.commit();
    }

    void launchGpu() {
        renderer = Renderer::StartingGpu;
        gpuSocket = QStringLiteral("@harbour-guest-panel-") + QUuid::createUuid().toString();
        auto environment = QProcessEnvironment::systemEnvironment();
        if (nativeGpu) {
            environment.insert(QStringLiteral("LD_LIBRARY_PATH"), nativeGpuPath + QStringLiteral(":/usr/lib/sailfish-native"));
            environment.insert(QStringLiteral("VK_ICD_FILENAMES"), nativeGpuPath + QStringLiteral("/freedreno_icd.json"));
        } else {
            // Outside /system/bin, Halium's linker can omit both APEX ICU and the HAL directory.
            QStringList paths{gpuPath};
            // Halium loads the HAL by basename. Only this host process sees the private KGSL driver.
            if (gpuAttempt == GpuAttempt::Turnip) paths.prepend(gpuPath + QStringLiteral("/turnip"));
            if (QFileInfo::exists(QStringLiteral("/apex/com.android.i18n/lib64/libandroidicu.so")))
                paths << QStringLiteral("/apex/com.android.i18n/lib64");
            if (QDir(QStringLiteral("/vendor/lib64/hw")).exists())
                paths << QStringLiteral("/vendor/lib64/hw");
            environment.insert(QStringLiteral("LD_LIBRARY_PATH"), paths.join(QLatin1Char(':')));
        }
        environment.insert(QStringLiteral("XDG_CACHE_HOME"), gpuWorkDir);
        environment.insert(QStringLiteral("TMPDIR"), gpuWorkDir);
        const bool smallGpu = gpuAttempt != GpuAttempt::Full;
        if (smallGpu) environment.insert(QStringLiteral("M2V_SMALL_FLOOR"), QStringLiteral("1"));
        QStringList arguments{QStringLiteral("-v"), QStringLiteral("--surface-ram"), QStringLiteral("256")};
        if (gpuAttempt == GpuAttempt::Adapt) arguments << QStringLiteral("--adapt");
        if (phone) arguments << "--mode" << display.mode();
        if (watch) arguments << QStringLiteral("--mode") << WatchPanel::mode();
        if (!displaySocket.isEmpty()) {
            environment.insert(QStringLiteral("IDROID_DISPLAY_SOCKET"), QString::fromLatin1(displaySocket));
            environment.insert(QStringLiteral("LD_PRELOAD"), gpuPath + QStringLiteral("/libidroid_refresh.so"));
            arguments << QStringLiteral("--display") << (QStringLiteral("/system/bin/env -u LD_PRELOAD ") + displayRelay);
        }
        arguments << gpuSocket;
        gpuHost.setProcessEnvironment(environment);
        gpuHost.setWorkingDirectory(gpuWorkDir);
        gpuHost.setProcessChannelMode(QProcess::MergedChannels);
        QFile output(gpuLog);
        if (output.open(QIODevice::WriteOnly | QIODevice::Append)) {
            output.write("\nGPU attempt: " + gpuExecutable().toUtf8() + " " + arguments.join(QLatin1Char(' ')).toUtf8()
                         + (gpuAttempt == GpuAttempt::Turnip ? " (Turnip, small floor)\n"
                            : smallGpu ? " (small floor)\n" : "\n"));
            output.close();
        }
        gpuHost.setStandardOutputFile(gpuLog, QIODevice::Append);
        gpuClock.start();
        gpuLogOffset = output.size();
        gpuLogTail.clear();
        gpuProbe.start(100);
        gpuHost.start(gpuExecutable(), arguments, QIODevice::ReadOnly);
    }

    void checkGpu() {
        if (renderer == Renderer::Gpu) {
            checkDisplay();
            return;
        }
        QFile output(gpuLog);
        const QByteArray ready = "gpu-host: listening on " + gpuSocket.toUtf8() + '\n';
        if (gpuHost.state() == QProcess::Running && output.open(QIODevice::ReadOnly)
            && output.seek(gpuLogOffset) && output.read(128 * 1024).contains(ready)) {
            if (displaySocket.isEmpty()) gpuProbe.stop();
            else gpuProbe.setInterval(1000);
            renderer = Renderer::Gpu;
            startup = localized("Starting the system with the GPU…", "正在用 GPU 启动系统…");
            startGuest();
        } else if (gpuClock.elapsed() >= 15000) {
            gpuFailed(localized("GPU initialization timed out.", "GPU 初始化超时。"));
        }
    }

    void checkDisplay() {
        QFile output(gpuLog);
        if (!output.open(QIODevice::ReadOnly) || !output.seek(gpuLogOffset)) return;
        QByteArray logLines = gpuLogTail + output.read(128 * 1024);
        gpuLogOffset = output.pos();
        gpuLogTail = logLines.right(256);
        if (!logLines.contains("reims-vgpu: no window: display 0's window stays empty")
            && !logLines.contains("the display: the relay cannot run")
            && !logLines.contains("the display: no image reader")
            && !logLines.contains("the display: the image reader has no window"))
            return;
        qWarning("iOS panel: native display initialization failed; using copied display");
        gpuProbe.stop();
        direct.stop();
        releaseContacts();
        socket.abort();
    }

    void gpuFailed(const QString& reason) {
        if (renderer == Renderer::StartingGpu) {
            if (!displaySocket.isEmpty()) {
                qWarning("iOS panel: retrying the GPU without native display: %s", qPrintable(reason));
                renderer = Renderer::Stopped;
                gpuProbe.stop();
                stopProcess(gpuHost, 1000);
                direct.stop();
                displaySocket.clear();
                launchGpu();
                return;
            }
            // Keep the compositor on the CPU when only the smaller feature set is available.
            GpuAttempt next = gpuAttempt;
            if (gpuAttempt == GpuAttempt::Full && (watch || !nativeGpu)) next = GpuAttempt::Small;
            else if (!nativeGpu && gpuAttempt == GpuAttempt::Small) next = GpuAttempt::Adapt;
            else if (gpuAttempt == GpuAttempt::Adapt && QFileInfo::exists(QStringLiteral("/dev/kgsl-3d0")))
                next = GpuAttempt::Turnip;
            if (!gpuWorkDir.isEmpty() && next != gpuAttempt) {
                renderer = Renderer::Stopped;
                gpuProbe.stop();
                stopProcess(gpuHost, 1000);
                gpuAttempt = next;
                appsOnlyGpu = true;
                launchGpu();
                return;
            }
            renderer = Renderer::Cpu;
            gpuProbe.stop();
            stopProcess(gpuHost, 1000);
            QFile output(gpuLog);
            if (output.open(QIODevice::WriteOnly | QIODevice::Append))
                output.write("CPU fallback: " + reason.toUtf8() + '\n');
            startup = localized("GPU unavailable. Starting on the CPU…", "GPU 不可用，正在用 CPU 启动系统…");
            startGuest();
        } else if (renderer == Renderer::Gpu) {
            fail(reason + QStringLiteral("\n") + gpuLog);
        }
    }

    void prepareCompanion() {
        const QString phoneHome = FirmwareSetup({}, FirmwareSetup::Phone).selectedSystem();
        const QString watchHome = FirmwareSetup({}, FirmwareSetup::Watch).selectedSystem();
        if (watchHome.isEmpty() || phoneHome.isEmpty() || firmware != (watch ? watchHome : phoneHome)) return;
        if (phone) homeOverlay.setWatchAvailable(true);
        const QSettings settings;
        const bool clocks = settings.value("watch/syncClocks", false).toBool();
        const bool alarmOptIn = settings.value("watch/syncAlarmsV2", false).toBool();
        if (!clocks && !alarmOptIn) return;
        const auto supported = [](const QString& base, const QByteArray& build) {
            QFile version(base + "/root/System/Library/CoreServices/SystemVersion.plist");
            return version.open(QIODevice::ReadOnly) && version.read(65536).contains("<string>" + build + "</string>");
        };
        if (!supported(phoneHome, "24B156") || !supported(watchHome, "24S118")) return;
        const QString module = watch ? "native-clock-watch/idroid-stopwatch.dylib" : "native-clock-phone/idroid-stopwatch.dylib";
        if (!prepareDaemon(root, QFileInfo(guestDaemon).dir().filePath(module)).isEmpty()) return;
        syncClocks = clocks;
        syncAlarms = alarmOptIn;
        if (watch && syncClocks) {
            stopwatch.follow(phoneHome + "/root", root, ClockLink::Stopwatch);
            countdown.follow(phoneHome + "/root", root, ClockLink::Countdown);
        }
        if (watch && syncAlarms) alarms.follow(phoneHome + "/root", root, ClockLink::Alarm);
    }

    void prepareCamera() {
        if (!runtimeDirectory || !runtimeDirectory->isValid() || !QFileInfo(cameraProvider).isReadable()) return;
        std::unique_ptr<CameraLink> bridge(new CameraLink);
        const QJsonObject lenses = bridge->discover();
        if (lenses.isEmpty()) return;
        const QDir runtime(runtimeDirectory->path());
        const QString socketPath = runtime.filePath(QStringLiteral("camera.sock"));
        const QString inventoryPath = runtime.filePath(QStringLiteral("camera-capabilities.json"));
        QSaveFile inventory(inventoryPath);
        const QByteArray json = QJsonDocument(lenses).toJson(QJsonDocument::Compact);
        if (!inventory.open(QIODevice::WriteOnly) || inventory.write(json) != json.size() || !inventory.commit()
            || !bridge->listen(socketPath)) {
            qWarning("iOS camera: could not prepare the local camera link");
            return;
        }
        const QString error = runFwprep({QStringLiteral("camera"), root, cameraProvider, inventoryPath});
        if (!error.isEmpty()) {
            qWarning("iOS camera: %s", qPrintable(error));
            return;
        }
        cameraSocket = socketPath;
        CameraLink* link = bridge.release();
        link->setVisible(false);
        connect(&hardware, &HostHardware::captureChanged, link, &CameraLink::setVisible);
        connect(&cameraThread, &QThread::finished, link, &QObject::deleteLater);
        link->moveToThread(&cameraThread);
        cameraThread.start();
        qInfo("iOS camera: prepared %d lens(es)", lenses.size());
    }

    void prepareLocation(bool unified) {
        if (!runtimeDirectory || !runtimeDirectory->isValid() || (!unified && !QFileInfo(locationProvider).isReadable())) return;
        const QString socketPath = unified ? QStringLiteral("--idlc") : QDir(runtimeDirectory->path()).filePath(QStringLiteral("gps.sock"));
        // GeoClue can block startUpdates for an entire D-Bus timeout on wake.
        // Keep the GPS socket and positioning plugin in their own event loop.
        location.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        location.start(QCoreApplication::applicationFilePath(), QStringList{"--location-service", socketPath});
        if (!location.waitForReadyRead(3000) || location.readLine() != "ready\n") {
            qWarning("iOS GPS service unavailable");
            stopProcess(location, 500);
            return;
        }
        if (unified) {
            connect(&location, &QProcess::readyReadStandardOutput, this, [this] {
                while (location.bytesAvailable() >= 48) {
                    const auto report = location.read(48);
                    if (locationLevel) hardware.sendLocation(report);
                }
            });
            updateHostActivity();
            return;
        }
        const QString error = runFwprep({QStringLiteral("location"), root, locationProvider});
        if (!error.isEmpty()) {
            qWarning("iOS GPS: %s", qPrintable(error));
            stopProcess(location, 500);
            return;
        }
        locationSocket = socketPath;
        updateHostActivity();
    }

    void updateHostActivity() {
        audio.foreground(displayAwake && (useSdl ? sdlActive : isActive() && isExposed()));
        const bool active = displayAwake && panelOn && (useSdl ? sdlActive : isActive() && isExposed())
            && socket.state() == QAbstractSocket::ConnectedState;
        hardware.setCaptureActive(active);
        airDrop.setActive(active);
        if (location.state() != QProcess::Running) return;
        const int level = LocationReport::demand(active, locationSocket.isEmpty() ? locationDemand : 2u);
        if (level != locationLevel) {
            locationLevel = level;
            location.write(QByteArray(1, char('0' + level)));
        }
    }

    void startGuest() {
        QStringList arguments = {QStringLiteral("--root"), root, QStringLiteral("--scratch"), scratch,
                                 QStringLiteral("--panel-port"), QString::number(port),
                                 QStringLiteral("--refresh"), QString::number(refreshHz)};
        if (phone) {
            arguments << "--phone-display" << display.spec();
            if (island != "off") arguments << "--dynamic-island" << island;
        }
        if (phone && qgetenv("IDROID_HOME_CORES") == "1") arguments << "--home-cores";
        QString batteryPath, speakerPath;
        if (runtimeDirectory && runtimeDirectory->isValid()) {
            if (useSdl && qgetenv("IDROID_PANEL_SHM") != "0") {
                panelSocket = QDir(runtimeDirectory->path()).filePath(QStringLiteral("panel.sock"));
                arguments << QStringLiteral("--panel-socket") << panelSocket;
            }
            batteryPath = QDir(runtimeDirectory->path()).filePath(QStringLiteral("battery.sock"));
            arguments << QStringLiteral("--battery-socket") << batteryPath;
            if (!watch) {
                speakerPath = QDir(runtimeDirectory->path()).filePath(QStringLiteral("audio.sock"));
                arguments << "--audio-socket" << speakerPath;
            }
        }
        if (renderer == Renderer::Gpu) {
            arguments << QStringLiteral("--gpu") << gpuSocket;
            if (appsOnlyGpu) {
                arguments << QStringLiteral("--gpu-not") << QStringLiteral("backboardd")
                          << QStringLiteral("--system-env") << QStringLiteral("CA_DISABLE_ASYNCHRONOUS=1");
                qInfo("Vulkan for applications, CPU compositor");
            }
            if (cameraSocket.isEmpty()) arguments << QStringLiteral("--gpu-not") << QStringLiteral("cameracaptured");
            arguments << QStringLiteral("--system-env") << QStringLiteral("CA_DISABLE_PRECOMPILED_PIPELINES=1")
                      << QStringLiteral("--system-env") << QStringLiteral("CA_DISABLE_COMPRESSED_CG_IMAGES=1")
                      << QStringLiteral("--system-env") << (phone && !nativeGpu && qgetenv("IDROID_RENDERBOX_GPU") == "1" ? "RB_DISABLE_GPU=0" : "RB_DISABLE_GPU=1")
                      << QStringLiteral("--system-env") << QStringLiteral("CA_DISABLE_COMPUTE_BLUR=1")
                      << QStringLiteral("--system-env") << QStringLiteral("CA_DISABLE_BACKDROP_COMPUTE=1");
        } else {
            arguments << QStringLiteral("--system-env") << QStringLiteral("CA_DISABLE_ASYNCHRONOUS=1");
        }
        auto environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("IDROID_PANEL_BIND"), QStringLiteral("127.0.0.1"));
        if (phone && !environment.contains("IDROID_CAMERA_HOLE")) {
            const QByteArray hole = display.cameraHole(cameraCutout());
            if (!hole.isEmpty()) environment.insert("IDROID_CAMERA_HOLE", QString::fromLatin1(hole));
        }
        environment.insert(QStringLiteral("IDROID_NETWORK_INTERFACE"), QStringLiteral("usb-ethernet"));
        if (!cameraSocket.isEmpty()) environment.insert(QStringLiteral("IDROID_CAMERA_SOCKET"), cameraSocket);
        if (!locationSocket.isEmpty()) environment.insert(QStringLiteral("IDROID_GPS_SOCKET"), locationSocket);
        if (qgetenv("IDROID_IAP_IN") == "1" && !radio.start(environment)) {
            environment.remove("IDROID_IAP_IN");
            qWarning("BlueZ radio unavailable");
        }
        const bool useWifi = environment.value("IDROID_WIFI") == "1";
        QString wifiPath;
        if (useWifi && runtimeDirectory && runtimeDirectory->isValid() && qgetenv("IDROID_WIFI_WIF1") != "1") {
            wifiPath = QDir(runtimeDirectory->path()).filePath("wifi.sock");
            arguments << "--wifi-socket" << wifiPath;
            // Select the upstream event socket as well as its ioctl handler.
            environment.remove("IDROID_WIFI");
        }
        if (syncClocks || syncAlarms) {
            QStringList apps;
            if (!watch) apps << "MobileTimer";
            if (watch && syncClocks) apps << "NanoStopwatch" << "NanoTimer";
            if (watch && syncAlarms) apps << "NanoAlarm";
            if (syncAlarms) arguments << "--guest-env" << "IDROID_SYNC_ALARMS=1";
            arguments << "--only" << apps.join(',')
                      << "--guest-env" << "DYLD_INSERT_LIBRARIES=/usr/libexec/idroid-stopwatch.dylib";
        } else if (useWifi && qgetenv("IDROID_WIFI_TRACE") == "1") {
            arguments << "--log" << "missing" << "--only" << "wifid";
        }
        arguments << QStringLiteral("/sbin/launchd");
        if (environment.value("IDROID_IAP_IN") == "1" && !environment.contains("IDROID_AVC")) {
            const QString endpoint = QStringLiteral("idroid.avc.") + QUuid::createUuid().toString();
            avc.setProcessChannelMode(QProcess::ForwardedErrorChannel);
            avc.start(QCoreApplication::applicationFilePath(), QStringList() << "--avc-service" << endpoint);
            if (avc.waitForReadyRead(1000) && avc.readLine() == "OK\n") {
                environment.insert("IDROID_AVC", endpoint);
            } else {
                stopProcess(avc, 500);
                qWarning("CarPlay AVC service unavailable");
            }
        }
        guest.setProcessEnvironment(environment);
        guest.setWorkingDirectory(firmware);
        guest.setProcessChannelMode(QProcess::MergedChannels);
        guest.setStandardOutputFile(log);
        auto boot = [this, arguments, batteryPath, speakerPath] {
            guest.start(kernel, arguments, QIODevice::ReadOnly);
            const bool background = !watch && QSettings().value("audio/background", false).toBool();
            if (background) connect(&audio, &AudioLink::playingChanged, &homeOverlay, &HomeOverlay::setPlaying, Qt::UniqueConnection);
            audio.start(speakerPath, background);
            updateHostActivity();
            hardware.start(batteryPath, watch, phone && QSettings().value("hardware/cellular", false).toBool());
            requestUpdate();
        };
        if (useWifi) wlan.start(firmware, boot, wifiPath);
        else boot();
    }

    void fail(const QString& message) {
        audio.stop();
        homeOverlay.setEnabled(false);
        stopSdl();
        showFullScreen();
        renderer = Renderer::Stopped;
        hardware.stop();
        stopProcess(location, 500);
        gpuProbe.stop();
        failure = message;
        if (!log.isEmpty()) failure += QStringLiteral("\n\n") + log;
        retry.stop();
        socket.abort();
        guest.stop();
        stopProcess(avc, 500);
        radio.stop();
        wlan.stop();
        cameraThread.quit();
        stopProcess(gpuHost, 3000);
        direct.stop();
        requestUpdate();
    }

    void receive() {
        while (socket.bytesAvailable() > 0) {
            if (incoming.isNull()) {
                auto* bytes = reinterpret_cast<char*>(header.data());
                const qint64 count = socket.read(bytes + headerBytes, header.size() - headerBytes);
                if (count <= 0) return;
                headerBytes += count;
                if (headerBytes != qint64(header.size())) return;
                headerBytes = 0;
                const auto kind = qFromLittleEndian<quint32>(header.data());
                const auto width = qFromLittleEndian<quint32>(header.data() + 4);
                const auto height = qFromLittleEndian<quint32>(header.data() + 8);
                if (kind == powerMagic) {
                    panelOn = width != 0;
                    powerKnown = true;
                    reconcileLock(true);
                    if (!panelOn) releaseContacts();
                    updateHostActivity();
                    requestUpdate();
                    continue;
                }
                if (kind == sensorRateMagic) {
                    if (width == 8) {
                        locationDemand = height;
                        updateHostActivity();
                    } else hardware.setSensorInterval(width, height);
                    continue;
                }
                if ((kind != frameMagic && kind != bgraFrameMagic) || !width || !height || width > maxPanelSize || height > maxPanelSize) {
                    socket.abort();
                    return;
                }
                if (traceCopy) receiveStart = statsClock.nsecsElapsed();
                const auto format = kind == bgraFrameMagic ? QImage::Format_RGB32 : QImage::Format_RGBA8888;
                if (buffer.size() == QSize(width, height) && buffer.format() == format) incoming.swap(buffer);
                else incoming = QImage(width, height, format);
                if (incoming.isNull()) {
                    socket.abort();
                    return;
                }
            }
            const qint64 total = qint64(incoming.bytesPerLine()) * incoming.height();
            const qint64 count = socket.read(reinterpret_cast<char*>(incoming.bits()) + pixelBytes, total - pixelBytes);
            if (count <= 0) return;
            pixelBytes += count;
            if (pixelBytes != total) return;
            pixelBytes = 0;
            if (frame.isNull() || frame.size() != incoming.size())
                qInfo("iOS panel frame %dx%d", incoming.width(), incoming.height());
            if (bootClock.isValid() && frame.isNull()) qInfo() << "First panel frame received (ms)" << bootClock.elapsed();
            frame.swap(incoming);
            buffer.swap(incoming);
            incoming = QImage();
            direct.copiedFrame();
            if (!direct.active()) {
                if (traceCopy) {
                    received = statsClock.nsecsElapsed();
                    sequence = qFromLittleEndian<quint32>(header.data() + 12);
                    qInfo("panel-rx seq=%u read_us=%lld replaced=%d", sequence, (received - receiveStart) / 1000, int(copyPending));
                }
                copyPending = true;
                requestUpdate();
            }
        }
    }

    QRectF panelRect() const {
        if (direct.active()) return direct.pictureRect();
        if (watch) return WatchPanel(size()).screen;
        const QRectF bounds = QRectF(QPointF(), size()).adjusted(8, 8, -8, -8);
        if (frame.isNull() || bounds.isEmpty()) return {};
        const QSizeF fitted = QSizeF(frame.size()).scaled(bounds.size(), Qt::KeepAspectRatio);
        return QRectF(bounds.center() - QPointF(fitted.width() / 2, fitted.height() / 2), fitted);
    }

    void drawWatch(QPainter& painter, const WatchPanel& panel) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        const qreal unit = panel.crown.width() / 43;
        const qreal rim = 12 * unit;
        painter.setBrush(QColor(156, 160, 165));
        painter.drawRoundedRect(panel.crown, rim, rim);
        painter.drawRoundedRect(panel.side.adjusted(0, 0, -rim, 0), rim, rim);
        painter.setBrush(QColor(55, 58, 63));
        for (int i = 1; i <= 8; ++i)
            painter.drawRect(QRectF(panel.crown.left(), panel.crown.top() + i * 8 * unit, 38 * unit, 3 * unit));
        painter.drawRoundedRect(QRectF(panel.screen).adjusted(-rim, -rim, rim, rim), rim, rim);
        painter.fillRect(panel.screen, Qt::black);
    }

    void draw() {
        const QRect bounds(QPoint(), size());
        const WatchPanel layout(size());
        direct.update(isExposed() && isVisible() && panelOn && failure.isEmpty(),
                      watch ? layout.screen : bounds.adjusted(8, 8, -8, -8));
        if (!isExposed() || size().isEmpty()) return;
        const auto start = traceCopy ? statsClock.nsecsElapsed() : 0;
        backingStore.resize(size());
        backingStore.beginPaint(bounds);
        {
            QPainter painter(backingStore.paintDevice());
            painter.fillRect(bounds, Qt::black);
            if (watch && failure.isEmpty()) drawWatch(painter, layout);
            if (!failure.isEmpty() || (frame.isNull() && !direct.active() && panelOn)) {
                painter.setPen(Qt::white);
                painter.drawText(bounds.adjusted(24, 24, -24, -24), Qt::AlignCenter | Qt::TextWordWrap,
                                 failure.isEmpty() ? startup : failure);
            } else if (panelOn && !direct.active()) {
                painter.drawImage(panelRect(), frame);
            }
        }
        backingStore.endPaint();
        const auto painted = traceCopy ? statsClock.nsecsElapsed() : 0;
        backingStore.flush(bounds);
        if (traceCopy && copyPending && !direct.active() && panelOn)
            qInfo("panel-draw seq=%u queue_us=%lld paint_us=%lld flush_us=%lld", sequence,
                  (start - received) / 1000, (painted - start) / 1000, (statsClock.nsecsElapsed() - painted) / 1000);
        if (copyPending && !direct.active() && panelOn) recordFrame("copied frames drawn");
        copyPending = false;
    }

    void recordFrame(const char* path) {
        if (bootClock.isValid()) {
            qInfo() << "First panel presentation (ms)" << bootClock.elapsed() << path;
            bootClock.invalidate();
        }
        if (!collectStats) return;
        const qint64 now = statsClock.nsecsElapsed();
        const qint64 gap = now - lastFrame;
        lastFrame = now;
        if (statsPath != path || gap > 1000000000) {
            statsPath = path;
            intervals.clear();
            statsStart = now;
            return;
        }
        intervals.push_back(gap);
        const qint64 elapsed = now - statsStart;
        if (elapsed < 2000000000) return;
        std::sort(intervals.begin(), intervals.end());
        const size_t p95 = (intervals.size() * 95 + 99) / 100 - 1;
        qInfo("iOS panel: %s: %zu frames in %.2f s (%.1f fps), P95 interval %.1f ms, max %.1f ms",
              path, intervals.size(), elapsed / 1e9, intervals.size() * 1e9 / elapsed, intervals[p95] / 1e6, intervals.back() / 1e6);
        intervals.clear();
        statsStart = now;
    }

    void setSdlActive(bool active) {
        if (!active) releaseContacts();
        active = active && displayAwake;
        if (sdlReady && useSdl && sdl.state() == QProcess::Running)
            sdl.write(active ? "1" : "0", 1);
        sdlActive = active;
        if (lockEnabled) lockFocus.start();
        homeOverlay.setExternalActive(active);
        updateHostActivity();
    }

    void readSdl() {
        while (useSdl && sdl.canReadLine()) {
            const auto line = sdl.readLine().trimmed();
            if (line == "ready") {
                releaseContacts();
                sdlReady = true;
                if (bootClock.isValid()) {
                    qInfo() << "First SDL presentation (ms)" << bootClock.elapsed();
                    bootClock.invalidate();
                }
                hide();
                setSdlActive(sdlFocused);
            } else if (line == "quit") {
                useSdl = false;
                QCoreApplication::quit();
            } else if (line.startsWith("active ")) {
                qInfo("SDL %s", line.constData());
                sdlFocused = line == "active 1";
                if (sdlReady) setSdlActive(sdlFocused);
            } else if (sdlActive && line.startsWith("touch ")) {
                const auto parts = line.split(' ');
                if (parts.size() != 6) continue;
                const int phase = parts[2].toInt(), height = parts[5].toInt();
                if (phase < 0 || phase > 2 || height <= 0) continue;
                // The child reports coordinates relative to its fitted texture.
                forwardTouch(parts[1].toInt(), TouchPhase(phase),
                             QPointF(parts[3].toDouble(), parts[4].toDouble() * height), QRectF(0, 0, 1, height));
            }
        }
    }

    void stopSdl() {
        if (!useSdl) return;
        useSdl = false;
        setSdlActive(false);
        stopProcess(sdl, 500);
    }

    void fallbackSdl() {
        if (!useSdl) return;
        qWarning("SDL unavailable, returning to Qt display");
        const bool foreground = sdlActive;
        stopSdl();
        // Let Lipstick finish removing the failed fullscreen surface before mapping Qt.
        QTimer::singleShot(foreground ? 450 : 0, this, [this, foreground] {
            showFullScreen();
            if (foreground) requestActivate();
        });
        socket.abort(); // Retry with pictures enabled, including the current frame.
    }

    void reconcileLock(bool fresh) {
        if (!lockEnabled || !lockGate.pending()) return;
        if (lockGate.step(powerKnown && !powerHeld, panelOn, fresh, lockClock.elapsed())) {
            powerHeld = true;
            const auto generation = ++powerGeneration;
            packet({keyMagic, 0x0c, 0x30, 1, 0});
            QTimer::singleShot(150, this, [this, generation] {
                if (powerGeneration != generation) return;
                packet({keyMagic, 0x0c, 0x30, 0, 0});
                powerHeld = false;
                reconcileLock(true);
            });
        }
        if (lockGate.pending()) lockRetry.start();
        else lockRetry.stop();
    }

    void selectPictures() {
        const bool bgra = phone && qgetenv("IDROID_PANEL_BGRA") != "0";
        packet({noPicturesMagic, (useSdl || !displayAwake) ? 2u : direct.active() ? 1u : 0u, bgra ? bgraFrameMagic : 0u, 0, 0});
    }

    void packet(const std::array<quint32, 5>& values) {
        if (socket.state() != QAbstractSocket::ConnectedState) return;
        std::array<uchar, 20> bytes;
        for (size_t index = 0; index < values.size(); ++index)
            qToLittleEndian(values[index], bytes.data() + index * sizeof(quint32));
        socket.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    }

    void sendSensor(quint32 sensor, float x, float y, float z) {
        if (sensor != 5 && socket.bytesToWrite() > 4096) return;
        timespec now{};
        if (clock_gettime(CLOCK_MONOTONIC, &now) == 0) {
            const quint64 ns = quint64(now.tv_sec) * 1000000000ULL + quint64(now.tv_nsec);
            packet({timeMagic, quint32(ns), quint32(ns >> 32), 0, 0});
        }
        packet({sensorMagic, sensor, floatBits(x), floatBits(y), floatBits(z)});
    }

    void forwardTouch(int id, TouchPhase phase, const QPointF& position, QRectF rect = {}) {
        if (rect.isEmpty()) rect = panelRect();
        if (rect.isEmpty() || !failure.isEmpty()) return;
        if (watch) {
            float turn = 0;
            const auto action = phase == Down ? watchInput.press(id, position, WatchPanel(size()))
                              : phase == Move ? watchInput.move(id, position, turn) : watchInput.release(id);
            if (action == WatchInput::Home) {
                packet({keyMagic, 0x0c, 0x40, 1, 0});
                packet({keyMagic, 0x0c, 0x40, 0, 0});
            } else if (action == WatchInput::Scroll) {
                packet({wheelMagic, floatBits(turn), 0, 0, 0});
            } else if (action == WatchInput::PowerDown || action == WatchInput::PowerUp) {
                packet({keyMagic, 0x0c, 0x30, action == WatchInput::PowerDown ? 1u : 0u, 0});
            }
            if (action != WatchInput::Pass) return;
        }
        if (!panelOn) {
            if (phase == Down && rect.contains(position) && !powerHeld && !lockGate.pending()) {
                packet({keyMagic, 0x0c, 0x30, 1, 0});
                packet({keyMagic, 0x0c, 0x30, 0, 0});
            }
            return;
        }
        auto slot = contacts.begin();
        while (slot != contacts.end() && slot->id != (phase == Down ? unusedContact : id)) ++slot;
        if (slot == contacts.end()) return;
        if (phase == Down && !rect.contains(position)) return;
        qreal y = position.y();
        if (phase == Down && !watch) {
            const qreal rim = screen()->logicalDotsPerInchY() * 5.0 / 25.4;
            if (y < rect.top() + rim) y = rect.top();
            else if (y > rect.bottom() - rim) y = rect.bottom();
        }
        slot->id = phase == Up ? unusedContact : id;
        slot->x = qBound(0.0, (position.x() - rect.left()) / rect.width(), 1.0);
        slot->y = qBound(0.0, (y - rect.top()) / rect.height(), 1.0);
        packet({touchMagic, quint32(slot - contacts.begin()), phase, floatBits(slot->x), floatBits(slot->y)});
    }

    // Match PanelView.backEnd and appSwitcher in normalized panel coordinates.
    // Both SDL and Qt use the same control socket and contact table.
    unsigned swipeGeneration = 0;
    void swipe(const QString& action) {
        if (!panelOn || !displayAwake || socket.state() != QAbstractSocket::ConnectedState) return;
        releaseContacts();
        const unsigned generation = swipeGeneration;
        const bool switcher = action == "switcher";
        const bool pullDown = action == "C" || action == "N";
        const float startX = action == "C" ? 0.88f : 0.12f;
        const int steps = switcher ? 28 : pullDown ? 18 : 4;
        const int interval = switcher || pullDown ? 16 : 12;
        auto send = [this, generation, switcher, pullDown, startX](TouchPhase phase, float t) {
            if (generation != swipeGeneration) return;
            auto& finger = contacts.front();
            finger.id = phase == Up ? unusedContact : -3;
            if (pullDown) {
                finger.x = startX;
                finger.y = 0.44f * t;
            } else if (switcher) {
                finger.x = 0.5f;
                finger.y = 0.62f + 0.38f * (1 - t) * (1 - t);
            } else {
                finger.x = 0.6f * t;
                finger.y = 0.5f;
            }
            packet({touchMagic, 0, phase, floatBits(finger.x), floatBits(finger.y)});
        };
        send(Down, 0);
        for (int i = 1; i <= steps; ++i) {
            QTimer::singleShot(i * interval, Qt::PreciseTimer, this, [send, i, steps, switcher] {
                send(Move, float(i) / steps);
                if (!switcher && i == steps) send(Up, 1);
            });
        }
        if (switcher) QTimer::singleShot(steps * interval + 300, this, [send] { send(Up, 1); });
    }

    void releaseContacts() {
        ++swipeGeneration;
        if (watchInput.reset() == WatchInput::PowerUp) packet({keyMagic, 0x0c, 0x30, 0, 0});
        for (size_t index = 0; index < contacts.size(); ++index) {
            auto& contact = contacts[index];
            if (contact.id == unusedContact) continue;
            packet({touchMagic, quint32(index), Cancel, floatBits(contact.x), floatBits(contact.y)});
            contact.id = unusedContact;
        }
    }

    const bool watch;
    int refreshHz = 30;
    bool phone = false;
    PhoneDisplay display;
    QString island;
    WatchInput watchInput;
    HomeOverlay homeOverlay;
    QBackingStore backingStore;
    QTcpSocket socket;
    std::unique_ptr<QLockFile> sessionLock;
    std::unique_ptr<QTemporaryDir> runtimeDirectory;
    QThread cameraThread;
    QString cameraSocket;
    QString locationSocket;
    HostHardware hardware;
    AudioLink audio;
    AirDropLink airDrop;
    bool syncClocks = false, syncAlarms = false;
    ClockLink stopwatch, countdown, alarms;
    WatchTimerWake timerWake;
    QProcess location;
    quint32 locationDemand = 0;
    int locationLevel = 0;
    RadioLink radio;
    WlanLink wlan;
    bool useSdl = false, sdlReady = false, sdlActive = false, sdlFocused = false;
    QProcess sdl;
    QProcess avc;
    GuestProcess guest;
    QProcess gpuHost;
    QTimer retry;
    QTimer gpuProbe;
    QElapsedTimer bootClock;
    QElapsedTimer gpuClock;
    QElapsedTimer statsClock;
    QImage frame;
    QImage incoming;
    QImage buffer;
    Renderer renderer = Renderer::Stopped;
    QString firmware;
    QString root;
    QString kernel;
    QString scratch;
    QString startup;
    QString failure;
    QString log;
    QString gpuSocket;
    QString gpuLog;
    bool nativeGpu = false;
    bool appsOnlyGpu = false;
    GpuAttempt gpuAttempt = GpuAttempt::Full;
    QString gpuWorkDir;
    QByteArray displaySocket;
    qint64 gpuLogOffset = 0;
    QByteArray gpuLogTail;
    std::array<uchar, 16> header;
    std::array<Contact, 5> contacts;
    qint64 headerBytes = 0;
    qint64 pixelBytes = 0;
    QString panelSocket;
    quint16 port = 0;
    bool displayAwake = true;
    bool panelOn = true;
    bool lockEnabled = false, lockForeground = true, powerKnown = false, powerHeld = false;
    quint64 powerGeneration = 0;
    GuestLock lockGate;
    QElapsedTimer lockClock;
    QTimer lockFocus, lockRetry;
    const bool traceCopy = qEnvironmentVariableIsSet("IDROID_COPY_TRACE");
    qint64 receiveStart = 0, received = 0;
    quint32 sequence = 0;
    bool copyPending = false;
    bool collectStats = qEnvironmentVariableIsSet("IDROID_DISPLAY_STATS");
    const char* statsPath = nullptr;
    qint64 statsStart = 0, lastFrame = 0;
    std::vector<qint64> intervals;
    DirectDisplay direct;
};

}

int runAvcService(const char *endpoint);

int main(int argc, char* argv[]) {
    if (argc == 3 && std::strcmp(argv[1], "--location-service") == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        QCoreApplication app(argc, argv);
        LocationLink link;
        if (!link.listen(QString::fromLocal8Bit(argv[2]))) return EXIT_FAILURE;
        QSocketNotifier input(STDIN_FILENO, QSocketNotifier::Read);
        QObject::connect(&input, &QSocketNotifier::activated, &app, [&link](int fd) {
            char states[64];
            const auto count = read(fd, states, sizeof(states));
            if (count <= 0) QCoreApplication::quit();
            else link.setDemand(qBound(0, states[count - 1] - '0', 2));
        });
        puts("ready");
        fflush(stdout);
        return app.exec();
    }
    if (argc == 3 && std::strcmp(argv[1], "--avc-service") == 0)
        return runAvcService(argv[2]);
    if (argc == 2 && std::strcmp(argv[1], "--launch") == 0) {
        execl("/usr/bin/systemctl", "systemctl", "--user", "start", "harbour-guest-panel.service",
              static_cast<char*>(nullptr));
        return EXIT_FAILURE;
    }
    QGuiApplication application(argc, argv);
    ManagedShutdown shutdown;
    application.setApplicationName(QStringLiteral("harbour-guest-panel"));
    application.setApplicationDisplayName(QStringLiteral("iFish"));
    QCommandLineParser options;
    options.addHelpOption();
    const QCommandLineOption firmware(QStringLiteral("firmware-dir"), QStringLiteral("Directory for the IPSW and prepared system."),
                                      QStringLiteral("directory"));
    options.addOption(firmware);
    const QCommandLineOption device(QStringLiteral("device"), QStringLiteral("Firmware model: iPhone14,7, iPad14,1 or Watch7,1."), QStringLiteral("model"));
    options.addOption(device);
    const QCommandLineOption renderer(QStringLiteral("renderer"), QStringLiteral("Renderer: auto, gpu-copy, or cpu."),
                                      QStringLiteral("mode"), QStringLiteral("auto"));
    options.addOption(renderer);
    options.process(application);
    const QString mode = options.value(renderer);
    if (mode != QStringLiteral("auto") && mode != QStringLiteral("gpu-copy") && mode != QStringLiteral("cpu"))
        options.showHelp(EXIT_FAILURE);
    const auto rendererMode = mode == QStringLiteral("cpu") ? RenderMode::Cpu
        : mode == QStringLiteral("gpu-copy") ? RenderMode::GpuCopy : RenderMode::Auto;
    const QString model = options.isSet(device) ? options.value(device)
        : QSettings().value(QStringLiteral("firmware/device"), QStringLiteral("iPhone14,7")).toString();
    const int index = FirmwareSetup::indexForModel(model);
    if (index < 0) options.showHelp(EXIT_FAILURE);
    FirmwareSetup setup(options.value(firmware), index);
    if (qgetenv("IDROID_COMPANION") == "1" && (!setup.isWatch() || setup.selectedSystem().isEmpty()))
        return EXIT_FAILURE;
    std::unique_ptr<PanelWindow> window;
    QQuickView setupView;
    auto openPanel = [&] {
        const QString directory = setup.firmwareDirectory();
        const QString installed = setup.selectedSystem();
        if (installed.isEmpty()) return false;
        if (!setup.isWatch() && setupView.rootObject())
            QSettings().setValue("audio/background", setupView.rootObject()->property("backgroundAudio"));
        if (setup.selectedDevice() != FirmwareSetup::Phone) {
            qunsetenv("IDROID_IAP_IN");
        } else if (setupView.rootObject()) {
            const bool enabled = setupView.rootObject()->property("carPlayEnabled").toBool();
            if (enabled) qputenv("IDROID_IAP_IN", "1");
            else qunsetenv("IDROID_IAP_IN");
        }
        if (setup.selectedDevice() == FirmwareSetup::Phone && setupView.rootObject()) {
            QSettings settings;
            settings.setValue("display/sdl", setupView.rootObject()->property("sdlDisplay"));
            const int limit = refreshLimits.value(setupView.rootObject()->property("refreshIndex").toInt(), 60);
            settings.setValue("display/refresh", limit);
            settings.setValue("display/fast", limit != 30);
            settings.setValue("display/reduced", setupView.rootObject()->property("lowerResolution"));
            settings.setValue("display/points", interfaceWidths.value(setupView.rootObject()->property("widthIndex").toInt(), -1));
            settings.setValue("display/island", islandModes.value(setupView.rootObject()->property("islandIndex").toInt(), "off"));
            settings.setValue("display/immersive", setupView.rootObject()->property("immersive"));
            settings.setValue("hardware/cellular", setupView.rootObject()->property("mobileSignal"));
            settings.setValue("display/lock", setupView.rootObject()->property("lockGuest"));
            settings.setValue("watch/syncClocks", setupView.rootObject()->property("syncClocks"));
            settings.setValue("watch/syncAlarmsV2", setupView.rootObject()->property("syncAlarms"));
        }
        window.reset(new PanelWindow(setup.isWatch()));
        window->showFullScreen();
        window->start(directory, installed, rendererMode, setup.selectedDevice() == FirmwareSetup::Phone);
        return true;
    };
    bool reboot = false;
    if (qgetenv("IDROID_MANAGED") == "1") {
        QFile marker(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/harbour-guest-panel.restart");
        if (marker.open(QIODevice::ReadOnly)) {
            const auto age = QFileInfo(marker).lastModified().secsTo(QDateTime::currentDateTime());
            const QByteArray carPlay = marker.read(2);
            reboot = marker.remove() && age >= 0 && age < 30 && (carPlay == "0" || carPlay == "1");
            if (reboot) qputenv("IDROID_IAP_IN", carPlay);
        }
    }
    if ((reboot || options.isSet(device)) && openPanel()) return application.exec();
    if (!setup.hostSupported()) qWarning().noquote() << setup.detail();
    // Silica's ApplicationWindow is a QQuickItem and needs a view to show it.
    setupView.rootContext()->setContextProperty("carPlayDefault", qgetenv("IDROID_IAP_IN") == "1");
    setupView.rootContext()->setContextProperty("carPlayTitle", localized("Wireless CarPlay (experimental)", "无线 CarPlay（实验性）"));
    setupView.rootContext()->setContextProperty("carPlayHint", localized(
        "For this boot, use Bluetooth and the current Wi-Fi network. First use updates the iOS display cache and keeps a backup.",
        "本次启动使用蓝牙和当前 Wi-Fi 网络。首次开启会更新 iOS 显示缓存并保留备份。"));
    auto* context = setupView.rootContext();
    context->setContextProperty("sdlDefault", QSettings().value("display/sdl", false).toBool());
    context->setContextProperty("sdlTitle", localized("SDL2 display (experimental)", "SDL2 显示（实验性）"));
    context->setContextProperty("sdlHint", localized("Use OpenGL ES for fullscreen display. Falls back to Qt on startup failure.",
        "使用 OpenGL ES 全屏显示，启动失败时自动切回 Qt。"));
    context->setContextProperty("refreshDefault", refreshLimits.indexOf(savedRefreshLimit()));
    context->setContextProperty("lowerDefault", QSettings().value("display/reduced", false).toBool());
    context->setContextProperty("refreshTitle", localized("Refresh rate", "刷新率"));
    context->setContextProperty("lowerTitle", localized("Lower rendering resolution", "降低渲染分辨率"));
    context->setContextProperty("lowerHint", localized("Render at 2× instead of 3× to reduce GPU load.", "以 2 倍替代 3 倍渲染，降低 GPU 负载。"));
    context->setContextProperty("widthDefault", qMax(0, interfaceWidths.indexOf(QSettings().value("display/points", -1).toInt())));
    context->setContextProperty("islandDefault", qMax(0, islandModes.indexOf(QSettings().value("display/island", "off").toString())));
    context->setContextProperty("immersiveDefault", QSettings().value("display/immersive", false).toBool());
    context->setContextProperty("mobileDefault", QSettings().value("hardware/cellular", false).toBool());
    context->setContextProperty("backgroundDefault", QSettings().value("audio/background", false).toBool());
    context->setContextProperty("watchInstalled", setup.canSelectDevice() && !FirmwareSetup({}, FirmwareSetup::Watch).selectedSystem().isEmpty());
    context->setContextProperty("clockDefault", QSettings().value("watch/syncClocks", false).toBool());
    context->setContextProperty("alarmDefault", QSettings().value("watch/syncAlarmsV2", false).toBool());
    context->setContextProperty("alarmTitle", localized("Sync new one-time alarms", "同步新建的单次闹钟"));
    context->setContextProperty("alarmHint", localized(
        "Open Clock on iPhone and Alarms on the companion watch first. Editing, deleting or stopping a paired alarm can affect both devices.",
        "先打开手机时钟和伴随手表的闹钟。修改、删除或停止响铃可能同时作用于两端已配对的闹钟。"));
    context->setContextProperty("clockTitle", localized("Sync stopwatch and timer", "同步秒表和倒计时"));
    context->setContextProperty("clockHint", localized("Open Watch from the floating menu. Open both clock apps before starting a timer.",
        "从悬浮菜单启动手表。在两端都打开时钟应用后再开始计时。"));
    context->setContextProperty("backgroundTitle", localized("Play in the background", "后台播放"));
    context->setContextProperty("backgroundHint", localized("Continue playing iOS audio in the background and use Sailfish media controls.",
        "切到后台后继续播放 iOS 音频，并启用 Sailfish 媒体控制。"));
    context->setContextProperty("lockDefault", QSettings().value("display/lock", false).toBool());
    context->setContextProperty("lockTitle", localized("iOS Lock Screen", "iOS 锁定屏幕"));
    context->setContextProperty("lockHint", localized("Show the iOS Lock Screen after leaving iFish or turning off the display. Only Sailfish checks your passcode.",
        "切到后台或熄屏后，返回时显示 iOS 锁屏。设备密码仍由 Sailfish 验证。"));
    context->setContextProperty("mobileTitle", localized("Mobile signal", "手机信号"));
    context->setContextProperty("mobileHint", localized("Show Sailfish carrier, network type and signal strength in iOS. Display only.",
        "在 iOS 中显示 Sailfish 的运营商、网络类型和信号强度。仅用于显示。"));
    context->setContextProperty("widthTitle", localized("Interface size", "界面尺寸"));
    context->setContextProperty("automaticLabel", localized("Automatic", "自动"));
    context->setContextProperty("immersiveTitle", localized("Immersive", "沉浸模式"));
    context->setContextProperty("immersiveHint", localized("Extend the layout on screens taller than 21:9, up to 22.5:9.", "在长宽比超过 21:9 的屏幕上延伸布局，最高支持 22.5:9。"));
    context->setContextProperty("islandTitle", localized("Dynamic Island", "灵动岛"));
    context->setContextProperty("islandLabels", QStringList{localized("Off", "关闭"), localized("Live Activities", "实时活动"), localized("Always", "始终显示")});
    setupView.setTitle(application.applicationDisplayName());
    setupView.setResizeMode(QQuickView::SizeRootObjectToView);
    setupView.rootContext()->setContextProperty(QStringLiteral("firmwareSetup"), &setup);
    setupView.setSource(QUrl(QStringLiteral("qrc:/setup/Setup.qml")));
    if (setupView.status() != QQuickView::Ready || !setupView.rootObject()) return EXIT_FAILURE;
    QObject::connect(&setup, &FirmwareSetup::installed, &application, [&] {
        if (openPanel()) setupView.close();
    });
    setupView.showFullScreen();
    return application.exec();
}
