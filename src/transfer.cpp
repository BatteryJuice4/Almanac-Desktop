#include "transfer.h"

#include <QDateTime>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <algorithm>
#include <QTimeZone>

#include "records.h"

using namespace rec;

namespace transfer
{
namespace
{

// ---- Reading vCard / iCalendar text ------------------------------------------------------

struct Prop {
    QByteArray name;   // upper case, without a group prefix ("item1.")
    QByteArray params; // after the name, without the leading ';'
    QByteArray value;  // raw (still escaped)
};

// Lines with folding undone and line ends removed.
QList<QByteArray> unfold(const QByteArray &text)
{
    QList<QByteArray> out;
    for (QByteArray line : text.split('\n')) {
        if (line.endsWith('\r')) {
            line.chop(1);
        }
        if ((line.startsWith(' ') || line.startsWith('\t')) && !out.isEmpty()) {
            out.last() += line.mid(1);
        } else if (!line.isEmpty()) {
            out << line;
        }
    }
    return out;
}

Prop prop(const QByteArray &line)
{
    Prop p;
    int colon = -1;
    bool quoted = false;
    for (int i = 0; i < line.size(); i++) {
        if (line[i] == '"') {
            quoted = !quoted;
        } else if (line[i] == ':' && !quoted) {
            colon = i;
            break;
        }
    }
    QByteArray head = colon < 0 ? line : line.left(colon);
    p.value = colon < 0 ? QByteArray() : line.mid(colon + 1);
    int semi = head.indexOf(';');
    p.name = (semi < 0 ? head : head.left(semi)).toUpper();
    p.params = semi < 0 ? QByteArray() : head.mid(semi + 1);
    int dot = p.name.lastIndexOf('.');
    if (dot >= 0) {
        p.name = p.name.mid(dot + 1);
    }
    return p;
}

QString unescape(const QByteArray &v)
{
    QByteArray out;
    for (int i = 0; i < v.size(); i++) {
        if (v[i] == '\\' && i + 1 < v.size()) {
            char c = v[++i];
            out += (c == 'n' || c == 'N') ? '\n' : c;
        } else {
            out += v[i];
        }
    }
    return QString::fromUtf8(out);
}

QByteArray escape(const QString &s)
{
    QByteArray v = s.toUtf8();
    QByteArray out;
    for (char c : v) {
        if (c == '\\' || c == ';' || c == ',') {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else if (c != '\r') {
            out += c;
        }
    }
    return out;
}

// Splits text into its BEGIN:what ... END:what blocks at any depth below the top.
QList<QByteArray> blocks(const QByteArray &text, const QByteArray &what)
{
    QList<QByteArray> out;
    QByteArray cur;
    int depth = 0;
    for (QByteArray line : text.split('\n')) {
        QByteArray t = line.trimmed().toUpper();
        if (depth == 0 && t == "BEGIN:" + what) {
            depth = 1;
            cur.clear();
        } else if (depth > 0 && t.startsWith("BEGIN:")) {
            depth++;
        } else if (depth > 0 && t.startsWith("END:")) {
            depth--;
        }
        if (depth > 0 || (t == "END:" + what && !cur.isEmpty())) {
            if (!line.endsWith('\r')) {
                line += '\r';
            }
            cur += line + '\n';
            if (depth == 0) {
                out << cur;
                cur.clear();
            }
        }
    }
    return out;
}

QByteArray firstValue(const QList<QByteArray> &lines, const QByteArray &name)
{
    for (const QByteArray &l : lines) {
        Prop p = prop(l);
        if (p.name == name) {
            return p.value;
        }
    }
    return {};
}

bool isPrivate(const QList<QByteArray> &lines)
{
    QByteArray c = firstValue(lines, "CLASS").trimmed().toUpper();
    return c == "PRIVATE" || c == "CONFIDENTIAL";
}

// What a record says, without the stamps programs change on every export.
QByteArray signature(const QByteArray &text, const QList<QByteArray> &skip)
{
    QList<QByteArray> keep;
    for (const QByteArray &l : unfold(text)) {
        if (!skip.contains(prop(l).name)) {
            keep << l.trimmed();
        }
    }
    return keep.join('\n');
}

QByteArray withUid(const QByteArray &card, const QByteArray &uid)
{
    int nl = card.indexOf('\n');
    return card.left(nl + 1) + "UID:" + uid + "\r\n" + card.mid(nl + 1);
}

QByteArray newUid()
{
    char id[RECID_MAX];
    recid_new(id, sizeof(id));
    return id;
}

QByteArray stampNow()
{
    return QDateTime::currentDateTimeUtc().toString("yyyyMMdd'T'HHmmss'Z'").toUtf8();
}

QByteArray readFile(const QString &path, QString *why)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        *why = QObject::tr("%1 could not be read.").arg(path);
        return {};
    }
    QByteArray d = f.readAll();
    if (d.startsWith("\xEF\xBB\xBF")) {
        d.remove(0, 3);
    } else if (d.startsWith("\xFF\xFE") || d.startsWith("\xFE\xFF")) { /* Outlook's "Unicode" */
        QStringDecoder dec(d.startsWith("\xFF\xFE") ? QStringDecoder::Utf16LE : QStringDecoder::Utf16BE);
        d = QString(dec.decode(d.mid(2))).toUtf8();
    } else {
        QStringDecoder utf8(QStringDecoder::Utf8);
        QString s = utf8.decode(d);
        if (utf8.hasError()) { /* old Windows exports: Latin-1 / Windows-1252 */
            d = QString::fromLatin1(d).toUtf8();
        }
    }
    return d;
}

// ---- Adding records to the PC folder ---------------------------------------------------

struct Incoming {
    QString key;      // UID, or a match key for records without one
    bool hasUid = true;
    QByteArray text;  // in the device's format
    QByteArray sig;   // to tell "unchanged"
};

// Puts records into the folder: new ones added, matched ones replaced if they differ.
void apply(Kind k, const QString &root, const QList<Incoming> &in, const Recs &have,
           const std::function<QString(const Rec &)> &keyOf,
           const std::function<QByteArray(const Rec &)> &sigOf, ImportResult *res)
{
    QMap<QString, QString> byKey; // match key -> ID, for records without a UID
    for (auto it = have.begin(); it != have.end(); ++it) {
        QString key = keyOf(*it);
        if (!key.isEmpty() && !byKey.contains(key)) {
            byKey.insert(key, it.key());
        }
    }
    Ops ops;
    QSet<QString> done;
    for (const Incoming &r : in) {
        QString id = r.hasUid ? r.key : byKey.value(r.key);
        QByteArray text = r.text;
        if (!id.isEmpty() && have.contains(id)) {
            if (done.contains(id)) {
                continue; /* twice in the file: the first one counts */
            }
            done.insert(id);
            if (sigOf(have[id]) == r.sig) {
                res->unchanged++;
                continue;
            }
            if (!r.hasUid && k == KContact) {
                text = withUid(text, id.toUtf8()); /* keeps its place in sync */
            }
            ops.remove << id;
            res->updated++;
        } else {
            if (!id.isEmpty()) {
                if (done.contains(id)) {
                    continue;
                }
                done.insert(id);
            }
            res->added++;
        }
        ops.add << qMakePair(id, text);
    }
    QString why;
    if (!Side(root).apply(k, ops, &why)) {
        res->errors << why;
        res->added = res->updated = 0;
    }
    Card::instance().useFolder({});
}

Recs listOf(Kind k, const QString &root, ImportResult *res)
{
    Recs r;
    QString why;
    if (!Side(root).list(k, true, &r, &why)) {
        res->errors << why;
    }
    Card::instance().useFolder({});
    return r;
}

// ---- Contacts --------------------------------------------------------------------------

// A contact's fields as the device reads them.
struct Fields {
    QStringList f;     // ADDR_FIELDS
    bool hadUid = true;
    bool priv = false;
    // Name | each e-mail or phone (or just the name if it has neither): two contacts
    // with the same name that share an e-mail or a phone number are the same person.
    QStringList keys() const
    {
        QString name = (f[ADDR_FIRST] + " " + f[ADDR_LAST]).simplified().toLower();
        if (name.isEmpty()) {
            name = f[ADDR_FN].simplified().toLower();
        }
        if (name.isEmpty()) {
            name = f[ADDR_COMPANY].simplified().toLower();
        }
        QStringList reach;
        if (!f[ADDR_EMAIL].trimmed().isEmpty()) {
            reach << f[ADDR_EMAIL].trimmed().toLower();
        }
        for (int t : {ADDR_MOBILE, ADDR_WORK, ADDR_HOME, ADDR_OTHER}) {
            QString digits = QString(f[t]).remove(QRegularExpression("[^0-9+]"));
            if (!digits.isEmpty()) {
                reach << digits;
            }
        }
        if (name.isEmpty() && reach.isEmpty()) {
            return {};
        }
        if (reach.isEmpty()) {
            reach << QString();
        }
        QStringList out;
        for (const QString &r : reach) {
            out << name + "|" + r;
        }
        return out;
    }
};

// Reads the contacts file in `root` with the device's code.
QList<Fields> readFields(const QString &root, bool *ok)
{
    QList<Fields> out;
    Card &c = Card::instance();
    c.useFolder(root);
    *ok = c.use(Card::Address) >= 0 && addr_db_writable();
    for (int i = 0; *ok && i < addr_db_count(); i++) {
        Fields x;
        for (int k = 0; k < ADDR_FIELDS; k++) {
            x.f << QString::fromUtf8(addr_db_field(i, k));
        }
        x.hadUid = !(addr_db_get(i)->flags & ADDR_F_NEWUID);
        x.priv = addr_db_private(i);
        out << x;
    }
    return out;
}

const QList<QByteArray> kContactStamps = {"UID", "REV", "PRODID", "X-ABUID"};

// A contact with the same UID is replaced if it differs. One matched by name and e-mail
// or phone (files without UIDs: Google's vCards, CSV) gets the file's non-empty fields
// filled in, through the device's own editing code, so lines the file lacks (a photo, a
// second address) are kept.
void importContacts(const QString &root, const QList<QByteArray> &cards, ImportResult *res)
{
    if (cards.isEmpty()) {
        return;
    }
    // The file's cards, read as the device reads them (from a scratch folder).
    QTemporaryDir scratch;
    QDir().mkpath(scratch.path() + "/PDA");
    {
        QFile f(scratch.path() + "/PDA/contacts.vcf");
        if (!f.open(QIODevice::WriteOnly)) {
            res->errors << QObject::tr("Could not read the contacts (no scratch folder).");
            return;
        }
        for (const QByteArray &c : cards) {
            f.write(c.endsWith('\n') ? c : c + "\r\n");
        }
    }
    bool ok;
    QList<Fields> in = readFields(scratch.path(), &ok);
    Card::instance().useFolder({});
    if (!ok || in.size() != cards.size()) {
        res->errors << QObject::tr("The contacts in the file could not all be read.");
        return;
    }
    Recs have = listOf(KContact, root, res); /* (gives old cards their UIDs first) */
    if (!res->ok()) {
        return;
    }
    QList<Fields> mine = readFields(root, &ok);
    if (!ok) {
        res->errors << QObject::tr("Address: the contacts file in %1 could not be read completely; "
                                   "it was left as it is.")
                           .arg(root);
        Card::instance().useFolder({});
        return;
    }
    QMap<QString, int> byUid, byKey;
    for (int i = 0; i < mine.size(); i++) {
        byUid.insert(mine[i].f[ADDR_UID], i);
        for (const QString &k : mine[i].keys()) {
            if (!byKey.contains(k)) {
                byKey.insert(k, i);
            }
        }
    }
    QList<int> replace;        // my records to remove (replaced by the file's card)
    QList<QByteArray> adds;    // cards to append
    QSet<int> touched;
    bool edited = false;
    for (int j = 0; j < in.size(); j++) {
        const Fields &x = in[j];
        int i = -1;
        bool sameUid = x.hadUid && byUid.contains(x.f[ADDR_UID]);
        if (sameUid) {
            i = byUid[x.f[ADDR_UID]];
        } else if (!x.keys().isEmpty()) {
            for (const QString &k : x.keys()) {
                if (i < 0) {
                    i = byKey.value(k, -1);
                }
            }
        } else {
            res->notes << QObject::tr("A contact with no name, e-mail or phone was skipped.");
            continue;
        }
        if (i < 0) {
            adds << cards[j];
            res->added++;
            continue;
        }
        if (touched.contains(i)) {
            continue; /* twice in the file: the first one counts */
        }
        touched.insert(i);
        if (sameUid) {
            if (signature(have.value(x.f[ADDR_UID]).text, kContactStamps) == signature(cards[j], kContactStamps)) {
                res->unchanged++;
            } else {
                replace << i;
                adds << cards[j];
                res->updated++;
            }
            continue;
        }
        QStringList merged = mine[i].f.mid(0, ADDR_EDIT_FIELDS);
        for (int k = 0; k < ADDR_EDIT_FIELDS; k++) {
            if (!x.f[k].trimmed().isEmpty()) {
                merged[k] = x.f[k];
            }
        }
        if (merged == mine[i].f.mid(0, ADDR_EDIT_FIELDS)) {
            res->unchanged++;
            continue;
        }
        QList<QByteArray> utf8;
        std::vector<const char *> ptrs;
        for (const QString &v : merged) {
            utf8 << v.toUtf8();
        }
        for (const QByteArray &b : utf8) {
            ptrs.push_back(b.constData());
        }
        if (!addr_db_set(i, ptrs.data())) {
            res->errors << QObject::tr("Address: out of memory while updating contacts.");
            break;
        }
        edited = true;
        res->updated++;
    }
    std::sort(replace.begin(), replace.end(), std::greater<int>());
    for (int i : replace) {
        addr_db_remove(i);
    }
    if (res->ok() && (edited || !replace.isEmpty()) && addr_db_save() < 0) {
        res->errors << QObject::tr("Address: could not save %1.").arg(root);
    }
    Card::instance().useFolder(root); /* unloaded: the cards are appended to the file */
    for (const QByteArray &c : adds) {
        if (res->ok() && addr_db_import(c.constData(), (int)c.size()) < 0) {
            res->errors << QObject::tr("Address: could not add a contact to %1.").arg(root);
        }
    }
    if (!res->ok()) {
        res->added = res->updated = 0;
    }
    Card::instance().useFolder({});
}

// A CSV file as rows of fields (RFC 4180; the separator is found from the header).
QList<QStringList> parseCsv(const QString &text)
{
    QList<QStringList> rows;
    int nl = text.indexOf('\n');
    QString head = text.left(nl < 0 ? text.size() : nl);
    QChar sep = head.count(';') > head.count(',') ? ';' : head.count('\t') > head.count(',') ? '\t' : ',';
    QStringList row;
    QString field;
    bool quoted = false, any = false;
    for (int i = 0; i < text.size(); i++) {
        QChar c = text[i];
        if (quoted) {
            if (c == '"' && i + 1 < text.size() && text[i + 1] == '"') {
                field += '"';
                i++;
            } else if (c == '"') {
                quoted = false;
            } else {
                field += c;
            }
        } else if (c == '"') {
            quoted = true;
            any = true;
        } else if (c == sep) {
            row << field;
            field.clear();
            any = true;
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
                i++;
            }
            if (any || !field.isEmpty()) {
                row << field;
                rows << row;
            }
            row.clear();
            field.clear();
            any = false;
        } else {
            field += c;
            any = true;
        }
    }
    if (any || !field.isEmpty()) {
        row << field;
        rows << row;
    }
    return rows;
}

