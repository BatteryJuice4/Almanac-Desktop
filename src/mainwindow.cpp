#include "mainwindow.h"

#include <QAction>
#include <QActionGroup>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QStackedWidget>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMenu>
#include <QTreeWidget>
#include <QCheckBox>
#include <QGroupBox>
#include <QScopeGuard>
#include <QApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QListWidget>
#include <QLocale>
#include <QProgressDialog>
#include <QUrl>
#include <QVBoxLayout>
#include <QCloseEvent>
#include <QFileDialog>
#include <QKeySequence>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <algorithm>
#include <QInputDialog>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QHostInfo>
#include <QToolBar>

#include <memory>

#include "backup.h"
#include "cryptbackup.h"
#include "bookstab.h"
#include "changes.h"
#include "cleanup.h"
#include "devicepicker.h"
#include "dav.h"
#include "davdialog.h"
#include "devicetab.h"
#include "voicetab.h"
#include "wifilink.h"
#include "wifipicker.h"
#include "finder.h"
#include "history.h"
#include "link.h"
#include "printout.h"
#include "linksync.h"
#include "transfer.h"
#include "calendartab.h"
#include "dialogs.h"
#include "storewindow.h"
#include "card.h"
#include "contactstab.h"
#include "memotab.h"
#include "picturestab.h"
#include "sync.h"
#include "theme.h"
#include "todotab.h"

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent)
{
    setWindowTitle(tr("Almanac Desktop"));
    tabs_ = new QTabWidget(this);
    Tab *pages[] = {new CalendarTab(tabs_), new ContactsTab(tabs_), new TodoTab(tabs_),
                    new MemoTab(tabs_), new PicturesTab(tabs_), new BooksTab(tabs_),
                    new VoiceTab(tabs_), new DeviceTab(tabs_)};
    const char *names[] = {QT_TR_NOOP("Date Book"), QT_TR_NOOP("Address"), QT_TR_NOOP("To Do"),
                           QT_TR_NOOP("Memos"), QT_TR_NOOP("Pictures"), QT_TR_NOOP("Books"),
                           QT_TR_NOOP("Voice"), QT_TR_NOOP("Device")};
    for (int i = 0; i < int(std::size(pages)); i++) {
        tabs_->addTab(pages[i], tr(names[i]));
        connect(pages[i], &Tab::touched, this, &MainWindow::showUndo);
        connect(pages[i], &Tab::status, this,
                [this](const QString &s) { statusBar()->showMessage(s); });
    }
    connect(static_cast<VoiceTab *>(pages[6]), &VoiceTab::memoMade, this, [this, pages](const QString &name) {
        tabs_->setCurrentWidget(pages[3]);
        pages[3]->reveal(name);
    });
    auto *device = static_cast<DeviceTab *>(pages[7]);
    connect(device, &DeviceTab::readRequested, this, [this] { readDevice(); });
    connect(device, &DeviceTab::updatesRequested, this, [this] { openStore({}, "updates"); });
    connect(device, &DeviceTab::firmwareRequested, this, [this] { runFirmwareUpdate(this); });
    connect(static_cast<CalendarTab *>(pages[0]), &CalendarTab::todoPicked, this,
            [this](const QString &id) { openFound(Card::ToDo, id); }, Qt::QueuedConnection);
    tabs_->setEnabled(false);
    found_ = new FinderPage(this);
    connect(found_, &FinderPage::chosen, this, &MainWindow::openFound);
    center_ = new QStackedWidget(this);
    center_->addWidget(tabs_);
    center_->addWidget(found_);
    setCentralWidget(center_);
    findTimer_ = new QTimer(this);
    findTimer_->setSingleShot(true);
    findTimer_->setInterval(200);
    connect(findTimer_, &QTimer::timeout, this, &MainWindow::search);

    auto *open = new QAction(tr("&Open Card or Folder…"), this);
    open->setShortcut(QKeySequence::Open);
    connect(open, &QAction::triggered, this, &MainWindow::chooseCard);
    auto *reloadAct = new QAction(tr("&Reload"), this);
    reloadAct->setShortcut(QKeySequence::Refresh);
    reloadAct->setToolTip(tr("Read the files again (after the device or another program "
                             "changed them)"));
    connect(reloadAct, &QAction::triggered, this, &MainWindow::reload);
    syncAct_ = new QAction(tr("&Sync with Card…"), this);
    syncAct_->setShortcut(QKeySequence(tr("Ctrl+Shift+S")));
    syncAct_->setToolTip(tr("Copy changes both ways between this folder (the copy on the PC) "
                            "and the device's card"));
    syncAct_->setEnabled(false);
    connect(syncAct_, &QAction::triggered, this, [this] { syncWithCard(); });
    linkAct_ = new QAction(tr("Sync over &Bluetooth"), this);
    linkAct_->setShortcut(QKeySequence(tr("Ctrl+Shift+B")));
    linkAct_->setToolTip(tr("Copy changes both ways between this folder and your Almanac, "
                            "over Bluetooth"));
    linkAct_->setEnabled(false);
    connect(linkAct_, &QAction::triggered, this, [this] { syncOverBluetooth(false); });
    auto *pickAct = new QAction(tr("Choose Bluetooth &Almanac…"), this);
    pickAct->setToolTip(tr("Find your Almanac over Bluetooth (or another one) and sync with it"));
    connect(pickAct, &QAction::triggered, this, [this] { syncOverBluetooth(true); });
    wifiAct_ = new QAction(tr("Sync over &Wi-Fi"), this);
    wifiAct_->setShortcut(QKeySequence(tr("Ctrl+Shift+W")));
    wifiAct_->setToolTip(tr("Copy changes both ways between this folder and your Almanac, "
                            "over Wi-Fi (encrypted)"));
    wifiAct_->setEnabled(false);
    connect(wifiAct_, &QAction::triggered, this, [this] { syncOverWifi(false); });
    auto *wifiPickAct = new QAction(tr("Choose or Pair &Wi-Fi Almanac…"), this);
    wifiPickAct->setToolTip(tr("Find Almanacs on this network, pair one, and sync with it"));
    connect(wifiPickAct, &QAction::triggered, this, [this] { syncOverWifi(true); });
    davAct_ = new QAction(tr("Sync &Accounts"), this);
    davAct_->setShortcut(QKeySequence(tr("Ctrl+Shift+A")));
    davAct_->setToolTip(tr("Copy changes both ways between this folder and your calendar and contacts "
                           "accounts (CalDAV, CardDAV)"));
    davAct_->setEnabled(false);
    connect(davAct_, &QAction::triggered, this, [this] { syncAccounts(); });
    auto *davListAct = new QAction(tr("Calendar and &Contacts Accounts…"), this);
    davListAct->setToolTip(tr("Nextcloud, Fastmail, iCloud and other CalDAV and CardDAV servers"));
    connect(davListAct, &QAction::triggered, this, [this] {
        DavAccountsDialog d(this);
        connect(&d, &DavAccountsDialog::syncRequested, this, [this] { syncAccounts(); });
        d.exec();
    });
    unlockAct_ = new QAction(tr("&Unlock Private Records…"), this);
    unlockAct_->setObjectName("unlock-private");
    unlockAct_->setShortcut(QKeySequence(tr("Ctrl+L")));
    unlockAct_->setToolTip(tr("Show and edit the private records encrypted on the card, with the "
                              "Almanac's Security password or its recovery code"));
    connect(unlockAct_, &QAction::triggered, this, [this] { unlockPrivate(); });
    lockAct_ = new QAction(tr("&Lock Private Records"), this);
    lockAct_->setObjectName("lock-private");
    lockAct_->setToolTip(tr("Forget the key: the encrypted records are shut again"));
    connect(lockAct_, &QAction::triggered, this, [this] { lockPrivate(); });
    importAct_ = new QAction(tr("&Import…"), this);
    importAct_->setShortcut(QKeySequence(tr("Ctrl+I")));
    importAct_->setToolTip(tr("Add calendars, contacts, tasks or text files from Google, Outlook, "
                              "Thunderbird and others"));
    importAct_->setEnabled(false);
    connect(importAct_, &QAction::triggered, this, [this] { importFiles(); });
    exportAct_ = new QAction(tr("&Export…"), this);
    exportAct_->setShortcut(QKeySequence(tr("Ctrl+E")));
    exportAct_->setToolTip(tr("Save the calendar, contacts, to-dos and memos as files other "
                              "programs read"));
    exportAct_->setEnabled(false);
    connect(exportAct_, &QAction::triggered, this, [this] { exportData(); });
    printAct_ = new QAction(tr("&Print…"), this);
    printAct_->setShortcut(QKeySequence::Print);
    printAct_->setToolTip(tr("A week, a month, the to-dos or the contacts on paper or as a PDF"));
    printAct_->setEnabled(false);
    connect(printAct_, &QAction::triggered, this, &MainWindow::print);
    auto *backupAct = new QAction(tr("&Back Up Card…"), this);
    backupAct->setToolTip(tr("Copy the card's PDA folder into a dated backup on the PC"));
    connect(backupAct, &QAction::triggered, this, [this] { backUpCard(); });
    auto *restoreAct = new QAction(tr("R&estore from Backup…"), this);
    connect(restoreAct, &QAction::triggered, this, [this] { restoreBackup(); });
    encryptAct_ = new QAction(tr("E&ncrypt Backups…"), this);
    encryptAct_->setCheckable(true);
    encryptAct_->setChecked(CryptBackup::enabled());
    encryptAct_->setToolTip(tr("Make each backup one file that only your backup password opens"));
    connect(encryptAct_, &QAction::triggered, this, [this](bool on) { setBackupEncryption(on); });
    passwordAct_ = new QAction(tr("Change Backup &Password…"), this);
    passwordAct_->setEnabled(CryptBackup::enabled());
    connect(passwordAct_, &QAction::triggered, this, [this] { changeBackupPassword(); });
    auto *appsAct = new QAction(tr("&Apps on Card…"), this);
    appsAct->setToolTip(tr("Install or delete the card's Lua apps"));
    connect(appsAct, &QAction::triggered, this, [this] { manageApps(); });
    auto *storeAct = new QAction(tr("App &Store…"), this);
    storeAct->setToolTip(tr("Find apps in app store sources and install them on the card"));
    connect(storeAct, &QAction::triggered, this, [this] { openStore(); });
    auto *fwAct = new QAction(tr("Update &Firmware…"), this);
    fwAct->setToolTip(tr("Copy a new system (.uf2 file) onto the device"));
    connect(fwAct, &QAction::triggered, this, [this] { runFirmwareUpdate(this); });
    auto *folderAct = new QAction(tr("Backup &Folder…"), this);
    connect(folderAct, &QAction::triggered, this, [this] {
        QString d = QFileDialog::getExistingDirectory(this, tr("Keep backups in which folder?"),
                                                      backupFolder());
        if (!d.isEmpty()) {
            QSettings().setValue("backup/folder", d);
            statusBar()->showMessage(tr("Backups go to %1.").arg(d));
        }
    });
    auto *quit = new QAction(tr("&Quit"), this);
    quit->setShortcut(QKeySequence::Quit);
    connect(quit, &QAction::triggered, this, &QWidget::close);
    auto *about = new QAction(tr("&About Almanac Desktop"), this);
    connect(about, &QAction::triggered, this, [this] {
        QMessageBox::about(this, tr("About Almanac Desktop"),
                           tr("<b>Almanac Desktop</b> %1<br>The companion app for the Almanac "
                              "handheld: view and edit its date book, contacts, to-do list "
                              "and memos on a card or in a folder.<br><br>Built with Qt %2 "
                              "(LGPLv3).<br>Copyright (c) 2026 Ray3. Free software under the "
                              "GNU GPL, version 3 or later, with no warranty.")
                               .arg(ALMANAC_DESKTOP_VERSION, qVersion()));
    });

    QMenu *file = menuBar()->addMenu(tr("&File"));
    file->addAction(open);
    file->addAction(reloadAct);
    file->addSeparator();
    file->addAction(syncAct_);
    file->addAction(linkAct_);
    file->addAction(pickAct);
    file->addAction(wifiAct_);
    file->addAction(wifiPickAct);
    file->addAction(davAct_);
    file->addAction(davListAct);
    file->addSeparator();
    file->addAction(unlockAct_);
    file->addAction(lockAct_);
    auto *showAct = file->addAction(tr("Show C&hanges before Syncing"));
    showAct->setObjectName("sync-preview");
    showAct->setCheckable(true);
    connect(file, &QMenu::aboutToShow, this, [showAct] {
        showAct->setChecked(QSettings().value("sync/preview", true).toBool());
    });
    connect(showAct, &QAction::triggered, this, [](bool on) { QSettings().setValue("sync/preview", on); });
    file->addSeparator();
    file->addAction(importAct_);
    file->addAction(exportAct_);
    file->addAction(printAct_);
    file->addSeparator();
    file->addAction(backupAct);
    file->addAction(restoreAct);
    file->addAction(encryptAct_);
    file->addAction(passwordAct_);
    changesAct_ = file->addAction(tr("&What Changed…"), this, &MainWindow::whatChanged);
    changesAct_->setToolTip(tr("What changed from one backup to the next, and taking back a single record"));
    changesAct_->setEnabled(false);
    file->addAction(folderAct);
    file->addSeparator();
    file->addAction(appsAct);
    file->addAction(storeAct);
    file->addAction(fwAct);
    file->addSeparator();
    file->addAction(quit);
    undoAct_ = new QAction(this);
    undoAct_->setShortcut(QKeySequence::Undo);
    connect(undoAct_, &QAction::triggered, this, [this] { undo(false); });
    redoAct_ = new QAction(this);
    redoAct_->setShortcuts({QKeySequence("Ctrl+Shift+Z"), QKeySequence("Ctrl+Y")});
    connect(redoAct_, &QAction::triggered, this, [this] { undo(true); });
    connect(&History::instance(), &History::changed, this, &MainWindow::showUndo);
    showUndo();
    auto *findAct = new QAction(tr("&Find…"), this);
    findAct->setShortcut(QKeySequence::Find);
    findAct->setToolTip(tr("Search events, contacts, to-dos and memos at once"));
    connect(findAct, &QAction::triggered, this, [this] {
        find_->setFocus();
        find_->selectAll();
    });
    QMenu *edit = menuBar()->addMenu(tr("&Edit"));
    connect(edit, &QMenu::aboutToShow, this, &MainWindow::showUndo);
    edit->addAction(undoAct_);
    edit->addAction(redoAct_);
    edit->addSeparator();
    edit->addAction(findAct);
    edit->addSeparator();
    cleanAct_ = edit->addAction(tr("&Clean Up Contacts…"), this, &MainWindow::cleanUpContacts);
    cleanAct_->setToolTip(tr("Find contacts that are there twice, and join them"));
    cleanAct_->setEnabled(false);
    QMenu *view = menuBar()->addMenu(tr("&View"));
    auto *looks = new QActionGroup(this);
    for (Theme::Kind k : {Theme::Dark, Theme::Light, Theme::System}) {
        QAction *a = view->addAction(Theme::name(k));
        a->setCheckable(true);
        a->setChecked(Theme::kind() == k);
        looks->addAction(a);
        connect(a, &QAction::triggered, this, [k] { Theme::choose(k); });
    }
    view->addSeparator();
    auto *hideAct = view->addAction(tr("&Hide Private Records"));
    hideAct->setObjectName("hide-private");
    hideAct->setCheckable(true);
    hideAct->setChecked(hidesPrivate());
    hideAct->setStatusTip(tr("Lists and Find leave them out. No password: it only keeps out a glance, the card's "
                             "files can be read as they are."));
    connect(hideAct, &QAction::toggled, this, [this, hideAct](bool on) {
        // what is being edited is saved first, as it may be about to go out of sight
        if (Card::instance().isOpen() && !finder_ && !static_cast<Tab *>(tabs_->currentWidget())->leave()) {
            QSignalBlocker quiet(hideAct);
            hideAct->setChecked(!on);
            return;
        }
        QSettings().setValue("view/hidePrivate", on);
        if (finder_) {
            delete finder_; // it was filled by the old choice
            finder_ = nullptr;
            search();
        } else {
            reload();
        }
    });
    menuBar()->addMenu(tr("&Help"))->addAction(about);
    sealLabel_ = new QLabel(this);
    sealLabel_->setObjectName("seal-state");
    sealLabel_->setVisible(false);
    statusBar()->addPermanentWidget(sealLabel_);
    showSeal();
    QToolBar *tb = addToolBar(tr("Main"));
    tb->setObjectName("main");
    tb->setMovable(false);
    tb->addAction(open);
    tb->addAction(reloadAct);
    tb->addAction(syncAct_);
    tb->addAction(linkAct_);
    auto *gap = new QWidget(tb);
    gap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    tb->addWidget(gap);
    find_ = new QLineEdit(tb);
    find_->setObjectName("find-everywhere");
    find_->setPlaceholderText(tr("Find in everything (Ctrl+F)"));
    find_->setClearButtonEnabled(true);
    find_->setMaximumWidth(280);
    find_->setEnabled(false);
    tb->addWidget(find_);
    connect(find_, &QLineEdit::textChanged, findTimer_, qOverload<>(&QTimer::start));
    connect(find_, &QLineEdit::returnPressed, this, [this] {
        search();
        if (center_->currentWidget() == found_) {
            found_->openFirst();
        }
    });
    qApp->installEventFilter(this); // keys in the search field; Ctrl+Z in a field with nothing to undo

    connect(tabs_, &QTabWidget::currentChanged, this, &MainWindow::tabChanged);
    statusBar()->showMessage(tr("Open a card (or a folder holding its PDA folder) to begin."));

    QSettings s;
    if (!restoreGeometry(s.value("window/geometry").toByteArray())) {
        resize(980, 680);
    }
}

