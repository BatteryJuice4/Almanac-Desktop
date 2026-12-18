// changes.cpp — see changes.h.
#include "changes.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QVBoxLayout>

extern "C" {
#include "os/zip.h"
}

#include "backup.h"
#include "history.h"
#include "tab.h"

using namespace rec;

namespace
{
const char *const kFiles[KCount] = {"memos", "contacts.vcf", "datebook.ics", "todo.json"};

QString u8(const char *s)
{
    return QString::fromUtf8(s);
}

// Into the scratch folder: the files records are in, and the ones the Almanac saves beside them
// (contacts.vcf.new, os/late.h).
void copyFiles(const QString &pda, const QString &to)
{
    for (const QFileInfo &f : QDir(pda).entryInfoList({"contacts.vcf*", "datebook.ics*", "todo.json"}, QDir::Files)) {
        QFile::copy(f.filePath(), to + "/" + f.fileName());
    }
    QDir().mkpath(to + "/memos");
    for (const QFileInfo &f : QDir(pda + "/memos").entryInfoList({"*.md"}, QDir::Files)) {
        QFile::copy(f.filePath(), to + "/memos/" + f.fileName());
    }
}

int writeTo(void *file, const uint8_t *data, int n) // inflate_write_fn
{
    return static_cast<QFile *>(file)->write(reinterpret_cast<const char *>(data), n) == n ? 0 : -1;
}

// A backup of the device's, read with its own code.
bool unpack(const QString &cardRoot, const QString &zip, const QString &to)
{
    Card::instance().useFolder(cardRoot);
    QByteArray dir(QFileInfo(zip).size() + 65557, Qt::Uninitialized);
    dir.resize(qMin(dir.size(), qsizetype(4 * 1024 * 1024)));
    zip_t z;
    const QByteArray path = "/sd/PDA/backup/" + QFileInfo(zip).fileName().toUtf8();
    if (zip_open(&z, path.constData(), reinterpret_cast<uint8_t *>(dir.data()), uint32_t(dir.size())) != ZIP_OK) {
        return false;
    }
    QDir().mkpath(to + "/memos");
    static const QRegularExpression wanted("^(contacts\\.vcf|datebook\\.ics|todo\\.json|memos/[^/\\\\:]+\\.md)$");
    auto *work = new inflate_t;
    bool ok = true;
    uint32_t pos = 0;
    zip_entry_t e;
    while (ok && zip_next(&z, &pos, &e)) {
        const QString name = QString::fromUtf8(e.name, e.name_n);
        if (!wanted.match(name).hasMatch()) {
            continue;
        }
        QFile f(to + "/" + name);
        ok = f.open(QIODevice::WriteOnly) && zip_extract(&z, &e, work, writeTo, &f) == ZIP_OK;
    }
    delete work;
    zip_close(&z);
    return ok;
}

// The text without what changes by saving it again: stamps, and (for records that had none) IDs.
QByteArray signOf(Kind k, const QByteArray &text)
{
    if (k == KMemo) {
        return text;
    }
    if (k == KTodo) {
        QJsonObject o = QJsonDocument::fromJson(text).object();
        for (const char *key : {"id", "changed"}) {
            o.remove(QLatin1String(key));
        }
        return o.isEmpty() ? text : QJsonDocument(o).toJson(QJsonDocument::Compact);
    }
    QList<QByteArray> lines;
    bool skip = false;
    for (QByteArray l : text.split('\n')) {
        if (l.endsWith('\r')) {
            l.chop(1);
        }
        if (!l.startsWith(' ') && !l.startsWith('\t')) {
            const QByteArray name = l.left(l.indexOf(l.contains(';') && l.indexOf(';') < l.indexOf(':') ? ';' : ':')).toUpper();
            skip = name == "UID" || name == "REV" || name == "DTSTAMP" || name == "LAST-MODIFIED" || name == "PRODID";
        }
        if (!skip && !l.isEmpty()) {
            lines << l;
        }
    }
    std::sort(lines.begin(), lines.end()); // (an edited card is written in another order)
    return lines.join('\n');
}

QString whenText(const dbk_event_t &e)
{
    const QLocale loc;
    const auto date = [&loc](int32_t d) {
        const QDate on = fromDays(d);
        return loc.toString(on, on.year() == QDate::currentDate().year() ? "ddd d MMM" : "ddd d MMM yyyy");
    };
    const QString day = date(e.day);
    if (e.start == DBK_UNTIMED) {
        return e.span > 1 ? day + QStringLiteral(" – ") + date(e.day + e.span - 1) : day;
    }
    const auto clock = [&](int m) { return loc.toString(QTime(0, 0).addSecs((m % 1440) * 60), QLocale::ShortFormat); };
    return day + " " + clock(e.start) + QStringLiteral("–") + clock(e.end);
}

// The records in `root`, which is the folder in use (Card::useFolder).
ChangeItems itemsOf(Kind k, const QString &root)
{
    ChangeItems out;
    const auto put = [&out, k](const QString &id, ChangeItem it) {
        it.sign = signOf(k, it.text);
        out.insert(id, it);
    };
    Card &c = Card::instance();
    const QString yes = QObject::tr("yes"), no = QObject::tr("no");
    if (k == KMemo && c.use(Card::Memos) >= 0) {
        for (int i = 0; i < memo_db_count(); i++) {
            QFile f(root + "/PDA/memos/" + u8(memo_db_name(i)));
            if (f.open(QIODevice::ReadOnly)) {
                ChangeItem it;
                it.text = f.readAll();
                it.title = u8(memo_db_title(i));
                it.priv = memo_db_private(i);
                put(u8(memo_db_name(i)), it);
            }
        }
    } else if (k == KContact && c.use(Card::Address) >= 0) {
        static const char *const names[ADDR_EDIT_FIELDS] = {
            QT_TRANSLATE_NOOP("QObject", "Last name"), QT_TRANSLATE_NOOP("QObject", "First name"),
            QT_TRANSLATE_NOOP("QObject", "Company"),   QT_TRANSLATE_NOOP("QObject", "Title"),
            QT_TRANSLATE_NOOP("QObject", "Work"),      QT_TRANSLATE_NOOP("QObject", "Home"),
            QT_TRANSLATE_NOOP("QObject", "Mobile"),    QT_TRANSLATE_NOOP("QObject", "E-mail"),
            QT_TRANSLATE_NOOP("QObject", "Other"),     QT_TRANSLATE_NOOP("QObject", "Address"),
            QT_TRANSLATE_NOOP("QObject", "City"),      QT_TRANSLATE_NOOP("QObject", "State"),
            QT_TRANSLATE_NOOP("QObject", "Zip code"),  QT_TRANSLATE_NOOP("QObject", "Country"),
            QT_TRANSLATE_NOOP("QObject", "Birthday"),  QT_TRANSLATE_NOOP("QObject", "Note"),
        };
        for (int i = 0; i < addr_db_count(); i++) {
            ChangeItem it;
            char name[160];
            addr_db_name(i, name, sizeof(name));
            it.title = u8(name);
            for (int f = 0; f < ADDR_EDIT_FIELDS; f++) {
                it.details << qMakePair(QObject::tr(names[f]), u8(addr_db_field(i, f)));
            }
            it.priv = addr_db_private(i);
            it.details << qMakePair(QObject::tr("Private"), it.priv ? yes : no);
            it.hasId = !(addr_db_get(i)->flags & ADDR_F_NEWUID);
            const QString id = u8(addr_db_field(i, ADDR_UID));
            it.text = exportWith([i](char *b, int cap) { return addr_db_export_kept(i, b, cap); });
            put(id, it);
        }
    } else if (k == KEvent && c.use(Card::DateBook) >= 0) {
        for (int i = 0; i < dbk_db_count(); i++) {
            if (dbk_db_get(i)->flags & DBK_F_MOVED) {
                continue; // told with its series
            }
            ChangeItem it;
            dbk_event_t e = *dbk_db_get(i);
            dbk_to_local(&e);
            char rule[160];
            dbk_rule_text(&e, rule, sizeof(rule));
            it.title = u8(dbk_db_text(i, DBK_T_SUMMARY));
            it.details << qMakePair(QObject::tr("Name"), it.title) << qMakePair(QObject::tr("When"), whenText(e))
                       << qMakePair(QObject::tr("Repeat"), u8(rule))
                       << qMakePair(QObject::tr("Alarm"),
                                    e.alarm == DBK_NO_ALARM ? QString() : QObject::tr("%1 minutes before").arg(e.alarm))
                       << qMakePair(QObject::tr("Note"), u8(dbk_db_text(i, DBK_T_NOTE)));
            it.priv = e.flags & DBK_F_PRIVATE;
            it.details << qMakePair(QObject::tr("Private"), it.priv ? yes : no);
            it.hasId = !(e.flags & DBK_F_NEWUID);
            const QString id = u8(dbk_db_text(i, DBK_T_UID));
            it.text = exportWith([i](char *b, int cap) { return dbk_db_export_kept(i, b, cap); });
            put(id, it);
        }
    } else if (k == KTodo && c.use(Card::ToDo) >= 0) {
        for (int i = 0; i < todo_db_count(); i++) {
            const todo_t *t = todo_db_get(i);
            ChangeItem it;
            char every[64] = "";
            if (t->repeat[0]) {
                todo_rep_text(t->repeat, every, sizeof(every));
            }
            it.title = u8(t->text);
            it.priv = t->priv;
            it.details << qMakePair(QObject::tr("Text"), it.title) << qMakePair(QObject::tr("Done"), t->done ? yes : no)
                       << qMakePair(QObject::tr("Priority"), QString::number(t->priority))
                       << qMakePair(QObject::tr("Due"), t->due == TODO_NO_DUE ? QString()
                                                                              : QLocale().toString(fromDays(t->due), "ddd d MMM yyyy"))
                       << qMakePair(QObject::tr("Repeat"), u8(every)) << qMakePair(QObject::tr("Private"), it.priv ? yes : no);
            it.text = exportWith([t](char *b, int cap) { return todo_db_format(t, b, cap); });
            put(u8(t->id), it);
        }
    }
    return out;
}

QString brief(const QString &s)
{
    const QString one = s.simplified();
    return one.size() > 60 ? one.left(58) + QStringLiteral("…") : one;
}

// "When: Thursday … → Friday …"
QString difference(Kind k, const ChangeItem &a, const ChangeItem &b)
{
    QStringList out;
    const QString none = QObject::tr("nothing");
    const auto tell = [&](const QString &name, const QString &x, const QString &y) {
        QString p = brief(x), q = brief(y);
        if (p == q) {
            out << QObject::tr("%1: changed").arg(name);
        } else {
            out << QObject::tr("%1: %2 → %3").arg(name, p.isEmpty() ? none : p, q.isEmpty() ? none : q);
        }
    };
    if (k == KMemo) {
        const QStringList x = QString::fromUtf8(a.text).split('\n'), y = QString::fromUtf8(b.text).split('\n');
        int i = 0;
        while (i < x.size() && i < y.size() && x[i] == y[i]) {
            i++;
        }
        tell(QObject::tr("Line %1").arg(i + 1), x.value(i), y.value(i));
    }
    for (int i = 0; i < a.details.size() && i < b.details.size(); i++) {
        if (a.details[i].second != b.details[i].second) {
            tell(a.details[i].first, a.details[i].second, b.details[i].second);
        }
    }
    return out.isEmpty() ? QObject::tr("Other details") : out.join('\n');
}

QString kindName(Kind k)
{
    return QObject::tr(kKindLabel[k]);
}

QString momentName(const Moment &m)
{
    return m.path.isEmpty() ? QObject::tr("now") : QLocale().toString(m.when, QLocale::ShortFormat);
}
} // namespace