QByteArray buildCard(const QMap<QString, QString> &f)
{
    auto v = [&](const char *k) { return f.value(k).trimmed(); };
    QString fn = v("fn");
    if (fn.isEmpty()) {
        fn = QStringList({v("prefix"), v("first"), v("middle"), v("last"), v("suffix")}).join(' ').simplified();
    }
    if (fn.isEmpty()) {
        fn = v("company");
    }
    if (fn.isEmpty()) {
        fn = v("email");
    }
    QByteArray c = "BEGIN:VCARD\r\nVERSION:3.0\r\n";
    c += "N:" + escape(v("last")) + ";" + escape(v("first")) + ";" + escape(v("middle")) + ";" +
         escape(v("prefix")) + ";" + escape(v("suffix")) + "\r\n";
    c += "FN:" + escape(fn) + "\r\n";
    auto line = [&](const QByteArray &name, const char *key) {
        if (!v(key).isEmpty()) {
            c += name + ":" + escape(v(key)) + "\r\n";
        }
    };
    line("ORG", "company");
    line("TITLE", "job");
    line("TEL;TYPE=WORK", "work");
    line("TEL;TYPE=HOME", "home");
    line("TEL;TYPE=CELL", "mobile");
    line("TEL", "other");
    line("EMAIL;TYPE=INTERNET", "email");
    if (!(v("street") + v("city") + v("state") + v("zip") + v("country")).isEmpty()) {
        c += "ADR:;;" + escape(v("street")) + ";" + escape(v("city")) + ";" + escape(v("state")) + ";" +
             escape(v("zip")) + ";" + escape(v("country")) + "\r\n";
    }
    line("NOTE", "note");
    c += "END:VCARD\r\n";
    return c;
}

