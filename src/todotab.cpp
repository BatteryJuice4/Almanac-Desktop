#include "todotab.h"

#include <QComboBox>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QMessageBox>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include "card.h"
#include "history.h"

namespace
{
enum { COL_DONE, COL_PRIO, COL_DUE, COL_TEXT, COL_REPEAT, COL_PRIV, COLS };

int32_t today()
{
    return toDays(QDate::currentDate());
}
}

TodoTab::TodoTab(QWidget *parent) : Tab(parent)
{
    banner_ = makeBanner(this);
    table_ = new QTableWidget(0, COLS, this);
    table_->setHorizontalHeaderLabels(
        {tr("Done"), tr("Priority"), tr("Due"), tr("Item"), tr("Repeat"), tr("Private")});
    table_->horizontalHeader()->setSectionResizeMode(COL_TEXT, QHeaderView::Stretch);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setToolTip(tr("Priority 1 (highest) to 5. Due: YYYY-MM-DD, or empty. "
                         "Double-click Repeat to change it."));
    new_ = new QPushButton(tr("&New Item"), this);
    delete_ = new QPushButton(tr("&Delete"), this);
    purge_ = new QPushButton(tr("&Purge Done"), this);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(new_);
    buttons->addWidget(delete_);
    buttons->addWidget(purge_);
    buttons->addStretch();
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(banner_);
    lay->addWidget(table_);
    lay->addLayout(buttons);

    connect(table_, &QTableWidget::cellChanged, this, &TodoTab::cellChanged);
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int col) {
        if (col == COL_REPEAT) {
            editRepeat(row);
        }
    });
    connect(new_, &QPushButton::clicked, this, &TodoTab::addItem);
    connect(delete_, &QPushButton::clicked, this, &TodoTab::deleteItem);
    connect(purge_, &QPushButton::clicked, this, &TodoTab::purgeDone);
}

void TodoTab::activate(bool reload)
{
    int n = Card::instance().use(Card::ToDo, reload);
    if (n < 0) {
        setBanner(banner_, tr("Cannot read the to-do list (%1).").arg(n));
    }
    fill();
}

void TodoTab::reveal(const QString &id)
{
    fill(id);
    table_->setFocus();
}

void TodoTab::fill(const QString &selectId)
{
    filling_ = true;
    bool ok = Card::instance().current() == Card::ToDo;
    bool writable = ok && todo_db_writable();
    if (ok && !writable) {
        setBanner(banner_, tr("PDA/todo.json could not be read completely (a typo in the "
                              "file?). It is shown read-only and will not be overwritten."));
    } else if (ok) {
        setBanner(banner_, {});
    }
    int n = ok ? todo_db_count() : 0;
    table_->setRowCount(n);
    int selectRow = -1, hidden = 0;
    const bool hide = hidesPrivate();
    for (int i = 0; i < n; i++) {
        const todo_t *t = todo_db_get(i);
        table_->setRowHidden(i, hide && t->priv); // (rows are the items' numbers)
        hidden += hide && t->priv;
        auto check = [&](bool on) {
            auto *it = new QTableWidgetItem;
            it->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            it->setCheckState(on ? Qt::Checked : Qt::Unchecked);
            return it;
        };
        table_->setItem(i, COL_DONE, check(t->done));
        table_->setItem(i, COL_PRIO, new QTableWidgetItem(QString::number(t->priority)));
        table_->setItem(i, COL_DUE,
                        new QTableWidgetItem(t->due == TODO_NO_DUE
                                                 ? QString()
                                                 : fromDays(t->due).toString(Qt::ISODate)));
        table_->setItem(i, COL_TEXT, new QTableWidgetItem(t->shut ? encryptedName() : QString::fromUtf8(t->text)));
        char every[64] = "";
        if (t->repeat[0]) {
            todo_rep_text(t->repeat, every, sizeof(every));
        }
        auto *rep = new QTableWidgetItem(QString::fromUtf8(every));
        rep->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable); // its own window: editRepeat()
        table_->setItem(i, COL_REPEAT, rep);
        table_->setItem(i, COL_PRIV, check(t->priv));
        if (t->shut) {
            table_->item(i, COL_TEXT)->setToolTip(encryptedNote());
        }
        if (!writable || t->shut) { // (shut: the device keeps it as it is until unlocked)
            for (int c = 0; c < COLS; c++) {
                table_->item(i, c)->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            }
        }
        if (!selectId.isEmpty() && selectId == QString::fromUtf8(t->id) && !(hide && t->priv)) {
            selectRow = i;
        }
    }
    new_->setEnabled(writable);
    delete_->setEnabled(writable);
    purge_->setEnabled(writable);
    if (selectRow >= 0) {
        table_->selectRow(selectRow);
        table_->scrollToItem(table_->item(selectRow, COL_TEXT));
    }
    filling_ = false;
    emit status(withHidden(counted(n - hidden, tr("1 to-do"), tr("%1 to-dos")), hidden));
}