bool Changes::load(Moment *m, const QString &cardRoot, Cache *cache)
{
    QTemporaryDir tmp;
    const QString pda = tmp.path() + "/PDA";
    if (!tmp.isValid() || !QDir().mkpath(pda)) {
        return false;
    }
    if (m->path.endsWith(".zip")) {
        if (!unpack(cardRoot, m->path, pda)) {
            return false;
        }
    } else {
        copyFiles((m->path.isEmpty() ? cardRoot : m->path) + "/PDA", pda);
    }
    Card::instance().useFolder(tmp.path());
    for (int k = 0; k < KCount; k++) {
        // most days change one file: the others are known already
        QCryptographicHash h(QCryptographicHash::Sha1);
        const QFileInfoList files = k == KMemo ? QDir(pda + "/memos").entryInfoList(QDir::Files, QDir::Name)
                                               : QFileInfoList{QFileInfo(pda + "/" + kFiles[k])};
        h.addData(QByteArray(1, char(k)));
        for (const QFileInfo &fi : files) {
            QFile f(fi.filePath());
            if (f.open(QIODevice::ReadOnly)) {
                h.addData(fi.fileName().toUtf8() + '\0' + QByteArray::number(f.size()) + '\0');
                h.addData(&f);
            }
        }
        const QByteArray key = h.result();
        if (!cache->contains(key)) {
            cache->insert(key, itemsOf(Kind(k), tmp.path()));
        }
        m->kinds[k] = cache->value(key);
    }
    Card::instance().useFolder({});
    return true;
}

