// linksync.h — two-way sync with an Almanac over PDA Link (Bluetooth LE, or the
// simulator's TCP bridge), with the same rules as the USB sync (sync.h).
//
// The device's data is copied into a folder on the PC (the "mirror", with the device's
// own file code), the USB sync runs between the PC's copy and the mirror, and what the
// sync changed in the mirror is sent back to the device (put / delete). The kinds that
// were changed are then read again, so the mirror and the sync state match what the
// device saved. A kind whose `rev` has not changed since the last sync is not read again.
//
// Positions (the protocol's ids for contacts, events and to-dos) change with every put
// or delete, so a record is found again by its title in a fresh `list`, and, if the
// title is not unique, by the stable ID in the item itself.
//
// If sending fails part way, the next sync is a merge (nothing is deleted), so nothing
// is lost because the device was missing a change the sync state assumed it had.
#pragma once

#include <QMap>
#include <QString>
#include <functional>

#include "link.h"
#include "records.h"
#include "sync.h"

class LinkSync
{
  public:
    // A step for the user ("Reading contacts 3 of 40"); return false to cancel.
    using Progress = std::function<bool(const QString &)>;

    // `stateDir` holds this device's mirror, sync state and cache (one per device and PC
    // copy).
    LinkSync(LinkClient *client, const QString &pcRoot, const QString &stateDir);

    // hello, then sync-start (the device opens its Phone Sync screen).
    bool start(const QString &clientName, QString *why);
    QString deviceName() const
    {
        return device_;
    }
    // Items read from the device so far (kinds that did not change are not read).
    int itemsRead() const
    {
        return reads_;
    }
    // Reads the device's data into the mirror.
    bool pull(const Progress &progress, QString *why);

    bool firstSync() const;     // no sync state yet: merge
    bool mergeNext() const;     // the last sync did not finish sending: merge
    QStringList unfamiliarKinds(); // as Sync::unfamiliarKinds, for the device's data

    // What run() would do now: nothing is written or sent.
    SyncResult plan(bool merge);
    // Syncs, then sends the changes to the device.
    SyncResult run(bool merge, const Progress &progress);

    // sync-end: the device closes its Phone Sync screen.
    void finish();

  private:
    bool call(const pdalink::Headers &h, const QByteArray &body, pdalink::Message *resp, QString *why);
    bool listAll(rec::Kind k, QList<QPair<QByteArray, QString>> *items, QString *why);
    bool getItem(rec::Kind k, const QByteArray &id, QByteArray *text, QString *why);
    bool pullKind(rec::Kind k, bool force, const Progress &progress, QString *why);
    bool locate(rec::Kind k, const QString &sid, QByteArray *pos, QString *why);
    bool push(rec::Kind k, const rec::Recs &before, const rec::Recs &after, SyncResult *res,
              bool *pushed, const Progress &progress);
    QString stableIdOf(rec::Kind k, const QByteArray &item) const;
    void loadState();
    bool saveState();
    QString basePath() const;
    QString mirror() const;
    bool cancelled(const Progress &p, const QString &step);

    LinkClient *c_;
    QString pc_, dir_, device_;
    QByteArray rev_[rec::KCount];
    QByteArray cachedRev_[rec::KCount];
    QMap<QString, QString> titles_[rec::KCount]; // stable ID -> the device's list title
    QMap<QString, QString> memoRenames_;          // PC name -> name the device gave it
    bool mergeNext_ = false;
    bool cancel_ = false;
    int reads_ = 0;
};