bool TodoTab::save(const QString &what)
{
    History::Change note(what, {Card::ToDo});
    int r = todo_db_save();
    if (r < 0) {
        QMessageBox::warning(this, tr("To Do"), tr("Saving PDA/todo.json failed (%1).").arg(r));
        return false;
    }
    return true;
}

void TodoTab::cellChanged(int row, int col)
{
    if (filling_ || Card::instance().use(Card::ToDo) < 0 || row >= todo_db_count()) {
        return;
    }
    todo_t *t = todo_db_get(row);
    QTableWidgetItem *it = table_->item(row, col);
    QString v = it->text().trimmed();
    switch (col) {
    case COL_DONE:
        // one that repeats leaves a done copy and goes on to its next date, as on the device
        if (it->checkState() == Qt::Checked) {
            row = todo_db_tick(row, today());
        } else if (const int back = todo_db_untick(row); back >= 0) {
            row = back;
        } else {
            t->done = false;
        }
        t = todo_db_get(row);
        break;
    case COL_PRIV:
        t->priv = it->checkState() == Qt::Checked;
        break;
    case COL_PRIO: {
        int p = v.toInt();
        t->priority = (uint8_t)(p < 1 ? 1 : p > 5 ? 5 : p);
        break;
    }
    case COL_DUE: {
        QDate d = QDate::fromString(v, Qt::ISODate);
        if (v.isEmpty()) {
            t->due = TODO_NO_DUE;
        } else if (d.isValid()) {
            t->due = toDays(d);
        } else {
            QMessageBox::information(this, tr("To Do"),
                                     tr("Write the date as YYYY-MM-DD, or leave it empty."));
        }
        break;
    }
    case COL_TEXT: {
        QByteArray b = v.toUtf8();
        if (b.isEmpty()) {
            QMessageBox::information(this, tr("To Do"), tr("An item needs some text."));
        } else {
            snprintf(t->text, sizeof(t->text), "%s", b.constData());
        }
        break;
    }
    }
    QString id = QString::fromUtf8(t->id);
    todo_db_resort(row);
    save(tr("Change to a To-Do"));
    fill(id);
}