QList<Moment> Changes::read(const QString &cardRoot, const QString &backupFolder, const std::function<bool(int, int)> &progress,
                            QString *why)
{
    QList<Moment> found;
    for (const BackupInfo &b : Backup::list(backupFolder)) {
        Moment m;
        m.when = b.when;
        m.path = b.path;
        found << m;
    }
    static const QRegularExpression name("^(\\d{4}-\\d\\d-\\d\\d)(?:-(\\d+))?\\.zip$");
    for (const QFileInfo &fi : QDir(cardRoot + "/PDA/backup").entryInfoList({"*.zip"}, QDir::Files)) {
        const QRegularExpressionMatch n = name.match(fi.fileName());
        const QDate day = QDate::fromString(n.captured(1), Qt::ISODate);
        if (!day.isValid()) {
            continue;
        }
        Moment m;
        m.when = fi.lastModified();
        if (m.when.date() != day) { // the file was copied: its name knows the day
            m.when = QDateTime(day, QTime(3, 0)).addSecs(60 * n.captured(2).toInt());
        }
        m.path = fi.filePath();
        found << m;
    }
    std::stable_sort(found.begin(), found.end(), [](const Moment &a, const Moment &b) { return a.when < b.when; });
    Moment now;
    now.when = QDateTime::currentDateTime();
    found << now;
    QList<Moment> out;
    Cache cache;
    for (int i = 0; i < found.size(); i++) {
        if (progress && !progress(i, int(found.size()))) {
            *why = QString();
            Card::instance().useFolder({});
            return {};
        }
        if (load(&found[i], cardRoot, &cache)) {
            out << found[i];
        } else if (found[i].path.isEmpty()) {
            *why = QObject::tr("The card could not be read.");
            Card::instance().useFolder({});
            return {};
        }
    }
    Card::instance().useFolder({});
    return out;
}

