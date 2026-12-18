# Calendar and contacts accounts (CalDAV and CardDAV)

**File ▸ Calendar and Contacts Accounts…** connects Almanac Desktop to a calendar and contacts
server: Nextcloud, Fastmail, iCloud (with an app password), mailbox.org, Radicale, Baïkal, SOGo
and others that speak CalDAV (RFC 4791) and CardDAV (RFC 6352). Google's CalDAV needs OAuth and is
not supported; use File ▸ Import / Export for Google.

**File ▸ Sync Accounts** (Ctrl+Shift+A) then keeps the open folder's Date Book, To Do and Address
in step with the chosen calendar, task list and address book. With a card open, that is the card;
the Almanac's own DAV Sync app does the same on the device over Wi-Fi, and both may be used.

## Adding an account

Give a name, the server's address (or a calendar's own address), the user name and password, and
press **Find Calendars**. Desktop looks at the address, then at `/.well-known/caldav` and
`/.well-known/carddav`, then the user's principal and its calendar and address book homes, and
offers what it found. Choose one collection for each of Date Book, To Do (a calendar that holds
tasks; it may be the same as the Date Book's) and Address, or "Not synced".

The password is kept in Desktop's settings when **Remember the password** is on (as most mail and
calendar programs do; use an app password where the service offers one). Otherwise each sync asks
for it, and `almanac dav-sync` reads `$ALMANAC_DAV_PASSWORD`.

## How a sync decides

The rules are DAV Sync's on the device (the Apps repo's `crates/dav/src/plan.rs`), so the two
agree:

| Since the last sync | What happens |
|---|---|
| changed here only | sent to the server (`If-Match` its last ETag) |
| changed on the server only | copied here |
| changed on both sides | both kept: this copy goes to the server, the server's is kept here as a new record |
| deleted here, unchanged there | deleted on the server |
| deleted there, unchanged here | deleted here |
| deleted on one side, changed on the other | the changed copy wins and comes back |
| new on the server | copied here; if a record with its UID is already here (a first sync), the newer one wins |
| new here | sent to the server as `<UID>.ics` or `<UID>.vcf` |

A server copy that changed between the listing and the upload (`412 Precondition Failed`) is left
for the next sync. **Private records** stay on this computer unless the account's **Send private
records too** is on; **encrypted** ones (`@@SEALED1:`, docs/private.md in the OS) are never sent.
Resources of another kind in a shared calendar (events in the task list, tasks in the Date Book's
calendar) are left alone. A to-do's sub-item goes out with `RELATED-TO` naming its parent.

## Where things are kept

- The accounts: Desktop's settings, `dav/accounts/<id>/…` (name, url, user, password when
  remembered, the three collection addresses, the last sync and its result).
- The state of the last sync, one file per account, folder and kind:
  `<app data>/dav/<account>-<folder hash>-<event|todo|contact>.tsv`, a line per record
  `UID \t href \t ETag \t checksum of the record here`. Removing it makes the next sync a first
  one again (records are matched by UID, nothing is doubled).

## Tests

`tests/test_dav.cpp` runs against `tests/dav_server.py`, a small CalDAV/CardDAV server with Basic
sign-in, `.well-known` redirects, PROPFIND, multiget REPORTs, GET, conditional PUT and DELETE: the
discovery, a first sync, changes and deletions on either side, both sides changed, private and
encrypted records and a wrong password. The test (`desktop.dav`) is added when CMake finds Python 3.
Not yet tried against a real service.
