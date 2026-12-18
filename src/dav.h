// dav.h — calendar and contacts accounts (CalDAV, RFC 4791; CardDAV, RFC 6352): the open folder's
// Date Book, To Do and Address kept in step with collections on a server such as Nextcloud,
// Fastmail, iCloud (an app password), Radicale or Baïkal. docs/dav.md.
//
// The sync's rules are DAV Sync's on the device (the Apps repo's crates/dav, plan.rs): a side that
// changed wins over one that did not; a deletion loses to a change; when both changed both copies
// are kept; records met on both sides with no state are linked and the newer wins. Encrypted
// private records (still shut here) are never sent, and private ones only when the account says so.
#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

namespace dav
{

// A collection on the server.
struct Collection {
    QString href; // its URL
    QString name;
    bool calendar = false, addressBook = false;
    QStringList components; // a calendar's: VEVENT, VTODO (empty: not said, any)
};

struct Account {
    QString id;       // a key in the settings ("dav/accounts/<id>/...")
    QString name;     // shown
    QString url;      // what the user typed (the server, or a collection)
    QString user;
    QString password; // empty when not remembered
    bool remember = true;
    bool privateToo = false;  // send private records too
    QString events, todos, contacts; // collection URLs, empty: not synced
    qint64 lastSync = 0;      // UTC seconds
    QString lastResult;
};

// The accounts in the settings, and saving or removing one (a new one gets an id).
QList<Account> accounts();
void save(Account *a);
void remove(const QString &id);

// The collections the server offers this user (found from a server's address through
// /.well-known, the user's principal and its homes; or the collection itself). False with `why`.
bool discover(const QString &url, const QString &user, const QString &password, QList<Collection> *out,
              QString *why);

struct Result {
    int up = 0, down = 0, deletedHere = 0, deletedThere = 0, conflicts = 0;
    QStringList log;    // one line per change
    QStringList errors; // collections that could not be synced, and why
    QString summary() const;
};

// One account with the folder holding PDA/ (`root`); `password` when the account keeps none.
// The state of the last sync is in `stateDir` (the app's data folder), per account and folder.
using Step = std::function<void(const QString &what)>;
Result sync(const Account &a, const QString &password, const QString &root, const QString &stateDir,
            const Step &step = {});

} // namespace dav
