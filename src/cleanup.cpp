// cleanup.cpp — see cleanup.h.
#include "cleanup.h"

#include <QCheckBox>
#include <QDate>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "history.h"
#include "tab.h"

static const char *const kKept = "contacts/keptApart"; // pairs, on this computer only

static QSet<QString> keptApart()
{
    const QStringList l = QSettings().value(kKept).toStringList();
    return QSet<QString>(l.begin(), l.end());
}

static const char *const kNames[ADDR_EDIT_FIELDS] = {
    QT_TRANSLATE_NOOP("CleanupDialog", "Last name"), QT_TRANSLATE_NOOP("CleanupDialog", "First name"),
    QT_TRANSLATE_NOOP("CleanupDialog", "Company"),   QT_TRANSLATE_NOOP("CleanupDialog", "Title"),
    QT_TRANSLATE_NOOP("CleanupDialog", "Work"),      QT_TRANSLATE_NOOP("CleanupDialog", "Home"),
    QT_TRANSLATE_NOOP("CleanupDialog", "Mobile"),    QT_TRANSLATE_NOOP("CleanupDialog", "E-mail"),
    QT_TRANSLATE_NOOP("CleanupDialog", "Other"),     QT_TRANSLATE_NOOP("CleanupDialog", "Address"),
    QT_TRANSLATE_NOOP("CleanupDialog", "City"),      QT_TRANSLATE_NOOP("CleanupDialog", "State"),
    QT_TRANSLATE_NOOP("CleanupDialog", "Zip code"),  QT_TRANSLATE_NOOP("CleanupDialog", "Country"),
    QT_TRANSLATE_NOOP("CleanupDialog", "Birthday"),  QT_TRANSLATE_NOOP("CleanupDialog", "Note"),
};

CleanupDialog::CleanupDialog(std::function<bool()> backUp, QWidget *parent) : QDialog(parent), backUp_(std::move(backUp))
{
    setWindowTitle(tr("Clean Up Contacts"));
    resize(760, 600);
    title_ = new QLabel(this);
    title_->setObjectName("cleanup-title");
    QFont big = title_->font();
    big.setBold(true);
    big.setPointSizeF(big.pointSizeF() * 1.2);
    title_->setFont(big);
    why_ = new QLabel(this);
    table_ = new QTableWidget(ADDR_EDIT_FIELDS, 3, this);
    table_->setObjectName("cleanup-table");
    table_->setHorizontalHeaderLabels({tr("This one"), tr("and this one"), tr("Joined")});
    QStringList names;
    for (const char *n : kNames) {
        names << tr(n);
    }
    table_->setVerticalHeaderLabels(names);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setWordWrap(true);
    hint_ = new QLabel(tr("Click a text on the left to use it. The joined contact can be edited. What finds no field goes into the note."),
                       this);
    hint_->setWordWrap(true);
    hint_->setForegroundRole(QPalette::PlaceholderText);
    connect(table_, &QTableWidget::cellClicked, this, [this](int row, int col) {
        if (col < 2 && at_ < pairs_.size()) {
            table_->item(row, 2)->setText(table_->item(row, col)->text());
        }
    });
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (!filling_ && it->column() == 2) {
            table_->resizeRowToContents(it->row());
        }
    });
    backupBox_ = new QCheckBox(tr("Back the card up before the first change"), this);
    backupBox_->setObjectName("cleanup-backup");
    backupBox_->setChecked(true);
    back_ = new QPushButton(tr("&Previous"), this);
    next_ = new QPushButton(tr("&Next"), this);
    keep_ = new QPushButton(tr("&Keep Both"), this);
    keep_->setToolTip(tr("They are two: don't show this pair again"));
    join_ = new QPushButton(tr("&Join"), this);
    back_->setObjectName("cleanup-back");
    next_->setObjectName("cleanup-next");
    keep_->setObjectName("cleanup-keep");
    join_->setObjectName("cleanup-join");
    auto *close = new QPushButton(tr("Close"), this);
    for (QPushButton *b : {back_, next_, keep_, join_, close}) {
        b->setAutoDefault(false); // Enter belongs to the field being edited
    }
    connect(back_, &QPushButton::clicked, this, [this] { show(at_ - 1); });
    connect(next_, &QPushButton::clicked, this, [this] { show(at_ + 1); });
    connect(keep_, &QPushButton::clicked, this, &CleanupDialog::keepBoth);
    connect(join_, &QPushButton::clicked, this, &CleanupDialog::join);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(back_);
    buttons->addWidget(next_);
    buttons->addStretch();
    buttons->addWidget(keep_);
    buttons->addWidget(join_);
    buttons->addWidget(close);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(title_);
    lay->addWidget(why_);
    lay->addWidget(table_, 1);
    lay->addWidget(hint_);
    lay->addWidget(backupBox_);
    lay->addLayout(buttons);
    look();
}