// Contacts from a Google, Outlook or Thunderbird CSV file, as vCards.
QList<QByteArray> csvContacts(const QString &text, ImportResult *res)
{
    QList<QStringList> rows = parseCsv(text);
    if (rows.size() < 2) {
        return {};
    }
    QMap<QString, int> col;
    for (int i = 0; i < rows[0].size(); i++) {
        col.insert(rows[0][i].trimmed().toLower(), i);
    }
    static const QList<QPair<const char *, QStringList>> fields = {
        {"first", {"first name", "given name"}},
        {"middle", {"middle name", "additional name"}},
        {"last", {"last name", "family name", "surname"}},
        {"prefix", {"name prefix", "title", "prefix"}},
        {"suffix", {"name suffix", "suffix"}},
        {"fn", {"display name", "name", "full name"}},
        {"company", {"company", "organization", "organization name", "organization 1 - name"}},
        {"job", {"job title", "organization title", "organization 1 - title"}},
        {"work", {"business phone", "work phone", "company main phone"}},
        {"home", {"home phone"}},
        {"mobile", {"mobile phone", "mobile number", "cell phone"}},
        {"other", {"other phone", "primary phone", "pager number", "pager", "fax number"}},
        {"email", {"e-mail address", "primary email", "email address", "e-mail 1 - value", "email",
                   "e-mail"}},
        {"note", {"notes", "note"}},
    };
    // Addresses come in groups (home, business, ...): the first group with something.
    static const QList<QStringList> addrGroups = {
        {"home street", "home city", "home state", "home postal code", "home country/region"},
        {"home address", "home city", "home state", "home zipcode", "home country"},
        {"business street", "business city", "business state", "business postal code",
         "business country/region"},
        {"work address", "work city", "work state", "work zipcode", "work country"},
        {"address 1 - street", "address 1 - city", "address 1 - region", "address 1 - postal code",
         "address 1 - country"},
    };
    static const char *addrKeys[] = {"street", "city", "state", "zip", "country"};
    QList<QByteArray> cards;
    int empty = 0;
    for (int r = 1; r < rows.size(); r++) {
        const QStringList &row = rows[r];
        auto cell = [&](const QString &h) {
            int i = col.value(h, -1);
            QString s = i >= 0 ? row.value(i) : QString();
            int multi = s.indexOf(" ::: "); /* Google: several values in one cell */
            return (multi >= 0 ? s.left(multi) : s).trimmed();
        };
        QMap<QString, QString> f;
        for (const auto &fd : fields) {
            for (const QString &h : fd.second) {
                if (!cell(h).isEmpty()) {
                    f[fd.first] = cell(h);
                    break;
                }
            }
        }
        // Google: "Phone 1 - Label" (or "- Type") and "Phone 1 - Value".
        for (int n = 1; n <= 6; n++) {
            QString value = cell(QString("phone %1 - value").arg(n));
            if (value.isEmpty()) {
                continue;
            }
            QString label = (cell(QString("phone %1 - label").arg(n)) + cell(QString("phone %1 - type").arg(n))).toLower();
            const char *k = label.contains("mobile") || label.contains("cell") ? "mobile"
                            : label.contains("work")                           ? "work"
                            : label.contains("home")                           ? "home"
                                                                               : "other";
            if (f.value(k).isEmpty()) {
                f[k] = value;
            }
        }
        for (const QStringList &g : addrGroups) {
            if (!cell(g[0]).isEmpty() || !cell(g[1]).isEmpty()) {
                for (int i = 0; i < 5; i++) {
                    f[addrKeys[i]] = cell(g[i]);
                }
                break;
            }
        }
        if ((f.value("first") + f.value("last") + f.value("fn") + f.value("company") + f.value("email") +
             f.value("mobile") + f.value("work") + f.value("home") + f.value("other"))
                .isEmpty()) {
            empty++;
            continue;
        }
        cards << buildCard(f);
    }
    if (empty) {
        res->notes << (empty == 1 ? QObject::tr("1 empty row skipped.") : QObject::tr("%1 empty rows skipped.").arg(empty));
    }
    return cards;
}

