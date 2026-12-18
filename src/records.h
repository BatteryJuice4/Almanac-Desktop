// records.h — one side of a sync (a folder holding PDA/) as records by stable ID, read
// and written with the device's own code. Used by the USB sync (sync.cpp) and the
// Bluetooth sync (linksync.cpp), which keeps a copy of the device's data in a folder.
#pragma once

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QPair>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStringList>
#include <functional>
#include <memory>
#include <vector>

#include "card.h"

extern "C" {
#include "os/mime.h"
}

namespace rec
{

// The records (up to KCount) are what every sync and the change lists know. Mail and texts
// come after: only the USB sync copies them (the PDA Link has no such kinds).
//   KMail: every file under PDA/mail/ (messages as .eml, each folder's state.json), its ID
//          the path below PDA/mail/, its Rec::text the file's path (read when copied).
//          The PC never changes mail, so a conflict keeps the card's copy.
//   KText: each line of PDA/sms/messages.jsonl, its ID from who, when, which way and
//          the text (so a text read on the device is the same text, changed).
//   KApp:  card apps' own files that their manifest's "sync" names (["*.md", "notes/*.txt"]),
//          under PDA/appdata/<id>/; its ID "<id>/<path>", its Rec::text the file's path.
//          Both sides change them, so a conflict keeps both (the PC's as "<name>-pc.<ext>").
enum Kind { KMemo, KContact, KEvent, KTodo, KCount, KMail = KCount, KText, KApp, KAll };
inline const char *const kKindName[KAll] = {"memo", "contact", "event", "todo", "mail", "text", "appfile"};
inline const char *const kKindLabel[KAll] = {"Memos", "Address", "Date Book", "To Do", "Mail", "Messages",
                                             "App files"};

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

// Encrypted private records' key put aside (os/seal.h seal_hold) while one lives: syncs copy sealed
// values exactly as they are and write nothing open in another folder, unlocked or not.
class SealHold
{
  public:
    SealHold()
    {
        if (count()++ == 0) {
            seal_hold(true);
        }
    }
    ~SealHold()
    {
        if (--count() == 0) {
            seal_hold(false);
        }
    }
    SealHold(const SealHold &) = delete;
    SealHold &operator=(const SealHold &) = delete;

