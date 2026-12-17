#include "sync.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QSaveFile>
#include <QSet>
#include <QUrl>
#include <functional>
#include <vector>

#include "card.h"
#include "records.h"

using namespace rec;

namespace
{


// Gives a vCard or iCalendar text a new UID (every UID line: an event's moved dates
// share their series' UID).
QByteArray withUid(const QByteArray &text, const QByteArray &uid)
{
    QList<QByteArray> lines = text.split('\n');
    QList<QByteArray> out;
    bool skip = false;
    for (const QByteArray &line : lines) {
        if (skip && (line.startsWith(' ') || line.startsWith('\t'))) {
            continue; /* folded rest of the old UID */
        }
        skip = false;
        if (line.size() > 3 && line.left(3).toUpper() == "UID" && (line[3] == ':' || line[3] == ';')) {
            out << "UID:" + uid + (line.endsWith('\r') ? "\r" : "");
            skip = true;
        } else {
            out << line;
        }
    }
    return out.join('\n');
}

QByteArray newId()
{
    char id[RECID_MAX];
    recid_new(id, sizeof(id));
    return QByteArray(id);
}

// The same record with a new identity, for keeping both copies. Memos: a new file name
// that neither side uses.
QPair<QString, QByteArray> copyOf(Kind k, const QString &id, const QByteArray &text,
                                  const Recs &a, const Recs &b, QSet<QString> *taken)
{
    if (k == KApp) { /* "<id>/<path>": the PC's copy as "<name>-pc.<ext>", unused on both sides */
        const int slash = id.lastIndexOf('/'), dot = id.lastIndexOf('.');
        const bool ext = dot > slash + 1;
        const QString stem = ext ? id.left(dot) : id, tail = ext ? id.mid(dot) : QString();
        for (int n = 1;; n++) {
            QString name = stem + (n == 1 ? QString("-pc") : QString("-pc%1").arg(n)) + tail;
            if (!a.contains(name) && !b.contains(name) && !taken->contains(name)) {
                taken->insert(name);
                return {name, text};
            }
        }
    }
    if (k == KMemo) {
        QString stem = id.left(id.size() - 3);
        for (int n = 1;; n++) {
            QString name = stem + (n == 1 ? QString("-pc.md") : QString("-pc%1.md").arg(n));
            if (!a.contains(name) && !b.contains(name) && !taken->contains(name) &&
                name.toUtf8().size() < MEMO_NAME_MAX) {
                taken->insert(name);
                return {name, text};
            }
        }
    }
    QByteArray uid = newId();
    if (k == KTodo) {
        todo_t t;
        if (todo_db_parse(text.constData(), (int)text.size(), &t)) {
            snprintf(t.id, sizeof(t.id), "%s", uid.constData());
            QByteArray out = exportWith([&t](char *buf, int cap) { return todo_db_format(&t, buf, cap); });
            return {QString::fromUtf8(uid), out};
        }
        return {QString::fromUtf8(uid), text};
    }
    return {QString::fromUtf8(uid), withUid(text, uid)};
}

// ---- The base ----------------------------------------------------------------------------

QMap<int, Base> readBase(const QString &path)
{
    QMap<int, Base> base;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return base;
    }
    while (!f.atEnd()) {
        QList<QByteArray> p = f.readLine().trimmed().split('\t');
        if (p.size() != 4) {
            continue; /* the header, or a damaged line */
        }
        for (int k = 0; k < KAll; k++) {
            if (p[0] == kKindName[k]) {
                base[k].insert(QUrl::fromPercentEncoding(p[1]), {p[2], p[3]});
            }
        }
    }
    return base;
}

bool writeBase(const QString &path, const QMap<int, Base> &base)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    f.write("# Almanac Desktop sync state: kind, id, card checksum, PC checksum\n");
    for (auto k = base.begin(); k != base.end(); ++k) {
        for (auto e = k->begin(); e != k->end(); ++e) {
            f.write(QByteArray(kKindName[k.key()]) + '\t' + QUrl::toPercentEncoding(e.key()) +
                    '\t' + e->card + '\t' + e->pc + '\n');
        }
    }
    return f.commit();
}

} // namespace

Sync::Sync(const QString &pcRoot, const QString &cardRoot, const QString &baseFile)
    : pc_(pcRoot), card_(cardRoot), baseFile_(baseFile)
{
}

bool Sync::firstSync() const
{
    return readBase(baseFile_).isEmpty();
}

QStringList Sync::unfamiliarKinds()
{
    QStringList out;
    QMap<int, Base> base = readBase(baseFile_);
    Side card(card_);
    card.setAppSync(readAppSync(card_));
    for (int k = 0; k < kinds(); k++) {
        const Base &b = base.value(k);
        Recs recs;
        QString why;
        if (b.size() < 4 || !card.list((Kind)k, false, &recs, &why)) {
            continue;
        }
        int shared = 0;
        for (auto it = b.begin(); it != b.end(); ++it) {
            shared += recs.contains(it.key());
        }
        if (shared * 2 < b.size()) {
            out << QObject::tr(kKindLabel[k]);
        }
    }
    Card::instance().useFolder({});
    return out;
}

SyncResult Sync::run(bool merge)
{
    return work(merge, false);
}

SyncResult Sync::plan(bool merge)
{
    return work(merge, true);
}

