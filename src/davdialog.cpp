#include "davdialog.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace
{
void addChoices(QComboBox *box, const QList<dav::Collection> &cols, const std::function<bool(const dav::Collection &)> &fits,
                const QString &current)
{
    box->clear();
    box->addItem(QObject::tr("Not synced"), QString());
    for (const dav::Collection &c : cols) {
        if (fits(c)) {
            box->addItem(c.name, c.href);
            box->setItemData(box->count() - 1, c.href, Qt::ToolTipRole);
        }
    }
    int at = box->findData(current);
    if (at < 0 && !current.isEmpty()) { // kept from before, though not found now
        box->addItem(QUrl(current).path(), current);
        at = box->count() - 1;
    }
    box->setCurrentIndex(qMax(0, at));
}
} // namespace

DavAccountDialog::DavAccountDialog(const dav::Account &a, QWidget *parent) : QDialog(parent), a_(a)
{
    setWindowTitle(a.id.isEmpty() ? tr("New Account") : tr("Account"));
    auto *about = new QLabel(tr("Keeps the Date Book, To Do and Address in step with a calendar and contacts "
                                "server (CalDAV and CardDAV): Nextcloud, Fastmail, iCloud with an app "
                                "password, Radicale, Baïkal and others. Give the server's address (or a "
                                "calendar's) and your sign-in, then Find."),
                             this);
    about->setWordWrap(true);
    name_ = new QLineEdit(a.name, this);
    name_->setObjectName("davName");
    url_ = new QLineEdit(a.url, this);
    url_->setObjectName("davUrl");
    url_->setPlaceholderText("https://cloud.example.org");
    user_ = new QLineEdit(a.user, this);
    user_->setObjectName("davUser");
    password_ = new QLineEdit(a.password, this);
    password_->setObjectName("davPassword");
    password_->setEchoMode(QLineEdit::Password);
    remember_ = new QCheckBox(tr("Remember the password on this computer"), this);
    remember_->setChecked(a.remember);
    remember_->setToolTip(tr("Kept in Almanac Desktop's settings, as most mail and calendar programs do. "
                             "Without it, each sync asks."));
    find_ = new QPushButton(tr("&Find Calendars"), this);
    found_ = new QLabel(this);
    found_->setWordWrap(true);
    events_ = new QComboBox(this);
    events_->setObjectName("davEvents");
    todos_ = new QComboBox(this);
    todos_->setObjectName("davTodos");
    contacts_ = new QComboBox(this);
    contacts_->setObjectName("davContacts");
    private_ = new QCheckBox(tr("Send private records too"), this);
    private_->setChecked(a.privateToo);
    private_->setToolTip(tr("Records marked private stay on this computer unless this is on. Encrypted "
                            "ones are never sent."));
    auto *form = new QFormLayout;
    form->addRow(tr("Name:"), name_);
    form->addRow(tr("Server:"), url_);
    form->addRow(tr("User name:"), user_);
    form->addRow(tr("Password:"), password_);
    form->addRow(QString(), remember_);
    auto *findRow = new QHBoxLayout;
    findRow->addWidget(find_);
    findRow->addWidget(found_, 1);
    form->addRow(QString(), findRow);
    form->addRow(tr("Date Book:"), events_);
    form->addRow(tr("To Do:"), todos_);
    form->addRow(tr("Address:"), contacts_);
    form->addRow(QString(), private_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(about);
    lay->addLayout(form);
    lay->addWidget(buttons);
    resize(540, 0);
    fillChoices({}); // what was chosen before, until Find shows what there is
    connect(find_, &QPushButton::clicked, this, &DavAccountDialog::find);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    for (QComboBox *b : {events_, todos_, contacts_}) {
        connect(b, &QComboBox::currentIndexChanged, this, &DavAccountDialog::check);
    }
    connect(name_, &QLineEdit::textChanged, this, &DavAccountDialog::check);
    check();
}

void DavAccountDialog::fillChoices(const QList<dav::Collection> &cols)
{
    auto holds = [](const dav::Collection &c, const char *comp) {
        return c.calendar && (c.components.isEmpty() || c.components.contains(comp));
    };
    addChoices(events_, cols, [&](const dav::Collection &c) { return holds(c, "VEVENT"); }, a_.events);
    addChoices(todos_, cols, [&](const dav::Collection &c) { return holds(c, "VTODO"); }, a_.todos);
    addChoices(contacts_, cols, [](const dav::Collection &c) { return c.addressBook; }, a_.contacts);
}

void DavAccountDialog::find()
{
    QList<dav::Collection> cols;
    QString why;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    found_->setText(tr("Looking…"));
    QApplication::processEvents();
    bool ok = dav::discover(url_->text(), user_->text(), password_->text(), &cols, &why);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        found_->setText(why);
        return;
    }
    int calendars = 0, books = 0;
    for (const dav::Collection &c : cols) {
        calendars += c.calendar;
        books += c.addressBook;
    }
    found_->setText(tr("Found %n calendar(s)", nullptr, calendars) + ", " + tr("%n address book(s).", nullptr, books));
    a_.events = events_->currentData().toString();
    a_.todos = todos_->currentData().toString();
    a_.contacts = contacts_->currentData().toString();
    // A first look: suggest the first fitting ones.
    auto first = [&](const std::function<bool(const dav::Collection &)> &fits) {
        for (const dav::Collection &c : cols) {
            if (fits(c)) {
                return c.href;
            }
        }
        return QString();
    };
    if (a_.events.isEmpty() && a_.todos.isEmpty() && a_.contacts.isEmpty()) {
        a_.events = first([](const dav::Collection &c) { return c.calendar && (c.components.isEmpty() || c.components.contains("VEVENT")); });
        a_.todos = first([](const dav::Collection &c) { return c.calendar && (c.components.isEmpty() || c.components.contains("VTODO")); });
        a_.contacts = first([](const dav::Collection &c) { return c.addressBook; });
    }
    fillChoices(cols);
    if (name_->text().trimmed().isEmpty()) {
        name_->setText(QUrl::fromUserInput(url_->text()).host());
    }
    check();
}

