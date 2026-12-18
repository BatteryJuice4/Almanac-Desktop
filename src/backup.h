// backup.h — backups of a card's PDA/ folder, and restoring one.
//
// A backup is a plain folder: <backups>/<yyyy-MM-dd HH.mm.ss>/PDA/... (an exact copy) and
// backup.json beside it (when, from where, how many files and bytes). Plain folders can
// be opened in the app (File ▸ Open) or browsed in a file manager; nothing is ever
// deleted automatically.
//
// Restoring replaces the card's PDA/ folder with the backup's: the copy is written to a
// temporary folder on the card first and only swapped in once it is complete, so a full
// card or a pulled cable leaves the card as it was. The UI backs the card up first.
#pragma once

#include <QDateTime>
#include <QList>
#include <QString>
#include <functional>

struct BackupInfo {
    QString path;   // the backup's folder (holding PDA/)
    QDateTime when; // local time it was made
    QString source; // the card it came from
    int files = 0;
    qint64 bytes = 0;
    bool encrypted = false; // one .almanac-backup file (cryptbackup.h); path is the file
};

// Called after each file with the bytes copied so far and the total; false cancels.
using BackupProgress = std::function<bool(qint64 done, qint64 total)>;

namespace Backup
{
// The default backup folder: Documents/Almanac Backups.
QString defaultFolder();

// Copies cardRoot/PDA into a new backup in `folder`. Returns the backup, or one with an
// empty path (and `why`) if it failed or was cancelled; a partial copy is removed.
BackupInfo create(const QString &cardRoot, const QString &folder, QString *why,
                  const BackupProgress &progress = {});

// The backups in `folder`, newest first.
QList<BackupInfo> list(const QString &folder);

// Replaces cardRoot/PDA with the backup's PDA folder. False (with `why`) if it failed or
// was cancelled; the card's folder is then unchanged.
bool restore(const QString &backupPath, const QString &cardRoot, QString *why,
             const BackupProgress &progress = {});

// Fills a staging folder on the card with `fill(incoming, why)`, then swaps it in for
// cardRoot/PDA. False (with `why`) if filling failed or the swap could not be done; the card's
// folder is then unchanged.
bool replaceFolder(const QString &cardRoot,
                   const std::function<bool(const QString &incoming, QString *why)> &fill, QString *why);

// Leaves room for `bytes` on `where`? (with a little over); `why` when not.
bool enoughRoom(const QString &where, qint64 bytes, QString *why);

// Copies the folder `from` (files, empty folders, file times) to `to`, which must not
// exist yet. False (with `why`) on an error or a cancel; a partial copy is left for the
// caller to remove.
bool copyFolder(const QString &from, const QString &to, QString *why,
                const BackupProgress &progress = {});
} // namespace Backup
