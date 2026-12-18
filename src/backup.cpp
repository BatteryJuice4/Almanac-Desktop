#include "backup.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStorageInfo>
#include <algorithm>

namespace
{

struct Tree {
    QStringList files; // relative paths
    QStringList dirs;  // relative paths (empty folders included)
    qint64 bytes = 0;
};

Tree scan(const QString &dir)
{
    Tree t;
    QDir base(dir);
    QDirIterator it(dir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        QFileInfo fi = it.fileInfo();
        if (fi.isSymLink()) {
            continue;
        }
        QString rel = base.relativeFilePath(fi.absoluteFilePath());
        if (fi.isDir()) {
            t.dirs << rel;
        } else {
            t.files << rel;
            t.bytes += fi.size();
        }
    }
    t.dirs.sort();
    t.files.sort();
    return t;
}

// Copies the tree `from` into `to` (which must not exist yet). File times are kept: the
// device dates memos by their file time.
bool copyTree(const QString &from, const QString &to, const Tree &t, QString *why,
              const BackupProgress &progress)
{
    if (!QDir().mkpath(to)) {
        *why = QObject::tr("Cannot create %1.").arg(to);
        return false;
    }
    for (const QString &d : t.dirs) {
        if (!QDir(to).mkpath(d)) {
            *why = QObject::tr("Cannot create %1.").arg(to + "/" + d);
            return false;
        }
    }
    qint64 done = 0;
    for (const QString &f : t.files) {
        QString src = from + "/" + f, dst = to + "/" + f;
        QFileInfo fi(src);
        if (!QFile::copy(src, dst)) {
            *why = QObject::tr("Could not copy %1 (is the disk full?).").arg(f);
            return false;
        }
        QFile out(dst);
        if (out.size() != fi.size()) {
            *why = QObject::tr("Could not copy %1 completely (is the disk full?).").arg(f);
            return false;
        }
        if (out.open(QIODevice::ReadWrite)) {
            out.setFileTime(fi.lastModified(), QFileDevice::FileModificationTime);
        }
        done += fi.size();
        if (progress && !progress(done, t.bytes)) {
            *why = QObject::tr("Cancelled.");
            return false;
        }
    }
    return true;
}

} // namespace

bool Backup::enoughRoom(const QString &where, qint64 bytes, QString *why)
{
    QStorageInfo st(where);
    // Leave a little over the copy's size (file system overhead, small files).
    qint64 need = bytes + bytes / 20 + 1024 * 1024;
    if (st.isValid() && st.bytesAvailable() >= 0 && st.bytesAvailable() < need) {
        *why = QObject::tr("Not enough room on %1: %2 MB needed, %3 MB free.")
                   .arg(st.rootPath())
                   .arg(need / (1024 * 1024) + 1)
                   .arg(st.bytesAvailable() / (1024 * 1024));
        return false;
    }
    return true;
}

QString Backup::defaultFolder()
{
    return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) +
           "/Almanac Backups";
}

BackupInfo Backup::create(const QString &cardRoot, const QString &folder, QString *why,
                          const BackupProgress &progress)
{
    QString src = cardRoot + "/PDA";
    if (!QFileInfo(src).isDir()) {
        *why = QObject::tr("%1 has no PDA folder.").arg(cardRoot);
        return {};
    }
    Tree t = scan(src);
    QDir().mkpath(folder);
    if (!Backup::enoughRoom(folder, t.bytes, why)) {
        return {};
    }
    BackupInfo b;
    b.when = QDateTime::currentDateTime();
    b.source = QDir(cardRoot).absolutePath();
    b.files = (int)t.files.size();
    b.bytes = t.bytes;
    QString name = b.when.toString("yyyy-MM-dd HH.mm.ss");
    for (int n = 2; QFileInfo::exists(folder + "/" + name); n++) {
        name = b.when.toString("yyyy-MM-dd HH.mm.ss") + QString(" (%1)").arg(n);
    }
    b.path = QDir(folder).absoluteFilePath(name);
    if (!copyTree(src, b.path + "/PDA", t, why, progress)) {
        QDir(b.path).removeRecursively();
        return {};
    }
    QJsonObject o{{"almanacBackup", 1},
                  {"made", b.when.toUTC().toString(Qt::ISODate)},
                  {"source", b.source},
                  {"files", b.files},
                  {"bytes", b.bytes}};
    QSaveFile f(b.path + "/backup.json");
    if (!f.open(QIODevice::WriteOnly) || f.write(QJsonDocument(o).toJson()) < 0 || !f.commit()) {
        *why = QObject::tr("Could not write %1.").arg(f.fileName());
        QDir(b.path).removeRecursively();
        return {};
    }
    return b;
}

