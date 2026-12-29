// SPDX-License-Identifier: GPL-3.0-or-later
#include "../package-records.h"
#include <QTemporaryDir>
#include <cassert>

int main() {
    QTemporaryDir tmp;
    assert(tmp.isValid());
    const QString base = tmp.path() + "/private/var";
    const auto write = [](const QString& name, const QByteArray& data) {
        QFile f(name);
        assert(QDir().mkpath(QFileInfo(f).path()));
        assert(f.open(QIODevice::WriteOnly) && f.write(data) == data.size());
    };
    assert(PackageRecords::read("").isEmpty());
    assert(PackageRecords::environment(base) == "none");
    write(base + "/jb/.idroid-packages", "");
    assert(PackageRecords::environment(base) == "legacy");
    const auto plist = base + "/db/idroid/bootstrap.plist";
    write(plist, "<plist><dict><key>layout</key><string>rootless</string><key>jbroot</key><string>/var/jb</string></dict></plist>");
    assert(PackageRecords::environment(base) == "rootless");
    write(plist, "<plist>");
    assert(PackageRecords::environment(base) == "unknown");
    const auto job = QStringLiteral("20261229-101512-001-00000000-0000-0000-0000-000000000001");
    const auto path = base + "/idroid/install-jobs/";
    write(path + job, "Example.ipa\n");
    write(path + "ignore", "extra");
    assert(QFile::link(path + job, path + QString(job).replace("001-", "002-")));
    write(base + "/mobile/Media/iDroidInbox/.results/" + job, "installed\n");
    const auto rows = PackageRecords::read(tmp.path())["receipts"].toList();
    assert(rows.size() == 1);
    const auto first = rows.first().toMap();
    assert(first["date"] == "2026-12-29 10:15:12" && first["stage"] == "installed" && first["name"] == "Example.ipa");
}
