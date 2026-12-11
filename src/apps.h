// apps.h — Lua app packages on a card: list, install, delete.
//
// A package is a folder "<id>.pda" (os/firmware/os/pkg.h): main.lua, manifest.json, an
// optional icon.pbm, more files. The device lists every valid package in the card's
// PDA/apps/ folder. Packages are checked and listed with the device's own code (pkg.c),
// so the desktop accepts exactly what the launcher will show.
#pragma once

#include <QImage>
#include <QList>
#include <QString>

struct AppPackage {
    QString id;     // from the folder name
    QString name, version, author;
    int api = 0;    // the app API version it needs
    QString path;   // its folder
    QImage icon;    // 32x32, or null (installed apps only)
};

namespace Apps
{
// The app API version of the OS this was built with. (There is no set number of apps.)
int deviceApi();

// Checks a package folder (named <id>.pda). False, with a reason, if the device would not
// list it.
bool readPackage(const QString &folder, AppPackage *out, QString *why);

// The apps the device lists on a card (cardRoot holds PDA/), in launcher order.
QList<AppPackage> installed(const QString &cardRoot);

// Copies a package onto the card, replacing an installed copy of the same app (its data
// in PDA/appdata/<id>/ is kept). The copy is finished under another name and then swapped
// in, so a failure leaves the card as it was.
bool install(const AppPackage &pkg, const QString &cardRoot, QString *why);

// Installs a one-file package (a .pda file, os/docs/store.md) with the device's own code
// (os/pkgzip.c: checked, unpacked, swapped in for an installed copy; its data is kept).
// `id` empty: from the file's name (tally.pda, tally.1.2.pda). The file is copied to the
// card's PDA/.cache/store/ first (where the device's Store downloads), then removed.
// The app's source is forgotten (a store install records it after).
bool installFile(const QString &file, const QString &cardRoot, QString id, QString *why);

// Which app store source an installed app came from, in the card's
// PDA/apps/.origins.json (the device's own os/store.c: its Store reads and writes the same
// file, so it offers an update only from that source). Empty: not known.
QString origin(const QString &cardRoot, const QString &id);
// Records it; an empty url forgets it.
void setOrigin(const QString &cardRoot, const QString &id, const QString &url);

// Deletes an installed app and its data, as Delete App does on the device.
bool remove(const QString &id, const QString &cardRoot, QString *why);
} // namespace Apps
