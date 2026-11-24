// records.h — one side of a sync (a folder holding PDA/) as records by stable ID, read
// and written with the device's own code. Used by the USB sync (sync.cpp) and the
// Bluetooth sync (linksync.cpp), which keeps a copy of the device's data in a folder.
#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPair>
#include <QSaveFile>
#include <QSet>
#include <QStringList>
#include <functional>
#include <vector>

#include "card.h"

namespace rec
{

enum Kind { KMemo, KContact, KEvent, KTodo, KCount };
inline const char *const kKindName[KCount] = {"memo", "contact", "event", "todo"};
inline const char *const kKindLabel[KCount] = {"Memos", "Address", "Date Book", "To Do"};

struct Rec {
    QByteArray text;
    QString title;
    QByteArray hash;
};
using Recs = QMap<QString, Rec>; // by ID

struct Ops {
    QStringList remove;                         // IDs
    QList<QPair<QString, QByteArray>> add;      // ID (memos: file name), text
};

struct BaseEntry {
    QByteArray card, pc; // each side's checksum after the last sync
};
using Base = QMap<QString, BaseEntry>; // by ID

inline QByteArray hashOf(const QByteArray &text)
{
    return QCryptographicHash::hash(text, QCryptographicHash::Sha1).toHex().left(20);
}

inline QString memoDir(const QString &root)
{
    return root + "/PDA/memos";
}

// Runs an export-style call (index, buffer, cap -> length or -1 if it does not fit) with
// a growing buffer.
inline QByteArray exportWith(const std::function<int(char *, int)> &fn)
{
    for (int cap = 64 * 1024; cap <= 8 * 1024 * 1024; cap *= 4) {
        std::vector<char> buf((size_t)cap);
        int n = fn(buf.data(), cap);
        if (n >= 0) {
            return QByteArray(buf.data(), n);
        }
    }
    return {};
}

// One side (a folder holding PDA/), read and written with the device's code.
class Side
{
  public:
    explicit Side(const QString &root) : root_(root) {}

    // Lists one kind. `normalize`: first give records without a stored ID one, and save
    // it, so IDs stay the same from one sync to the next. False (with a reason) if the
    // kind's file cannot be read completely (the device would show it read-only).
    bool list(Kind k, bool normalize, Recs *out, QString *why)
    {
        out->clear();
        if (k == KMemo) {
            return listMemos(out);
        }
        Card &c = Card::instance();
        c.useFolder(root_);
        Card::Data d = k == KContact ? Card::Address : k == KEvent ? Card::DateBook : Card::ToDo;
        if (c.use(d) < 0 || !writable(k)) {
            *why = QObject::tr("%1: a file on %2 could not be read completely; it was left as "
                               "it is.")
                       .arg(kKindLabel[k], root_);
            return false;
        }
        if (normalize && needsIds(k)) {
            if (save(k) < 0 || c.use(d, true) < 0) {
                *why = QObject::tr("%1: could not save %2.").arg(kKindLabel[k], root_);
                return false;
            }
        }
        if (k == KContact) {
            for (int i = 0; i < addr_db_count(); i++) {
                Rec r;
                r.text = exportWith([i](char *b, int cap) { return addr_db_export(i, b, cap); });
                char name[96];
                addr_db_name(i, name, sizeof(name));
                r.title = QString::fromUtf8(name);
                add(out, QString::fromUtf8(addr_db_field(i, ADDR_UID)), r);
            }
        } else if (k == KEvent) {
            for (int i = 0; i < dbk_db_count(); i++) {
                if (dbk_db_get(i)->flags & DBK_F_MOVED) {
                    continue; /* exported with its series */
                }
                Rec r;
                r.text = exportWith([i](char *b, int cap) { return dbk_db_export(i, b, cap); });
                const dbk_event_t *e = dbk_db_get(i);
                r.title = fromDays(e->day).toString(Qt::ISODate) + " " +
                          QString::fromUtf8(dbk_db_text(i, DBK_T_SUMMARY));
                add(out, QString::fromUtf8(dbk_db_text(i, DBK_T_UID)), r);
            }
        } else {
            for (int i = 0; i < todo_db_count(); i++) {
                const todo_t *t = todo_db_get(i);
                Rec r;
                r.text = exportWith([t](char *b, int cap) { return todo_db_format(t, b, cap); });
                r.title = QString::fromUtf8(t->text);
                add(out, QString::fromUtf8(t->id), r);
            }
        }
        return true;
    }