SyncResult Sync::work(bool merge, bool dry)
{
    SyncResult res;
    QMap<int, Base> base = readBase(baseFile_);
    Side card(card_), pc(pc_);
    const QMap<QString, AppSync> apps = readAppSync(card_); /* the card's apps say which files */
    card.setAppSync(apps);
    pc.setAppSync(apps);
    for (int ki = 0; ki < kinds(); ki++) {
        Kind k = (Kind)ki;
        Recs C, P;
        QString why;
        // (A plan gives records without an ID one in memory only: new on their side in both.)
        if (!card.list(k, !dry, &C, &why) || !pc.list(k, !dry, &P, &why)) {
            res.errors << why;
            continue; /* its base stays as it was */
        }
        const Base b = merge ? Base() : base.value(k);
        Ops toCard, toPc;
        QSet<QString> taken;
        QSet<QString> ids;
        for (auto it = C.begin(); it != C.end(); ++it) {
            ids.insert(it.key());
        }
        for (auto it = P.begin(); it != P.end(); ++it) {
            ids.insert(it.key());
        }
        QStringList sorted(ids.begin(), ids.end());
        sorted.sort();
        const QString label = QObject::tr(kKindLabel[k]);
        const auto step = [&](SyncStep::What w, const QString &title) { res.steps << SyncStep{w, label, title}; };
        for (const QString &id : sorted) {
            bool inC = C.contains(id), inP = P.contains(id), inB = b.contains(id);
            const Rec c = C.value(id), p = P.value(id);
            bool cChanged = inC && (!inB || c.hash != b[id].card);
            bool pChanged = inP && (!inB || p.hash != b[id].pc);
            if (inC && inP) {
                if (c.hash == p.hash || (!cChanged && !pChanged)) {
                    continue;
                }
                if (cChanged && pChanged && (k == KMail || k == KText)) { /* the device's: its copy */
                    toPc.remove << id;
                    toPc.add << qMakePair(id, c.text);
                    res.toPc++;
                    step(SyncStep::ToPc, c.title);
                    res.log << QObject::tr("%1: \"%2\" changed on both; the card's copy kept.").arg(label, c.title);
                } else if (cChanged && pChanged) { /* both: keep both */
                    toPc.remove << id;
                    toPc.add << qMakePair(id, c.text);
                    auto copy = copyOf(k, id, p.text, C, P, &taken);
                    toPc.add << copy;
                    toCard.add << copy;
                    res.conflicts++;
                    step(SyncStep::KeepBoth, p.title);
                    res.log << QObject::tr("%1: \"%2\" was changed on both; both versions kept.")
                                   .arg(label, p.title);
                } else if (cChanged) {
                    toPc.remove << id;
                    toPc.add << qMakePair(id, c.text);
                    res.toPc++;
                    step(SyncStep::ToPc, c.title);
                    res.log << QObject::tr("%1: \"%2\" changed on the card.").arg(label, c.title);
                } else {
                    toCard.remove << id;
                    toCard.add << qMakePair(id, p.text);
                    res.toCard++;
                    step(SyncStep::ToCard, p.title);
                    res.log << QObject::tr("%1: \"%2\" changed on the PC.").arg(label, p.title);
                }
            } else if (inC) {
                if (inB && !cChanged) { /* deleted on the PC */
                    toCard.remove << id;
                    res.deletedCard++;
                    step(SyncStep::DeleteOnCard, c.title);
                    res.log << QObject::tr("%1: \"%2\" deleted (deleted on the PC).").arg(label, c.title);
                } else {
                    toPc.add << qMakePair(id, c.text);
                    res.toPc++;
                    step(SyncStep::ToPc, c.title);
                    res.log << (inB ? QObject::tr("%1: \"%2\" changed on the card, so it was not "
                                                  "deleted.")
                                    : QObject::tr("%1: \"%2\" new on the card."))
                                   .arg(label, c.title);
                }
            } else {
                if (inB && !pChanged) { /* deleted on the card */
                    toPc.remove << id;
                    res.deletedPc++;
                    step(SyncStep::DeleteOnPc, p.title);
                    res.log << QObject::tr("%1: \"%2\" deleted (deleted on the card).").arg(label, p.title);
                } else {
                    toCard.add << qMakePair(id, p.text);
                    res.toCard++;
                    step(SyncStep::ToCard, p.title);
                    res.log << (inB ? QObject::tr("%1: \"%2\" changed on the PC, so it was not "
                                                  "deleted.")
                                    : QObject::tr("%1: \"%2\" new on the PC."))
                                   .arg(label, p.title);
                }
            }
        }
        if (dry) {
            continue;
        }
        if (!card.apply(k, toCard, &why) || !pc.apply(k, toPc, &why)) {
            res.errors << why;
            continue;
        }
        /* The new base: each side's copy as it is now. */
        if (!card.list(k, false, &C, &why) || !pc.list(k, false, &P, &why)) {
            res.errors << why;
            continue;
        }
        Base nb;
        for (auto it = C.begin(); it != C.end(); ++it) {
            if (P.contains(it.key())) {
                nb.insert(it.key(), {it->hash, P[it.key()].hash});
            }
        }
        base[k] = nb;
    }
    Card::instance().useFolder({});
    if (!dry && !writeBase(baseFile_, base)) {
        res.errors << QObject::tr("Could not save the sync state (%1).").arg(baseFile_);
    }
    return res;
}
