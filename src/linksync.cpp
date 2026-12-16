#include "linksync.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>

using namespace rec;

namespace
{

const char *const kFile[KCount] = {"PDA/memos", "PDA/contacts.vcf", "PDA/datebook.ics", "PDA/todo.json"};
const char *const kNoun[KCount] = {"memos", "contacts", "events", "to-dos"};

QString errorText(const pdalink::Message &m)
{
    QByteArray e = m.value("error"), msg = m.value("message");
    QString t;
    if (e == "no-card") {
        t = QObject::tr("The Almanac has no memory card.");
    } else if (e == "refused") {
        t = QObject::tr("The Almanac refused the change (a damaged file is read-only).");
    } else if (e == "too-big") {
        t = QObject::tr("too big to send");
    } else if (e == "full") {
        t = QObject::tr("the app on the Almanac is full");
    } else if (e == "no-sync") {
        t = QObject::tr("The sync was cancelled on the Almanac.");
    } else {
        t = QObject::tr("The Almanac answered: %1").arg(QString::fromUtf8(e));
    }
    if (!msg.isEmpty()) {
        t += " (" + QString::fromUtf8(msg) + ")";
    }
    return t;
}

} // namespace

LinkSync::LinkSync(LinkClient *client, const QString &pcRoot, const QString &stateDir)
    : c_(client), pc_(pcRoot), dir_(stateDir)
{
    loadState();
}

QString LinkSync::mirror() const
{
    return dir_ + "/mirror";
}

QString LinkSync::basePath() const
{
    return dir_ + "/base.tsv";
}

bool LinkSync::cancelled(const Progress &p, const QString &step)
{
    if (!cancel_ && p && !p(step)) {
        cancel_ = true;
    }
    return cancel_;
}

// ---- State: the revs and titles of the mirror's kinds, and the merge flag --------------

void LinkSync::loadState()
{
    QFile f(dir_ + "/state.json");
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    mergeNext_ = o.value("mergeNext").toBool();
    QJsonObject kinds = o.value("kinds").toObject();
    for (int k = 0; k < KCount; k++) {
        QJsonObject ko = kinds.value(kKindName[k]).toObject();
        cachedRev_[k] = ko.value("rev").toString().toUtf8();
        QJsonObject t = ko.value("titles").toObject();
        for (auto it = t.begin(); it != t.end(); ++it) {
            titles_[k].insert(it.key(), it.value().toString());
        }
    }
}

bool LinkSync::saveState()
{
    QJsonObject kinds;
    for (int k = 0; k < KCount; k++) {
        if (cachedRev_[k].isEmpty()) {
            continue;
        }
        QJsonObject t;
        for (auto it = titles_[k].begin(); it != titles_[k].end(); ++it) {
            t.insert(it.key(), it.value());
        }
        kinds.insert(kKindName[k], QJsonObject{{"rev", QString::fromUtf8(cachedRev_[k])}, {"titles", t}});
    }
    QJsonObject o{{"device", device_}, {"mergeNext", mergeNext_}, {"kinds", kinds}};
    QDir().mkpath(dir_);
    QSaveFile f(dir_ + "/state.json");
    return f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(o).toJson()) > 0 && f.commit();
}

bool LinkSync::firstSync() const
{
    Sync s(pc_, mirror(), basePath());
    s.recordsOnly();
    return s.firstSync();
}

bool LinkSync::mergeNext() const
{
    return mergeNext_;
}

QStringList LinkSync::unfamiliarKinds()
{
    Sync s(pc_, mirror(), basePath());
    s.recordsOnly();
    return s.unfamiliarKinds();
}

// ---- Requests ------------------------------------------------------------------------

bool LinkSync::call(const pdalink::Headers &h, const QByteArray &body, pdalink::Message *resp, QString *why)
{
    for (int tries = 0;; tries++) {
        if (!c_->request(h, body, resp, why)) {
            return false;
        }
        if (resp->ok()) {
            return true;
        }
        if (resp->value("error") == "busy" && tries < 5) {
            QThread::msleep(1000);
            continue;
        }
        *why = errorText(*resp);
        return false;
    }
}

