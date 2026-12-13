#include "finder.h"

#include <QDate>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QVBoxLayout>

extern "C" {
#include "os/find.h"
}

#include "tab.h"
#include "theme.h"

static QString u8(const char *s)
{
    return QString::fromUtf8(s);
}

void Finder::load()
{
    Card &c = Card::instance();
    all_.clear();
    const QLocale loc;
    const bool hide = hidesPrivate();
    if (c.use(Card::DateBook, true) >= 0) {
        for (int i = 0; i < dbk_db_count(); i++) {
            dbk_event_t e = *dbk_db_get(i);
            if (hide && e.flags & DBK_F_PRIVATE) {
                continue;
            }
            dbk_to_local(&e);
            int32_t day = e.day;
            if (e.freq != DBK_NONE || (e.flags & DBK_F_CUSTOM)) { // its next date, or its last
                const int32_t next = dbk_next_start(&e, toDays(QDate::currentDate()));
                day = next == DBK_NO_DAY ? day : next;
            }
            const QString title = u8(dbk_db_text(i, DBK_T_SUMMARY));
            const QString note = u8(dbk_db_text(i, DBK_T_NOTE));
            all_ << Record{{Card::DateBook, u8(dbk_db_text(i, DBK_T_UID)), title,
                            loc.toString(fromDays(day), QLocale::ShortFormat)},
                           title + "\n" + note};
        }
    }
    if (c.use(Card::Address, true) >= 0) {
        char name[160];
        for (int pos = 0; pos < addr_db_count(); pos++) {
            const int i = addr_db_sorted(pos);
            if (hide && addr_db_private(i)) {
                continue;
            }
            addr_db_name(i, name, sizeof(name));
            QStringList fields{u8(name)};
            for (int f = 0; f < ADDR_EDIT_FIELDS; f++) {
                fields << u8(addr_db_field(i, f));
            }
            all_ << Record{{Card::Address, u8(addr_db_field(i, ADDR_UID)), fields[0], {}}, fields.join("\n")};
        }
    }
    if (c.use(Card::ToDo, true) >= 0) {
        for (int i = 0; i < todo_db_count(); i++) {
            const todo_t *t = todo_db_get(i);
            if (hide && t->priv) {
                continue;
            }
            all_ << Record{{Card::ToDo, u8(t->id), u8(t->text), t->done ? QObject::tr("done") : QString()},
                           u8(t->text)};
        }
    }
    if (c.use(Card::Memos, true) >= 0) {
        static char buf[MEMO_TEXT_MAX];
        for (int i = 0; i < memo_db_count(); i++) {
            if (hide && memo_db_private(i)) {
                continue;
            }
            const int n = memo_db_read(i, buf, sizeof(buf));
            if (n < 0 && n != HAL_FS_ENOSPC) {
                continue;
            }
            buf[sizeof(buf) - 1] = '\0';
            all_ << Record{{Card::Memos, u8(memo_db_name(i)), u8(memo_db_title(i)), {}}, u8(buf)};
        }
    }
    c.useFolder({});
}

QList<Found> Finder::find(const QString &text, int max) const
{
    QList<QByteArray> words;
    for (const QString &w : text.simplified().split(' ', Qt::SkipEmptyParts)) {
        words << w.toUtf8();
    }
    QList<Found> out;
    QMap<int, int> count;
    if (words.isEmpty()) {
        return out;
    }
    for (const Record &r : all_) {
        const QByteArray hay = r.text.toUtf8();
        bool all = count[r.found.kind] < max;
        for (int i = 0; all && i < words.size(); i++) {
            all = find_match(hay.constData(), words[i].constData());
        }
        if (!all) {
            continue;
        }
        Found f = r.found;
        // where it was found, if the title does not say
        for (const QByteArray &w : std::as_const(words)) {
            if (find_match(f.title.toUtf8().constData(), w.constData())) {
                continue;
            }
            for (const QString &line : r.text.split('\n')) {
                if (find_match(line.toUtf8().constData(), w.constData())) {
                    f.detail += (f.detail.isEmpty() ? "" : "  ") + line.simplified().left(100);
                    break;
                }
            }
            break;
        }
        out << f;
        count[r.found.kind]++;
    }
    return out;
}

// ---- The page ----------------------------------------------------------------------------

FinderPage::FinderPage(QWidget *parent) : QWidget(parent)
{
    head_ = new QLabel(this);
    head_->setContentsMargins(4, 4, 4, 4);
    list_ = new QListWidget(this);
    list_->setObjectName("found");
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(head_);
    lay->addWidget(list_);
    const auto open = [this](QListWidgetItem *it) {
        if (it && it->flags() & Qt::ItemIsSelectable) {
            emit chosen(it->data(Qt::UserRole).toInt(), it->data(Qt::UserRole + 1).toString());
        }
    };
    connect(list_, &QListWidget::itemClicked, this, open);
    connect(list_, &QListWidget::itemActivated, this, open);
}

void FinderPage::show(const QString &text, const QList<Found> &found)
{
    list_->clear();
    head_->setText(found.isEmpty() ? tr("Nothing holds \"%1\".").arg(text)
                   : found.size() == 1 ? tr("1 record with \"%1\"").arg(text)
                                       : tr("%1 records with \"%2\"").arg(found.size()).arg(text));
    int kind = -1;
    for (const Found &f : found) {
        if (f.kind != kind) {
            kind = f.kind;
            auto *h = new QListWidgetItem(kind == Card::DateBook  ? tr("Date Book")
                                          : kind == Card::Address ? tr("Address")
                                          : kind == Card::ToDo    ? tr("To Do")
                                                                  : tr("Memos"),
                                          list_);
            h->setFlags(Qt::ItemIsEnabled);
            h->setForeground(Theme::dimColor());
            QFont b = h->font();
            b.setBold(true);
            h->setFont(b);
        }
        auto *it = new QListWidgetItem("    " + (f.title.isEmpty() ? tr("(untitled)") : f.title) +
                                           (f.detail.isEmpty() ? QString() : "   —   " + f.detail),
                                       list_);
        it->setData(Qt::UserRole, int(f.kind));
        it->setData(Qt::UserRole + 1, f.id);
    }
    list_->setCurrentRow(found.isEmpty() ? -1 : 1);
}

void FinderPage::openFirst()
{
    if (QListWidgetItem *it = list_->currentItem(); it && it->flags() & Qt::ItemIsSelectable) {
        emit chosen(it->data(Qt::UserRole).toInt(), it->data(Qt::UserRole + 1).toString());
    }
}

void FinderPage::focusList()
{
    list_->setFocus();
}