void TodoTab::editRepeat(int row)
{
    if (Card::instance().use(Card::ToDo) < 0 || row < 0 || row >= todo_db_count() || !todo_db_writable()) {
        return;
    }
    const todo_t was = *todo_db_get(row);
    int unit = TODO_REP_NONE, n = 1;
    const bool ours = !was.repeat[0] || todo_rep_read(was.repeat, &unit, &n);
    QDialog d(this);
    d.setWindowTitle(tr("Repeat"));
    auto *every = new QSpinBox(&d);
    every->setRange(1, 99);
    every->setValue(n);
    every->setPrefix(tr("every "));
    auto *units = new QComboBox(&d);
    units->setObjectName("todo-repeat");
    units->addItem(tr("Never"), TODO_REP_NONE);
    units->addItem(tr("Days after it was done"), TODO_REP_DAY);
    units->addItem(tr("Weeks"), TODO_REP_WEEK);
    units->addItem(tr("Months"), TODO_REP_MONTH);
    units->addItem(tr("Years"), TODO_REP_YEAR);
    if (!ours) { // "the first Monday", from another program: kept unless another is chosen
        char text[64];
        todo_rep_text(was.repeat, text, sizeof(text));
        units->addItem(QString::fromUtf8(text), -1);
        units->setCurrentIndex(units->count() - 1);
    } else {
        units->setCurrentIndex(units->findData(unit));
    }
    const auto show = [every, units] { every->setEnabled(units->currentData().toInt() > TODO_REP_NONE); };
    show();
    connect(units, &QComboBox::currentIndexChanged, &d, show);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    auto *line = new QHBoxLayout;
    line->addWidget(every);
    line->addWidget(units, 1);
    auto *lay = new QVBoxLayout(&d);
    lay->addWidget(new QLabel(tr("\"%1\" comes back after it is ticked off:").arg(QString::fromUtf8(was.text)), &d));
    lay->addLayout(line);
    lay->addWidget(buttons);
    if (d.exec() != QDialog::Accepted || units->currentData().toInt() < 0) {
        return;
    }
    todo_t *t = todo_db_get(row);
    const int u = units->currentData().toInt();
    if (u == TODO_REP_NONE) {
        t->repeat[0] = '\0';
    } else {
        if (t->due == TODO_NO_DUE) {
            t->due = today(); // it has to start somewhere
        }
        todo_rep_make(u, every->value(), t->due, t->repeat, sizeof(t->repeat));
    }
    const QString id = QString::fromUtf8(t->id);
    todo_db_resort(row);
    save(tr("Change to a To-Do"));
    fill(id);
}

void TodoTab::addItem()
{
    if (Card::instance().use(Card::ToDo) < 0) {
        return;
    }
    todo_t t{};
    snprintf(t.text, sizeof(t.text), "%s", tr("New item").toUtf8().constData());
    t.priority = 1;
    t.due = TODO_NO_DUE;
    int at = todo_db_add(&t);
    if (at < 0) {
        QMessageBox::warning(this, tr("To Do"), tr("The list is full (%1 items).").arg(TODO_MAX));
        return;
    }
    QString id = QString::fromUtf8(todo_db_get(at)->id);
    save(tr("New To-Do"));
    fill(id);
    for (int r = 0; r < table_->rowCount(); r++) {
        if (table_->item(r, COL_TEXT)->isSelected()) {
            table_->editItem(table_->item(r, COL_TEXT));
            break;
        }
    }
}

void TodoTab::deleteItem()
{
    QList<int> rows;
    for (const auto &r : table_->selectionModel()->selectedRows()) {
        if (!table_->isRowHidden(r.row())) { // Select All takes hidden ones too
            rows << r.row();
        }
    }
    if (rows.isEmpty() || Card::instance().use(Card::ToDo) < 0) {
        return;
    }
    if (QMessageBox::question(this, tr("To Do"), rows.size() == 1 ? tr("Delete this item?") : tr("Delete %1 items?").arg(rows.size())) !=
        QMessageBox::Yes) {
        return;
    }
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int r : rows) {
        todo_db_remove(r);
    }
    save(rows.size() == 1 ? tr("Delete To-Do") : tr("Delete To-Dos"));
    fill();
}

void TodoTab::purgeDone()
{
    if (Card::instance().use(Card::ToDo) < 0) {
        return;
    }
    const bool hide = hidesPrivate(); // what isn't shown isn't deleted
    if (QMessageBox::question(this, tr("To Do"), hide ? tr("Delete all completed items shown? Private ones stay.")
                                                      : tr("Delete all completed items?")) != QMessageBox::Yes) {
        return;
    }
    for (int i = todo_db_count() - 1; i >= 0; i--) {
        const todo_t *t = todo_db_get(i);
        if (t->done && !(hide && t->priv)) {
            todo_db_remove(i);
        }
    }
    save(tr("Purge Done"));
    fill();
}