bool LinkSync::start(const QString &clientName, QString *why)
{
    pdalink::Message m;
    QByteArray client = clientName.toUtf8();
    if (!call({{"op", "hello"}, {"client", client}}, {}, &m, why)) {
        return false;
    }
    device_ = QString::fromUtf8(m.value("name"));
    if (!m.value("kinds").contains("todo")) {
        *why = QObject::tr("This Almanac's system is too old to sync. Update it first.");
        return false;
    }
    return call({{"op", "sync-start"}, {"client", client}}, {}, &m, why);
}

void LinkSync::finish()
{
    if (c_->isOpen()) {
        pdalink::Message m;
        QString why;
        c_->request({{"op", "sync-end"}}, {}, &m, &why, 5000);
    }
}

bool LinkSync::listAll(Kind k, QList<QPair<QByteArray, QString>> *items, QString *why)
{
    items->clear();
    int from = 0;
    for (;;) {
        pdalink::Message m;
        if (!call({{"op", "list"}, {"kind", kKindName[k]}, {"from", QByteArray::number(from)}}, {}, &m, why)) {
            return false;
        }
        rev_[k] = m.value("rev");
        for (const QByteArray &line : m.body.split('\n')) {
            int tab = line.indexOf('\t');
            if (tab > 0) {
                items->append({line.left(tab), QString::fromUtf8(line.mid(tab + 1))});
            }
        }
        QByteArray more = m.value("more");
        if (more.isEmpty() || more.toInt() <= from) {
            return true;
        }
        from = more.toInt();
    }
}

bool LinkSync::getItem(Kind k, const QByteArray &id, QByteArray *text, QString *why)
{
    pdalink::Message m;
    if (!call({{"op", "get"}, {"kind", kKindName[k]}, {"id", id}, {"rev", rev_[k]}}, {}, &m, why)) {
        *why = QObject::tr("Reading %1 from the Almanac: %2").arg(kNoun[k], *why);
        return false;
    }
    *text = m.body;
    reads_++;
    return true;
}

QString LinkSync::stableIdOf(Kind k, const QByteArray &item) const
{
    if (k == KTodo) {
        return QJsonDocument::fromJson(item).object().value("id").toString();
    }
    for (QByteArray line : item.split('\n')) {
        line = line.trimmed();
        if (line.size() > 4 && line.left(3).toUpper() == "UID" && (line[3] == ':' || line[3] == ';')) {
            return QString::fromUtf8(line.mid(line.indexOf(':') + 1));
        }
    }
    return {};
}

// ---- Reading the device ------------------------------------------------------------------

