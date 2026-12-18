// dav.cpp — see dav.h and docs/dav.md.
#include "dav.h"

#include <QDateTime>
#include <QDir>
#include <QDomDocument>
#include <QEventLoop>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>
#include <QTimer>
#include <QTimeZone>
#include <QUuid>
#include <memory>

#include "records.h"
#include "transfer.h"

using namespace rec;

namespace dav
{
namespace
{

// ---- HTTP ----------------------------------------------------------------------------------

struct Reply {
    int status = 0;
    QByteArray body;
    QMap<QByteArray, QByteArray> headers; // lower-case names
    QString error;
    QUrl url; // after redirects
};

class Http
{
  public:
    Http(const QString &user, const QString &password)
        : auth_("Basic " + (user + ":" + password).toUtf8().toBase64())
    {
    }

    Reply send(const QByteArray &method, QUrl url, const QByteArray &body = {},
               const QList<QPair<QByteArray, QByteArray>> &headers = {})
    {
        Reply r;
        for (int hop = 0; hop < 6; hop++) {
            QNetworkRequest req(url);
            req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
            req.setRawHeader("Authorization", auth_);
            req.setRawHeader("User-Agent", "AlmanacDesktop");
            for (const auto &h : headers) {
                req.setRawHeader(h.first, h.second);
            }
            QNetworkReply *rep = net_.sendCustomRequest(req, method, body);
            QEventLoop wait;
            QTimer limit;
            limit.setSingleShot(true);
            QObject::connect(&limit, &QTimer::timeout, rep, &QNetworkReply::abort);
            QObject::connect(rep, &QNetworkReply::finished, &wait, &QEventLoop::quit);
            limit.start(60000);
            wait.exec();
            r.status = rep->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            r.body = rep->readAll();
            r.headers.clear();
            for (const auto &h : rep->rawHeaderPairs()) {
                r.headers.insert(h.first.toLower(), h.second);
            }
            r.url = url;
            r.error = r.status == 0 ? rep->errorString() : QString();
            rep->deleteLater();
            if ((r.status == 301 || r.status == 302 || r.status == 307 || r.status == 308) &&
                r.headers.contains("location")) {
                url = url.resolved(QUrl(QString::fromUtf8(r.headers.value("location"))));
                continue;
            }
            break;
        }
        return r;
    }

  private:
    QNetworkAccessManager net_;
    QByteArray auth_;
};

QString statusText(const Reply &r)
{
    if (r.status == 0) {
        return r.error;
    }
    if (r.status == 401) {
        return QObject::tr("the server did not accept the user name and password");
    }
    return QObject::tr("the server answered %1").arg(r.status);
}

// ---- Multistatus ---------------------------------------------------------------------------

struct Resource {
    QString href; // absolute URL
    QMap<QString, QDomElement> props; // by local name, those with a 200 status
    bool has(const QString &n) const
    {
        return props.contains(n);
    }
    QString text(const QString &n) const
    {
        return props.value(n).text();
    }
};

// QDomDocument without namespace processing keeps prefixes ("d:href"); with it, local names. Parse
// with namespaces so firstChildElement("href") etc. match by local name.
QList<Resource> parseNs(const QByteArray &body, const QUrl &base)
{
    QList<Resource> out;
    QDomDocument doc;
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    const bool parsed = bool(doc.setContent(body, QDomDocument::ParseOption::UseNamespaceProcessing));
#else
    const bool parsed = doc.setContent(body, true); // (Qt 6.4, as on Ubuntu 24.04)
#endif
    if (!parsed) {
        return out;
    }
    auto child = [](const QDomElement &e, const QString &name) {
        for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
            if (c.localName() == name) {
                return c;
            }
        }
        return QDomElement();
    };
    for (QDomElement resp = doc.documentElement().firstChildElement(); !resp.isNull(); resp = resp.nextSiblingElement()) {
        if (resp.localName() != "response") {
            continue;
        }
        Resource r;
        r.href = base.resolved(QUrl(child(resp, "href").text().trimmed())).toString();
        for (QDomElement ps = resp.firstChildElement(); !ps.isNull(); ps = ps.nextSiblingElement()) {
            if (ps.localName() != "propstat" || !child(ps, "status").text().contains(" 200")) {
                continue;
            }
            for (QDomElement p = child(ps, "prop").firstChildElement(); !p.isNull(); p = p.nextSiblingElement()) {
                r.props.insert(p.localName(), p);
            }
        }
        out << r;
    }
    return out;
}

QString childHref(const QDomElement &e, const QUrl &base)
{
    for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
        if (c.localName() == "href") {
            return base.resolved(QUrl(c.text().trimmed())).toString();
        }
    }
    return {};
}

