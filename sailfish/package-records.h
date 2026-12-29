// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QVariantMap>
#include <QXmlStreamReader>

// Local, read-only records. IPA receipts describe a past operation and cannot
// say whether the app is still installed. Never resolve links outside the root.
namespace PackageRecords {
inline bool regular(const QString& path) {
    const QFileInfo info(path);
    return info.isFile() && info.canonicalFilePath() == path;
}

inline QString environment(const QString& base) {
    // DaemonClient.readLocalBootstrap checks the modern record first.
    for (const auto& dir : {"idroid", "vphoned"}) {
        QFile file(base + "/db/" + dir + "/bootstrap.plist");
        if (!regular(file.fileName())) continue;
        if (file.size() > 65536 || !file.open(QIODevice::ReadOnly)) return "unknown";
        QXmlStreamReader xml(file.read(65536));
        if (!xml.readNextStartElement() || xml.name() != "plist" ||
            !xml.readNextStartElement() || xml.name() != "dict") return "unknown";
        QString layout, root;
        bool installed = true;
        while (xml.readNextStartElement()) {
            if (xml.name() != "key") return "unknown";
            const auto key = xml.readElementText();
            if (!xml.readNextStartElement()) return "unknown";
            if (key == "layout" && xml.name() == "string") layout = xml.readElementText();
            else if (key == "jbroot" && xml.name() == "string") root = xml.readElementText();
            else {
                if (key == "installed" && xml.name() == "false") installed = false;
                xml.skipCurrentElement();
            }
        }
        while (!xml.atEnd()) xml.readNext();
        if (xml.hasError()) return "unknown";
        if (!installed) return "none";
        if (!root.isEmpty() && (layout == "rootless" || layout == "roothide")) return layout;
        return "unknown";
    }
    if (regular(base + "/jb/.idroid-packages") || regular(base + "/jb/.installed_dopamine")) return "legacy";
    return "none";
}

inline QString firstLine(const QString& path) {
    QFile file(path);
    if (!regular(path) || !file.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(file.readLine(1024)).trimmed();
}

inline QVariantMap read(const QString& root) {
    const auto real = QDir(root).canonicalPath();
    if (root.isEmpty() || real.isEmpty()) return {};
    const QString base = real + "/private/var";
    const QDir jobs(base + "/idroid/install-jobs");
    QVariantList rows;
    if (jobs.canonicalPath() == jobs.absolutePath()) {
        static const QRegularExpression id("^[0-9]{8}-[0-9]{6}-[0-9]{3}-[0-9a-f-]{36}$");
        for (const auto& key : jobs.entryList(QDir::Files | QDir::NoSymLinks, QDir::Name | QDir::Reversed)) {
            if (!id.match(key).hasMatch()) continue;
            const auto name = firstLine(jobs.filePath(key));
            if (name.isEmpty()) continue;
            const auto result = firstLine(base + "/mobile/Media/iDroidInbox/.results/" + key);
            const auto time = QDateTime::fromString(key.left(15), "yyyyMMdd-hhmmss");
            rows.append(QVariantMap{{"name", name}, {"stage", result}, {"date", time.toString("yyyy-MM-dd hh:mm:ss")}});
            if (rows.size() == 50) break;
        }
    }
    return {{"environment", environment(base)}, {"receipts", rows}};
}
} // namespace PackageRecords