void CleanupDialog::look()
{
    pairs_.clear();
    if (Card::instance().use(Card::Address, true) >= 0 && addr_db_writable()) { // (as the file is now)
        pairs_ = doublesIn(keptApart(), !hidesPrivate());
    }
    show(qMin(at_, int(pairs_.size()) - 1));
}

void CleanupDialog::show(int at)
{
    at_ = qMax(0, at);
    const bool any = at_ < pairs_.size();
    const int n = int(pairs_.size());
    back_->setEnabled(any && at_ > 0);
    next_->setEnabled(any && at_ + 1 < n);
    keep_->setEnabled(any);
    join_->setEnabled(any);
    table_->setVisible(any);
    hint_->setVisible(any);
    backupBox_->setVisible(any && !backedUp_);
    if (!any) {
        title_->setText(joined_ ? tr("Done: no more doubles.") : tr("No doubles found."));
        why_->setText(tr("Contacts with the same name, phone number or e-mail would be shown here."));
        return;
    }
    const Double &d = pairs_[at_];
    title_->setText(n == 1 ? tr("One likely double") : tr("%1 of %2 likely doubles").arg(at_ + 1).arg(n));
    why_->setText(d.why + (d.rank >= 3 ? tr(", but another name") : QString()));
    filling_ = true;
    const QStringList both = joinedFields(d.a, d.b);
    for (int f = 0; f < ADDR_EDIT_FIELDS; f++) {
        const auto shown = [f](const QString &v) {
            char day[64];
            if (f != ADDR_BDAY) {
                return v;
            }
            bday_show(v.toUtf8().constData(), day, sizeof(day));
            return QString::fromUtf8(day);
        };
        const QString a = shown(QString::fromUtf8(addr_db_field(d.a, f))), b = shown(QString::fromUtf8(addr_db_field(d.b, f)));
        const QString texts[3] = {a, b, shown(both[f])};
        for (int c = 0; c < 3; c++) {
            auto *it = new QTableWidgetItem(texts[c]);
            it->setFlags(c == 2 ? Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsEditable : Qt::ItemIsEnabled);
            if (c < 2 && a != b && !a.isEmpty() && !b.isEmpty()) {
                QFont bold = table_->font();
                bold.setBold(true); // where they differ
                it->setFont(bold);
            }
            table_->setItem(f, c, it);
        }
        table_->setRowHidden(f, texts[0].isEmpty() && texts[1].isEmpty() && texts[2].isEmpty());
    }
    filling_ = false;
    QTimer::singleShot(0, table_, [this] { table_->resizeRowsToContents(); }); // once the columns have their widths
}

QStringList CleanupDialog::result() const
{
    QStringList out;
    for (int f = 0; f < ADDR_EDIT_FIELDS; f++) {
        QString v = table_->item(f, 2)->text().trimmed();
        int y, m, d;
        if (f == ADDR_BDAY && bday_typed(v.toUtf8().constData(), QDate::currentDate().year(), &y, &m, &d)) {
            char day[32];
            bday_format(y, m, d, day, sizeof(day));
            v = QString::fromUtf8(day);
        }
        out << v;
    }
    return out;
}

void CleanupDialog::join()
{
    table_->setCurrentItem(nullptr); // takes over what is being typed
    const Double d = pairs_.value(at_);
    const QStringList fields = result();
    if (!backedUp_ && backupBox_->isChecked() && !backUp_()) {
        return;
    }
    backedUp_ = true;
    if (Card::instance().use(Card::Address) < 0) { // (a backup reads only files)
        return;
    }
    char name[160];
    addr_db_name(d.a, name, sizeof(name));
    QString why;
    bool ok;
    {
        History::Change note(tr("Join %1").arg(QString::fromUtf8(name)), {Card::Address});
        ok = joinContacts(d, fields, &why);
    }
    if (ok) {
        joined_++;
    } else {
        QMessageBox::warning(this, windowTitle(), why);
    }
    look();
}

void CleanupDialog::keepBoth()
{
    const Double d = pairs_.value(at_);
    QStringList l = QSettings().value(kKept).toStringList();
    l << pairKey(d.uidA, d.uidB);
    QSettings().setValue(kKept, l);
    pairs_.removeAt(at_);
    show(qMin(at_, int(pairs_.size()) - 1));
}