bool hasChild(const QDomElement &e, const QString &name)
{
    for (QDomElement c = e.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
        if (c.localName() == name) {
            return true;
        }
    }
    return false;
}

QStringList components(const QDomElement &set)
{
    QStringList out;
    for (QDomElement c = set.firstChildElement(); !c.isNull(); c = c.nextSiblingElement()) {
        if (c.localName() == "comp") {
            out << c.attribute("name").toUpper();
        }
    }
    return out;
}

const QByteArray kFindProps =
    "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    "<d:propfind xmlns:d=\"DAV:\" xmlns:c=\"urn:ietf:params:xml:ns:caldav\" "
    "xmlns:a=\"urn:ietf:params:xml:ns:carddav\"><d:prop><d:resourcetype/><d:displayname/>"
    "<d:current-user-principal/><c:calendar-home-set/><a:addressbook-home-set/>"
    "<c:supported-calendar-component-set/></d:prop></d:propfind>";

Reply propfind(Http &h, const QUrl &u, int depth, const QByteArray &body)
{
    return h.send("PROPFIND", u, body,
                  {{"Depth", QByteArray::number(depth)}, {"Content-Type", "application/xml; charset=utf-8"}});
}

QString withSlash(QString u)
{
    return u.endsWith('/') ? u : u + "/";
}

// ---- Records -------------------------------------------------------------------------------

struct Known {
    QString uid, href, etag, sum;
};

QList<Known> readState(const QString &file)
{
    QList<Known> out;
    QFile f(file);
    if (f.open(QIODevice::ReadOnly)) {
        for (const QByteArray &l : f.readAll().split('\n')) {
            QList<QByteArray> p = l.split('\t');
            if (p.size() == 4) {
                out << Known{QString::fromUtf8(p[0]), QString::fromUtf8(p[1]), QString::fromUtf8(p[2]),
                             QString::fromUtf8(p[3])};
            }
        }
    }
    return out;
}

bool writeState(const QString &file, const QList<Known> &ks)
{
    QDir().mkpath(QFileInfo(file).absolutePath());
    QSaveFile f(file);
    if (!f.open(QIODevice::WriteOnly)) {
        return false;
    }
    for (const Known &k : ks) {
        f.write((k.uid + '\t' + k.href + '\t' + k.etag + '\t' + k.sum + '\n').toUtf8());
    }
    return f.commit();
}

QByteArray icalValue(const QByteArray &text, const QByteArray &name)
{
    for (QByteArray l : text.split('\n')) {
        l = l.trimmed();
        int colon = (int)l.indexOf(':');
        if (colon < 0) {
            continue;
        }
        QByteArray key = l.left(colon);
        int semi = (int)key.indexOf(';');
        if ((semi >= 0 ? key.left(semi) : key).toUpper() == name) {
            return l.mid(colon + 1);
        }
    }
    return {};
}

qint64 stampOf(const QByteArray &v)
{
    QByteArray s = v.trimmed();
    s.replace("-", "").replace(":", "");
    QDateTime t = QDateTime::fromString(QString::fromLatin1(s.left(15)), "yyyyMMdd'T'HHmmss");
    if (!t.isValid()) {
        return 0;
    }
    t.setTimeZone(QTimeZone::utc());
    return t.toSecsSinceEpoch();
}

bool sealed(const QByteArray &text)
{
    return text.contains("@@SEALED1:");
}

bool privateRecord(Kind k, const QByteArray &text)
{
    if (k == KTodo) {
        return text.contains("\"private\": true") || text.contains("\"private\":true");
    }
    QByteArray c = icalValue(text, "CLASS").trimmed().toUpper();
    return !c.isEmpty() && c != "PUBLIC";
}

