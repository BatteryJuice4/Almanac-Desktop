// firmware.h — checking a firmware file (UF2) and copying it to the device.
//
// The RP2350's boot ROM shows up as a USB drive named RP2350 in update mode (os/docs/
// firmware-update.md); copying a .uf2 file onto it writes the firmware and restarts the
// device. The user's data is on the microSD card and is not touched.
#pragma once

#include <QString>

struct Uf2Info {
    bool ok = false;
    QString why;           // why not, if !ok
    int blocks = 0;
    qint64 bytes = 0;      // firmware bytes written to flash
    quint32 lowest = 0, highest = 0; // flash addresses covered
};

namespace Firmware
{
// Checks that `file` is RP2350 (Arm) firmware that fits below the device's settings area.
Uf2Info check(const QString &file);

// The mount point of a device in update mode (an RP2350 boot drive), or empty.
QString findBootDrive();

// Copies the firmware onto the boot drive. The device restarts when it has it all.
bool install(const QString &file, const QString &drive, QString *why);
} // namespace Firmware
