// test_backup.cpp — backups of a card's PDA folder and restoring them (src/backup.h).
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cstdio>

#include "backup.h"

static int s_fail;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) {                                                                               \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c);            \
            s_fail++;                                                                             \
        }                                                                                         \
    } while (0)

static void put(const QString &path, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(text);
}

static QByteArray get(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QString dir = argc > 1 ? argv[1] : QDir::tempPath() + "/almanac-test-backup";
    QDir(dir).removeRecursively();
    QString card = dir + "/card", backups = dir + "/backups";
    QString why;

    // A card with data, an app package, an empty folder and a file beside PDA/.
    put(card + "/PDA/memos/0001.md", "Groceries\nmilk\n");
    put(card + "/PDA/contacts.vcf", "BEGIN:VCARD\nVERSION:3.0\nUID:a\nFN:Ada\nEND:VCARD\n");
    put(card + "/PDA/apps/tiles.pda/main.lua", "-- tiles\n");
    QDir().mkpath(card + "/PDA/sketches");
    put(card + "/DCIM/photo.jpg", "not ours");
    QDateTime memoTime = QFileInfo(card + "/PDA/memos/0001.md").lastModified();

    // ---- Backup: an exact copy, listed with its details.
    BackupInfo b = Backup::create(card, backups, &why);
    CHECK(!b.path.isEmpty());
    CHECK(b.files == 3);
    CHECK(get(b.path + "/PDA/memos/0001.md") == "Groceries\nmilk\n");
    CHECK(get(b.path + "/PDA/apps/tiles.pda/main.lua") == "-- tiles\n");
    CHECK(QFileInfo(b.path + "/PDA/sketches").isDir());
    CHECK(!QFileInfo::exists(b.path + "/DCIM"));
    CHECK(QFileInfo(b.path + "/PDA/memos/0001.md").lastModified() == memoTime);
    QList<BackupInfo> all = Backup::list(backups);
    CHECK(all.size() == 1 && all[0].path == b.path && all[0].files == 3 &&
          all[0].source == QDir(card).absolutePath());

    // A second backup in the same second gets its own folder; newest first.
    BackupInfo b2 = Backup::create(card, backups, &why);
    CHECK(!b2.path.isEmpty() && b2.path != b.path);
    CHECK(Backup::list(backups).size() == 2);

    // ---- Cancelling removes the partial backup.
    BackupInfo none = Backup::create(card, backups, &why, [](qint64, qint64) { return false; });
    CHECK(none.path.isEmpty());
    CHECK(Backup::list(backups).size() == 2);
    CHECK(QDir(backups).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 2);

    // ---- Restore: the card's PDA folder becomes the backup's exactly.
    put(card + "/PDA/memos/0001.md", "changed\n");
    put(card + "/PDA/memos/0002.md", "new since the backup\n");
    QFile::remove(card + "/PDA/contacts.vcf");
    CHECK(Backup::restore(b.path, card, &why));
    CHECK(get(card + "/PDA/memos/0001.md") == "Groceries\nmilk\n");
    CHECK(!QFileInfo::exists(card + "/PDA/memos/0002.md"));
    CHECK(get(card + "/PDA/contacts.vcf").contains("FN:Ada"));
    CHECK(get(card + "/DCIM/photo.jpg") == "not ours"); /* outside PDA/: untouched */
    CHECK(!QFileInfo::exists(card + "/PDA.restoring") &&
          !QFileInfo::exists(card + "/PDA.before-restore"));
    CHECK(!QFileInfo::exists(card + "/PDA/backup.json"));

    // ---- A cancelled restore leaves the card as it was.
    put(card + "/PDA/memos/0003.md", "keep me\n");
    CHECK(!Backup::restore(b.path, card, &why, [](qint64, qint64) { return false; }));
    CHECK(get(card + "/PDA/memos/0003.md") == "keep me\n");
    CHECK(!QFileInfo::exists(card + "/PDA.restoring"));

    // ---- Not a backup, or no card: refused, nothing changed.
    CHECK(!Backup::restore(dir + "/nowhere", card, &why));
    CHECK(!Backup::restore(b.path, dir + "/no-card", &why));
    CHECK(Backup::create(dir + "/no-card", backups, &why).path.isEmpty());
    CHECK(get(card + "/PDA/memos/0003.md") == "keep me\n");

    std::fprintf(stderr, s_fail ? "test_backup: %d failure(s)\n" : "test_backup: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