// The device's record as the server takes it, and the server's text as the device takes it.
QByteArray toServer(Kind k, const QByteArray &local)
{
    if (k == KTodo) {
        todo_t t;
        if (!todo_db_parse(local.constData(), (int)local.size(), &t)) {
            return {};
        }
        QByteArray now = QDateTime::currentDateTimeUtc().toString("yyyyMMdd'T'HHmmss'Z'").toUtf8();
        return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Almanac//Almanac Desktop//EN\r\n" +
               transfer::vtodoOf(t, now) + "END:VCALENDAR\r\n";
    }
    if (k == KEvent && !local.trimmed().startsWith("BEGIN:VCALENDAR")) {
        return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Almanac//Almanac Desktop//EN\r\n" + local +
               "END:VCALENDAR\r\n";
    }
    return local;
}

QByteArray toLocal(Kind k, const QByteArray &server, const QString &uid = {})
{
    if (k == KTodo) {
        todo_t t;
        if (!transfer::todoFromVtodo(server, &t)) {
            return {};
        }
        if (!uid.isEmpty()) {
            snprintf(t.id, sizeof(t.id), "%s", uid.toUtf8().constData());
        }
        return exportWith([&t](char *b, int cap) { return todo_db_format(&t, b, cap); });
    }
    return server;
}

// The server copy of a record kept beside the device's: the same text with a new UID.
QByteArray withNewUid(const QByteArray &text, const QString &old, const QString &fresh)
{
    QByteArray out = text;
    out.replace("UID:" + old.toUtf8(), "UID:" + fresh.toUtf8());
    return out;
}

// Which records this collection holds: a resource of another component is not ours.
bool ours(Kind k, const QByteArray &text)
{
    if (k == KContact) {
        return text.contains("BEGIN:VCARD");
    }
    if (k == KTodo) {
        return text.contains("BEGIN:VTODO");
    }
    return text.contains("BEGIN:VEVENT");
}

QString uidOf(Kind k, const QByteArray &text)
{
    if (k == KTodo) { // the VTODO's UID (a calendar may have a VTIMEZONE before it)
        int at = (int)text.indexOf("BEGIN:VTODO");
        return QString::fromUtf8(icalValue(text.mid(at < 0 ? 0 : at), "UID").trimmed());
    }
    if (k == KEvent) {
        int at = (int)text.indexOf("BEGIN:VEVENT");
        return QString::fromUtf8(icalValue(text.mid(at < 0 ? 0 : at), "UID").trimmed());
    }
    return QString::fromUtf8(icalValue(text, "UID").trimmed());
}

qint64 changedOf(Kind k, const QByteArray &text)
{
    if (k == KTodo && text.trimmed().startsWith("{")) {
        int at = (int)text.indexOf("\"changed\":");
        return at < 0 ? 0 : text.mid(at + 10, 24).trimmed().split(',').first().split('}').first().toLongLong();
    }
    QByteArray v = icalValue(text, k == KContact ? "REV" : "LAST-MODIFIED");
    if (v.isEmpty()) {
        v = icalValue(text, "DTSTAMP");
    }
    return stampOf(v);
}

QString encodeSegment(const QString &s)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(s, "-_.~@"));
}