// ---- Events and to-dos -----------------------------------------------------------------

const QList<QByteArray> kEventStamps = {"DTSTAMP", "UID"};

QByteArray eventSig(const QByteArray &calendar)
{
    QByteArray s;
    for (const QByteArray &e : blocks(calendar, "VEVENT")) {
        s += signature(e, kEventStamps) + "\n--\n";
    }
    return s;
}

void importCalendar(const QString &root, const QByteArray &text, ImportResult *res)
{
    // Time zones by TZID; events grouped by UID (a series and its moved dates).
    QMap<QByteArray, QByteArray> zones;
    for (const QByteArray &z : blocks(text, "VTIMEZONE")) {
        zones.insert(firstValue(unfold(z), "TZID").trimmed(), z);
    }
    QList<QByteArray> order;
    QMap<QByteArray, QByteArray> series;
    int n = 0;
    for (const QByteArray &e : blocks(text, "VEVENT")) {
        QByteArray uid = firstValue(unfold(e), "UID").trimmed();
        QByteArray key = uid.isEmpty() ? "\x01" + QByteArray::number(n++) : uid;
        if (!series.contains(key)) {
            order << key;
        }
        series[key] += e;
    }
    QList<Incoming> events;
    for (const QByteArray &key : order) {
        QByteArray body = series[key], cal = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Almanac//Almanac Desktop//EN\r\n";
        for (auto z = zones.begin(); z != zones.end(); ++z) {
            if (!z.key().isEmpty() && body.contains("TZID=" + z.key())) {
                cal += z.value();
            }
        }
        cal += body + "END:VCALENDAR\r\n";
        Incoming r;
        r.hasUid = !key.startsWith('\x01');
        r.text = cal;
        r.sig = eventSig(cal);
        r.key = r.hasUid ? QString::fromUtf8(key) : QString::fromUtf8(r.sig.toBase64());
        events << r;
    }
    if (!events.isEmpty()) {
        Recs have = listOf(KEvent, root, res);
        if (!res->ok()) {
            return;
        }
        apply(KEvent, root, events, have, [](const Rec &r) { return QString::fromUtf8(eventSig(r.text).toBase64()); },
              [](const Rec &r) { return eventSig(r.text); }, res);
    }

    // Tasks (VTODO) become to-dos.
    QList<QByteArray> tasks = blocks(text, "VTODO");
    if (tasks.isEmpty()) {
        return;
    }
    Recs have = listOf(KTodo, root, res);
    if (!res->ok()) {
        return;
    }
    QMap<QString, QString> byText;
    for (auto it = have.begin(); it != have.end(); ++it) {
        byText.insert(it->title, it.key());
    }
    auto todoSig = [](todo_t t) {
        t.changed = 0;
        return exportWith([&t](char *b, int cap) { return todo_db_format(&t, b, cap); });
    };
    QList<Incoming> in;
    int cut = 0;
    for (const QByteArray &task : tasks) {
        todo_t t;
        bool cutText = false, longRule = false;
        if (!todoFromVtodo(task, &t, &cutText, &longRule)) {
            continue;
        }
        cut += cutText ? 1 : 0;
        if (longRule) {
            res->notes << QObject::tr("\"%1\" repeats by a rule too long for the device.")
                              .arg(QString::fromUtf8(t.text).left(40));
        }
        QList<QByteArray> lines = unfold(task);
        QByteArray uid = firstValue(lines, "UID").trimmed();
        Incoming r;
        r.hasUid = true;
        r.key = !uid.isEmpty() ? QString::fromUtf8(uid) : byText.value(QString::fromUtf8(t.text));
        if (r.key.isEmpty()) {
            r.key = QString::fromUtf8(newUid());
        }
        snprintf(t.id, sizeof(t.id), "%s", r.key.toUtf8().constData());
        r.sig = todoSig(t);
        r.text = r.sig;
        in << r;
    }
    if (cut) {
        res->notes << QObject::tr("To-dos cut to the device's %1 bytes: %2.").arg(TODO_TEXT_MAX - 1).arg(cut);
    }
    apply(KTodo, root, in, have, [](const Rec &) { return QString(); },
          [todoSig](const Rec &r) {
              todo_t t;
              return todo_db_parse(r.text.constData(), (int)r.text.size(), &t) ? todoSig(t) : r.text;
          },
          res);
}