MainWindow::~MainWindow()
{
    qApp->removeEventFilter(this);
    delete finder_;
}

void MainWindow::print()
{
    if (!Card::instance().isOpen() || !leaveTab()) {
        return;
    }
    const auto *cal = static_cast<CalendarTab *>(tabs_->widget(0));
    const int tab = tabs_->currentIndex();
    PrintDialog d(tab == 1 ? Printout::Contacts : tab == 2 ? Printout::Todos : Printout::Week, cal->day(), this);
    d.exec();
    static_cast<Tab *>(tabs_->currentWidget())->activate(false); // the printout read other records
}

static BackupInfo backUpWithProgress(QWidget *parent, const QString &cardRoot, const QString &folder);

void MainWindow::whatChanged()
{
    if (!Card::instance().isOpen() || !leaveTab()) {
        return;
    }
    const QString root = Card::instance().root();
    QProgressDialog prog(tr("Comparing the backups…"), tr("Cancel"), 0, 100, this);
    prog.setWindowModality(Qt::WindowModal);
    prog.setMinimumDuration(500);
    QString why;
    const QList<Moment> moments = Changes::read(
        root, backupFolder(),
        [&](int n, int total) {
            prog.setValue(n * 100 / total);
            QApplication::processEvents();
            return !prog.wasCanceled();
        },
        &why);
    prog.reset();
    if (!moments.isEmpty()) {
        ChangesDialog d(root, moments, this);
        d.exec();
    } else if (!why.isEmpty()) {
        QMessageBox::warning(this, tr("What Changed"), why);
    }
    static_cast<Tab *>(tabs_->currentWidget())->activate(true);
}