QList<RecordChange> Changes::between(const Moment &before, const Moment &after)
{
    QList<RecordChange> out;
    for (Kind k : {KEvent, KContact, KTodo, KMemo}) {
        const ChangeItems &a = before.kinds[k], &b = after.kinds[k];
        QList<RecordChange> added;
        QHash<QByteArray, int> signs; // a record without an ID gets a new one each time it is read
        for (auto it = b.cbegin(); it != b.cend(); ++it) {
            const auto was = a.constFind(it.key());
            if (was != a.cend() && was->sign == it->sign) {
                continue;
            }
            RecordChange c;
            c.kind = k;
            c.id = it.key();
            c.title = it->title;
            c.hasId = it->hasId;
            c.priv = it->priv || (was != a.cend() && was->priv);
            if (was == a.cend()) {
                c.what = RecordChange::Added;
                signs[it->sign]++;
                added << c;
            } else {
                c.text = difference(k, *was, *it);
                out << c;
            }
        }
        for (auto it = a.cbegin(); it != a.cend(); ++it) {
            if (b.contains(it.key())) {
                continue;
            }
            if (signs.value(it->sign) > 0) { // the same one
                signs[it->sign]--;
                for (int i = 0; i < added.size(); i++) {
                    if (b[added[i].id].sign == it->sign) {
                        added.removeAt(i);
                        break;
                    }
                }
                continue;
            }
            RecordChange c;
            c.kind = k;
            c.what = RecordChange::Deleted;
            c.id = it.key();
            c.title = it->title;
            c.priv = it->priv;
            c.hasId = it->hasId;
            out << c;
        }
        out << added;
    }
    return out;
}