// Fetches the texts of these resources: a multiget REPORT, else one GET each.
QMap<QString, QPair<QByteArray, QString>> fetch(Http &h, Kind k, const QString &coll, const QStringList &hrefs)
{
    QMap<QString, QPair<QByteArray, QString>> got; // href → text, etag
    const bool card = k == KContact;
    for (int at = 0; at < hrefs.size(); at += 50) {
        QByteArray body = card ? "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<a:addressbook-multiget xmlns:d=\"DAV:\" "
                                 "xmlns:a=\"urn:ietf:params:xml:ns:carddav\"><d:prop><d:getetag/><a:address-data/>"
                                 "</d:prop>"
                               : "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<c:calendar-multiget xmlns:d=\"DAV:\" "
                                 "xmlns:c=\"urn:ietf:params:xml:ns:caldav\"><d:prop><d:getetag/><c:calendar-data/>"
                                 "</d:prop>";
        for (const QString &href : hrefs.mid(at, 50)) {
            body += "<d:href>" + QUrl(href).path(QUrl::FullyEncoded).toUtf8() + "</d:href>";
        }
        body += card ? "</a:addressbook-multiget>" : "</c:calendar-multiget>";
        Reply r = h.send("REPORT", QUrl(coll), body,
                         {{"Depth", "1"}, {"Content-Type", "application/xml; charset=utf-8"}});
        if (r.status == 207) {
            for (const Resource &res : parseNs(r.body, QUrl(coll))) {
                QString data = res.text(card ? "address-data" : "calendar-data");
                if (!data.isEmpty()) {
                    got.insert(res.href, {data.toUtf8(), res.text("getetag")});
                }
            }
        }
    }
    for (const QString &href : hrefs) {
        if (!got.contains(href)) {
            Reply r = h.send("GET", QUrl(href));
            if (r.status == 200) {
                got.insert(href, {r.body, QString::fromUtf8(r.headers.value("etag"))});
            }
        }
    }
    return got;
}

QString etagAfterPut(Http &h, const Reply &put, const QString &href)
{
    QString e = QString::fromUtf8(put.headers.value("etag"));
    if (!e.isEmpty()) {
        return e;
    }
    Reply r = propfind(h, QUrl(href), 0,
                       "<?xml version=\"1.0\"?><d:propfind xmlns:d=\"DAV:\"><d:prop><d:getetag/></d:prop></d:propfind>");
    QList<Resource> res = parseNs(r.body, QUrl(href));
    return res.isEmpty() ? QString() : res.first().text("getetag");
}

