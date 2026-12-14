// doubles.cpp — see doubles.h.
#include "doubles.h"

#include <QFile>
#include <QHash>
#include <QMap>
#include <QObject>
#include <QSaveFile>
#include <algorithm>
#include <vector>

#include "records.h"

namespace
{
const int kPhones[] = {ADDR_MOBILE, ADDR_WORK, ADDR_HOME, ADDR_OTHER};
const int kShared = 3; // a number or address of more contacts than this is an office's

QString field(int rec, int f)
{
    return QString::fromUtf8(addr_db_field(rec, f)).trimmed();
}

// Case, accents and the order of the words don't matter.
QString plain(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_D).toLower()) {
        if (c.isLetterOrNumber()) {
            out += c;
        } else if (!c.isMark()) {
            out += ' ';
        }
    }
    QStringList words = out.split(' ', Qt::SkipEmptyParts);
    words.sort();
    return words.join(' ');
}

// The digits that tell numbers apart, with or without the country's code.
QString digits(const QString &s)
{
    if (s.contains('@')) {
        return {};
    }
    QString out;
    for (const QChar c : s) {
        if (c.isDigit()) {
            out += QString::number(c.digitValue());
        }
    }
    return out.size() < 6 ? QString() : out.right(9);
}

bool sameWord(const QString &a, const QString &b)
{
    for (const QString &w : a.split(' ', Qt::SkipEmptyParts)) {
        if (w.size() > 1 && b.split(' ').contains(w)) {
            return true;
        }
    }
    return false;
}

struct Line {
    QByteArray raw, name, params, value;
};

// A card's lines with their folding, so that they can be moved as they are.
QList<Line> linesOf(const QByteArray &card)
{
    QList<Line> out;
    bool soft = false; // quoted-printable goes on after a '=' at the end
    for (const QByteArray &l : card.split('\n')) {
        const QByteArray line = l.endsWith('\r') ? l.chopped(1) : l;
        if (line.isEmpty()) {
            continue;
        }
        if (!out.isEmpty() && (soft || line[0] == ' ' || line[0] == '\t')) {
            out.last().raw += line + "\r\n";
            out.last().value += soft ? line : line.mid(1);
        } else {
            Line n;
            n.raw = line + "\r\n";
            bool quoted = false;
            int colon = -1;
            for (int i = 0; i < line.size() && colon < 0; i++) {
                quoted = line[i] == '"' ? !quoted : quoted;
                colon = line[i] == ':' && !quoted ? i : -1;
            }
            const QByteArray head = colon < 0 ? line : line.left(colon);
            n.value = colon < 0 ? QByteArray() : line.mid(colon + 1);
            const int semi = int(head.indexOf(';'));
            n.name = (semi < 0 ? head : head.left(semi)).toUpper();
            n.name = n.name.mid(n.name.lastIndexOf('.') + 1);
            n.params = semi < 0 ? QByteArray() : head.mid(semi + 1).toUpper();
            out << n;
        }
        soft = out.last().params.contains("QUOTED-PRINTABLE") && line.endsWith('=');
    }
    return out;
}

QString reach(const QByteArray &name, const QByteArray &value)
{
    const QString v = QString::fromUtf8(value).trimmed();
    return name == "TEL" && !digits(v).isEmpty() ? digits(v) : v.toLower();
}
} // namespace

QString pairKey(const QString &a, const QString &b)
{
    return a < b ? a + "|" + b : b + "|" + a;
}

