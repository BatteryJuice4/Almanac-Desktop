// changes.h — what changed from one backup to the next (user, 2026-12-13), record by record, and
// taking back a single one instead of the whole card.
//
// The earlier states are this program's backups (backup.h) and the ones the Almanac makes at
// night on its own card (PDA/backup/2026-12-13.zip, os/backup.h). They are copied to a scratch
// folder to be read with the device's code, so a backup is never written to.
#pragma once

#include <QDateTime>
#include <QDialog>
#include <QHash>
#include <QList>
#include <QMap>
#include <QString>

#include "records.h"

class QLabel;
class QListWidget;
class QPushButton;
class QTreeWidget;

struct ChangeItem { // a record as it was
    QString title;
    QList<QPair<QString, QString>> details; // what it says, named
    QByteArray text, sign;                  // sign: the text without the stamps of saving it
    bool priv = false, hasId = true;
};
using ChangeItems = QMap<QString, ChangeItem>; // by ID

struct Moment {
    QDateTime when;
    QString path; // a backup's folder or ZIP file; empty: the card as it is
    ChangeItems kinds[rec::KCount];
};

struct RecordChange {
    enum What { Added, Deleted, Changed } what = Changed;
    rec::Kind kind = rec::KMemo;
    QString id, title, text; // "When: Thursday 10:00 → Friday 14:00"
    bool priv = false, hasId = true;
};

class Changes
{
  public:
    // Reads the card and the backups, oldest first; the last one is the card as it is. `progress`
    // gets (done, total) and can stop it with false.
    static QList<Moment> read(const QString &cardRoot, const QString &backupFolder, const std::function<bool(int, int)> &progress,
                              QString *why);
    static QList<RecordChange> between(const Moment &before, const Moment &after);
    // Makes the record what it was in `before`: back if it was deleted or changed, gone if it was
    // added. One step of undo.
    static bool takeBack(const QString &cardRoot, const Moment &before, const RecordChange &c, QString *why);

  private:
    using Cache = QHash<QByteArray, ChangeItems>; // by the files' contents
    static bool load(Moment *m, const QString &cardRoot, Cache *cache);
    friend class ChangesDialog;
};

class ChangesDialog : public QDialog
{
    Q_OBJECT
  public:
    ChangesDialog(const QString &cardRoot, const QList<Moment> &moments, QWidget *parent = nullptr);
    bool changed() const
    {
        return changed_;
    }

  private:
    void fillDays(int moment = -1);
    void showDay();
    void showRecord();
    void takeBack();
    QList<RecordChange> changesAt(int moment) const;

    QString root_;
    QList<Moment> moments_;
    QList<RecordChange> shown_;
    bool changed_ = false;
    QListWidget *days_;
    QTreeWidget *list_;
    QLabel *info_;
    QPushButton *back_;
};