    // Removes, then adds (a replaced record is removed and added again with its ID).
    bool apply(Kind k, const Ops &ops, QString *why)
    {
        if (ops.remove.isEmpty() && ops.add.isEmpty()) {
            return true;
        }
        if (k == KMemo) {
            return applyMemos(ops, why);
        }
        Card &c = Card::instance();
        c.useFolder(root_);
        Card::Data d = k == KContact ? Card::Address : k == KEvent ? Card::DateBook : Card::ToDo;
        if (c.use(d) < 0 || !writable(k)) {
            *why = QObject::tr("%1: %2 could not be read.").arg(kKindLabel[k], root_);
            return false;
        }
        QSet<QString> gone(ops.remove.begin(), ops.remove.end());
        if (k == KTodo) {
            for (int i = todo_db_count() - 1; i >= 0; i--) {
                if (gone.contains(QString::fromUtf8(todo_db_get(i)->id))) {
                    todo_db_remove(i);
                }
            }
            for (const auto &a : ops.add) {
                todo_t t;
                if (!todo_db_parse(a.second.constData(), (int)a.second.size(), &t) ||
                    todo_db_add(&t) < 0) {
                    *why = QObject::tr("To Do: the list on %1 is full, or an item could not "
                                       "be read.")
                               .arg(root_);
                    return false;
                }
            }
            if (todo_db_save() < 0) {
                *why = QObject::tr("To Do: could not save %1.").arg(root_);
                return false;
            }
            return true;
        }
        /* Contacts and events: removals through the database, then the received texts
         * are appended to the file (as when beamed), so the database is not saved again. */
        if (!gone.isEmpty()) {
            int n = k == KContact ? addr_db_count() : dbk_db_count();
            for (int i = n - 1; i >= 0; i--) {
                if (k == KContact && gone.contains(QString::fromUtf8(addr_db_field(i, ADDR_UID)))) {
                    addr_db_remove(i);
                } else if (k == KEvent && i < dbk_db_count() &&
                           !(dbk_db_get(i)->flags & DBK_F_MOVED) &&
                           gone.contains(QString::fromUtf8(dbk_db_text(i, DBK_T_UID)))) {
                    dbk_db_remove(i); /* and the moved dates of its series */
                }
            }
            if (save(k) < 0) {
                *why = QObject::tr("%1: could not save %2.").arg(kKindLabel[k], root_);
                return false;
            }
        }
        c.useFolder(root_); /* unloaded: the imports below write the file directly */
        for (const auto &a : ops.add) {
            int rc;
            if (k == KContact) {
                rc = addr_db_import(a.second.constData(), (int)a.second.size());
            } else {
                char uid[RECID_MAX];
                rc = dbk_db_import(a.second.constData(), (int)a.second.size(), uid, sizeof(uid));
            }
            if (rc < 0) {
                *why = QObject::tr("%1: could not write a record to %2 (%3).")
                           .arg(kKindLabel[k], root_)
                           .arg(rc);
                return false;
            }
        }
        return true;
    }

  private:
    static bool writable(Kind k)
    {
        return k == KContact ? addr_db_writable() : k == KEvent ? dbk_db_writable() : todo_db_writable();
    }

    static int save(Kind k)
    {
        return k == KContact ? addr_db_save() : k == KEvent ? dbk_db_save() : todo_db_save();
    }

    bool needsIds(Kind k) const
    {
        if (k == KContact) {
            for (int i = 0; i < addr_db_count(); i++) {
                if (addr_db_get(i)->flags & ADDR_F_NEWUID) {
                    return true;
                }
            }
        } else if (k == KEvent) {
            for (int i = 0; i < dbk_db_count(); i++) {
                if (dbk_db_get(i)->flags & DBK_F_NEWUID) {
                    return true;
                }
            }
        } else if (todo_db_count() > 0) {
            /* Items loaded without an "id" got one in memory only. */
            QFile f(root_ + "/PDA/todo.json");
            if (f.open(QIODevice::ReadOnly)) {
                return f.readAll().count("\"id\"") < todo_db_count();
            }
        }
        return false;
    }

    static void add(Recs *out, const QString &id, Rec r)
    {
        if (id.isEmpty() || out->contains(id)) {
            return; /* (a second record with the same ID is left alone) */
        }
        r.hash = hashOf(r.text);
        out->insert(id, r);
    }

    bool listMemos(Recs *out)
    {
        QDir d(memoDir(root_));
        for (const QFileInfo &fi : d.entryInfoList(QDir::Files, QDir::Name)) {
            QString name = fi.fileName();
            if (!name.endsWith(".md") || name.toUtf8().size() >= MEMO_NAME_MAX) {
                continue; /* the device does not list it either */
            }
            QFile f(fi.absoluteFilePath());
            if (!f.open(QIODevice::ReadOnly)) {
                continue;
            }
            Rec r;
            r.text = f.readAll();
            char title[MEMO_TITLE_MAX];
            QByteArray z = r.text;
            memo_title_of(z.constData(), title, sizeof(title));
            r.title = QString::fromUtf8(title);
            add(out, name, r);
        }
        return true;
    }

    bool applyMemos(const Ops &ops, QString *why)
    {
        QDir().mkpath(memoDir(root_));
        for (const QString &name : ops.remove) {
            QFile::remove(memoDir(root_) + "/" + name);
        }
        for (const auto &a : ops.add) {
            QSaveFile f(memoDir(root_) + "/" + a.first);
            if (!f.open(QIODevice::WriteOnly) || f.write(a.second) != a.second.size() || !f.commit()) {
                *why = QObject::tr("Memos: could not write %1 to %2.").arg(a.first, root_);
                return false;
            }
        }
        return true;
    }

    QString root_;
};

} // namespace rec