QList<BackupInfo> Backup::list(const QString &folder)
{
    QList<BackupInfo> out;
    for (const QFileInfo &fi : QDir(folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile f(fi.absoluteFilePath() + "/backup.json");
        if (!QFileInfo(fi.absoluteFilePath() + "/PDA").isDir() || !f.open(QIODevice::ReadOnly)) {
            continue;
        }
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        if (o.value("almanacBackup").toInt() != 1) {
            continue;
        }
        BackupInfo b;
        b.path = fi.absoluteFilePath();
        b.when = QDateTime::fromString(o.value("made").toString(), Qt::ISODate).toLocalTime();
        b.source = o.value("source").toString();
        b.files = o.value("files").toInt();
        b.bytes = (qint64)o.value("bytes").toDouble();
        out << b;
    }
    std::sort(out.begin(), out.end(),
              [](const BackupInfo &a, const BackupInfo &b) { return a.when > b.when; });
    return out;
}

bool Backup::copyFolder(const QString &from, const QString &to, QString *why,
                        const BackupProgress &progress)
{
    return copyTree(from, to, scan(from), why, progress);
}

bool Backup::restore(const QString &backupPath, const QString &cardRoot, QString *why,
                     const BackupProgress &progress)
{
    QString src = backupPath + "/PDA";
    if (!QFileInfo(src).isDir()) {
        *why = QObject::tr("%1 is not a backup (it has no PDA folder).").arg(backupPath);
        return false;
    }
    if (!QFileInfo(cardRoot).isDir()) {
        *why = QObject::tr("Cannot find the card (%1).").arg(cardRoot);
        return false;
    }
    Tree t = scan(src);
    if (!enoughRoom(cardRoot, t.bytes, why)) {
        return false;
    }
    return replaceFolder(
        cardRoot, [&](const QString &incoming, QString *w) { return copyTree(src, incoming, t, w, progress); },
        why);
}

bool Backup::replaceFolder(const QString &cardRoot,
                           const std::function<bool(const QString &incoming, QString *why)> &fill, QString *why)
{
    if (!QFileInfo(cardRoot).isDir()) {
        *why = QObject::tr("Cannot find the card (%1).").arg(cardRoot);
        return false;
    }
    // Temporary folders next to PDA/; their names show what they are if one is left
    // behind (only by a crash or a pulled card).
    QString pda = cardRoot + "/PDA", incoming = cardRoot + "/PDA.restoring",
            old = cardRoot + "/PDA.before-restore";
    QDir(incoming).removeRecursively();
    if (!fill(incoming, why)) {
        QDir(incoming).removeRecursively();
        return false;
    }
    QDir(old).removeRecursively();
    QDir root(cardRoot);
    if (QFileInfo(pda).exists() && !root.rename("PDA", "PDA.before-restore")) {
        *why = QObject::tr("Could not replace the card's PDA folder (is a file open?).");
        QDir(incoming).removeRecursively();
        return false;
    }
    if (!root.rename("PDA.restoring", "PDA")) {
        root.rename("PDA.before-restore", "PDA");
        QDir(incoming).removeRecursively();
        *why = QObject::tr("Could not replace the card's PDA folder.");
        return false;
    }
    QDir(old).removeRecursively();
    return true;
}