// ---- Memos -----------------------------------------------------------------------------

void importMemo(const QString &root, QByteArray text, ImportResult *res)
{
    text.replace("\r\n", "\n");
    if (text.trimmed().isEmpty()) {
        res->notes << QObject::tr("An empty text file was skipped.");
        return;
    }
    if (!text.endsWith('\n')) {
        text += '\n';
    }
    Recs have = listOf(KMemo, root, res);
    long next = 0;
    for (auto it = have.begin(); it != have.end(); ++it) {
        if (it->text == text) {
            res->unchanged++;
            return;
        }
        next = qMax(next, it.key().section('.', 0, 0).toLong());
    }
    QString name = QString("%1.md").arg(next + 1, 4, 10, QChar('0'));
    Ops ops;
    ops.add << qMakePair(name, text);
    QString why;
    if (Side(root).apply(KMemo, ops, &why)) {
        res->added++;
    } else {
        res->errors << why;
    }
}

// ---- Export ----------------------------------------------------------------------------

bool writeOut(const QString &path, const QByteArray &data, QStringList *written, QStringList *errors)
{
    QSaveFile f(path);
    if (f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit()) {
        *written << path;
        return true;
    }
    *errors << QObject::tr("Could not write %1.").arg(path);
    return false;
}

QByteArray csvField(const QString &s)
{
    QString v = s;
    v.replace("\r\n", "\n");
    if (v.contains(',') || v.contains('"') || v.contains('\n')) {
        v = '"' + v.replace("\"", "\"\"") + '"';
    }
    return v.toUtf8();
}

