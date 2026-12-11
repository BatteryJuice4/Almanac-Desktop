// storewindow.h — File ▸ App Store…: the apps of the user's store sources (storeclient.h),
// an app's page, and installing, updating or removing apps on a card.
#pragma once

#include <QDialog>
#include <QHash>
#include <QImage>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTextBrowser;
class StoreClient;

class StoreWindow : public QDialog
{
    Q_OBJECT
  public:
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

  private:
    void fill();         // the list, from the client's apps and the card's
    void showApp(int i); // the page on the right
    void installSelected();
    void removeSelected();
    void manageSources();
    void addSource();
    void chooseCard();
    void readCard(); // installed versions
    int selected() const;

    StoreClient *client_;
    QString card_;
    QHash<QString, QString> installed_; // id -> version on the card
    QHash<QString, QString> from_;      // id -> the source it came from (the card's record)
    QHash<QString, QImage> icons_;      // icon sha256 hex -> icon
    QHash<int, QString> desc_;          // app entry -> its description, once fetched
    QLineEdit *search_;
    QCheckBox *updatesOnly_;
    QListWidget *list_;
    QTextBrowser *page_;
    QPushButton *install_, *remove_, *refresh_;
    QLabel *status_, *cardLabel_;
};