QList<Double> doublesIn(const QSet<QString> &apart, bool privates)
{
    const int n = addr_db_count();
    enum { Name = 1, Phone = 2, Mail = 4 };
    QList<QString> names(n);
    QHash<QString, QList<int>> by[3];
    for (int i = 0; i < n; i++) {
        if (!privates && addr_db_private(i)) {
            continue;
        }
        names[i] = plain(field(i, ADDR_FIRST) + " " + field(i, ADDR_LAST));
        if (names[i].isEmpty()) {
            names[i] = plain(field(i, ADDR_COMPANY));
        }
        if (!names[i].isEmpty()) {
            by[0][names[i]] << i;
        }
        QSet<QString> seen;
        for (int f : kPhones) {
            const QString d = digits(field(i, f));
            if (!d.isEmpty() && !seen.contains(d)) {
                seen << d;
                by[1][d] << i;
            }
        }
        for (int f : {ADDR_EMAIL, ADDR_OTHER}) {
            const QString m = field(i, f).toLower();
            if (m.contains('@') && !seen.contains(m)) {
                seen << m;
                by[2][m] << i;
            }
        }
    }
    QMap<QPair<int, int>, int> pairs;
    for (int k = 0; k < 3; k++) {
        for (const QList<int> &who : std::as_const(by[k])) {
            for (int i = 0; i < who.size(); i++) {
                // (many with one name: each with its neighbour; after joining, the next)
                const int to = who.size() > kShared + 1 ? qMin(i + 2, int(who.size())) : int(who.size());
                for (int j = i + 1; j < to; j++) {
                    if (k > 0 && who.size() > kShared && !sameWord(names[who[i]], names[who[j]])) {
                        continue;
                    }
                    pairs[{who[i], who[j]}] |= 1 << k;
                }
            }
        }
    }
    QList<Double> out;
    for (auto it = pairs.cbegin(); it != pairs.cend(); ++it) {
        Double d;
        d.a = it.key().first;
        d.b = it.key().second;
        const int how = it.value();
        // (a family shares its last name and its phone: two first names are two people)
        const QString firstA = plain(field(d.a, ADDR_FIRST)), firstB = plain(field(d.b, ADDR_FIRST));
        const bool two = !firstA.isEmpty() && !firstB.isEmpty() && !sameWord(firstA, firstB);
        const bool alike = how & Name || names[d.a].isEmpty() || names[d.b].isEmpty() ||
                           (!two && sameWord(names[d.a], names[d.b]));
        if (how == Phone && !alike) {
            d.rank = 4; // a family's or an office's phone, as likely as not
        } else if (how & Name && how != Name) {
            d.rank = 0;
        } else {
            d.rank = how == Name ? 2 : alike ? 1 : 3;
        }
        QStringList same;
        if (how & Name) {
            same << QObject::tr("name");
        }
        if (how & Phone) {
            same << QObject::tr("phone number");
        }
        if (how & Mail) {
            same << QObject::tr("e-mail");
        }
        d.why = QObject::tr("Same %1").arg(same.join(QObject::tr(" and ")));
        // the one with more in it is kept
        const auto weight = [](int r) {
            int w = 0;
            for (int f = 0; f < ADDR_VERSION; f++) {
                w += f != ADDR_FN && !field(r, f).isEmpty() ? (f >= ADDR_EDIT_FIELDS ? 20 : 1) : 0;
            }
            return w;
        };
        if (weight(d.b) > weight(d.a)) {
            std::swap(d.a, d.b);
        }
        d.uidA = field(d.a, ADDR_UID);
        d.uidB = field(d.b, ADDR_UID);
        if (!apart.contains(pairKey(d.uidA, d.uidB))) {
            out << d;
        }
    }
    std::stable_sort(out.begin(), out.end(), [](const Double &x, const Double &y) { return x.rank < y.rank; });
    return out;
}