bool Changes::takeBack(const QString &cardRoot, const Moment &before, const RecordChange &c, QString *why)
{
    const ChangeItems &was = before.kinds[c.kind];
    Ops ops;
    ops.remove << c.id;
    if (c.what != RecordChange::Added) {
        ops.add << qMakePair(c.id, was[c.id].text);
    }
    static const char *const how[] = {QT_TRANSLATE_NOOP("QObject", "Remove \"%1\""), QT_TRANSLATE_NOOP("QObject", "Bring Back \"%1\""),
                                      QT_TRANSLATE_NOOP("QObject", "Take Back \"%1\"")};
    static const Card::Data data[KCount] = {Card::Memos, Card::Address, Card::DateBook, Card::ToDo};
    Card::instance().useFolder({});
    History::Change note(QObject::tr(how[c.what]).arg(c.title.left(40)), {data[c.kind]});
    const bool ok = Side(cardRoot).apply(c.kind, ops, why);
    Card::instance().useFolder({});
    return ok;
}

// ---- The window ------------------------------------------------------------------------------

ChangesDialog::ChangesDialog(const QString &cardRoot, const QList<Moment> &moments, QWidget *parent)
    : QDialog(parent), root_(cardRoot), moments_(moments)
{
    setWindowTitle(tr("What Changed"));
    resize(860, 560);
    days_ = new QListWidget(this);
    days_->setObjectName("change-days");
    days_->setSpacing(3);
    list_ = new QTreeWidget(this);
    list_->setObjectName("change-list");
    list_->setHeaderLabels({tr("Record"), tr("What changed")});
    list_->setWordWrap(true);
    list_->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    list_->setColumnWidth(0, 240);
    info_ = new QLabel(this);
    info_->setWordWrap(true);
    info_->setForegroundRole(QPalette::PlaceholderText);
    auto *split = new QSplitter(this);
    split->addWidget(days_);
    split->addWidget(list_);
    split->setStretchFactor(1, 3);
    split->setSizes({220, 640});
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    back_ = buttons->addButton(tr("&Take Back"), QDialogButtonBox::ActionRole);
    back_->setObjectName("change-back");
    back_->setToolTip(tr("Only this record, to how it was before"));
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(split, 1);
    lay->addWidget(info_);
    lay->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(back_, &QPushButton::clicked, this, &ChangesDialog::takeBack);
    connect(days_, &QListWidget::currentRowChanged, this, &ChangesDialog::showDay);
    connect(list_, &QTreeWidget::currentItemChanged, this, &ChangesDialog::showRecord);
    fillDays();
}

QList<RecordChange> ChangesDialog::changesAt(int m) const
{
    QList<RecordChange> all = Changes::between(moments_[m - 1], moments_[m]);
    if (hidesPrivate()) {
        all.removeIf([](const RecordChange &c) { return c.priv; });
    }
    return all;
}

// Only the stretches in which something changed, newest first.
void ChangesDialog::fillDays(int moment)
{
    QSignalBlocker quiet(days_);
    days_->clear();
    for (int i = int(moments_.size()) - 1; i > 0; i--) {
        const int n = int(changesAt(i).size());
        if (!n) {
            continue;
        }
        const QString from = momentName(moments_[i - 1]);
        auto *it = new QListWidgetItem((i + 1 == moments_.size() ? tr("Since %1").arg(from) : tr("%1 to\n%2").arg(from, momentName(moments_[i]))) +
                                           "\n" + counted(n, tr("1 change"), tr("%1 changes")),
                                       days_);
        it->setData(Qt::UserRole, i);
        if (i == moment) {
            days_->setCurrentItem(it);
        }
    }
    if (!days_->currentItem()) {
        days_->setCurrentRow(0);
    }
    showDay();
}

