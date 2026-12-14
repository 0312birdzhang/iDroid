// SPDX-License-Identifier: GPL-3.0-or-later
#include "ipa-installer.h"
#include "firmware-setup.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>

IpaInstaller::IpaInstaller() {
    poll.setInterval(500);
    connect(&poll, &QTimer::timeout, this, &IpaInstaller::pollResult);
    connect(&process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) report(process.errorString());
    });
    connect(&process, static_cast<void(QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished),
            this, [this](int code, QProcess::ExitStatus status) {
        if (code || status != QProcess::NormalExit) {
            report(localized("Unpacking failed. ", "解包失败。") + QString::fromUtf8(process.readAllStandardError()).trimmed());
            return;
        }
        remaining = 600;
        poll.start();
        pollResult();
    });
}

void IpaInstaller::setRoot(const QString& directory) {
    if (directory == root) return;
    poll.stop();
    root = directory;
    name.clear();
    job.clear();
    if (root.isEmpty()) {
        report({});
        return;
    }
    const QDir jobs(root + QStringLiteral("/private/var/idroid/install-jobs"));
    const auto records = jobs.entryList({QStringLiteral("[0-9]*-*-*-*-*-*-*-*")},
                                        QDir::Files | QDir::NoSymLinks, QDir::Name | QDir::Reversed);
    if (!records.isEmpty()) {
        job = records.first();
        QFile record(jobs.filePath(job));
        if (record.open(QIODevice::ReadOnly)) name = QString::fromUtf8(record.readLine(1024)).trimmed();
        pollResult();
    } else report({});
}

void IpaInstaller::report(const QString& text) {
    message = name.isEmpty() ? text : name + QLatin1Char('\n') + text;
    emit changed();
}

void IpaInstaller::installIpa(const QString& path) {
    if (!available() || busy()) return;
    const QFileInfo source(path);
    name = source.fileName();
    if (source.isDir()) {
        report(localized("Choose an IPA file, not a folder.", "请选择 IPA 文件，不要选目录。"));
        return;
    }
    if (!source.isFile() || !source.isReadable() || source.suffix().compare("ipa", Qt::CaseInsensitive)) {
        report(localized("Choose a readable IPA file.", "请选择可读取的 IPA 文件。"));
        return;
    }
    job = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz-"))
        + QUuid::createUuid().toString().mid(1, 36);
    process.start(packagedFwprep(), {QStringLiteral("ipa"), root, job, source.absoluteFilePath()}, QIODevice::ReadOnly);
    report(localized("Unpacking…", "正在解包…"));
}

void IpaInstaller::pollResult() {
    if (poll.isActive() && --remaining <= 0) {
        poll.stop();
        report(localized("Still waiting for iOS. Check the Home Screen.", "仍在等待 iOS 响应，请查看主屏幕。"));
        return;
    }
    const QString inbox = root + QStringLiteral("/private/var/mobile/Media/iDroidInbox/");
    QFile receipt(inbox + QStringLiteral(".results/") + job);
    if (!QFileInfo(receipt).isFile() || QFileInfo(receipt).isSymLink() || !receipt.open(QIODevice::ReadOnly)) {
        report(localized("Waiting for iOS to install…", "正在等待 iOS 安装…"));
        return;
    }
    const auto stage = receipt.readLine(128).trimmed();
    const auto detail = QString::fromUtf8(receipt.read(4096)).trimmed();
    if (stage == "checking") report(localized("Checking app…", "正在校验应用…"));
    else if (stage == "moving") report(localized("Installing…", "正在安装…"));
    else if (stage == "registering") report(localized("Registering…", "正在注册…"));
    else if (stage == "restoring") report(localized("Restoring…", "正在恢复旧版…"));
    else {
        poll.stop();
        if (stage == "installed") report(localized("Registered. Check the Home Screen.", "注册成功，请在主屏幕查看。"));
        else if (stage == "restored") report(localized("Update failed. Previous version restored. ", "更新失败，已恢复旧版。") + detail);
        else if (stage == "recovery") report(localized("Restart the guest to retry recovery. ", "请重启客体系统以重试恢复。") + detail);
        else report(localized("Installation failed. ", "安装失败。") + detail);
    }
}