QStringList joinedFields(int a, int b)
{
    QStringList out, more; // `more`: what found no field
    for (int f = 0; f < ADDR_EDIT_FIELDS; f++) {
        out << field(a, f);
    }
    const bool noStreet = out[ADDR_STREET].isEmpty() && out[ADDR_CITY].isEmpty() && out[ADDR_ZIP].isEmpty();
    const auto reachable = [&](const QString &v) {
        for (int f : {ADDR_MOBILE, ADDR_WORK, ADDR_HOME, ADDR_OTHER, ADDR_EMAIL}) {
            if (out[f].compare(v, Qt::CaseInsensitive) == 0 || (!digits(v).isEmpty() && digits(out[f]) == digits(v))) {
                return true;
            }
        }
        return false;
    };
    QStringList where;
    for (int f = 0; f < ADDR_EDIT_FIELDS; f++) {
        const QString v = field(b, f);
        if (v.isEmpty() || v == out[f]) {
            continue;
        }
        switch (f) {
        case ADDR_WORK:
        case ADDR_HOME:
        case ADDR_MOBILE:
        case ADDR_EMAIL:
        case ADDR_OTHER:
            if (reachable(v)) {
                break;
            }
            if (out[f].isEmpty()) {
                out[f] = v;
            } else if (out[ADDR_OTHER].isEmpty() && field(b, ADDR_OTHER).isEmpty()) {
                out[ADDR_OTHER] = v;
            } else {
                more << v;
            }
            break;
        case ADDR_STREET:
        case ADDR_CITY:
        case ADDR_STATE:
        case ADDR_ZIP:
        case ADDR_COUNTRY:
            if (noStreet) {
                out[f] = v; // a whole address, never half of each
            } else {
                where << v;
            }
            break;
        case ADDR_NOTE:
            if (!out[f].contains(v)) {
                out[f] = out[f].isEmpty() ? v : v.contains(out[f]) ? v : out[f] + "\n" + v;
            }
            break;
        case ADDR_BDAY:
            if (out[f].isEmpty() || (out[f].startsWith("--") && v.endsWith(out[f].mid(2)))) {
                out[f] = v; // (the one that knows the year)
            } else if (!v.startsWith("--") || !out[f].endsWith(v.mid(2))) {
                more << QObject::tr("birthday %1").arg(v);
            }
            break;
        default: // names, company, title
            if (out[f].isEmpty()) {
                out[f] = v;
            } else if (plain(out[f]) != plain(v) && !plain(field(a, ADDR_FIRST) + " " + field(a, ADDR_LAST)).contains(plain(v))) {
                more << v;
            }
        }
    }
    // the address: only if it isn't the same one
    if (!where.isEmpty()) {
        const QString full = field(b, ADDR_STREET) + field(b, ADDR_CITY);
        if (plain(full) != plain(field(a, ADDR_STREET) + field(a, ADDR_CITY)) || full.isEmpty()) {
            where.clear(); // all of it, also what the two have in common
            for (int f : {ADDR_STREET, ADDR_CITY, ADDR_STATE, ADDR_ZIP, ADDR_COUNTRY}) {
                if (!field(b, f).isEmpty()) {
                    where << field(b, f);
                }
            }
            more << where.join(", ");
        } else {
            for (int f : {ADDR_STATE, ADDR_ZIP, ADDR_COUNTRY}) {
                const QString v = field(b, f);
                if (out[f].isEmpty()) {
                    out[f] = v;
                } else if (!v.isEmpty() && plain(v) != plain(out[f])) {
                    more << v;
                }
            }
        }
    }
    // what the card shows nowhere, and can't be moved as a line (parts of the name)
    for (int f : {ADDR_MIDDLE, ADDR_PREFIX, ADDR_SUFFIX, ADDR_POBOX, ADDR_EXT}) {
        const QString v = field(b, f);
        if (!v.isEmpty() && v != field(a, f)) {
            more << v;
        }
    }
    for (const QString &m : more) {
        if (!out[ADDR_NOTE].contains(m)) {
            out[ADDR_NOTE] += (out[ADDR_NOTE].isEmpty() ? "" : "\n") + m;
        }
    }
    return out;
}

QByteArray linesToMove(const QByteArray &into, const QByteArray &from, const QStringList &shown)
{
    static const QList<QByteArray> once = {"BEGIN", "END", "VERSION", "UID", "REV", "PRODID", "N", "FN", "ORG",
                                           "TITLE", "CLASS", "BDAY", "NOTE", "X-ABUID", "SORT-STRING"};
    QSet<QByteArray> have;
    QSet<QString> reached;
    for (const QString &s : shown) {
        reached << s.trimmed().toLower() << digits(s);
    }
    for (const Line &l : linesOf(into)) {
        have << l.name + ":" + (l.name == "TEL" || l.name == "EMAIL" ? reach(l.name, l.value).toUtf8() : l.value);
    }
    const bool photo = into.toUpper().contains("\nPHOTO");
    QByteArray out;
    bool address = false;
    for (const Line &l : linesOf(from)) {
        if (once.contains(l.name)) {
            continue;
        }
        const bool tel = l.name == "TEL" || l.name == "EMAIL";
        const QString who = tel ? reach(l.name, l.value) : QString();
        if (tel && (who.isEmpty() || reached.contains(who))) {
            continue;
        }
        if (l.name == "ADR" && !address) {
            address = true; // the one the fields show
            continue;
        }
        if (l.name == "PHOTO" && photo) {
            continue; // one face is enough
        }
        if (have.contains(l.name + ":" + (tel ? who.toUtf8() : l.value))) {
            continue;
        }
        // "item1.TEL" and its "item1.X-ABLabel": not into the other card's item1
        const int dot = int(l.raw.indexOf('.')), end = int(l.raw.indexOf(l.raw.contains(';') ? ';' : ':'));
        out += dot > 0 && dot < end && l.raw.left(dot).toUpper() + "." + l.name == l.raw.left(dot + 1 + l.name.size()).toUpper()
                   ? "j" + l.raw
                   : l.raw;
    }
    return out;
}