void syncCollection(Http &h, const Account &a, Kind k, const QString &collUrl, const QString &root,
                    const QString &stateFile, Result *res, const Step &step)
{
    const QString label = kKindLabel[k];
    const QString coll = withSlash(collUrl);
    if (step) {
        step(QObject::tr("%1…").arg(label));
    }
    // The device's side: the open folder's records.
    Side side(root);
    Recs local;
    QString why;
    if (!side.list(k, true, &local, &why)) {
        res->errors << why;
        return;
    }
    struct Dev {
        QString sum;
        qint64 changed;
        bool locked;
    };
    QMap<QString, Dev> dev;
    for (auto it = local.cbegin(); it != local.cend(); ++it) {
        dev.insert(it.key(), Dev{QString::fromLatin1(hashOf(it->text)), changedOf(k, it->text),
                                 sealed(it->text) || (!a.privateToo && privateRecord(k, it->text))});
    }
    // The server's side.
    Reply r = propfind(h, QUrl(coll), 1,
                       "<?xml version=\"1.0\"?><d:propfind xmlns:d=\"DAV:\"><d:prop><d:getetag/><d:resourcetype/>"
                       "</d:prop></d:propfind>");
    if (r.status != 207) {
        res->errors << QObject::tr("%1: %2 (%3)").arg(label, statusText(r), coll);
        return;
    }
    QMap<QString, QString> srvEtag; // href → etag
    for (const Resource &s : parseNs(r.body, QUrl(coll))) {
        if (withSlash(s.href) == coll || (s.has("resourcetype") && hasChild(s.props.value("resourcetype"), "collection"))) {
            continue;
        }
        srvEtag.insert(s.href, s.text("getetag"));
    }
    const QList<Known> known = readState(stateFile);
    QSet<QString> knownHref, knownUid;
    for (const Known &kn : known) {
        knownHref << kn.href;
        knownUid << kn.uid;
    }
    // Texts needed: resources not known yet (their UIDs), and known ones that changed.
    QStringList need;
    for (auto it = srvEtag.cbegin(); it != srvEtag.cend(); ++it) {
        if (!knownHref.contains(it.key())) {
            need << it.key();
        }
    }
    for (const Known &kn : known) {
        if (srvEtag.contains(kn.href) && srvEtag.value(kn.href) != kn.etag) {
            need << kn.href;
        }
    }
    QMap<QString, QPair<QByteArray, QString>> texts = fetch(h, k, coll, need);
    struct Srv {
        QString uid;
        qint64 changed = 0;
    };
    QMap<QString, Srv> srvNew; // href → what it holds, for resources not known
    for (const QString &href : need) {
        if (knownHref.contains(href) || !texts.contains(href)) {
            continue;
        }
        const QByteArray &t = texts.value(href).first;
        if (ours(k, t)) {
            srvNew.insert(href, Srv{uidOf(k, t), changedOf(k, t)});
        }
    }

    Ops ops;
    QList<Known> next;
    QSet<QString> sumLater; // UIDs whose sum is read after the changes are saved
    auto upload = [&](const QString &uid, const QString &href, const QString &etag) {
        QByteArray body = toServer(k, local.value(uid).text);
        if (body.isEmpty()) {
            return false;
        }
        QList<QPair<QByteArray, QByteArray>> hd = {
            {"Content-Type", k == KContact ? "text/vcard; charset=utf-8" : "text/calendar; charset=utf-8"}};
        hd << (etag.isEmpty() ? qMakePair(QByteArray("If-None-Match"), QByteArray("*"))
                              : qMakePair(QByteArray("If-Match"), etag.toUtf8()));
        Reply p = h.send("PUT", QUrl(href), body, hd);
        if (p.status == 412) {
            res->log << QObject::tr("%1: \"%2\" changed on the server meanwhile; the next sync takes it.")
                            .arg(label, local.value(uid).title);
            return false;
        }
        if (p.status < 200 || p.status > 299) {
            res->errors << QObject::tr("%1: \"%2\" was not sent: %3").arg(label, local.value(uid).title, statusText(p));
            return false;
        }
        next << Known{uid, href, etagAfterPut(h, p, href), dev.value(uid).sum};
        res->up++;
        res->log << QObject::tr("%1: \"%2\" sent to %3.").arg(label, local.value(uid).title, a.name);
        return true;
    };
    auto download = [&](const QString &uid, const QString &href) {
        if (!texts.contains(href)) {
            return false;
        }
        QByteArray t = toLocal(k, texts.value(href).first, uid);
        if (t.isEmpty()) {
            return false;
        }
        if (local.contains(uid)) {
            ops.remove << uid;
        }
        ops.add << qMakePair(uid, t);
        next << Known{uid, href, texts.value(href).second.isEmpty() ? srvEtag.value(href) : texts.value(href).second, {}};
        sumLater << uid;
        res->down++;
        res->log << QObject::tr("%1: a record from %2 (%3).").arg(label, a.name, QUrl(href).fileName());
        return true;
    };

    for (const Known &kn : known) {
        const bool d = dev.contains(kn.uid), s = srvEtag.contains(kn.href);
        if (d && dev.value(kn.uid).locked) {
            next << kn; // held
            continue;
        }
        const bool dc = d && dev.value(kn.uid).sum != kn.sum, sc = s && srvEtag.value(kn.href) != kn.etag;
        if (d && s && !dc && !sc) {
            next << kn;
        } else if (d && s && dc && !sc) {
            if (!upload(kn.uid, kn.href, kn.etag)) {
                next << kn;
            }
        } else if (s && sc && (!d || !dc)) {
            if (!download(kn.uid, kn.href)) {
                next << kn;
            }
        } else if (d && s && dc && sc) { // both changed: both kept
            QByteArray theirs = texts.value(kn.href).first;
            if (upload(kn.uid, kn.href, srvEtag.value(kn.href)) && !theirs.isEmpty()) {
                const QString fresh = QUuid::createUuid().toString(QUuid::WithoutBraces);
                QByteArray copy = toLocal(k, withNewUid(theirs, kn.uid, fresh), fresh);
                if (!copy.isEmpty()) {
                    ops.add << qMakePair(fresh, copy);
                }
                res->conflicts++;
                res->log << QObject::tr("%1: \"%2\" changed on both sides; both copies kept.")
                                .arg(label, local.value(kn.uid).title);
            } else {
                next << kn;
            }
        } else if (!d && s && !sc) {
            Reply del = h.send("DELETE", QUrl(kn.href), {}, {{"If-Match", kn.etag.toUtf8()}});
            if ((del.status >= 200 && del.status <= 299) || del.status == 404) {
                res->deletedThere++;
                res->log << QObject::tr("%1: deleted on %2 (%3).").arg(label, a.name, QUrl(kn.href).fileName());
            } else {
                next << kn;
            }
        } else if (d && !s && !dc) {
            ops.remove << kn.uid;
            res->deletedHere++;
            res->log << QObject::tr("%1: \"%2\" deleted, as on %3.").arg(label, local.value(kn.uid).title, a.name);
        } else if (d && !s && dc) { // deleted there, changed here: it goes back
            upload(kn.uid, kn.href, {});
        }
        // gone on both sides: forgotten
    }
    // Resources new on the server.
    QSet<QString> seenUid = knownUid;
    for (auto it = srvNew.cbegin(); it != srvNew.cend(); ++it) {
        const QString &uid = it->uid;
        if (uid.isEmpty() || knownUid.contains(uid) || seenUid.contains(uid)) {
            continue;
        }
        seenUid << uid;
        if (dev.contains(uid) && dev.value(uid).locked) {
            continue;
        }
        if (dev.contains(uid) && dev.value(uid).changed > it->changed) {
            upload(uid, it.key(), srvEtag.value(it.key()));
        } else if (dev.contains(uid) && toLocal(k, texts.value(it.key()).first, uid) == local.value(uid).text) {
            next << Known{uid, it.key(), srvEtag.value(it.key()), dev.value(uid).sum}; // already the same
        } else {
            download(uid, it.key());
        }
    }
    // Records new on the device.
    for (auto it = dev.cbegin(); it != dev.cend(); ++it) {
        if (!seenUid.contains(it.key()) && !it->locked) {
            upload(it.key(), coll + encodeSegment(it.key()) + (k == KContact ? ".vcf" : ".ics"), {});
        }
    }
    if (!side.apply(k, ops, &why)) {
        res->errors << why;
        return; // the state stays as it was: the next sync tries again
    }
    if (!sumLater.isEmpty()) {
        Recs now;
        side.list(k, false, &now, &why);
        for (Known &kn : next) {
            if (sumLater.contains(kn.uid)) {
                kn.sum = now.contains(kn.uid) ? QString::fromLatin1(hashOf(now.value(kn.uid).text)) : QString("-");
            }
        }
    }
    if (!writeState(stateFile, next)) {
        res->errors << QObject::tr("%1: the sync's state could not be saved.").arg(label);
    }
}

} // namespace

