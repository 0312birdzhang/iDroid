// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

// A completed export from guest/airdrop/AirDrop.m. Claim it by a single rename
// outside the guest root. Never follow links or open special files on its behalf.
class ShareBatch {
public:
    explicit ShareBatch(const QString& cache) : staging(cache + "/share-XXXXXX") {}
    bool claim(const QString& inbox, const QString& key) {
        static const QRegularExpression name("^send-[0-9]+-[0-9]+-[0-9]+$");
        if (!staging.isValid() || !name.match(key).hasMatch() || !source.isEmpty()) return false;
        source = inbox + '/' + key;
        const QDir dir(staging.path() + "/files");
        if (!valid(source) || ::rename(QFile::encodeName(source), QFile::encodeName(dir.path()))) return false;
        if (!valid(dir.path())) return false;
        const auto entries = dir.entryInfoList(QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDir::Name);
        for (const auto& item : entries) {
            QString file = item.filePath();
            if (item.fileName() == ".text") {
                file = dir.filePath("Text.txt");
                for (int i = 2; QFile::exists(file); ++i) file = dir.filePath(QString("Text-%1.txt").arg(i));
                if (!QFile::rename(item.filePath(), file)) return false;
            }
            files << file;
        }
        return true;
    }
    bool answer(bool opened) const {
        if (source.isEmpty()) return false;
        const auto path = QFile::encodeName(source + (opened ? ".opened" : ".failed"));
        const int fd = ::open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0) return false;
        ::close(fd);
        return true;
    }
    QStringList files;
private:
    static bool valid(const QString& path) {
        const QFileInfo info(path);
        if (info.isSymLink() || !info.isDir()) return false;
        const auto entries = QDir(path).entryInfoList(QDir::AllEntries | QDir::System | QDir::Hidden | QDir::NoDotAndDotDot);
        if (entries.isEmpty()) return false;
        for (const auto& item : entries) {
            struct stat st{};
            if (::lstat(QFile::encodeName(item.filePath()), &st) || !S_ISREG(st.st_mode) ||
                st.st_nlink != 1 || st.st_uid != getuid() || !item.isReadable()) return false;
        }
        return true;
    }
    QTemporaryDir staging;
    QString source;
};