const char kCalName[] = "Almanac Calendar.ics";
const char kVcfName[] = "Almanac Contacts.vcf";
const char kCsvName[] = "Almanac Contacts (Outlook).csv";
const char kTodoName[] = "Almanac To Do.ics";
const char kMemoName[] = "Almanac Memos";

} // namespace

QByteArray vtodoOf(const todo_t &t, const QByteArray &now)
{
    QByteArray cal = "BEGIN:VTODO\r\nUID:" + QByteArray(t.id) + "\r\nDTSTAMP:" + now + "\r\n";
    if (t.changed > 0) {
        cal += "LAST-MODIFIED:" +
               QDateTime::fromSecsSinceEpoch(t.changed, QTimeZone::utc()).toString("yyyyMMdd'T'HHmmss'Z'").toUtf8() +
               "\r\n";
    }
    cal += "SUMMARY:" + escape(QString::fromUtf8(t.text)) + "\r\n";
    cal += "PRIORITY:" + QByteArray::number(t.priority * 2 - 1) + "\r\n";
    if (t.due != TODO_NO_DUE) {
        cal += "DUE;VALUE=DATE:" + fromDays(t.due).toString("yyyyMMdd").toUtf8() + "\r\n";
        if (t.repeat[0]) {
            cal += "RRULE:" + QByteArray(t.repeat) + "\r\n";
        }
    }
    if (t.parent[0]) {
        cal += "RELATED-TO;RELTYPE=PARENT:" + QByteArray(t.parent) + "\r\n";
    }
    cal += t.done ? "STATUS:COMPLETED\r\n" : "STATUS:NEEDS-ACTION\r\n";
    if (t.priv) {
        cal += "CLASS:PRIVATE\r\n";
    }
    return cal + "END:VTODO\r\n";
}

