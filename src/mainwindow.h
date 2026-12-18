// mainwindow.h — Almanac Desktop's window: one tab per app, on the card that is open.
#pragma once

#include <QMainWindow>

class QAction;
class QLineEdit;
class QStackedWidget;
class QTabWidget;
class QTimer;
class Finder;
class FinderPage;
class Tab;
class LinkTransport;
class LinkClient;
struct SyncResult;

class MainWindow : public QMainWindow
{
    Q_OBJECT
  public:
    void reload(); // the current tab read again from the card
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    // Opens a card or folder; false (after telling the user) if it has no Almanac data.
    bool openCard(const QString &folder, bool ask = true);
    // Syncs the open folder (the PC's copy) with a card; asks for the card if empty.
    void syncWithCard(const QString &card = {});
    // Backs a card's PDA folder up; asks for the card if empty.
    void backUpCard(const QString &card = {});
    // Lists the backups and restores the chosen one onto a card (asked for if empty).
    void restoreBackup(const QString &card = {});
    // The Apps on Card window for a card (asked for if empty); installs `app` first if set.
    void manageApps(const QString &card = {}, const QString &app = {});
    // File > App Store…: installing on `card`, or the open card.
    // tab: "apps", "installed" or "updates", optionally ":ID" to show that app's page.
    void openStore(const QString &card = {}, const QString &tab = {});
    // Syncs the open folder with the Almanac used last over Bluetooth (`choose`, or none
    // yet: find one first).
    void syncOverBluetooth(bool choose);
    void syncOverWifi(bool choose);
    void readDevice();
    void syncAccounts();
    void showSeal();
    void unlockPrivate();
    void lockPrivate();
    void setBackupEncryption(bool on);
    void changeBackupPassword();
    bool saveDeviceSummary(LinkClient *client, QString *why);
    // Syncs over a PDA Link connection (taken over); `deviceKey` names the device's sync
    // state. False if it could not connect.
    bool syncOverLink(LinkTransport *transport, const QString &deviceKey, const QString &label,
                      bool wifi = false);
    // Imports files into the open folder (asks for them if empty).
    void importFiles(QStringList files = {});
    // Exports the open folder's data (asks what and where if `dir` is empty; else all).
    void exportData(const QString &dir = {});
    // Types into the search field (for screenshots and tests).
    void findEverywhere(const QString &text);

  protected:
    void closeEvent(QCloseEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;

  private:
    void chooseCard();
    void print();
    void cleanUpContacts();
    void whatChanged();
    void tabChanged(int index);
    bool leaveTab();
    QString askCard(const QString &title, const QString &given);
    QString backupFolder() const;
    void afterCardChanged(const QString &cardRoot);
    int askMerge(const QStringList &odd, const QString &what);
    void undo(bool redo);
    void showUndo();
    void search();
    void endSearch();
    void openFound(int kind, const QString &id);
    // What the sync will do, for the user to agree to. False: they cancelled.
    bool confirmSync(const SyncResult &plan, const QString &with, bool merge);
    void showSyncResult(const SyncResult &r, const QString &title, const QString &head);

    QTabWidget *tabs_;
    int lastTab_ = -1;
    QAction *syncAct_;
    QAction *linkAct_;
    QAction *wifiAct_;
    QAction *encryptAct_;
    QAction *davAct_;
    QAction *unlockAct_, *lockAct_;
    class QLabel *sealLabel_ = nullptr;
    QAction *passwordAct_;
    QAction *importAct_;
    QAction *exportAct_;
    QAction *printAct_;
    QAction *cleanAct_;
    QAction *changesAct_;
    QAction *undoAct_, *redoAct_;
    QStackedWidget *center_;
    QLineEdit *find_;
    QTimer *findTimer_;
    FinderPage *found_;
    Finder *finder_ = nullptr; // what it read, while the search is open
};
