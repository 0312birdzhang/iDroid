// SPDX-License-Identifier: GPL-3.0-or-later
#include "watch-timer-wake.h"
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSocketNotifier>
#include <cstring>
#include <fcntl.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr char domain[] = "com.apple.mobiletimerd.plist";
constexpr int limit = 1024 * 1024;
}

WatchTimerWake::~WatchTimerWake() {
    if (fd >= 0) ::close(fd);
    parser.disconnect(this);
    if (parser.state() != QProcess::NotRunning) {
        parser.kill();
        parser.waitForFinished(1000);
    }
}

bool WatchTimerWake::start(const QString& root, const QString& fwprep, std::function<void()> wake) {
    const auto dir = root + "/private/var/mobile/Library/Preferences";
    if (fd >= 0 || QFileInfo(dir).canonicalFilePath() != dir) return false;
    fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0 || inotify_add_watch(fd, QFile::encodeName(dir).constData(), IN_MOVED_TO | IN_CLOSE_WRITE) < 0)
        return false;
    path = dir + '/' + domain;
    tool = fwprep;
    callback = wake;
    last = QDateTime::currentMSecsSinceEpoch();
    auto* events = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(events, &QSocketNotifier::activated, this, &WatchTimerWake::changed);
    debounce.setSingleShot(true);
    connect(&debounce, &QTimer::timeout, this, &WatchTimerWake::check);
    timeout.setSingleShot(true);
    connect(&timeout, &QTimer::timeout, &parser, &QProcess::kill);
    connect(&parser, static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
            this, [this](int code, QProcess::ExitStatus status) {
        timeout.stop();
        const auto output = parser.readAllStandardOutput().trimmed();
        parser.readAllStandardError();
        if (pending || code || status != QProcess::NormalExit) return;
        bool ok = false;
        const auto fired = output.toLongLong(&ok);
        const auto now = QDateTime::currentMSecsSinceEpoch();
        if (!ok || fired <= last || fired > now || now - fired > 30000) return;
        last = fired;
        callback();
    });
    return true;
}

void WatchTimerWake::changed() {
    alignas(inotify_event) char bytes[4096];
    const auto n = ::read(fd, bytes, sizeof bytes);
    for (int i = 0; i < n;) {
        const auto* event = reinterpret_cast<const inotify_event*>(bytes + i);
        if (event->len && !std::strcmp(event->name, domain)) {
            pending = true;
            debounce.start(100);
        }
        i += sizeof(inotify_event) + event->len;
    }
}

void WatchTimerWake::check() {
    if (parser.state() != QProcess::NotRunning) { debounce.start(100); return; }
    pending = false;
    // Never let a replaced preferences entry redirect fwprep to a pipe or link.
    const int input = ::open(QFile::encodeName(path).constData(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (input < 0) return;
    QFile file;
    if (!file.open(input, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) { ::close(input); return; }
    struct stat st{};
    if (fstat(input, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > limit) return;
    const auto data = file.read(limit + 1);
    if (data.size() != st.st_size) return;
    parser.start(tool, QStringList() << "watch-timer");
    parser.write(data);
    parser.closeWriteChannel();
    timeout.start(2000);
}