  private:
    static int &count()
    {
        static int n = 0;
        return n;
    }
};

inline QByteArray hashOf(const QByteArray &text)
{
    return QCryptographicHash::hash(text, QCryptographicHash::Sha1).toHex().left(20);
}

inline QString memoDir(const QString &root)
{
    return root + "/PDA/memos";
}

inline QString mailDir(const QString &root)
{
    return root + "/PDA/mail";
}

inline QString textsFile(const QString &root)
{
    return root + "/PDA/sms/messages.jsonl";
}

inline QString appDataDir(const QString &root)
{
    return root + "/PDA/appdata";
}

// A card app whose manifest says "sync": its name and the patterns of its files to sync.
struct AppSync {
    QString name;
    QList<QRegularExpression> files; // matched against the path below PDA/appdata/<id>/
};

// The card's apps that sync files (PDA/apps/<id>.pda/manifest.json), by app id. A pattern
// is a path relative to the app's folder with * and ? ('*' stops at '/'); others are left out.
inline QMap<QString, AppSync> readAppSync(const QString &cardRoot)
{
    QMap<QString, AppSync> out;
    QDir apps(cardRoot + "/PDA/apps");
    for (const QString &dir : apps.entryList({"*.pda"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile f(apps.filePath(dir + "/manifest.json"));
        if (!f.open(QIODevice::ReadOnly)) {
            continue;
        }
        const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        AppSync a;
        a.name = o.value("name").toString(dir.chopped(4));
        for (const QJsonValue &v : o.value("sync").toArray()) {
            const QString p = v.toString();
            if (p.isEmpty() || p.startsWith('/') || p.contains("..") || p.contains('\\') ||
                p.startsWith('.') || p.contains("/.")) {
                continue;
            }
            a.files << QRegularExpression(QRegularExpression::wildcardToRegularExpression(
                p, QRegularExpression::DefaultWildcardConversion));
        }
        if (!a.files.isEmpty()) {
            out.insert(dir.chopped(4), a);
        }
    }
    return out;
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
    // Which card apps' files KApp syncs (readAppSync of the card), the same for both sides.
    void setAppSync(const QMap<QString, AppSync> &apps)
    {
        apps_ = apps;
    }

    // `holdKey`: the syncs' Sides (all but those showing records: the command line, exports) see
    // encrypted records as they are on the card, unlocked or not (SealHold).
    explicit Side(const QString &root, bool holdKey = true)
        : root_(root), hold_(holdKey ? std::make_shared<SealHold>() : nullptr)
    {
    }

    // Lists one kind. `normalize`: first give records without a stored ID one, and save
    // it, so IDs stay the same from one sync to the next. False (with a reason) if the
    // kind's file cannot be read completely (the device would show it read-only).
    bool list(Kind k, bool normalize, Recs *out, QString *why)
    {
        out->clear();
        if (k == KMemo) {
            return listMemos(out);
        }
        if (k == KMail) {
            return listMail(out, why);
        }
        if (k == KText) {
            return listTexts(out, why);
        }
        if (k == KApp) {
            return listAppFiles(out, why);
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
                r.text = exportWith([i](char *b, int cap) { return addr_db_export_kept(i, b, cap); });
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
                r.text = exportWith([i](char *b, int cap) { return dbk_db_export_kept(i, b, cap); });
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
        if (k == KMail) {
            return applyMail(ops, why);
        }
        if (k == KText) {
            return applyTexts(ops, why);
        }
        if (k == KApp) {
            return copyFiles(appDataDir(root_), ops, kKindLabel[KApp], why);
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

    // Mail: the files under PDA/mail/<account>/<folder>/ (not the device's caches, which
    // start with a dot).
    bool listMail(Recs *out, QString *why)
    {
        const QString top = mailDir(root_);
        QDirIterator it(top, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            const QString id = path.mid(top.size() + 1);
            if (id.count('/') != 2 || id.startsWith('.') || id.contains("/.")) {
                continue;
            }
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly)) {
                *why = QObject::tr("Mail: %1 could not be read.").arg(path);
                return false;
            }
            QCryptographicHash h(QCryptographicHash::Sha1);
            QByteArray head;
            while (!f.atEnd()) {
                const QByteArray part = f.read(1 << 20);
                if (part.isEmpty()) {
                    break;
                }
                if (head.size() < 16384) {
                    head += part.left(16384 - head.size());
                }
                h.addData(part);
            }
            Rec r;
            r.text = path.toUtf8();
            r.hash = h.result().toHex().left(20);
            r.title = id;
            mime_summary_t s;
            if (id.endsWith(".eml") && mime_summary(head.constData(), int(head.size()), &s) == 0 && s.subject[0]) {
                r.title = QString::fromUtf8(s.subject);
            }
            out->insert(id, r);
        }
        return true;
    }

    // A file's checksum (SHA-1, as hashOf); the first `headCap` bytes into head if asked.
    static bool fileHash(const QString &path, QByteArray *hash, QByteArray *head = nullptr, int headCap = 0)
    {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            return false;
        }
        QCryptographicHash h(QCryptographicHash::Sha1);
        while (!f.atEnd()) {
            const QByteArray part = f.read(1 << 20);
            if (part.isEmpty()) {
                break;
            }
            if (head && head->size() < headCap) {
                *head += part.left(headCap - head->size());
            }
            h.addData(part);
        }
        *hash = h.result().toHex().left(20);
        return true;
    }

    bool listAppFiles(Recs *out, QString *why)
    {
        const QString top = appDataDir(root_);
        for (auto a = apps_.begin(); a != apps_.end(); ++a) {
            const QString dir = top + "/" + a.key();
            QDirIterator it(dir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
            while (it.hasNext()) {
                const QString path = it.next();
                const QString rel = path.mid(dir.size() + 1);
                if (rel.startsWith('.') || rel.contains("/.")) {
                    continue;
                }
                bool wanted = false;
                for (const QRegularExpression &re : a->files) {
                    wanted = wanted || re.match(rel).hasMatch();
                }
                if (!wanted) {
                    continue;
                }
                Rec r;
                if (!fileHash(path, &r.hash)) {
                    *why = QObject::tr("App files: %1 could not be read.").arg(path);
                    return false;
                }
                r.text = path.toUtf8();
                r.title = a->name + ": " + rel;
                out->insert(a.key() + "/" + rel, r);
            }
        }
        return true;
    }

    // Copies each added file (its Rec::text is the path), below top. Copies from this side
    // itself come first (a conflict's "-pc" copy of a file that is then replaced), then the
    // removals, then the files from the other side.
    bool copyFiles(const QString &top, const Ops &ops, const char *label, QString *why)
    {
        const QString own = QDir(root_).absolutePath() + "/";
        QList<QPair<QString, QByteArray>> adds;
        for (const auto &a : ops.add) {
            if (QFileInfo(QString::fromUtf8(a.second)).absoluteFilePath().startsWith(own)) {
                adds.prepend(a);
            } else {
                adds.append(a);
            }
        }
        int ownCount = 0;
        for (const auto &a : adds) {
            ownCount += QFileInfo(QString::fromUtf8(a.second)).absoluteFilePath().startsWith(own);
        }
        for (int i = 0; i < adds.size(); i++) {
            if (i == ownCount) {
                for (const QString &id : ops.remove) {
                    QFile::remove(top + "/" + id);
                }
            }
            const auto &a = adds[i];
            const QString to = top + "/" + a.first;
            QDir().mkpath(QFileInfo(to).absolutePath());
            QFile in(QString::fromUtf8(a.second));
            QSaveFile out(to);
            bool ok = in.open(QIODevice::ReadOnly) && out.open(QIODevice::WriteOnly);
            while (ok && !in.atEnd()) {
                const QByteArray part = in.read(1 << 20);
                ok = !part.isEmpty() && out.write(part) == part.size();
            }
            if (!ok || !out.commit()) {
                *why = QObject::tr("%1: could not copy %2 to %3.").arg(QObject::tr(label), a.first, root_);
                return false;
            }
        }
        if (ownCount == adds.size()) {
            for (const QString &id : ops.remove) {
                QFile::remove(top + "/" + id);
            }
        }
        return true;
    }

    // Copies each added file from the other side (its Rec::text is the path).
    bool applyMail(const Ops &ops, QString *why)
    {
        return copyFiles(mailDir(root_), ops, "Mail", why);
    }

    // A text's ID: who, when, which way and what (not whether it was read or failed).
    static QString textId(const QJsonObject &o)
    {
        const QByteArray key = o.value("num").toString().toUtf8() + '\n' +
                               QByteArray::number(o.value("time").toInteger()) + '\n' +
                               (o.value("out").toBool() ? "out" : "in") + '\n' +
                               o.value("text").toString().toUtf8();
        return QString::number(o.value("time").toInteger()) + "-" + QString::fromLatin1(hashOf(key).left(12));
    }

    // Texts: one record per line, in the file's order (`order` gives each ID's place).
    bool listTexts(Recs *out, QString *why, QStringList *order = nullptr)
    {
        QFile f(textsFile(root_));
        if (!f.exists()) {
            return true;
        }
        if (!f.open(QIODevice::ReadOnly)) {
            *why = QObject::tr("Messages: %1 could not be read.").arg(f.fileName());
            return false;
        }
        while (!f.atEnd()) {
            QByteArray line = f.readLine();
            while (line.endsWith('\n') || line.endsWith('\r')) {
                line.chop(1);
            }
            const QJsonObject o = QJsonDocument::fromJson(line).object();
            if (o.isEmpty()) {
                continue; /* the device skips such a line too */
            }
            QString id = textId(o);
            for (int n = 2; out->contains(id); n++) {
                id = textId(o) + "." + QString::number(n); /* the same text twice in a second */
            }
            Rec r;
            r.text = line;
            const QString words = o.value("text").toString().simplified();
            r.title = o.value("num").toString() + ": " + (words.size() > 40 ? words.left(39) + "…" : words);
            add(out, id, r);
            if (order) {
                *order << id;
            }
        }
        return true;
    }

    // Writes the texts again: those kept in their place, then the added ones, all in time
    // order (the device keeps the file in the order texts came and went).
    bool applyTexts(const Ops &ops, QString *why)
    {
        Recs have;
        QStringList order;
        if (!listTexts(&have, why, &order)) {
            return false;
        }
        for (const QString &id : ops.remove) {
            have.remove(id);
        }
        for (const auto &a : ops.add) {
            if (!have.contains(a.first)) {
                order << a.first;
            }
            Rec r;
            r.text = a.second;
            have.insert(a.first, r);
        }
        QList<QPair<qint64, QByteArray>> lines;
        for (const QString &id : order) {
            if (have.contains(id)) {
                const QByteArray t = have.take(id).text;
                lines << qMakePair(QJsonDocument::fromJson(t).object().value("time").toInteger(), t);
            }
        }
        std::stable_sort(lines.begin(), lines.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        QDir().mkpath(QFileInfo(textsFile(root_)).absolutePath());
        QSaveFile f(textsFile(root_));
        bool ok = f.open(QIODevice::WriteOnly);
        for (const auto &l : lines) {
            ok = ok && f.write(l.second + '\n') == l.second.size() + 1;
        }
        if (!ok || !f.commit()) {
            *why = QObject::tr("Messages: could not save %1.").arg(textsFile(root_));
            return false;
        }
        return true;
    }

    QString root_;
    QMap<QString, AppSync> apps_; // KApp: the card apps that sync files
    std::shared_ptr<SealHold> hold_;
};

} // namespace rec