// ---- Accounts ------------------------------------------------------------------------------

QList<Account> accounts()
{
    QList<Account> out;
    QSettings s;
    s.beginGroup("dav/accounts");
    for (const QString &id : s.childGroups()) {
        s.beginGroup(id);
        Account a;
        a.id = id;
        a.name = s.value("name").toString();
        a.url = s.value("url").toString();
        a.user = s.value("user").toString();
        a.remember = s.value("remember", true).toBool();
        a.password = a.remember ? QString::fromUtf8(QByteArray::fromBase64(s.value("password").toByteArray())) : QString();
        a.privateToo = s.value("private", false).toBool();
        a.events = s.value("events").toString();
        a.todos = s.value("todos").toString();
        a.contacts = s.value("contacts").toString();
        a.lastSync = s.value("lastSync", 0).toLongLong();
        a.lastResult = s.value("lastResult").toString();
        out << a;
        s.endGroup();
    }
    std::sort(out.begin(), out.end(), [](const Account &x, const Account &y) { return x.name.localeAwareCompare(y.name) < 0; });
    return out;
}

void save(Account *a)
{
    if (a->id.isEmpty()) {
        a->id = QUuid::createUuid().toString(QUuid::Id128).left(12);
    }
    QSettings s;
    s.beginGroup("dav/accounts/" + a->id);
    s.setValue("name", a->name);
    s.setValue("url", a->url);
    s.setValue("user", a->user);
    s.setValue("remember", a->remember);
    if (a->remember) {
        s.setValue("password", a->password.toUtf8().toBase64()); // (kept as other mail and calendar programs do)
    } else {
        s.remove("password");
    }
    s.setValue("private", a->privateToo);
    s.setValue("events", a->events);
    s.setValue("todos", a->todos);
    s.setValue("contacts", a->contacts);
    s.setValue("lastSync", a->lastSync);
    s.setValue("lastResult", a->lastResult);
}