void DavAccountDialog::check()
{
    const bool any = !events_->currentData().toString().isEmpty() || !todos_->currentData().toString().isEmpty() ||
                     !contacts_->currentData().toString().isEmpty();
    ok_->setEnabled(any && !name_->text().trimmed().isEmpty());
}

dav::Account DavAccountDialog::account() const
{
    dav::Account a = a_;
    a.name = name_->text().trimmed();
    a.url = url_->text().trimmed();
    a.user = user_->text();
    a.remember = remember_->isChecked();
    a.password = a.remember ? password_->text() : QString();
    a.privateToo = private_->isChecked();
    a.events = events_->currentData().toString();
    a.todos = todos_->currentData().toString();
    a.contacts = contacts_->currentData().toString();
    return a;
}

// ---- The list ------------------------------------------------------------------------------

DavAccountsDialog::DavAccountsDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Calendar and Contacts Accounts"));
    auto *about = new QLabel(tr("File ▸ Sync Accounts keeps the open folder's Date Book, To Do and Address in "
                                "step with these. Changes on either side go to the other; when a record "
                                "changed on both, both copies are kept."),
                             this);
    about->setWordWrap(true);
    list_ = new QListWidget(this);
    list_->setObjectName("davAccounts");
    auto *add = new QPushButton(tr("&Add…"), this);
    edit_ = new QPushButton(tr("&Change…"), this);
    remove_ = new QPushButton(tr("&Remove"), this);
    sync_ = new QPushButton(tr("&Sync Now"), this);
    auto *close = new QPushButton(tr("Close"), this);
    auto *row = new QHBoxLayout;
    row->addWidget(add);
    row->addWidget(edit_);
    row->addWidget(remove_);
    row->addStretch();
    row->addWidget(sync_);
    row->addWidget(close);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(about);
    lay->addWidget(list_, 1);
    lay->addLayout(row);
    resize(560, 320);
    connect(add, &QPushButton::clicked, this, [this] { edit(true); });
    connect(edit_, &QPushButton::clicked, this, [this] { edit(false); });
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] { edit(false); });
    connect(remove_, &QPushButton::clicked, this, [this] {
        QListWidgetItem *it = list_->currentItem();
        if (it && QMessageBox::question(this, tr("Remove Account"),
                                        tr("Remove \"%1\"? Nothing is deleted on the server or here.").arg(it->text().section('\n', 0, 0))) ==
                      QMessageBox::Yes) {
            dav::remove(it->data(Qt::UserRole).toString());
            fill();
        }
    });
    connect(sync_, &QPushButton::clicked, this, [this] {
        emit syncRequested();
        fill();
    });
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int r) {
        edit_->setEnabled(r >= 0);
        remove_->setEnabled(r >= 0);
    });
    fill();
}

void DavAccountsDialog::fill()
{
    QString keep = list_->currentItem() ? list_->currentItem()->data(Qt::UserRole).toString() : QString();
    list_->clear();
    for (const dav::Account &a : dav::accounts()) {
        QStringList what;
        if (!a.events.isEmpty()) {
            what << tr("Date Book");
        }
        if (!a.todos.isEmpty()) {
            what << tr("To Do");
        }
        if (!a.contacts.isEmpty()) {
            what << tr("Address");
        }
        QString last = a.lastSync ? tr("Last synced %1: %2")
                                        .arg(QLocale().toString(QDateTime::fromSecsSinceEpoch(a.lastSync), QLocale::ShortFormat),
                                             a.lastResult)
                                  : tr("Not synced yet");
        auto *it = new QListWidgetItem(a.name + " — " + what.join(", ") + "\n" + last, list_);
        it->setData(Qt::UserRole, a.id);
        it->setToolTip(a.url);
        if (a.id == keep) {
            list_->setCurrentItem(it);
        }
    }
    if (!list_->currentItem() && list_->count()) {
        list_->setCurrentRow(0);
    }
    edit_->setEnabled(list_->currentItem());
    remove_->setEnabled(list_->currentItem());
    sync_->setEnabled(list_->count());
}

void DavAccountsDialog::edit(bool add)
{
    dav::Account a;
    if (!add) {
        QListWidgetItem *it = list_->currentItem();
        if (!it) {
            return;
        }
        for (const dav::Account &x : dav::accounts()) {
            if (x.id == it->data(Qt::UserRole).toString()) {
                a = x;
            }
        }
    }
    DavAccountDialog d(a, this);
    if (d.exec() != QDialog::Accepted) {
        return;
    }
    dav::Account changed = d.account();
    dav::save(&changed);
    fill();
}
