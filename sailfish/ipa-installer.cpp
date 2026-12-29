// SPDX-License-Identifier: GPL-3.0-or-later
#include "ipa-installer.h"
#include "firmware-setup.h"

#include <QDateTime>
#include <QCoreApplication>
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
            report(QCoreApplication::translate("iFish", "Unpacking failed. ") + QString::fromUtf8(process.readAllStandardError()).trimmed());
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
        report(QCoreApplication::translate("iFish", "Choose an IPA file, not a folder."));
        return;
    }
    if (!source.isFile() || !source.isReadable() || source.suffix().compare("ipa", Qt::CaseInsensitive)) {
        report(QCoreApplication::translate("iFish", "Choose a readable IPA file."));
        return;
    }
    job = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss-zzz-"))
        + QUuid::createUuid().toString().mid(1, 36);
    process.start(packagedFwprep(), {QStringLiteral("ipa"), root, job, source.absoluteFilePath()}, QIODevice::ReadOnly);
    report(QCoreApplication::translate("iFish", "Unpacking…"));
}

void IpaInstaller::pollResult() {
    if (poll.isActive() && --remaining <= 0) {
        poll.stop();
        report(QCoreApplication::translate("iFish", "Still waiting for iOS. Check the Home Screen."));
        return;
    }
    const QString inbox = root + QStringLiteral("/private/var/mobile/Media/iDroidInbox/");
    QFile receipt(inbox + QStringLiteral(".results/") + job);
    if (!QFileInfo(receipt).isFile() || QFileInfo(receipt).isSymLink() || !receipt.open(QIODevice::ReadOnly)) {
        report(QCoreApplication::translate("iFish", "Waiting for iOS to install…"));
        return;
    }
    const auto stage = receipt.readLine(128).trimmed();
    const auto detail = QString::fromUtf8(receipt.read(4096)).trimmed();
    if (stage == "checking") report(QCoreApplication::translate("iFish", "Checking app…"));
    else if (stage == "moving") report(QCoreApplication::translate("iFish", "Installing…"));
    else if (stage == "registering") report(QCoreApplication::translate("iFish", "Registering…"));
    else if (stage == "restoring") report(QCoreApplication::translate("iFish", "Restoring…"));
    else {
        poll.stop();
        if (stage == "installed") report(QCoreApplication::translate("iFish", "Registered. Check the Home Screen."));
        else if (stage == "restored") report(QCoreApplication::translate("iFish", "Update failed. Previous version restored. ") + detail);
        else if (stage == "recovery") report(QCoreApplication::translate("iFish", "Restart the guest to retry recovery. ") + detail);
        else report(QCoreApplication::translate("iFish", "Installation failed. ") + detail);
    }
}