static QByteArray exported(int rec)
{
    return rec::exportWith([rec](char *b, int cap) { return addr_db_export(rec, b, cap); });
}

// Puts lines into the card with this ID, before its END. False if it isn't there.
static bool addLines(const QString &uid, const QByteArray &lines)
{
    QFile f(Card::instance().root() + "/PDA/contacts.vcf");
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    QByteArray all = f.readAll();
    f.close();
    const qsizetype at = all.indexOf("\nUID:" + uid.toUtf8() + "\r");
    const qsizetype lf = at >= 0 ? at : all.indexOf("\nUID:" + uid.toUtf8() + "\n");
    const qsizetype end = lf < 0 ? -1 : all.indexOf("\nEND:VCARD", lf);
    if (end < 0) {
        return false;
    }
    all.insert(end + 1, lines);
    QSaveFile out(f.fileName());
    return out.open(QIODevice::WriteOnly) && out.write(all) == all.size() && out.commit();
}

bool joinContacts(const Double &d, const QStringList &fields, QString *why)
{
    Card &c = Card::instance();
    if (c.use(Card::Address) < 0 || !addr_db_writable() || d.a >= addr_db_count() || d.b >= addr_db_count() ||
        field(d.a, ADDR_UID) != d.uidA || field(d.b, ADDR_UID) != d.uidB) {
        *why = QObject::tr("The contacts have changed. Look for doubles again.");
        return false;
    }
    if ((addr_db_get(d.a)->flags | addr_db_get(d.b)->flags) & ADDR_F_LOCKED) {
        *why = QObject::tr("One of them has a text that is too long to edit here.");
        return false;
    }
    QStringList shown = fields;
    for (int f : {ADDR_MOBILE, ADDR_WORK, ADDR_HOME, ADDR_OTHER, ADDR_EMAIL}) {
        shown << field(d.b, f); // left out on purpose, or in the note
    }
    const QByteArray move = linesToMove(exported(d.a), exported(d.b), shown);
    QList<QByteArray> utf8;
    std::vector<const char *> ptrs;
    for (const QString &v : fields) {
        utf8 << v.trimmed().toUtf8();
    }
    for (const QByteArray &b : utf8) {
        ptrs.push_back(b.constData());
    }
    const bool priv = addr_db_private(d.a) || addr_db_private(d.b);
    if (!addr_db_set(d.a, ptrs.data())) {
        c.use(Card::Address, true);
        *why = QObject::tr("Not enough memory for this change.");
        return false;
    }
    addr_db_set_private(d.a, priv);
    addr_db_remove(d.b);
    const int rc = addr_db_save();
    if (rc < 0) {
        c.use(Card::Address, true);
        *why = QObject::tr("Saving PDA/contacts.vcf failed (%1).").arg(rc);
        return false;
    }
    if (!move.isEmpty()) {
        c.useFolder({}); // the list keeps its file open, and Windows won't replace an open one
        const bool moved = addLines(d.uidA, move);
        c.use(Card::Address, true);
        if (!moved) {
            *why = QObject::tr("They are joined, but a photo or other lines the Almanac doesn't show could not be moved. "
                               "Edit ▸ Undo brings both contacts back.");
            return false;
        }
    }
    return true;
}