void remove(const QString &id)
{
    QSettings().remove("dav/accounts/" + id);
}

QString Result::summary() const
{
    return QObject::tr("%1 sent, %2 received, %3 deleted here, %4 deleted there, %5 kept twice")
        .arg(up)
        .arg(down)
        .arg(deletedHere)
        .arg(deletedThere)
        .arg(conflicts);
}

bool discover(const QString &urlText, const QString &user, const QString &password, QList<Collection> *out,
              QString *why)
{
    out->clear();
    QUrl url = QUrl::fromUserInput(urlText.trimmed());
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http")) {
        *why = QObject::tr("That is not a web address.");
        return false;
    }
    Http h(user, password);
    QSet<QString> principals, homes, seen;
    auto look = [&](const QUrl &u, int depth) {
        Reply r = propfind(h, u, depth, kFindProps);
        if (r.status != 207) {
            return r;
        }
        for (const Resource &res : parseNs(r.body, r.url)) {
            QString p = res.has("current-user-principal") ? childHref(res.props.value("current-user-principal"), r.url) : QString();
            if (!p.isEmpty()) {
                principals << p;
            }
            for (const char *home : {"calendar-home-set", "addressbook-home-set"}) {
                QString hh = res.has(home) ? childHref(res.props.value(home), r.url) : QString();
                if (!hh.isEmpty()) {
                    homes << withSlash(hh);
                }
            }
            if (res.has("resourcetype")) {
                QDomElement t = res.props.value("resourcetype");
                Collection c;
                c.href = withSlash(res.href);
                c.calendar = hasChild(t, "calendar");
                c.addressBook = hasChild(t, "addressbook");
                if ((c.calendar || c.addressBook) && !seen.contains(c.href)) {
                    seen << c.href;
                    c.name = res.text("displayname").trimmed();
                    if (c.name.isEmpty()) {
                        c.name = QUrl(c.href).path().section('/', -2, -2);
                    }
                    c.components = components(res.props.value("supported-calendar-component-set"));
                    *out << c;
                }
            }
        }
        return r;
    };
    Reply first = look(url, 0);
    if (first.status == 401) {
        *why = statusText(first);
        return false;
    }
    if (principals.isEmpty() && homes.isEmpty() && out->isEmpty()) {
        for (const char *wk : {"/.well-known/caldav", "/.well-known/carddav"}) {
            QUrl w = url;
            w.setPath(wk);
            look(w, 0);
        }
    }
    for (const QString &p : QStringList(principals.begin(), principals.end())) {
        look(QUrl(p), 0);
    }
    for (const QString &hh : QStringList(homes.begin(), homes.end())) {
        look(QUrl(hh), 1);
    }
    if (out->isEmpty()) {
        *why = first.status == 207 || first.status == 0 ? (first.status == 0 ? first.error : QObject::tr("No calendars or address books were found there."))
                                                         : QObject::tr("No calendars or address books were found there (%1).").arg(statusText(first));
        return false;
    }
    return true;
}

Result sync(const Account &a, const QString &password, const QString &root, const QString &stateDir, const Step &step)
{
    Result res;
    Http h(a.user, a.password.isEmpty() ? password : a.password);
    const QString folderKey =
        QString::fromLatin1(QCryptographicHash::hash(QDir(root).canonicalPath().toUtf8(), QCryptographicHash::Sha1).toHex().left(12));
    auto state = [&](const char *kind) { return stateDir + "/dav/" + a.id + "-" + folderKey + "-" + kind + ".tsv"; };
    if (!a.events.isEmpty()) {
        syncCollection(h, a, KEvent, a.events, root, state("event"), &res, step);
    }
    if (!a.todos.isEmpty()) {
        syncCollection(h, a, KTodo, a.todos, root, state("todo"), &res, step);
    }
    if (!a.contacts.isEmpty()) {
        syncCollection(h, a, KContact, a.contacts, root, state("contact"), &res, step);
    }
    return res;
}

} // namespace dav
