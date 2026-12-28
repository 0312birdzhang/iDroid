// SPDX-License-Identifier: GPL-3.0-or-later
#include "../share-batch.h"
#include <cassert>

int main() {
    QTemporaryDir root;
    assert(root.isValid());
    QDir inbox(root.path());
    const QString key = "send-1-1234567890-1";
    const QString path = inbox.filePath(key);
    assert(inbox.mkdir(key));
    auto write = [](QString name) {
        QFile file(name);
        assert(file.open(QIODevice::WriteOnly) && file.write("test") == 4);
    };
    write(path + "/.text");
    write(path + "/Text.txt");
    write(path + "/image.jpg");
    QStringList files;
    {
        ShareBatch transfer(root.path());
        assert(!transfer.claim(root.path(), "../" + key));
        assert(transfer.claim(root.path(), key));
        assert(!inbox.exists(key));
        files = transfer.files;
        assert(files.size() == 3 && files.join(' ').contains("Text-2.txt"));
        for (const auto& name : files) assert(QFileInfo(name).size() == 4);
        assert(transfer.answer(true) && !transfer.answer(true));
        assert(inbox.exists(key + ".opened"));
    }
    for (const auto& name : files) assert(!QFileInfo::exists(name));
    assert(inbox.mkdir(key));
    write(inbox.filePath("original"));
    assert(QFile::link(inbox.filePath("original"), path + "/link"));
    ShareBatch invalid(root.path());
    assert(!invalid.claim(root.path(), key));
    assert(invalid.answer(false) && inbox.exists(key + ".failed"));
    assert(inbox.exists("original") && QFileInfo(path + "/link").isSymLink());
}