void MainWindow::cleanUpContacts()
{
    if (!Card::instance().isOpen() || !leaveTab()) {
        return;
    }
    CleanupDialog d([this] { return !backUpWithProgress(this, Card::instance().root(), backupFolder()).path.isEmpty(); }, this);
    d.exec();
    static_cast<Tab *>(tabs_->currentWidget())->activate(true);
    if (d.joined()) {
        statusBar()->showMessage(counted(d.joined(), tr("1 contact joined."), tr("%1 contacts joined.")));
    }
}

// ---- Undo --------------------------------------------------------------------------------

void MainWindow::showUndo()
{
    const History &h = History::instance();
    // what is being typed is taken back first (undo() saves it, so that it can be done again)
    const bool typing = lastTab_ >= 0 && static_cast<Tab *>(tabs_->widget(lastTab_))->edited();
    undoAct_->setEnabled(typing || h.canUndo());
    redoAct_->setEnabled(!typing && h.canRedo());
    undoAct_->setText(typing ? tr("&Undo These Changes") : h.canUndo() ? tr("&Undo %1").arg(h.undoText().replace('&', "&&")) : tr("&Undo"));
    redoAct_->setText(h.canRedo() ? tr("&Redo %1").arg(h.redoText().replace('&', "&&")) : tr("&Redo"));
}

void MainWindow::undo(bool redo)
{
    // what is being typed is saved first: then that is the change taken back
    if (!Card::instance().isOpen() || !leaveTab()) {
        return;
    }
    History &h = History::instance();
    if (redo ? !h.canRedo() : !h.canUndo()) {
        return;
    }
    const QString what = redo ? h.redoText() : h.undoText();
    QString why;
    const Card::Data kind = redo ? h.redo(&why) : h.undo(&why);
    if (kind != Card::None) { // where it can be seen
        QSignalBlocker quiet(tabs_);
        lastTab_ = int(kind) - 1;
        tabs_->setCurrentIndex(lastTab_);
    }
    static_cast<Tab *>(tabs_->currentWidget())->activate(true);
    showUndo();
    if (kind == Card::None) {
        QMessageBox::warning(this, redo ? tr("Redo") : tr("Undo"), why);
        return;
    }
    statusBar()->showMessage((redo ? tr("Done again: %1.") : tr("Undone: %1.")).arg(what));
}

bool MainWindow::eventFilter(QObject *o, QEvent *e)
{
    if (o == find_ && e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent *>(e)->key();
        if (key == Qt::Key_Escape) {
            endSearch();
            return true;
        }
        if (key == Qt::Key_Down && center_->currentWidget() == found_) {
            found_->focusList();
            return true;
        }
    }
    // A text field keeps Ctrl+Z for itself even when it has nothing to undo: then it is for
    // the last change to the card.
    if (e->type() == QEvent::ShortcutOverride && static_cast<QKeyEvent *>(e)->matches(QKeySequence::Undo)) {
        bool own = true;
        if (auto *l = qobject_cast<QLineEdit *>(o)) {
            own = l->isUndoAvailable();
        } else if (auto *t = qobject_cast<QPlainTextEdit *>(o)) {
            own = t->document()->isUndoAvailable();
        }
        if (!own) {
            e->ignore();
            return true;
        }
    }
    return QMainWindow::eventFilter(o, e);
}

// ---- Find in everything --------------------------------------------------------------------

void MainWindow::findEverywhere(const QString &text)
{
    find_->setText(text);
    search();
}

void MainWindow::search()
{
    findTimer_->stop();
    const QString text = find_->text().simplified();
    if (!Card::instance().isOpen()) {
        return;
    }
    if (text.isEmpty()) {
        if (center_->currentWidget() == found_) {
            endSearch();
        }
        return;
    }
    if (!finder_) {
        if (lastTab_ >= 0 && !static_cast<Tab *>(tabs_->widget(lastTab_))->leave()) {
            return;
        }
        QApplication::setOverrideCursor(Qt::WaitCursor);
        finder_ = new Finder;
        finder_->load();
        QApplication::restoreOverrideCursor();
    }
    found_->show(text, finder_->find(text));
    center_->setCurrentWidget(found_);
}

// Back to the tabs, with what they show read again (the search unloaded it).
void MainWindow::endSearch()
{
    findTimer_->stop();
    if (!find_->text().isEmpty()) {
        QSignalBlocker quiet(find_);
        find_->clear();
    }
    if (!finder_) {
        return;
    }
    delete finder_;
    finder_ = nullptr;
    center_->setCurrentWidget(tabs_);
    static_cast<Tab *>(tabs_->currentWidget())->activate(true);
}

void MainWindow::openFound(int kind, const QString &id)
{
    endSearch();
    tabs_->setCurrentIndex(kind - 1);
    auto *tab = static_cast<Tab *>(tabs_->currentWidget());
    if (tabs_->currentIndex() == kind - 1) {
        tab->reveal(id);
    }
}

bool MainWindow::openCard(const QString &folder, bool ask)
{
    endSearch();
    if (Card::instance().isOpen() && lastTab_ >= 0 &&
        !static_cast<Tab *>(tabs_->widget(lastTab_))->leave()) {
        return false;
    }
    QString state = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QString why;
    bool create = false;
    if (Card::findRoot(folder).isEmpty()) {
        if (!ask) {
            return false;
        }
        if (QMessageBox::question(this, tr("Almanac Desktop"),
                                  tr("%1 has no Almanac data yet. Start a new PDA folder "
                                     "there?")
                                      .arg(folder)) != QMessageBox::Yes) {
            return false;
        }
        create = true;
    }
    if (!Card::instance().open(folder, state, create, &why)) {
        QMessageBox::warning(this, tr("Almanac Desktop"), why);
        return false;
    }
    History::instance().clear();
    QSettings().setValue("card/last", Card::instance().root());
    setWindowTitle(tr("%1 — Almanac Desktop").arg(Card::instance().root()));
    tabs_->setEnabled(true);
    syncAct_->setEnabled(true);
    linkAct_->setEnabled(true);
    wifiAct_->setEnabled(true);
    davAct_->setEnabled(true);
    importAct_->setEnabled(true);
    exportAct_->setEnabled(true);
    printAct_->setEnabled(true);
    cleanAct_->setEnabled(true);
    changesAct_->setEnabled(true);
    find_->setEnabled(true);
    showSeal();
    lastTab_ = tabs_->currentIndex();
    static_cast<Tab *>(tabs_->currentWidget())->activate(true);
    return true;
}

