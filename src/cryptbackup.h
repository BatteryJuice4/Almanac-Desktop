// cryptbackup.h — encrypted backups (File ▸ Encrypt Backups…): a card's PDA/ folder in one file,
// "<yyyy-MM-dd HH.mm.ss>.almanac-backup", that only the backup password opens. Format in
// docs/backup-format.md.
//
// Making a backup needs no password: turning encryption on makes a key pair, keeps the public key,
// and keeps the private key only locked by the password (PBKDF2-SHA-256, then AES-256-GCM). Each
// backup gets a key of its own from a fresh X25519 key and the public key, and carries the locked
// private key, so any computer opens it with the password. A password change locks the same
// private key again: backups made before open with the password they were made under.
//
// The contents are sealed in pieces of 1 MB with AES-256-GCM, each tied to the header and to its
// place, the last one marked: a changed, reordered or shortened file is refused. Restoring writes
// the files straight into the card's staging folder (never in plain on the PC) and swaps it in
// only when everything checked out.
#pragma once

#include <QString>

#include "backup.h"

namespace CryptBackup
{
inline const char kExtension[] = ".almanac-backup";
constexpr int kIterations = 600000; // PBKDF2 rounds for a new or changed password

// Encryption is on: a key is set up.
bool enabled();
// Turns it on with a new key locked by `password`.
bool enable(const QString &password, QString *why);
// Turns it off (the key is forgotten here; encrypted backups still open with their password).
void disable();
// Locks the same key with a new password. False if `oldPassword` is wrong.
bool changePassword(const QString &oldPassword, const QString &newPassword, QString *why);
// The password opens the key set up here.
bool checkPassword(const QString &password);

// Like Backup::create, into one encrypted file in `folder`.
BackupInfo create(const QString &cardRoot, const QString &folder, QString *why,
                  const BackupProgress &progress = {});
// The encrypted backups in `folder` (what their headers say; `encrypted` set).
QList<BackupInfo> list(const QString &folder);
// The password opens this backup (checked on its locked key only: quick).
bool opens(const QString &file, const QString &password);
// Like Backup::restore, from an encrypted file. False with `why`; the card is then unchanged.
bool restore(const QString &file, const QString &password, const QString &cardRoot, QString *why,
             const BackupProgress &progress = {});
} // namespace CryptBackup
