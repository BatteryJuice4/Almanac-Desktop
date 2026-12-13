#include "history.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

static const int kMaxEntries = 100;
static const qint64 kMaxBytes = 64 * 1024 * 1024;

static QString base()
{
    return Card::instance().root() + "/PDA/";
}

static bool readFile(const QString &path, QByteArray *out)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    *out = f.readAll();
    return true;
}

// A data set's files as they are now, by path under PDA/.
static QMap<QString, QByteArray> filesOf(const QList<Card::Data> &kinds)
{
    QMap<QString, QByteArray> all;
    QStringList paths;
    for (Card::Data k : kinds) {
        switch (k) {
        case Card::DateBook:
            paths << "datebook.ics";
            break;
        case Card::Address:
            paths << "contacts.vcf";
            break;
        case Card::ToDo:
            paths << "todo.json";
            break;
        case Card::Memos:
            for (const QString &n : QDir(base() + "memos").entryList({"*.md"}, QDir::Files)) {
                paths << "memos/" + n;
            }
            break;
        default:
            break;
        }
    }
    for (const QString &p : paths) {
        QByteArray text;
        if (readFile(base() + p, &text)) {
            all.insert(p, text);
        }
    }
    return all;
}

History &History::instance()
{
    static History h;
    return h;
}

static int s_open; // Changes inside one another are one

History::Change::Change(const QString &what, const QList<Card::Data> &kinds)
    : what_(what), kinds_(kinds)
{
    if (s_open++ == 0) {
        before_ = filesOf(kinds);
    }
}

History::Change::~Change()
{
    if (--s_open > 0) {
        return; // part of a bigger change: undone with it
    }
    const QMap<QString, QByteArray> after = filesOf(kinds_);
    Entry e;
    e.what = what_;
    e.kind = kinds_.value(0, Card::None);
    QStringList paths = before_.keys();
    for (const QString &p : after.keys()) {
        if (!before_.contains(p)) {
            paths << p;
        }
    }
    for (const QString &p : paths) {
        File f{p, before_.contains(p), after.contains(p), before_.value(p), after.value(p)};
        if (f.had != f.has || f.before != f.after) {
            e.size += f.before.size() + f.after.size();
            e.files << f;
        }
    }
    if (!e.files.isEmpty()) {
        instance().add(e);
    }
}

void History::add(const Entry &e)
{
    redo_.clear();
    undo_ << e;
    qint64 size = 0;
    for (const Entry &u : std::as_const(undo_)) {
        size += u.size;
    }
    while (undo_.size() > 1 && (undo_.size() > kMaxEntries || size > kMaxBytes)) {
        size -= undo_.first().size;
        undo_.removeFirst();
    }
    emit changed();
}

QString History::undoText() const
{
    return undo_.isEmpty() ? QString() : undo_.last().what;
}

QString History::redoText() const
{
    return redo_.isEmpty() ? QString() : redo_.last().what;
}

Card::Data History::undo(QString *why)
{
    return swap(&undo_, &redo_, true, why);
}

Card::Data History::redo(QString *why)
{
    return swap(&redo_, &undo_, false, why);
}

Card::Data History::swap(QList<Entry> *from, QList<Entry> *to, bool back, QString *why)
{
    if (from->isEmpty() || !Card::instance().isOpen()) {
        *why = tr("There is nothing to undo.");
        return Card::None;
    }
    Card::instance().useFolder({}); // its files are closed while they are written
    const Entry e = from->last();
    for (const File &f : e.files) {
        QByteArray now;
        const bool is = readFile(base() + f.path, &now);
        if (is != (back ? f.has : f.had) || (is && now != (back ? f.after : f.before))) {
            *why = tr("PDA/%1 was changed by something else since (the Almanac, a sync or another "
                      "program), so this can't be undone safely. Nothing was changed.")
                       .arg(f.path);
            clear();
            return Card::None;
        }
    }
    for (const File &f : e.files) {
        const QString path = base() + f.path;
        bool ok;
        if (back ? f.had : f.has) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            const QByteArray &text = back ? f.before : f.after;
            QSaveFile out(path);
            ok = out.open(QIODevice::WriteOnly) && out.write(text) == text.size() && out.commit();
        } else {
            ok = QFile::remove(path);
        }
        if (!ok) {
            *why = tr("Could not write PDA/%1.").arg(f.path);
            clear(); // the files are no longer what the history says
            return Card::None;
        }
    }
    from->removeLast();
    *to << e;
    emit changed();
    return e.kind;
}

void History::clear()
{
    undo_.clear();
    redo_.clear();
    emit changed();
}