bool MainWindow::leaveTab()
{
    endSearch();
    return lastTab_ < 0 || static_cast<Tab *>(tabs_->widget(lastTab_))->leave();
}

void MainWindow::syncWithCard(const QString &cardArg)
{
    Card &c = Card::instance();
    if (!c.isOpen() || !leaveTab()) {
        return;
    }
    QSettings s;
    QString card = cardArg;
    if (card.isEmpty()) {
        card = QFileDialog::getExistingDirectory(
            this, tr("Sync with which card? (the card, or the folder that holds its PDA folder)"),
            s.value("sync/card").toString());
        if (card.isEmpty()) {
            return;
        }
    }
    QString cardRoot = Card::findRoot(card);
    if (cardRoot.isEmpty()) {
        QMessageBox::warning(this, tr("Sync"),
                             tr("%1 has no Almanac data (no PDA folder). Choose the device's "
                                "card.")
                                 .arg(card));
        return;
    }
    if (QDir(cardRoot).canonicalPath() == QDir(c.root()).canonicalPath()) {
        QMessageBox::warning(this, tr("Sync"),
                             tr("That is the folder open here. Sync copies changes between "
                                "a folder on the PC (open one with File ▸ Open) and the card."));
        return;
    }
    s.setValue("sync/card", cardRoot);

    // One sync state per PC copy, in the app's own folder (nothing extra on the card).
    QString key = QCryptographicHash::hash(QDir(c.root()).canonicalPath().toUtf8(),
                                           QCryptographicHash::Sha1)
                      .toHex()
                      .left(16);
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) +
                   "/sync/" + key + ".tsv";
    Sync sync(c.root(), cardRoot, base);
    // After a restore the card is older than the last sync: merge, never delete.
    const QString mergeKey = "sync/merge-next/" + QString(QCryptographicHash::hash(
                                 QDir(cardRoot).canonicalPath().toUtf8(), QCryptographicHash::Sha1)
                                                               .toHex()
                                                               .left(16));
    bool merge = sync.firstSync() || s.value(mergeKey).toBool();
    if (!merge) {
        int answer = askMerge(sync.unfamiliarKinds(), tr("This card"));
        if (answer < 0) {
            static_cast<Tab *>(tabs_->currentWidget())->activate(true);
            return;
        }
        merge = answer == 1;
    }

    if (s.value("sync/preview", true).toBool()) {
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const SyncResult plan = sync.plan(merge);
        QApplication::restoreOverrideCursor();
        if (!confirmSync(plan, cardRoot, merge)) {
            static_cast<Tab *>(tabs_->currentWidget())->activate(true);
            return;
        }
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    SyncResult r = sync.run(merge);
    History::instance().clear(); // what came from the card is not undone here
    if (r.ok()) {
        s.remove(mergeKey);
    }
    QApplication::restoreOverrideCursor();
    static_cast<Tab *>(tabs_->currentWidget())->activate(true);

    statusBar()->showMessage(tr("Synced with %1.").arg(cardRoot));
    showSyncResult(r, tr("Sync"), merge ? tr("Merged with the card.") : tr("Synced with the card."));
}