bool LinkSync::pullKind(Kind k, bool force, const Progress &progress, QString *why)
{
    const QString label = QObject::tr(kKindLabel[k]);
    if (cancelled(progress, QObject::tr("Checking %1…").arg(label))) {
        return false;
    }
    /* A list starting past the end costs one short message and gives the rev. */
    pdalink::Message m;
    if (!call({{"op", "list"}, {"kind", kKindName[k]}, {"from", "1000000"}}, {}, &m, why)) {
        return false;
    }
    rev_[k] = m.value("rev");
    if (!force && !rev_[k].isEmpty() && rev_[k] == cachedRev_[k] && QFileInfo::exists(dir_ + "/state.json")) {
        return true; /* the mirror still holds it */
    }
    QList<QPair<QByteArray, QString>> items;
    if (!listAll(k, &items, why)) {
        return false;
    }
    Ops ops;
    QMap<QString, QString> titles;
    for (int i = 0; i < items.size(); i++) {
        if (cancelled(progress, QObject::tr("Reading %1: %2 of %3").arg(label).arg(i + 1).arg(items.size()))) {
            return false;
        }
        QByteArray text;
        if (!getItem(k, items[i].first, &text, why)) {
            return false;
        }
        QString sid = k == KMemo ? QString::fromUtf8(items[i].first) : stableIdOf(k, text);
        if (sid.isEmpty() || titles.contains(sid)) {
            continue; /* an event's moved date (its series carries it), or no ID */
        }
        titles.insert(sid, items[i].second);
        if (k == KMemo && !text.endsWith('\n')) {
            text += '\n'; /* the file has a final newline; `get` leaves it out */
        }
        ops.add << qMakePair(sid, text);
    }
    /* The kind's file in the mirror, written fresh by the device's code. */
    Card::instance().useFolder({});
    QString path = mirror() + "/" + kFile[k];
    if (k == KMemo) {
        QDir(path).removeRecursively();
    } else {
        QFile::remove(path);
    }
    QDir().mkpath(mirror() + "/PDA");
    bool ok;
    if (k == KTodo) {
        /* The items as the device sent them (adding them through todo_db would stamp
         * them with this PC's change time). */
        QByteArray json = "[\n";
        for (int i = 0; i < ops.add.size(); i++) {
            json += "  " + ops.add[i].second.trimmed() + (i + 1 < ops.add.size() ? ",\n" : "\n");
        }
        json += "]\n";
        QSaveFile f(path);
        ok = f.open(QIODevice::WriteOnly) && f.write(json) == json.size() && f.commit();
        if (!ok) {
            *why = QObject::tr("Could not write %1.").arg(path);
        }
    } else {
        Side side(mirror());
        ok = side.apply(k, ops, why);
    }
    Card::instance().useFolder({});
    if (!ok) {
        return false;
    }
    titles_[k] = titles;
    cachedRev_[k] = rev_[k];
    return true;
}

bool LinkSync::pull(const Progress &progress, QString *why)
{
    for (int k = 0; k < KCount; k++) {
        if (!pullKind((Kind)k, false, progress, why)) {
            if (cancel_) {
                *why = QObject::tr("Cancelled.");
            }
            return false;
        }
    }
    return saveState();
}

// ---- Sending changes ---------------------------------------------------------------------

bool LinkSync::locate(Kind k, const QString &sid, QByteArray *pos, QString *why)
{
    QList<QPair<QByteArray, QString>> items;
    if (!listAll(k, &items, why)) {
        return false;
    }
    const QString title = titles_[k].value(sid);
    QList<int> order, rest;
    for (int i = 0; i < items.size(); i++) {
        (items[i].second == title ? order : rest).append(i);
    }
    if (order.size() == 1) {
        *pos = items[order[0]].first;
        return true;
    }
    order += rest;
    for (int i : order) {
        QByteArray text;
        if (!getItem(k, items[i].first, &text, why)) {
            return false;
        }
        if (stableIdOf(k, text) == sid) {
            *pos = items[i].first;
            return true;
        }
    }
    *why = QObject::tr("a record was not found on the Almanac");
    return false;
}