void ChangesDialog::showDay()
{
    list_->clear();
    shown_.clear();
    const QListWidgetItem *day = days_->currentItem();
    if (day) {
        shown_ = changesAt(day->data(Qt::UserRole).toInt());
        QTreeWidgetItem *head = nullptr;
        for (int i = 0; i < shown_.size(); i++) {
            const RecordChange &c = shown_[i];
            if (!i || shown_[i - 1].kind != c.kind) {
                head = new QTreeWidgetItem(list_, {kindName(c.kind)});
                head->setFlags(Qt::ItemIsEnabled);
                QFont f = list_->font();
                f.setBold(true);
                head->setFont(0, f);
                head->setFirstColumnSpanned(true);
            }
            static const char *const how[] = {QT_TR_NOOP("New"), QT_TR_NOOP("Deleted"), QT_TR_NOOP("")};
            auto *it = new QTreeWidgetItem(head, {c.title.isEmpty() ? tr("(no name)") : c.title,
                                                  c.what == RecordChange::Changed ? c.text : tr(how[c.what])});
            it->setData(0, Qt::UserRole, i + 1);
            it->setTextAlignment(0, Qt::AlignTop);
            it->setToolTip(1, it->text(1));
        }
        list_->expandAll();
    }
    showRecord();
}

void ChangesDialog::showRecord()
{
    const QTreeWidgetItem *it = list_->currentItem();
    const int n = it ? it->data(0, Qt::UserRole).toInt() - 1 : -1;
    back_->setEnabled(false);
    if (n < 0) {
        info_->setText(moments_.size() < 2 ? tr("There is no backup to compare with yet. File ▸ Back Up Card makes one, and the "
                                                "Almanac makes its own at night (Settings ▸ Backup).")
                       : days_->count() ? tr("Choose a record to see whether it can be taken back.")
                                        : tr("Nothing has changed since the oldest backup."));
        return;
    }
    const RecordChange &c = shown_[n];
    const int m = days_->currentItem()->data(Qt::UserRole).toInt();
    const ChangeItems &now = moments_.last().kinds[c.kind], &before = moments_[m - 1].kinds[c.kind], &after = moments_[m].kinds[c.kind];
    const bool there = now.contains(c.id);
    if (!c.hasId && c.what != RecordChange::Deleted) {
        info_->setText(tr("This record has no ID in the file yet: change it by hand."));
    } else if (c.what == RecordChange::Added ? !there : there && now[c.id].sign == before[c.id].sign) {
        info_->setText(c.what == RecordChange::Added ? tr("It is gone already.") : tr("It is as it was then."));
    } else {
        const bool since = there != after.contains(c.id) || (there && now[c.id].sign != after[c.id].sign);
        back_->setEnabled(true);
        info_->setText((c.what == RecordChange::Added     ? tr("Take Back removes it.")
                        : c.what == RecordChange::Deleted ? tr("Take Back brings it back.")
                                                          : tr("Take Back makes it as it was before.")) +
                       (since ? tr(" It has changed again since then: that goes too.") : QString()) + tr(" Edit ▸ Undo works on it."));
    }
}

void ChangesDialog::takeBack()
{
    const int n = list_->currentItem() ? list_->currentItem()->data(0, Qt::UserRole).toInt() - 1 : -1;
    if (n < 0) {
        return;
    }
    const int m = days_->currentItem()->data(Qt::UserRole).toInt();
    QString why;
    if (!Changes::takeBack(root_, moments_[m - 1], shown_[n], &why)) {
        QMessageBox::warning(this, windowTitle(), why);
    }
    changed_ = true;
    // the card as it is now; the days stay
    Changes::Cache cache;
    Moment now;
    now.when = QDateTime::currentDateTime();
    if (Changes::load(&now, root_, &cache)) {
        moments_.last() = now;
    }
    fillDays(m);
}
