#include "dialogs.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QLabel>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include "apps.h"
#include "firmware.h"

// ---- Apps on Card ---------------------------------------------------------------------------

AppsDialog::AppsDialog(const QString &cardRoot, QWidget *parent) : QDialog(parent), card_(cardRoot)
{
    setWindowTitle(tr("Apps on Card"));
    auto *lay = new QVBoxLayout(this);
    head_ = new QLabel(this);
    head_->setWordWrap(true);
    list_ = new QListWidget(this);
    list_->setIconSize(QSize(32, 32));
    auto *buttons = new QDialogButtonBox(this);
    QPushButton *install = buttons->addButton(tr("Install App…"), QDialogButtonBox::ActionRole);
    QPushButton *folder = buttons->addButton(tr("Install Folder…"), QDialogButtonBox::ActionRole);
    delete_ = buttons->addButton(tr("Delete"), QDialogButtonBox::ActionRole);
    buttons->addButton(QDialogButtonBox::Close);
    lay->addWidget(head_);
    lay->addWidget(list_);
    auto *note = new QLabel(tr("An app is a .pda file (one file, as the app store has them) or "
                               "a folder ending in .pda. Installed apps appear in the device's "
                               "launcher once the card is back in it."),
                            this);
    note->setWordWrap(true);
    lay->addWidget(note);
    lay->addWidget(buttons);
    connect(install, &QPushButton::clicked, this, &AppsDialog::chooseAndInstall);
    connect(folder, &QPushButton::clicked, this, &AppsDialog::chooseFolderAndInstall);
    connect(delete_, &QPushButton::clicked, this, &AppsDialog::deleteSelected);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(list_, &QListWidget::currentRowChanged, this,
            [this](int row) { delete_->setEnabled(row >= 0); });
    resize(480, 400);
    refresh();
}

static QIcon iconFor(const AppPackage &a)
{
    QPixmap pm(32, 32);
    pm.fill(Qt::white);
    QPainter p(&pm);
    if (!a.icon.isNull()) {
        p.drawImage(0, 0, a.icon);
    } else { /* the device's generic icon is a plain box, roughly */
        p.drawRoundedRect(4, 4, 23, 23, 3, 3);
    }
    return QIcon(pm);
}

void AppsDialog::refresh()
{
    QList<AppPackage> apps = Apps::installed(card_);
    list_->clear();
    for (const AppPackage &a : apps) {
        QString text = a.name;
        if (!a.version.isEmpty()) {
            text += " " + a.version;
        }
        if (!a.author.isEmpty()) {
            text += tr("  —  by %1").arg(a.author);
        }
        auto *item = new QListWidgetItem(iconFor(a), text, list_);
        item->setData(Qt::UserRole, a.id);
        item->setData(Qt::UserRole + 1, a.name);
        item->setToolTip(a.path);
    }
    head_->setText(apps.isEmpty() ? tr("No apps installed on %1.").arg(card_)
                                  : tr("%1 installed on %2:")
                                        .arg(apps.size() == 1 ? tr("1 app")
                                                              : tr("%1 apps").arg(apps.size()),
                                             card_));
    list_->setCurrentRow(apps.isEmpty() ? -1 : 0);
    delete_->setEnabled(!apps.isEmpty());
}

void AppsDialog::installFrom(const QString &folder)
{
    AppPackage pkg;
    QString why;
    if (QFileInfo(folder).isFile()) {
        installFile(folder);
        return;
    }
    if (!Apps::readPackage(folder, &pkg, &why)) {
        QMessageBox::warning(this, tr("Install App"), why);
        return;
    }
    for (const AppPackage &a : Apps::installed(card_)) {
        if (a.id == pkg.id &&
            QMessageBox::question(this, tr("Install App"),
                                  tr("%1 %2 is installed. Replace it with %3 %4? Its saved "
                                     "data is kept.")
                                      .arg(a.name, a.version, pkg.name, pkg.version)) !=
                QMessageBox::Yes) {
            return;
        }
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    bool ok = Apps::install(pkg, card_, &why);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::warning(this, tr("Install App"), why);
    }
    refresh();
    for (int i = 0; i < list_->count(); i++) {
        if (list_->item(i)->data(Qt::UserRole).toString() == pkg.id) {
            list_->setCurrentRow(i);
        }
    }
}

void AppsDialog::installFile(const QString &file)
{
    QString name = QFileInfo(file).fileName();
    QString id = name.section('.', 0, 0);
    for (const AppPackage &a : Apps::installed(card_)) {
        if (a.id == id &&
            QMessageBox::question(this, tr("Install App"),
                                  tr("%1 %2 is installed. Replace it with %3? Its saved data is "
                                     "kept.")
                                      .arg(a.name, a.version, name)) != QMessageBox::Yes) {
            return;
        }
    }
    QString why;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    bool ok = Apps::installFile(file, card_, {}, &why);
    QApplication::restoreOverrideCursor();
    if (!ok) {
        QMessageBox::warning(this, tr("Install App"), why);
    }
    refresh();
    for (int i = 0; i < list_->count(); i++) {
        if (list_->item(i)->data(Qt::UserRole).toString() == id) {
            list_->setCurrentRow(i);
        }
    }
}

