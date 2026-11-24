#include "firmware.h"

#include <QFile>
#include <QFileInfo>
#include <QObject>
#include <QStorageInfo>
#include <QtEndian>

namespace
{
// UF2 (https://github.com/microsoft/uf2): 512-byte blocks.
constexpr quint32 kMagic0 = 0x0A324655, kMagic1 = 0x9E5D5157, kMagicEnd = 0x0AB16F30;
constexpr quint32 kFlagNotMain = 0x00000001, kFlagFamily = 0x00002000;
constexpr quint32 kFamilyRp2040 = 0xe48bff56;
constexpr quint32 kFamilyAbsolute = 0xe48bff57; // the SDK's RP2350-E10 workaround block
constexpr quint32 kFamilyRp2350Arm = 0xe48bff59;
constexpr quint32 kFamilyRp2350Riscv = 0xe48bff5a;
constexpr quint32 kFlashBase = 0x10000000;
// The top 1 MB of the 16 MB flash holds the OS settings (LittleFS /flash): firmware must
// stay below it (os/docs/firmware-update.md, "Your data survives updates").
constexpr quint32 kFirmwareEnd = kFlashBase + 15 * 1024 * 1024;
} // namespace

Uf2Info Firmware::check(const QString &file)
{
    Uf2Info info;
    QFile f(file);
    if (!f.open(QIODevice::ReadOnly)) {
        info.why = QObject::tr("Cannot read %1.").arg(file);
        return info;
    }
    if (f.size() == 0 || f.size() % 512 != 0 || f.size() > 32 * 1024 * 1024) {
        info.why = QObject::tr("%1 is not a firmware file (UF2).").arg(QFileInfo(file).fileName());
        return info;
    }
    int arm = 0, other = 0;
    info.lowest = 0xffffffff;
    while (!f.atEnd()) {
        QByteArray b = f.read(512);
        auto word = [&](int i) { return qFromLittleEndian<quint32>(b.constData() + i * 4); };
        if (b.size() != 512 || word(0) != kMagic0 || word(1) != kMagic1 ||
            qFromLittleEndian<quint32>(b.constData() + 508) != kMagicEnd) {
            info.why = QObject::tr("%1 is not a firmware file (UF2), or it is damaged.")
                           .arg(QFileInfo(file).fileName());
            return info;
        }
        quint32 flags = word(2), addr = word(3), size = word(4), family = word(7);
        info.blocks++;
        if (flags & kFlagNotMain) {
            continue;
        }
        if (!(flags & kFlagFamily)) {
            other++;
            continue;
        }
        if (family == kFamilyAbsolute) {
            continue; /* handled by the boot ROM itself */
        }
        if (family == kFamilyRp2040) {
            info.why = QObject::tr("This firmware is for the older RP2040 chip (a Pico or Pico "
                                   "W), not for Almanac.");
            return info;
        }
        if (family == kFamilyRp2350Riscv) {
            info.why = QObject::tr("This firmware is built for the RP2350's RISC-V cores; "
                                   "Almanac uses its Arm cores.");
            return info;
        }
        if (family != kFamilyRp2350Arm) {
            other++;
            continue;
        }
        if (size == 0 || size > 476 || addr < kFlashBase || addr + size > kFirmwareEnd) {
            info.why = QObject::tr("This firmware would write outside the firmware area "
                                   "(address 0x%1) and could erase the device's settings.")
                           .arg(addr, 8, 16, QLatin1Char('0'));
            return info;
        }
        arm++;
        info.bytes += size;
        info.lowest = qMin(info.lowest, addr);
        info.highest = qMax(info.highest, addr + size);
    }
    if (arm == 0) {
        info.why = other ? QObject::tr("This firmware is for another kind of device.")
                         : QObject::tr("This file holds no firmware for the device.");
        return info;
    }
    if (info.lowest != kFlashBase) {
        info.why = QObject::tr("This file does not start at the beginning of flash: it is not "
                               "a complete firmware.");
        return info;
    }
    info.ok = true;
    return info;
}

QString Firmware::findBootDrive()
{
    for (const QStorageInfo &v : QStorageInfo::mountedVolumes()) {
        if (!v.isValid() || !v.isReady()) {
            continue;
        }
        QFile f(v.rootPath() + "/INFO_UF2.TXT");
        if (f.open(QIODevice::ReadOnly) && f.read(4096).contains("RP2350")) {
            return v.rootPath();
        }
    }
    return {};
}

bool Firmware::install(const QString &file, const QString &drive, QString *why)
{
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly)) {
        *why = QObject::tr("Cannot read %1.").arg(file);
        return false;
    }
    QByteArray data = in.readAll();
    QFile out(drive + "/" + QFileInfo(file).fileName());
    if (!out.open(QIODevice::WriteOnly)) {
        *why = QObject::tr("Cannot write to the device's update drive (%1).").arg(drive);
        return false;
    }
    qint64 n = out.write(data);
    // The device restarts as soon as it has every block, often before the file is
    // closed; the drive then vanishes and closing may report an error. All bytes written
    // is what counts.
    out.flush();
    out.close();
    if (n != data.size()) {
        *why = QObject::tr("The copy to the device stopped early. Put it in update mode again "
                           "and retry.");
        return false;
    }
    return true;
}
