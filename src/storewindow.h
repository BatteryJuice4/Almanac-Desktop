// storewindow.h — File ▸ App Store…: the apps of the user's store sources (storeclient.h)
// in three tabs like the device's Store (os/docs/store.md): Apps (search), Installed (the
// card's apps and where each came from) and Updates (an Update button on each, Update
// All). An app's page: Install / Update, the version and the source to install from,
// size, permissions, what's new (shown on a click) and the description; Remove.
#pragma once

#include <QDialog>
#include <QHash>
#include <QImage>
#include <QList>

#include "storeclient.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTabBar;
class QTextBrowser;

class StoreWindow : public QDialog
{
    Q_OBJECT
  public:
    enum Tab { TabApps, TabInstalled, TabUpdates };
    // cardRoot: the card to install on (may be empty: chosen when needed).
    StoreWindow(const QString &dataDir, const QString &cardRoot, QWidget *parent = nullptr);
    QString card() const
    {
        return card_;
    }
    StoreClient *client() const
    {
        return client_;
    }
    // Shows the sources' cached lists (and gets them again if `refresh`).
    void start(bool refresh);
    void setTab(Tab t);
    // Shows an app's page (an entry of client()->apps()), as a click in the list does.
    void openEntry(int i);

  private:
    void fill();         // the list for the tab
    void showApp(int i); // the page on the right
    void drawPage();
    void installChosen();
    void updateEntries(const QList<int> &entries, bool ask);
    void nextInQueue();
    void removeShown();
    void manageSources();
    void addSource();
    void chooseCard();
    void readCard(); // installed versions and origins
    int pick(const QString &id) const;
    bool isUpdate(int i) const;
    QList<int> updates() const;
    QPixmap iconFor(int i);
    int selected() const;

    StoreClient *client_;
    QString card_;
    QHash<QString, QString> installed_; // id -> version on the card
    QHash<QString, QString> names_;     // id -> its name on the card
    QHash<QString, QString> from_;      // id -> the source it came from (the card's record)
    QHash<QString, QImage> icons_;      // icon sha256 hex -> icon
    QHash<int, StorePage> pages_;       // app entry -> its page, once fetched
    QHash<int, QString> pageErr_;
    int shown_ = -1;
    bool showNew_ = false;
    QList<int> queue_; // entries being updated one after another
    int queueDone_ = 0;
    QStringList queueFailed_;

    QTabBar *tabs_;
    QLineEdit *search_;
    QListWidget *list_;
    QPushButton *updateAll_;
    QLabel *head_;
    QPushButton *install_, *remove_, *refresh_;
    QComboBox *version_, *source_;
    QLabel *sourceLabel_;
    QTextBrowser *page_;
    QLabel *status_, *cardLabel_;
};
