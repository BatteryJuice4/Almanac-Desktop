// davdialog.h — File ▸ Calendar and Contacts Accounts…: the CalDAV/CardDAV accounts (dav.h), adding
// one (its server, user and password, then which calendar and address book), changing, removing.
#pragma once

#include <QDialog>

#include "dav.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

// One account's details.
class DavAccountDialog : public QDialog
{
    Q_OBJECT
  public:
    DavAccountDialog(const dav::Account &a, QWidget *parent = nullptr);
    dav::Account account() const;

  private:
    void find();
    void fillChoices(const QList<dav::Collection> &cols);
    void check();

    dav::Account a_;
    QLineEdit *name_, *url_, *user_, *password_;
    QCheckBox *remember_, *private_;
    QComboBox *events_, *todos_, *contacts_;
    QPushButton *find_, *ok_;
    QLabel *found_;
};

class DavAccountsDialog : public QDialog
{
    Q_OBJECT
  public:
    explicit DavAccountsDialog(QWidget *parent = nullptr);

  signals:
    void syncRequested();

  private:
    void fill();
    void edit(bool add);

    QListWidget *list_;
    QPushButton *edit_, *remove_, *sync_;
};
