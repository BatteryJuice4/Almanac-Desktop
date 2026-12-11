// storeclient.h — app store sources on the PC (os/docs/store.md), checked with the device's
// own code: addresses (store_source_url), key fingerprints, index signatures and the
// index itself (os/store_idx.c), version order, and installing (os/pkgzip.c via
// Apps::installFile).
//
// Like the device's Store: a source is added after its key's fingerprint is shown and
// trusted, and its key is pinned from then on. Each source's index is checked when it
// arrives and again when read back from the cache; a list its key didn't sign is refused
// and the last good one kept. An app's page, icon and package must match the SHA-256 in
// the signed index. Updates come only from the source an app was installed from.
//
// Kept in the app's data folder (never on the card): store.json (sources, and where each
// app came from) and store-cache/ (each source's last good index and signature).
#pragma once

#include <QByteArray>
#include <QImage>
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <functional>

extern "C" {
#include "os/store_idx.h"
}

class QNetworkAccessManager;

struct StoreSource {
    QString name, url; // url: a base URL ending in '/'
    QByteArray key;    // 32 bytes
};

struct StoreEntry {
    store_app_t app;
    int source = 0; // index in sources()
};

class StoreClient : public QObject
{
    Q_OBJECT
  public:
    static constexpr int kAppsMax = 400;
    static constexpr qint64 kIndexMax = 256 * 1024, kPageMax = 16 * 1024, kIconMax = 4096;

    explicit StoreClient(const QString &dataDir, QObject *parent = nullptr);

    // A typed address as the device makes it a source's URL; empty if it isn't one.
    static QString sourceUrl(const QString &typed);
    static QString fingerprint(const QByteArray &key);

    const QList<StoreSource> &sources() const
    {
        return sources_;
    }
    // Adds or replaces (by URL) a source; saves.
    void addSource(const QString &name, const QString &url, const QByteArray &key);
    void removeSource(const QString &url);
    QString origin(const QString &id) const
    {
        return origins_.value(id);
    }
    // After an app is deleted from the card: it came from nowhere now.
    void forgetOrigin(const QString &id);

    // Every source's apps from the cached indexes (each checked again).
    void loadCached();
    const QList<StoreEntry> &apps() const
    {
        return apps_;
    }
    // Whether entry i is an update for an installed version: newer, runnable, and from
    // the source the app came from.
    bool isUpdate(int i, const QString &installedVersion) const;
    bool busy() const
    {
        return pending_ > 0;
    }

    // Gets a source's key.pub: keyFetched.
    void fetchKey(const QString &url);
    // Gets every source's index and signature: refreshed (the errors, one a source).
    void refresh();
    // An app's description (its page, checked): pageReady.
    void fetchPage(int i);
    // An app's icon (checked): iconReady.
    void fetchIcon(int i);
    // Downloads and checks a package, then installs it on the card: installed.
    void install(int i, const QString &cardRoot);

  signals:
    void keyFetched(const QString &url, const QByteArray &key, const QString &error);
    void refreshed(const QStringList &errors);
    void pageReady(int i, const QString &description, const QString &error);
    void iconReady(int i, const QImage &icon);
    void installed(int i, bool ok, const QString &why);

  private:
    void get(const QString &url, qint64 limit,
             std::function<void(const QByteArray &body, const QString &error)> done);
    void refreshFrom(int s);
    void save() const;
    QString cachePath(const QString &url, const char *ext) const;

    QString dataDir_;
    QNetworkAccessManager *nam_;
    QList<StoreSource> sources_;
    QMap<QString, QString> origins_; // app id -> source URL
    QList<StoreEntry> apps_;
    QStringList errors_;
    int pending_ = 0;
};