void AppsDialog::chooseAndInstall()
{
    QSettings s;
    QString file = QFileDialog::getOpenFileName(this, tr("Install which app?"),
                                                s.value("apps/last").toString(),
                                                tr("App packages (*.pda)"));
    if (file.isEmpty()) {
        return;
    }
    s.setValue("apps/last", QFileInfo(file).absolutePath());
    installFile(file);
}

void AppsDialog::chooseFolderAndInstall()
{
    QSettings s;
    QString folder = QFileDialog::getExistingDirectory(
        this, tr("Install which app? (a folder ending in .pda)"), s.value("apps/last").toString());
    if (folder.isEmpty()) {
        return;
    }
    s.setValue("apps/last", QFileInfo(folder).absolutePath());
    installFrom(folder);
}

void AppsDialog::deleteSelected()
{
    QListWidgetItem *item = list_->currentItem();
    if (!item) {
        return;
    }
    QString id = item->data(Qt::UserRole).toString(), name = item->data(Qt::UserRole + 1).toString();
    if (QMessageBox::warning(this, tr("Delete App"),
                             tr("Delete %1 and everything it has saved from the card?").arg(name),
                             QMessageBox::Yes | QMessageBox::Cancel,
                             QMessageBox::Cancel) != QMessageBox::Yes) {
        return;
    }
    QString why;
    if (!Apps::remove(id, card_, &why)) {
        QMessageBox::warning(this, tr("Delete App"), why);
    }
    refresh();
}

// ---- Firmware update ------------------------------------------------------------------------

void runFirmwareUpdate(QWidget *parent, const QString &given)
{
    QSettings s;
    QString file = given;
    if (file.isEmpty()) {
        file = QFileDialog::getOpenFileName(parent, QObject::tr("Update with which firmware?"),
                                            s.value("firmware/last").toString(),
                                            QObject::tr("Firmware (*.uf2)"));
        if (file.isEmpty()) {
            return;
        }
    }
    s.setValue("firmware/last", QFileInfo(file).absolutePath());
    Uf2Info info = Firmware::check(file);
    if (!info.ok) {
        QMessageBox::warning(parent, QObject::tr("Update Firmware"), info.why);
        return;
    }

    QDialog dlg(parent);
    dlg.setWindowTitle(QObject::tr("Update Firmware"));
    auto *lay = new QVBoxLayout(&dlg);
    auto *text = new QLabel(
        QObject::tr("<b>%1</b> — %2 of firmware.<br><br>Put the device in <b>update mode</b>: "
                    "plug it in with USB, then hold the pinhole button while pressing reset "
                    "(or type <tt>bootsel</tt> on its serial console). It then appears on "
                    "this computer as a drive named <b>RP2350</b>.<br><br>Your memos, "
                    "calendar, contacts, to-dos and apps are on the memory card and are not "
                    "touched; settings are kept too.")
            .arg(QFileInfo(file).fileName().toHtmlEscaped(),
                 QLocale().formattedDataSize(info.bytes)),
        &dlg);
    text->setWordWrap(true);
    auto *status = new QLabel(QObject::tr("Waiting for the device in update mode…"), &dlg);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dlg);
    lay->addWidget(text);
    lay->addWidget(status);
    lay->addWidget(buttons);
    dlg.resize(460, 0);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);

    // The drive appears when the user has done the steps: look for it once a second.
    QString why;
    bool done = false;
    QTimer timer;
    auto look = [&] {
        QString drive = Firmware::findBootDrive();
        if (drive.isEmpty()) {
            return;
        }
        timer.stop();
        status->setText(QObject::tr("Copying to the device (%1)…").arg(drive));
        QApplication::setOverrideCursor(Qt::WaitCursor);
        QApplication::processEvents();
        done = Firmware::install(file, drive, &why);
        QApplication::restoreOverrideCursor();
        dlg.accept();
    };
    QObject::connect(&timer, &QTimer::timeout, &dlg, look);
    timer.start(1000);
    QTimer::singleShot(0, &dlg, look);
    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    if (done) {
        QMessageBox::information(parent, QObject::tr("Update Firmware"),
                                 QObject::tr("The firmware is on the device. It restarts by "
                                             "itself with the new version."));
    } else {
        QMessageBox::warning(parent, QObject::tr("Update Firmware"), why);
    }
}