bool todoFromVtodo(const QByteArray &task, todo_t *out, bool *cut, bool *longRule)
{
    QList<QByteArray> lines = unfold(task);
    todo_t &t = *out;
    memset(&t, 0, sizeof(t));
    QString summary = unescape(firstValue(lines, "SUMMARY")).simplified();
    if (summary.isEmpty()) {
        return false;
    }
    QByteArray s = summary.toUtf8();
    if (s.size() >= TODO_TEXT_MAX) {
        int at = TODO_TEXT_MAX - 1;
        while (at > 0 && (s[at] & 0xC0) == 0x80) {
            at--; /* not inside a UTF-8 character */
        }
        s.truncate(at);
        if (cut) {
            *cut = true;
        }
    }
    memcpy(t.text, s.constData(), (size_t)s.size());
    int prio = firstValue(lines, "PRIORITY").trimmed().toInt();
    t.priority = (uint8_t)(prio <= 0 ? 1 : qBound(1, (prio + 1) / 2, 5));
    QByteArray status = firstValue(lines, "STATUS").trimmed().toUpper();
    t.done = status == "COMPLETED" || !firstValue(lines, "COMPLETED").isEmpty();
    QByteArray due = firstValue(lines, "DUE").trimmed();
    QDate d = QDate::fromString(QString::fromUtf8(due.left(8)), "yyyyMMdd");
    t.due = d.isValid() ? toDays(d) : TODO_NO_DUE;
    t.priv = isPrivate(lines);
    const QByteArray rule = firstValue(lines, "RRULE").trimmed();
    if (!rule.isEmpty() && t.due != TODO_NO_DUE && !t.done) {
        if (rule.size() < int(sizeof(t.repeat))) {
            memcpy(t.repeat, rule.constData(), size_t(rule.size()));
        } else if (longRule) {
            *longRule = true;
        }
    }
    for (const QByteArray &l : lines) { // RELATED-TO (RELTYPE PARENT, the default): a sub-item
        if (l.toUpper().startsWith("RELATED-TO") && !l.toUpper().contains("RELTYPE=CHILD") &&
            !l.toUpper().contains("RELTYPE=SIBLING")) {
            QByteArray p = l.mid(l.indexOf(':') + 1).trimmed();
            if (p.size() < int(sizeof(t.parent))) {
                memcpy(t.parent, p.constData(), size_t(p.size()));
            }
            break;
        }
    }
    const QByteArray uid = firstValue(lines, "UID").trimmed();
    if (uid.size() < int(sizeof(t.id))) {
        memcpy(t.id, uid.constData(), size_t(uid.size()));
    }
    const QByteArray lm = firstValue(lines, "LAST-MODIFIED").trimmed();
    QDateTime when = QDateTime::fromString(QString::fromLatin1(lm), "yyyyMMdd'T'HHmmss'Z'");
    if (when.isValid()) {
        when.setTimeZone(QTimeZone::utc());
        t.changed = when.toSecsSinceEpoch();
    }
    return true;
}

QString importFilter()
{
    return QObject::tr("Calendars, contacts, tasks and text (*.ics *.vcf *.csv *.txt *.md);;"
                       "Calendar or tasks (*.ics);;Contacts (*.vcf *.csv);;Text (*.txt *.md);;"
                       "All files (*)");
}

ImportResult importFile(const QString &pcRoot, const QString &file)
{
    ImportResult res;
    QString why;
    QByteArray data = readFile(file, &why);
    if (!why.isEmpty()) {
        res.errors << why;
        return res;
    }
    QString ext = QFileInfo(file).suffix().toLower();
    QByteArray head = data.left(512).trimmed().toUpper();
    if (head.startsWith("BEGIN:VCALENDAR")) {
        importCalendar(pcRoot, data, &res);
    } else if (head.startsWith("BEGIN:VCARD")) {
        importContacts(pcRoot, blocks(data, "VCARD"), &res);
    } else if (ext == "csv") {
        QList<QByteArray> cards = csvContacts(QString::fromUtf8(data), &res);
        if (cards.isEmpty()) {
            res.errors << QObject::tr("%1 has no contacts that could be read (the first line must "
                                      "name the columns, as Google, Outlook and Thunderbird write "
                                      "them).")
                              .arg(QFileInfo(file).fileName());
        } else {
            importContacts(pcRoot, cards, &res);
        }
    } else if (ext == "txt" || ext == "md" || ext == "text") {
        importMemo(pcRoot, data, &res);
    } else {
        res.errors << QObject::tr("%1 is not a calendar, contacts or text file.").arg(QFileInfo(file).fileName());
    }
    Card::instance().useFolder({});
    return res;
}

QStringList exportNames(const ExportOptions &opt)
{
    QStringList n;
    if (opt.calendar) {
        n << kCalName;
    }
    if (opt.contactsVcf) {
        n << kVcfName;
    }
    if (opt.contactsCsv) {
        n << kCsvName;
    }
    if (opt.todos) {
        n << kTodoName;
    }
    if (opt.memos) {
        n << kMemoName;
    }
    return n;
}