// -1: cancel, 0: sync, 1: merge. Asked when the other side does not look like last time.
int MainWindow::askMerge(const QStringList &odd, const QString &what)
{
    if (odd.isEmpty()) {
        return 0;
    }
    QMessageBox box(QMessageBox::Question, tr("Sync"),
                    tr("%1 does not look like the one synced last time (%2). It may be another "
                       "one, or one restored from an old backup.")
                        .arg(what, odd.join(", ")),
                    QMessageBox::NoButton, this);
    box.setInformativeText(tr("<b>Merge</b> copies what is missing on each side and deletes "
                              "nothing. <b>Sync</b> also deletes, on the PC, what is no longer "
                              "there."));
    QPushButton *mergeBtn = box.addButton(tr("Merge"), QMessageBox::AcceptRole);
    QPushButton *syncBtn = box.addButton(tr("Sync"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(mergeBtn);
    box.exec();
    if (box.clickedButton() == mergeBtn) {
        return 1;
    }
    return box.clickedButton() == syncBtn ? 0 : -1;
}

bool MainWindow::confirmSync(const SyncResult &plan, const QString &with, bool merge)
{
    if (!plan.changes()) {
        return true; // nothing to agree to: what it found (or could not read) is said after
    }
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Before Syncing"));
    dlg.setObjectName("sync-plan");
    auto *lay = new QVBoxLayout(&dlg);
    auto *head = new QLabel(merge ? tr("The first sync with %1 only adds: nothing is deleted.").arg(with)
                                  : tr("This is what syncing with %1 will do.").arg(with),
                            &dlg);
    head->setWordWrap(true);
    lay->addWidget(head);
    auto *tree = new QTreeWidget(&dlg);
    tree->setColumnCount(2);
    tree->setHeaderLabels({tr("Record"), tr("In")});
    tree->setRootIsDecorated(true);
    const QList<QPair<SyncStep::What, QString>> groups = {
        {SyncStep::DeleteOnCard, tr("Delete on the Almanac (deleted on the PC)")},
        {SyncStep::DeleteOnPc, tr("Delete on the PC (deleted on the Almanac)")},
        {SyncStep::KeepBoth, merge ? tr("Different on both: keep both versions") : tr("Changed on both: keep both versions")},
        {SyncStep::ToCard, tr("Copy to the Almanac")},
        {SyncStep::ToPc, tr("Copy to the PC")},
    };
    for (const auto &g : groups) {
        QTreeWidgetItem *top = nullptr;
        int n = 0;
        for (const SyncStep &st : plan.steps) {
            if (st.what != g.first) {
                continue;
            }
            if (!top) {
                top = new QTreeWidgetItem(tree);
                QFont b = top->font(0);
                b.setBold(true);
                top->setFont(0, b);
                top->setFirstColumnSpanned(true);
                if (g.first == SyncStep::DeleteOnCard || g.first == SyncStep::DeleteOnPc) {
                    top->setForeground(0, Theme::errorColor());
                }
            }
            new QTreeWidgetItem(top, {st.title.isEmpty() ? tr("(untitled)") : st.title, st.kind});
            n++;
        }
        if (top) {
            top->setText(0, QString("%1: %2").arg(g.second).arg(n));
            top->setExpanded(n <= 50);
        }
    }
    tree->header()->setStretchLastSection(false);
    tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    lay->addWidget(tree, 1);
    if (!plan.errors.isEmpty()) {
        auto *bad = new QLabel(tr("Not synced: ") + plan.errors.join("\n"), &dlg);
        bad->setWordWrap(true);
        lay->addWidget(bad);
    }
    auto *again = new QCheckBox(tr("Show this before every sync"), &dlg);
    again->setChecked(true);
    lay->addWidget(again);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    buttons->button(QDialogButtonBox::Ok)->setText(merge ? tr("Merge") : tr("Sync"));
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    lay->addWidget(buttons);
    dlg.resize(560, 420);
    if (dlg.exec() != QDialog::Accepted) {
        return false;
    }
    if (!again->isChecked()) {
        QSettings().setValue("sync/preview", false);
    }
    return true;
}

void MainWindow::showSyncResult(const SyncResult &r, const QString &title, const QString &head)
{
    QString summary;
    if (r.changes() == 0) {
        summary = tr("Everything was already the same on both sides.");
    } else {
        QStringList parts;
        if (r.toCard) {
            parts << tr("Copied to the Almanac: %1").arg(r.toCard);
        }
        if (r.toPc) {
            parts << tr("Copied to the PC: %1").arg(r.toPc);
        }
        if (r.deletedCard) {
            parts << tr("Deleted on the Almanac: %1").arg(r.deletedCard);
        }
        if (r.deletedPc) {
            parts << tr("Deleted on the PC: %1").arg(r.deletedPc);
        }
        if (r.conflicts) {
            parts << tr("Changed on both sides, both versions kept: %1").arg(r.conflicts);
        }
        summary = parts.join("\n");
    }
    QMessageBox *box = new QMessageBox(r.ok() ? QMessageBox::Information : QMessageBox::Warning,
                                       title, head + "\n\n" + summary, QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    if (!r.ok()) {
        box->setInformativeText(tr("Some data could not be synced:\n") + r.errors.join("\n"));
    }
    if (!r.log.isEmpty()) {
        box->setDetailedText(r.log.join("\n"));
    }
    box->open();
}

// ---- Import and export ---------------------------------------------------------------

void MainWindow::importFiles(QStringList files)
{
    Card &c = Card::instance();
    if (!c.isOpen() || !leaveTab()) {
        return;
    }
    QSettings s;
    if (files.isEmpty()) {
        files = QFileDialog::getOpenFileNames(this, tr("Import Files"), s.value("transfer/in").toString(),
                                              transfer::importFilter());
    }
    if (files.isEmpty()) {
        static_cast<Tab *>(tabs_->currentWidget())->activate(true);
        return;
    }
    s.setValue("transfer/in", QFileInfo(files.first()).absolutePath());
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QStringList lines, problems, details;
    int added = 0, updated = 0, unchanged = 0;
    QStringList names;
    for (const QString &f : files) {
        names << QFileInfo(f).fileName();
    }
    auto note = std::make_unique<History::Change>(
        tr("Import of %1").arg(names.size() == 1 ? names[0] : tr("%1 files").arg(names.size())),
        QList<Card::Data>{Card::DateBook, Card::Address, Card::ToDo, Card::Memos});
    for (const QString &f : files) {
        transfer::ImportResult r = transfer::importFile(c.root(), f);
        QString name = QFileInfo(f).fileName();
        added += r.added;
        updated += r.updated;
        unchanged += r.unchanged;
        if (!r.ok()) {
            problems << name + ": " + r.errors.join(" ");
        }
        details << tr("%1: %2 new, %3 updated, %4 already here").arg(name).arg(r.added).arg(r.updated).arg(r.unchanged);
        for (const QString &n : r.notes) {
            details << "  " + n;
        }
    }
    note.reset();
    QApplication::restoreOverrideCursor();
    static_cast<Tab *>(tabs_->currentWidget())->activate(true);
    if (added || updated) {
        lines << tr("New: %1").arg(added);
        if (updated) {
            lines << tr("Updated: %1").arg(updated);
        }
    }
    if (unchanged) {
        lines << tr("Already here, unchanged: %1").arg(unchanged);
    }
    if (lines.isEmpty() && problems.isEmpty()) {
        lines << tr("The files held nothing to import.");
    }
    statusBar()->showMessage(counted(int(files.size()), tr("Imported 1 file."), tr("Imported %1 files.")));
    auto *box = new QMessageBox(problems.isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
                                tr("Import"),
                                counted(int(files.size()), tr("Imported 1 file."), tr("Imported %1 files.")) + "\n\n" + lines.join("\n"),
                                QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    if (!problems.isEmpty()) {
        box->setInformativeText(tr("Some files could not be imported:\n") + problems.join("\n"));
    }
    box->setDetailedText(details.join("\n"));
    box->open();
}

void MainWindow::exportData(const QString &dirArg)
{
    Card &c = Card::instance();
    if (!c.isOpen() || !leaveTab()) {
        return;
    }
    auto reactivate = qScopeGuard([this] { static_cast<Tab *>(tabs_->currentWidget())->activate(true); });
    QSettings s;
    transfer::ExportOptions opt;
    QString dir = dirArg;
    if (dir.isEmpty()) {
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Export"));
        auto *lay = new QVBoxLayout(&dlg);
        auto *what = new QGroupBox(tr("Save as files other programs read:"), &dlg);
        auto *wl = new QVBoxLayout(what);
        struct Choice {
            QCheckBox *box;
            bool *flag;
            const char *key;
        };
        QList<Choice> choices = {
            {new QCheckBox(tr("Calendar (.ics): Google Calendar, Outlook, Thunderbird, Apple"), what),
             &opt.calendar, "calendar"},
            {new QCheckBox(tr("Contacts (.vcf): Google Contacts, Thunderbird, Apple"), what), &opt.contactsVcf,
             "vcf"},
            {new QCheckBox(tr("Contacts for Outlook (.csv)"), what), &opt.contactsCsv, "csv"},
            {new QCheckBox(tr("To-dos as tasks (.ics): Thunderbird"), what), &opt.todos, "todos"},
            {new QCheckBox(tr("Memos as text files (a folder of .txt files)"), what), &opt.memos, "memos"},
        };
        for (const Choice &ch : choices) {
            ch.box->setChecked(s.value(QString("transfer/") + ch.key, true).toBool());
            wl->addWidget(ch.box);
        }
        lay->addWidget(what);
        auto *priv = new QCheckBox(tr("Leave out private records"), &dlg);
        priv->setChecked(s.value("transfer/skipPrivate", false).toBool());
        lay->addWidget(priv);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        buttons->button(QDialogButtonBox::Ok)->setText(tr("Choose Folder…"));
        connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        lay->addWidget(buttons);
        if (dlg.exec() != QDialog::Accepted) {
            return;
        }
        for (const Choice &ch : choices) {
            *ch.flag = ch.box->isChecked();
            s.setValue(QString("transfer/") + ch.key, *ch.flag);
        }
        opt.skipPrivate = priv->isChecked();
        s.setValue("transfer/skipPrivate", opt.skipPrivate);
        if (transfer::exportNames(opt).isEmpty()) {
            return;
        }
        dir = QFileDialog::getExistingDirectory(this, tr("Export into which folder?"),
                                                s.value("transfer/out", QDir::homePath()).toString());
        if (dir.isEmpty()) {
            return;
        }
        QStringList there;
        for (const QString &n : transfer::exportNames(opt)) {
            if (QFileInfo::exists(dir + "/" + n)) {
                there << n;
            }
        }
        if (!there.isEmpty() &&
            QMessageBox::question(this, tr("Export"),
                                  tr("Replace these in %1?\n\n%2").arg(dir, there.join("\n"))) != QMessageBox::Yes) {
            return;
        }
        s.setValue("transfer/out", dir);
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QStringList errors;
    QStringList written = transfer::exportTo(c.root(), dir, opt, &errors);
    QApplication::restoreOverrideCursor();
    QStringList names;
    for (const QString &w : written) {
        names << QFileInfo(w).fileName();
    }
    statusBar()->showMessage(tr("Exported to %1.").arg(dir));
    auto *box = new QMessageBox(errors.isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
                                tr("Export"), tr("Saved in %1:\n\n%2").arg(dir, names.join("\n")),
                                QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    if (!errors.isEmpty()) {
        box->setInformativeText(errors.join("\n"));
    }
    QPushButton *show = box->addButton(tr("Show Folder"), QMessageBox::ActionRole);
    box->setEscapeButton(QMessageBox::Ok);
    connect(show, &QPushButton::clicked, this, [dir] { QDesktopServices::openUrl(QUrl::fromLocalFile(dir)); });
    box->open();
}

// ---- Sync over PDA Link (Bluetooth, or the simulator) ----------------------------------

void MainWindow::syncOverBluetooth(bool choose)
{
    if (!Card::instance().isOpen()) {
        return;
    }
    QBluetoothDeviceInfo dev = choose ? QBluetoothDeviceInfo() : DevicePicker::remembered();
    if (!dev.isValid()) {
        DevicePicker picker(this);
        if (picker.exec() != QDialog::Accepted || !picker.device().isValid()) {
            return;
        }
        dev = picker.device();
        DevicePicker::remember(dev);
    }
    QString key = dev.address().isNull() ? dev.deviceUuid().toString() : dev.address().toString();
    if (!syncOverLink(new BleLinkTransport(dev), "ble:" + key, DevicePicker::label(dev)) && !choose) {
        if (QMessageBox::question(this, tr("Bluetooth Sync"),
                                  tr("Look for your Almanac again (or choose another one)?")) ==
            QMessageBox::Yes) {
            syncOverBluetooth(true);
        }
    }
}

void MainWindow::syncOverWifi(bool choose)
{
    if (!Card::instance().isOpen()) {
        return;
    }
    wifilink::Pairing p;
    if (choose || !WifiPicker::remembered(&p)) {
        WifiPicker picker(this);
        if (picker.exec() != QDialog::Accepted) {
            return;
        }
        p = picker.chosen();
    }
    QString label = p.name.isEmpty() ? p.host : p.name;
    if (!syncOverLink(new wifilink::Transport(p), "wifi:" + QString::fromLatin1(p.deviceId), label, true) &&
        !choose) {
        if (QMessageBox::question(this, tr("Wi-Fi Sync"),
                                  tr("Look for your Almanac on the network again (or pair another one)?")) ==
            QMessageBox::Yes) {
            syncOverWifi(true);
        }
    }
}

bool MainWindow::syncOverLink(LinkTransport *transport, const QString &deviceKey, const QString &label, bool wifi)
{
    const QString title = wifi ? tr("Wi-Fi Sync") : tr("Bluetooth Sync");
    Card &c = Card::instance();
    transport->setParent(this);
    auto done = qScopeGuard([transport] { transport->deleteLater(); });
    if (!c.isOpen() || !leaveTab()) {
        return true;
    }
    auto reactivate = qScopeGuard([this] { static_cast<Tab *>(tabs_->currentWidget())->activate(true); });
    // One mirror and sync state per device and PC copy, in the app's own folder.
    QString key = QCryptographicHash::hash((deviceKey + "|" + QDir(c.root()).canonicalPath()).toUtf8(),
                                           QCryptographicHash::Sha1)
                      .toHex()
                      .left(16);
    QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/link/" + key;

    QProgressDialog progress(tr("Connecting to %1…").arg(label), tr("Cancel"), 0, 0, this);
    progress.setWindowTitle(title);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setMinimumWidth(380);
    progress.show();
    QApplication::processEvents();
    auto step = [&progress](const QString &text) {
        progress.setLabelText(text);
        QApplication::processEvents();
        return !progress.wasCanceled();
    };

    LinkClient client(transport);
    QString why;
    if (!client.open(20000, &why)) {
        progress.close();
        QMessageBox::warning(this, title, tr("Could not connect to %1.\n\n%2").arg(label, why));
        return false;
    }
    LinkSync ls(&client, c.root(), dir);
    step(tr("Waiting for the Almanac to open its sync screen…"));
    const QString me = tr("Almanac Desktop on %1").arg(QHostInfo::localHostName());
    if (!ls.start(me, &why) || !ls.pull(step, &why)) {
        ls.finish();
        client.close();
        progress.close();
        QMessageBox::warning(this, title, tr("The sync did not start.\n\n%1").arg(why));
        return true;
    }
    bool merge = ls.firstSync() || ls.mergeNext();
    if (!merge) {
        progress.hide();
        int answer = askMerge(ls.unfamiliarKinds(), tr("This Almanac's data"));
        if (answer < 0) {
            ls.finish();
            client.close();
            return true;
        }
        merge = answer == 1;
        progress.show();
    }
    if (QSettings().value("sync/preview", true).toBool()) {
        progress.hide();
        if (!confirmSync(ls.plan(merge), ls.deviceName().isEmpty() ? label : ls.deviceName(), merge)) {
            ls.finish();
            client.close();
            return true;
        }
        progress.show();
    }
    step(tr("Syncing…"));
    SyncResult r = ls.run(merge, step);
    History::instance().clear();
    ls.finish();
    saveDeviceSummary(&client, nullptr); // for the Device page
    client.close();
    progress.close();
    reactivate.dismiss();
    static_cast<Tab *>(tabs_->currentWidget())->activate(true);
    QString name = ls.deviceName().isEmpty() ? label : ls.deviceName();
    statusBar()->showMessage(wifi ? tr("Synced with %1 over Wi-Fi.").arg(name)
                                  : tr("Synced with %1 over Bluetooth.").arg(name));
    showSyncResult(r, title,
                   merge ? tr("Merged with %1.").arg(name) : tr("Synced with %1.").arg(name));
    return true;
}

// Asks the Almanac for its summary (os/docs/link.md "Device summary") and keeps it as the open
// folder's PDA/.device.json, where the Device page reads it.
bool MainWindow::saveDeviceSummary(LinkClient *client, QString *why)
{
    QString err;
    pdalink::Message m;
    if (!client->request({{"op", "device"}}, {}, &m, &err, 15000) || !m.ok() ||
        !DeviceTab::parse(m.body).valid) {
        if (why) {
            *why = err.isEmpty() ? tr("The Almanac did not send its summary (it may need a newer "
                                      "version of Almanac OS).")
                                 : err;
        }
        return false;
    }
    QDir().mkpath(Card::instance().root() + "/PDA");
    QSaveFile f(Card::instance().root() + "/PDA/.device.json");
    if (!f.open(QIODevice::WriteOnly) || f.write(m.body) != m.body.size() || !f.commit()) {
        if (why) {
            *why = f.errorString();
        }
        return false;
    }
    return true;
}

// Device ▸ Read from Almanac: over Wi-Fi to the Almanac paired there, else over Bluetooth.
void MainWindow::readDevice()
{
    if (!Card::instance().isOpen()) {
        return;
    }
    wifilink::Pairing p;
    LinkTransport *t = nullptr;
    QString label;
    if (WifiPicker::remembered(&p)) {
        t = new wifilink::Transport(p, this);
        label = p.name.isEmpty() ? p.host : p.name;
    } else if (DevicePicker::remembered().isValid()) {
        t = new BleLinkTransport(DevicePicker::remembered(), this);
        label = DevicePicker::label(DevicePicker::remembered());
    } else {
        QMessageBox::information(this, tr("Read from Almanac"),
                                 tr("Pair an Almanac first: File ▸ Choose or Pair Wi-Fi Almanac…, or "
                                    "File ▸ Choose Bluetooth Almanac…. A USB sync brings the summary "
                                    "too."));
        return;
    }
    auto done = qScopeGuard([t] { t->deleteLater(); });
    QApplication::setOverrideCursor(Qt::WaitCursor);
    statusBar()->showMessage(tr("Asking %1…").arg(label));
    LinkClient client(t);
    QString why;
    bool ok = client.open(15000, &why) && saveDeviceSummary(&client, &why);
    client.close();
    QApplication::restoreOverrideCursor();
    if (!ok) {
        statusBar()->clearMessage();
        QMessageBox::warning(this, tr("Read from Almanac"), tr("Could not read %1.\n\n%2").arg(label, why));
        return;
    }
    if (auto *d = qobject_cast<DeviceTab *>(tabs_->currentWidget())) {
        d->activate(true);
    }
    statusBar()->showMessage(tr("Read from %1.").arg(label));
}

// File ▸ Sync Accounts: every calendar and contacts account with the open folder (dav.h).
void MainWindow::syncAccounts()
{
    if (!Card::instance().isOpen()) {
        QMessageBox::information(this, tr("Sync Accounts"), tr("Open a card or folder first."));
        return;
    }
    QList<dav::Account> all = dav::accounts();
    if (all.isEmpty()) {
        DavAccountsDialog d(this);
        d.exec();
        all = dav::accounts();
        if (all.isEmpty()) {
            return;
        }
    }
    if (!leaveTab()) {
        return;
    }
    const QString root = Card::instance().root();
    const QString stateDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QStringList lines, problems;
    int changes = 0;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    for (dav::Account &a : all) {
        QString pw = a.password;
        if (pw.isEmpty()) {
            QApplication::restoreOverrideCursor();
            bool ok = false;
            pw = QInputDialog::getText(this, tr("Sync Accounts"), tr("The password for %1 (%2):").arg(a.name, a.user),
                                       QLineEdit::Password, {}, &ok);
            QApplication::setOverrideCursor(Qt::WaitCursor);
            if (!ok || pw.isEmpty()) {
                continue;
            }
        }
        statusBar()->showMessage(tr("Syncing with %1…").arg(a.name));
        QApplication::processEvents();
        dav::Result r = dav::sync(a, pw, root, stateDir, [this, &a](const QString &what) {
            statusBar()->showMessage(tr("Syncing with %1: %2").arg(a.name, what));
            QApplication::processEvents();
        });
        changes += r.up + r.down + r.deletedHere + r.deletedThere + r.conflicts;
        a.lastSync = QDateTime::currentSecsSinceEpoch();
        a.lastResult = r.errors.isEmpty() ? r.summary() : tr("problems: %1").arg(r.errors.join(" "));
        dav::save(&a);
        lines << a.name + ": " + r.summary();
        for (const QString &e : r.errors) {
            problems << a.name + ": " + e;
        }
    }
    QApplication::restoreOverrideCursor();
    History::instance().clear(); // the records changed underneath the undo steps
    Card::instance().useFolder({});
    if (lastTab_ >= 0) {
        static_cast<Tab *>(tabs_->currentWidget())->activate(true);
    }
    statusBar()->showMessage(tr("Accounts synced: %n change(s).", nullptr, changes));
    if (!problems.isEmpty()) {
        QMessageBox::warning(this, tr("Sync Accounts"), lines.join("\n") + "\n\n" + problems.join("\n"));
    }
}

QString MainWindow::backupFolder() const
{
    return QSettings().value("backup/folder", Backup::defaultFolder()).toString();
}

// The card to work on: `given`, or one the user picks (starting at the last card used).
// Empty if cancelled or it has no PDA folder (after saying so).
QString MainWindow::askCard(const QString &title, const QString &given)
{
    QString card = given;
    if (card.isEmpty()) {
        card = QFileDialog::getExistingDirectory(this, title, QSettings().value("sync/card").toString());
        if (card.isEmpty()) {
            return {};
        }
    }
    QString root = Card::findRoot(card);
    if (root.isEmpty()) {
        QMessageBox::warning(this, title,
                             tr("%1 has no Almanac data (no PDA folder). Choose the device's "
                                "card.")
                                 .arg(card));
        return {};
    }
    QSettings().setValue("sync/card", root);
    return root;
}

static QString filesText(int n)
{
    return n == 1 ? QObject::tr("1 file") : QObject::tr("%1 files").arg(n);
}

// Runs a backup with a progress window. Empty path if it failed (the user was told).
static BackupInfo backUpWithProgress(QWidget *parent, const QString &cardRoot, const QString &folder)
{
    QProgressDialog prog(QObject::tr("Backing up %1…").arg(cardRoot), QObject::tr("Cancel"), 0,
                         1000, parent);
    prog.setWindowModality(Qt::WindowModal);
    prog.setMinimumDuration(500);
    QString why;
    auto step = [&](qint64 done, qint64 total) {
        prog.setValue(total > 0 ? (int)(done * 1000 / total) : 1000);
        QApplication::processEvents();
        return !prog.wasCanceled();
    };
    BackupInfo b = CryptBackup::enabled() ? CryptBackup::create(cardRoot, folder, &why, step)
                                          : Backup::create(cardRoot, folder, &why, step);
    prog.reset();
    if (b.path.isEmpty()) {
        QMessageBox::warning(parent, QObject::tr("Back Up"),
                             QObject::tr("The card was not backed up.\n\n%1").arg(why));
    }
    return b;
}

void MainWindow::backUpCard(const QString &given)
{
    if (!leaveTab()) {
        return;
    }
    QString root = askCard(tr("Back up which card? (the card, or the folder that holds its "
                              "PDA folder)"),
                           given);
    if (root.isEmpty()) {
        return;
    }
    BackupInfo b = backUpWithProgress(this, root, backupFolder());
    if (b.path.isEmpty()) {
        return;
    }
    statusBar()->showMessage(tr("Backed up to %1.").arg(b.path));
    auto *box = new QMessageBox(QMessageBox::Information, tr("Back Up"),
                                (b.encrypted ? tr("The card is backed up, encrypted: %1, %2.")
                                             : tr("The card is backed up: %1, %2."))
                                    .arg(filesText(b.files), QLocale().formattedDataSize(b.bytes)),
                                QMessageBox::Ok, this);
    box->setInformativeText(b.path);
    QPushButton *show = box->addButton(tr("Show Folder"), QMessageBox::ActionRole);
    box->setEscapeButton(QMessageBox::Ok); /* else Esc, the close button and quitting are refused */
    box->setAttribute(Qt::WA_DeleteOnClose);
    connect(box, &QMessageBox::buttonClicked, this, [show, b](QAbstractButton *btn) {
        if (btn == show) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(b.encrypted ? QFileInfo(b.path).absolutePath() : b.path));
        }
    });
    box->open();
}

// Asks for a password (twice when `confirm`); empty if cancelled.
static QString askPassword(QWidget *parent, const QString &title, const QString &text, bool confirm)
{
    for (;;) {
        bool ok = false;
        QString pw = QInputDialog::getText(parent, title, text, QLineEdit::Password, {}, &ok);
        if (!ok || pw.isEmpty()) {
            return {};
        }
        if (!confirm) {
            return pw;
        }
        QString again = QInputDialog::getText(parent, title, QObject::tr("Type it again:"), QLineEdit::Password, {}, &ok);
        if (!ok) {
            return {};
        }
        if (again == pw) {
            return pw;
        }
        QMessageBox::warning(parent, title, QObject::tr("The two passwords were not the same. Try again."));
    }
}

void MainWindow::setBackupEncryption(bool on)
{
    const QString title = tr("Encrypt Backups");
    if (on) {
        if (QMessageBox::information(this, title,
                                     tr("From now on each backup is one file that only your backup "
                                        "password opens, here or on any computer with Almanac "
                                        "Desktop.\n\nKeep the password safe: nobody can open the "
                                        "backups without it, not even us. Backups are made without "
                                        "asking for it; restoring asks."),
                                     QMessageBox::Ok | QMessageBox::Cancel) != QMessageBox::Ok) {
            encryptAct_->setChecked(false);
            return;
        }
        QString pw = askPassword(this, title, tr("A password for the backups:"), true);
        QString why;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        bool made = !pw.isEmpty() && CryptBackup::enable(pw, &why);
        QApplication::restoreOverrideCursor();
        if (!made) {
            if (!why.isEmpty()) {
                QMessageBox::warning(this, title, why);
            }
            encryptAct_->setChecked(false);
            return;
        }
        statusBar()->showMessage(tr("Backups will be encrypted."));
    } else {
        if (QMessageBox::question(this, title,
                                  tr("Make plain backups again? The encrypted backups made so far "
                                     "still open with their password.")) != QMessageBox::Yes) {
            encryptAct_->setChecked(true);
            return;
        }
        CryptBackup::disable();
        statusBar()->showMessage(tr("Backups will be plain folders."));
    }
    passwordAct_->setEnabled(CryptBackup::enabled());
}

void MainWindow::changeBackupPassword()
{
    const QString title = tr("Change Backup Password");
    QString old = askPassword(this, title, tr("The backup password now:"), false);
    if (old.isEmpty()) {
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    bool right = CryptBackup::checkPassword(old);
    QApplication::restoreOverrideCursor();
    if (!right) {
        QMessageBox::warning(this, title, tr("That is not the backup password."));
        return;
    }
    QString pw = askPassword(this, title, tr("The new password:"), true);
    QString why;
    if (pw.isEmpty()) {
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    bool changed = CryptBackup::changePassword(old, pw, &why);
    QApplication::restoreOverrideCursor();
    if (!changed) {
        QMessageBox::warning(this, title, why);
        return;
    }
    QMessageBox::information(this, title,
                             tr("The password is changed for new backups. Backups made before open "
                                "with the password they were made under."));
}

// The open folder may be the card that was just replaced: show what is there now.
void MainWindow::afterCardChanged(const QString &cardRoot)
{
    Card &c = Card::instance();
    if (c.isOpen() && QDir(c.root()).canonicalPath() == QDir(cardRoot).canonicalPath()) {
        History::instance().clear();
        c.useFolder({});
    }
    if (c.isOpen() && lastTab_ >= 0) {
        static_cast<Tab *>(tabs_->currentWidget())->activate(true);
    }
}

void MainWindow::restoreBackup(const QString &given)
{
    if (!leaveTab()) {
        return;
    }
    // Choose the backup.
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Restore from Backup"));
    auto *lay = new QVBoxLayout(&dlg);
    auto *where = new QLabel(&dlg);
    where->setWordWrap(true);
    auto *list = new QListWidget(&dlg);
    auto *buttons = new QDialogButtonBox(&dlg);
    QPushButton *ok = buttons->addButton(tr("Restore…"), QDialogButtonBox::AcceptRole);
    QPushButton *other = buttons->addButton(tr("Other Folder…"), QDialogButtonBox::ActionRole);
    buttons->addButton(QDialogButtonBox::Cancel);
    lay->addWidget(where);
    lay->addWidget(list);
    lay->addWidget(buttons);
    dlg.resize(520, 360);
    QString folder = backupFolder();
    QList<BackupInfo> backups;
    auto fill = [&] {
        backups = Backup::list(folder) + CryptBackup::list(folder);
        std::sort(backups.begin(), backups.end(),
                  [](const BackupInfo &a, const BackupInfo &b) { return a.when > b.when; });
        list->clear();
        for (const BackupInfo &b : backups) {
            auto *item = new QListWidgetItem(
                tr("%1  —  %2, %3%4")
                    .arg(QLocale().toString(b.when, QLocale::ShortFormat), filesText(b.files),
                         QLocale().formattedDataSize(b.bytes), b.encrypted ? tr(", encrypted") : QString()),
                list);
            item->setToolTip(b.encrypted ? b.path : tr("From %1\n%2").arg(b.source, b.path));
        }
        where->setText(backups.isEmpty() ? tr("No backups in %1.").arg(folder)
                                         : tr("Backups in %1, newest first:").arg(folder));
        list->setCurrentRow(0);
        ok->setEnabled(!backups.isEmpty());
    };
    fill();
    connect(other, &QPushButton::clicked, &dlg, [&] {
        QString d = QFileDialog::getExistingDirectory(&dlg, tr("Backups in which folder?"), folder);
        if (!d.isEmpty()) {
            folder = d;
            fill();
        }
    });
    connect(list, &QListWidget::itemDoubleClicked, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted || list->currentRow() < 0) {
        return;
    }
    BackupInfo b = backups.value(list->currentRow());
    QString password;
    if (b.encrypted) {
        password = askPassword(this, tr("Restore from Backup"), tr("The password of this backup:"), false);
        if (password.isEmpty()) {
            return;
        }
        QApplication::setOverrideCursor(Qt::WaitCursor);
        bool opens = CryptBackup::opens(b.path, password);
        QApplication::restoreOverrideCursor();
        if (!opens) {
            QMessageBox::warning(this, tr("Restore from Backup"),
                                 tr("That password does not open this backup. (After a password "
                                    "change, older backups still take the old one.)"));
            return;
        }
    }

    // Onto which card, after asking.
    QString root = askCard(tr("Restore onto which card?"), given);
    if (root.isEmpty()) {
        return;
    }
    if (QMessageBox::warning(this, tr("Restore from Backup"),
                             tr("Replace everything in the PDA folder of %1 with the backup "
                                "from %2?\n\nThe card's data as it is now is backed up first.")
                                 .arg(root, QLocale().toString(b.when, QLocale::ShortFormat)),
                             QMessageBox::Yes | QMessageBox::Cancel,
                             QMessageBox::Cancel) != QMessageBox::Yes) {
        return;
    }
    BackupInfo before = backUpWithProgress(this, root, backupFolder());
    if (before.path.isEmpty()) {
        return; /* never replace data that could not be backed up */
    }
    Card::instance().useFolder({}); /* nothing loaded from the card while it changes */
    QProgressDialog prog(tr("Restoring…"), tr("Cancel"), 0, 1000, this);
    prog.setWindowModality(Qt::WindowModal);
    prog.setMinimumDuration(500);
    QString why;
    auto rstep = [&](qint64 n, qint64 total) {
        prog.setValue(total > 0 ? (int)(n * 1000 / total) : 1000);
        QApplication::processEvents();
        return !prog.wasCanceled();
    };
    bool done = b.encrypted ? CryptBackup::restore(b.path, password, root, &why, rstep)
                            : Backup::restore(b.path, root, &why, rstep);
    prog.reset();
    afterCardChanged(root);
    if (!done) {
        QMessageBox::warning(this, tr("Restore from Backup"),
                             tr("The card was not changed.\n\n%1").arg(why));
        return;
    }
    QSettings().setValue("sync/merge-next/" + QString(QCryptographicHash::hash(
                             QDir(root).canonicalPath().toUtf8(), QCryptographicHash::Sha1)
                                                           .toHex()
                                                           .left(16)),
                         true);
    statusBar()->showMessage(tr("Restored %1 from %2.").arg(root, b.path));
    auto *box = new QMessageBox(QMessageBox::Information, tr("Restore from Backup"),
                                tr("The card now holds the backup from %1.")
                                    .arg(QLocale().toString(b.when, QLocale::ShortFormat)),
                                QMessageBox::Ok, this);
    box->setInformativeText(tr("What was on the card before is in %1. The next sync with "
                               "this card is a merge: it copies what is missing on each side "
                               "and deletes nothing.")
                                .arg(before.path));
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->open();
}

void MainWindow::manageApps(const QString &given, const QString &app)
{
    if (!Card::instance().isOpen() || !leaveTab()) {
        return;
    }
    QString root = askCard(tr("Which card's apps? (the card, or the folder that holds its PDA "
                              "folder)"),
                           given);
    if (root.isEmpty()) {
        return;
    }
    AppsDialog dlg(root, this);
    if (!app.isEmpty()) {
        QTimer::singleShot(0, &dlg, [&] { dlg.installFrom(app); });
    }
    dlg.exec();
    afterCardChanged(root);
}

void MainWindow::openStore(const QString &given, const QString &tab)
{
    QString root = Card::findRoot(given.isEmpty() && Card::instance().isOpen() ? Card::instance().root() : given);
    StoreWindow w(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation), root, this);
    w.start(true);
    QString t = tab.section(':', 0, 0), id = tab.section(':', 1);
    if (!t.isEmpty() || !id.isEmpty()) {
        connect(w.client(), &StoreClient::refreshed, &w, [&w, t, id]() {
            w.setTab(t == "installed" ? StoreWindow::TabInstalled
                     : t == "updates" ? StoreWindow::TabUpdates
                                      : StoreWindow::TabApps);
            const QList<StoreEntry> &apps = w.client()->apps();
            for (int i = 0; i < apps.size() && !id.isEmpty(); i++) {
                if (QString::fromUtf8(apps[i].app.id) == id) {
                    w.openEntry(i);
                    break;
                }
            }
        }, Qt::SingleShotConnection);
    }
    w.exec();
    if (!w.card().isEmpty()) {
        afterCardChanged(w.card());
    }
}

void MainWindow::chooseCard()
{
    QString start = Card::instance().isOpen() ? Card::instance().root()
                                              : QSettings().value("card/last").toString();
    QString dir = QFileDialog::getExistingDirectory(
        this, tr("Open the card (or the folder that holds its PDA folder)"), start);
    if (!dir.isEmpty()) {
        openCard(dir);
    }
}

// Encrypted private records (the OS's docs/private.md): the device's own code opens them once the
// key is unlocked here, and seals them again as they are saved. The key stays in memory only.
void MainWindow::showSeal()
{
    const bool on = Card::instance().isOpen() && seal_enabled();
    unlockAct_->setVisible(on && !seal_ready());
    lockAct_->setVisible(on && seal_ready());
    sealLabel_->setText(!on ? QString() : seal_ready() ? tr("Private records unlocked") : tr("🔒 Private records locked"));
    sealLabel_->setVisible(on);
}

void MainWindow::unlockPrivate()
{
    if (!Card::instance().isOpen() || !seal_enabled() || seal_ready() || !leaveTab()) {
        showSeal();
        return;
    }
    QString note = tr("The private records on this card are encrypted. Type the Almanac's Security password, "
                      "or the 24-letter recovery code:");
    for (;;) {
        bool ok = false;
        const QString pw = QInputDialog::getText(this, tr("Unlock Private Records"), note, QLineEdit::Password, {}, &ok);
        if (!ok || pw.isEmpty()) {
            return;
        }
        const QByteArray p = pw.toUtf8();
        QApplication::setOverrideCursor(Qt::WaitCursor);
        const bool opened = seal_unlock_password(p.constData()) || seal_unlock_code(p.constData());
        QApplication::restoreOverrideCursor();
        if (opened) {
            break;
        }
        note = tr("That does not open them. Type the Security password, or the recovery code:");
    }
    showSeal();
    statusBar()->showMessage(tr("Private records unlocked until you lock them or close Almanac Desktop."), 5000);
    reload();
}

void MainWindow::lockPrivate()
{
    if (!leaveTab()) {
        return;
    }
    seal_forget();
    showSeal();
    reload();
}

void MainWindow::reload()
{
    if (!Card::instance().isOpen()) {
        return;
    }
    showSeal();
    auto *tab = static_cast<Tab *>(tabs_->currentWidget());
    if (tab->leave()) {
        tab->activate(true);
    }
}

void MainWindow::tabChanged(int index)
{
    if (!Card::instance().isOpen() || index == lastTab_) {
        return;
    }
    if (lastTab_ >= 0 && !static_cast<Tab *>(tabs_->widget(lastTab_))->leave()) {
        QSignalBlocker block(tabs_);
        tabs_->setCurrentIndex(lastTab_);
        return;
    }
    lastTab_ = index;
    // Another data set took over the shared memory: always load it afresh.
    static_cast<Tab *>(tabs_->widget(index))->activate(true);
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    if (Card::instance().isOpen() && lastTab_ >= 0 &&
        !static_cast<Tab *>(tabs_->widget(lastTab_))->leave()) {
        e->ignore();
        return;
    }
    QSettings().setValue("window/geometry", saveGeometry());
    e->accept();
}
