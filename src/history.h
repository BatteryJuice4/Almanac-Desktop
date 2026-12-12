// history.h — undo and redo of changes to the open card or folder.
//
// Every change is saved at once, so undo works on the files: a Change notes the files of
// its data set before and after the change was saved, and undoing it writes the earlier
// ones back, but only while the files still are as that change left them (the device, a
// sync or another program may have written them since: then nothing is touched). Kept in
// memory only, for this run of the app.
#pragma once

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>

#include "card.h"

class History : public QObject
{
    Q_OBJECT
  public:
    static History &instance();

    // Made just before a change is saved; what was changed is noted when it goes.
    class Change
    {
      public:
        Change(const QString &what, const QList<Card::Data> &kinds);
        ~Change();
        Change(const Change &) = delete;
        Change &operator=(const Change &) = delete;

      private:
        QString what_;
        QList<Card::Data> kinds_;
        QMap<QString, QByteArray> before_;
    };

    bool canUndo() const
    {
        return !undo_.isEmpty();
    }
    bool canRedo() const
    {
        return !redo_.isEmpty();
    }
    QString undoText() const; // "Delete \"Dentist\""
    QString redoText() const;
    // Undoes (or does again) the last change. Returns the data set it touched, or
    // Card::None with a reason. Unloads the data set: load it again after.
    Card::Data undo(QString *why);
    Card::Data redo(QString *why);
    // Another card was opened, or a sync or restore replaced the files.
    void clear();

  signals:
    void changed();

  private:
    struct File {
        QString path; // under PDA/
        bool had, has;
        QByteArray before, after;
    };
    struct Entry {
        QString what;
        Card::Data kind;
        QList<File> files;
        qint64 size = 0;
    };
    Card::Data swap(QList<Entry> *from, QList<Entry> *to, bool back, QString *why);
    void add(const Entry &e);

    QList<Entry> undo_, redo_;
};