QStringList exportTo(const QString &pcRoot, const QString &dir, const ExportOptions &opt, QStringList *errors)
{
    QStringList written;
    Side side(pcRoot, false); // (exports what is shown: encrypted records opened if unlocked)
    QString why;
    Card &card = Card::instance();
    QDir().mkpath(dir);

    if (opt.calendar) {
        Recs events;
        if (!side.list(KEvent, false, &events, &why)) {
            *errors << why;
        } else {
            QMap<QByteArray, QByteArray> zones;
            QByteArray body;
            for (const Rec &r : events) {
                QList<QByteArray> evs = blocks(r.text, "VEVENT");
                if (opt.skipPrivate && !evs.isEmpty() && isPrivate(unfold(evs[0]))) {
                    continue;
                }
                for (const QByteArray &z : blocks(r.text, "VTIMEZONE")) {
                    zones.insert(firstValue(unfold(z), "TZID").trimmed(), z);
                }
                for (const QByteArray &e : evs) {
                    body += e;
                }
            }
            QByteArray cal = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Almanac//Almanac Desktop//EN\r\n"
                             "CALSCALE:GREGORIAN\r\n";
            for (const QByteArray &z : zones) {
                cal += z;
            }
            writeOut(dir + "/" + kCalName, cal + body + "END:VCALENDAR\r\n", &written, errors);
        }
    }
    if (opt.contactsVcf) {
        Recs contacts;
        if (!side.list(KContact, false, &contacts, &why)) {
            *errors << why;
        } else {
            QByteArray out;
            for (const Rec &r : contacts) {
                if (opt.skipPrivate && isPrivate(unfold(r.text))) {
                    continue;
                }
                QByteArray t = r.text;
                if (!t.endsWith('\n')) {
                    t += "\r\n";
                }
                out += t;
            }
            writeOut(dir + "/" + kVcfName, out, &written, errors);
        }
    }
    if (opt.contactsCsv) {
        card.useFolder(pcRoot);
        if (card.use(Card::Address) < 0) {
            *errors << QObject::tr("The contacts could not be read.");
        } else {
            // Outlook's own column names (also read by Google and Outlook.com).
            static const QList<QPair<const char *, int>> cols = {
                {"Title", ADDR_PREFIX},        {"First Name", ADDR_FIRST},
                {"Middle Name", ADDR_MIDDLE},  {"Last Name", ADDR_LAST},
                {"Suffix", ADDR_SUFFIX},       {"Company", ADDR_COMPANY},
                {"Job Title", ADDR_TITLE},     {"Home Street", ADDR_STREET},
                {"Home City", ADDR_CITY},      {"Home State", ADDR_STATE},
                {"Home Postal Code", ADDR_ZIP}, {"Home Country/Region", ADDR_COUNTRY},
                {"Business Phone", ADDR_WORK}, {"Home Phone", ADDR_HOME},
                {"Mobile Phone", ADDR_MOBILE}, {"Other Phone", ADDR_OTHER},
                {"E-mail Address", ADDR_EMAIL}, {"Birthday", ADDR_BDAY},
                {"Notes", ADDR_NOTE},
            };
            QByteArray out = "\xEF\xBB\xBF"; /* UTF-8 mark: Excel and Outlook read accents right */
            QByteArrayList head;
            for (const auto &c : cols) {
                head << c.first;
            }
            out += head.join(',') + "\r\n";
            for (int i = 0; i < addr_db_count(); i++) {
                if (opt.skipPrivate && addr_db_private(i)) {
                    continue;
                }
                QByteArrayList row;
                for (const auto &c : cols) {
                    const char *v = addr_db_field(i, c.second);
                    int y, m, d;
                    if (c.second == ADDR_BDAY && (!bday_parse(v, &y, &m, &d) || !y)) {
                        v = ""; // these programs want a whole date
                    }
                    row << csvField(QString::fromUtf8(v));
                }
                out += row.join(',') + "\r\n";
            }
            writeOut(dir + "/" + kCsvName, out, &written, errors);
        }
    }
    if (opt.todos) {
        card.useFolder(pcRoot);
        if (card.use(Card::ToDo) < 0) {
            *errors << QObject::tr("The to-do list could not be read.");
        } else {
            QByteArray cal = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//Almanac//Almanac Desktop//EN\r\n";
            QByteArray now = stampNow();
            for (int i = 0; i < todo_db_count(); i++) {
                const todo_t *t = todo_db_get(i);
                if (opt.skipPrivate && t->priv) {
                    continue;
                }
                cal += vtodoOf(*t, now);
            }
            writeOut(dir + "/" + kTodoName, cal + "END:VCALENDAR\r\n", &written, errors);
        }
    }
    if (opt.memos) {
        Recs memos;
        if (!side.list(KMemo, false, &memos, &why)) {
            *errors << why;
        } else {
            QString mdir = dir + "/" + kMemoName;
            QDir(mdir).removeRecursively();
            QDir().mkpath(mdir);
            QSet<QString> used;
            for (const Rec &r : memos) {
                QByteArray text = r.text;
                bool priv = text.startsWith(MEMO_PRIVATE_MARK);
                if (priv) {
                    if (opt.skipPrivate) {
                        continue;
                    }
                    text = text.mid(text.indexOf('\n') + 1);
                }
                char title[MEMO_TITLE_MAX];
                QByteArray z = text;
                memo_title_of(z.constData(), title, sizeof(title));
                QString stem = QString::fromUtf8(title);
                stem.replace(QRegularExpression("[\\\\/:*?\"<>|\\x00-\\x1f]"), " ");
                stem = stem.simplified().left(60);
                if (stem.isEmpty() || stem.startsWith('.')) {
                    stem = QObject::tr("Memo");
                }
                QString name = stem;
                for (int k = 2; used.contains(name.toLower()); k++) {
                    name = QString("%1 (%2)").arg(stem).arg(k);
                }
                used.insert(name.toLower());
                QStringList scratch;
                writeOut(mdir + "/" + name + ".txt", text, &scratch, errors);
            }
            written << mdir;
        }
    }
    card.useFolder({});
    return written;
}

} // namespace transfer