bool LinkSync::push(Kind k, const Recs &before, const Recs &after, SyncResult *res, bool *pushed,
                    const Progress &progress)
{
    QStringList removed, changed, added;
    for (auto it = before.begin(); it != before.end(); ++it) {
        if (!after.contains(it.key())) {
            removed << it.key();
        } else if (after[it.key()].text != it->text) {
            changed << it.key();
        }
    }
    for (auto it = after.begin(); it != after.end(); ++it) {
        if (!before.contains(it.key())) {
            added << it.key();
        }
    }
    const int total = removed.size() + changed.size() + added.size();
    if (total == 0) {
        return true;
    }
    *pushed = true;
    const QString label = QObject::tr(kKindLabel[k]);
    bool allOk = true;
    int n = 0;
    auto failed = [&](const QString &title, const QString &why) {
        res->errors << QObject::tr("%1: \"%2\" could not be sent to the Almanac: %3").arg(label, title, why);
        allOk = false;
    };
    for (const QString &sid : removed + changed + added) {
        if (cancelled(progress, QObject::tr("Sending %1: %2 of %3").arg(label).arg(++n).arg(total))) {
            return false;
        }
        bool remove = removed.contains(sid), add = added.contains(sid);
        const QString title = (remove ? before : after)[sid].title;
        QByteArray pos;
        QString why;
        if (!add) {
            if (k == KMemo) {
                pos = sid.toUtf8();
                if (rev_[k].isEmpty() && !locate(k, sid, &pos, &why)) { /* (gets the rev) */
                    failed(title, why);
                    continue;
                }
            } else if (!locate(k, sid, &pos, &why)) {
                failed(title, why);
                if (!c_->isOpen()) {
                    return false;
                }
                continue;
            }
        }
        pdalink::Headers h{{"op", remove ? "delete" : "put"}, {"kind", kKindName[k]}};
        if (!add) {
            h << qMakePair(QByteArray("id"), pos) << qMakePair(QByteArray("rev"), rev_[k]);
        }
        pdalink::Message m;
        if (!call(h, remove ? QByteArray() : after[sid].text, &m, &why)) {
            failed(title, why);
            if (!c_->isOpen()) {
                return false;
            }
            continue;
        }
        rev_[k] = m.value("rev");
        if (k == KMemo && add && !m.value("id").isEmpty() && QString::fromUtf8(m.value("id")) != sid) {
            memoRenames_.insert(sid, QString::fromUtf8(m.value("id")));
        }
    }
    return allOk;
}

SyncResult LinkSync::plan(bool merge)
{
    Sync s(pc_, mirror(), basePath());
    s.recordsOnly();
    return s.plan(merge);
}

SyncResult LinkSync::run(bool merge, const Progress &progress)
{
    Side side(mirror());
    Recs before[KCount];
    SyncResult res;
    for (int k = 0; k < KCount; k++) {
        QString why;
        side.list((Kind)k, true, &before[k], &why);
    }
    Card::instance().useFolder({});
    Sync sync(pc_, mirror(), basePath());
    sync.recordsOnly();
    res = sync.run(merge);

    bool sentAll = true;
    for (int round = 0; round < 3 && sentAll; round++) {
        bool pushed[KCount] = {};
        bool any = false;
        memoRenames_.clear();
        for (int k = 0; k < KCount && sentAll; k++) {
            Recs after;
            QString why;
            if (!side.list((Kind)k, false, &after, &why)) {
                continue;
            }
            Card::instance().useFolder({});
            if (!push((Kind)k, before[k], after, &res, &pushed[k], progress)) {
                sentAll = false;
            }
            any |= pushed[k];
        }
        if (!any || !sentAll) {
            break;
        }
        /* Read back what the device saved, give new memos the device's names on the PC
         * too, and settle the sync state on the result (a quiet second sync). */
        for (int k = 0; k < KCount && sentAll; k++) {
            QString why;
            if (pushed[k] && !pullKind((Kind)k, true, progress, &why)) {
                res.errors << why;
                sentAll = false;
            }
        }
        if (!sentAll) {
            break;
        }
        for (auto it = memoRenames_.begin(); it != memoRenames_.end(); ++it) {
            QString from = memoDir(pc_) + "/" + it.key(), to = memoDir(pc_) + "/" + it.value();
            if (QFile::exists(from) && !QFile::exists(to)) {
                QFile::rename(from, to);
            }
        }
        for (int k = 0; k < KCount; k++) {
            QString why;
            side.list((Kind)k, false, &before[k], &why);
        }
        Card::instance().useFolder({});
        SyncResult settle = sync.run(false);
        res.errors += settle.errors;
        if (round == 2 && settle.toCard + settle.deletedCard + settle.conflicts > 0) {
            sentAll = false; /* still not settled: be careful next time */
        }
    }
    if (cancel_) {
        res.errors << QObject::tr("Cancelled before everything was sent; the next sync will "
                                  "merge (it deletes nothing).");
    }
    mergeNext_ = !sentAll;
    if (!saveState()) {
        res.errors << QObject::tr("Could not save the sync state in %1.").arg(dir_);
    }
    Card::instance().useFolder({});
    return res;
}
