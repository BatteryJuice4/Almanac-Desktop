// devicetab.h — the Device page: the Almanac's battery (and its history), the space on its card
// and inside, its OS version, and the installed apps with any updates, in one place.
//
// It reads the summary the device leaves in PDA/.device.json (os/devinfo.c: written when USB
// sync starts and when a sync over Wi-Fi or Bluetooth ends, os/docs/link.md "Device summary").
// Read from Almanac asks a paired Almanac for a fresh one over Wi-Fi or Bluetooth and keeps it in
// the same file. Updates come from the store sources' cached lists (no network until Check for
// Updates…).
#pragma once

#include <QDateTime>
#include <QList>
#include <QWidget>

#include "tab.h"

class QLabel;
class QProgressBar;
class QPushButton;
class QTreeWidget;

struct DeviceInfo {
    bool valid = false;
    QDateTime time; // when the device wrote it
    QString name, os;
    int api = -1;
    int percent = -1, mv = -1, hoursLeft = -1;
    QString source; // battery, usb, pad
    bool charging = false, full = false;
    qint64 cardTotal = -1, cardFree = -1, flashTotal = -1, flashFree = -1; // KB
    struct App {
        QString id, name, version;
        bool native = false;
    };
    QList<App> apps;
    struct Power {
        qint64 time;
        int kind; // PDA_PWR_*: 6 plugged in, 7 unplugged, 5 off
        int percent;
    };
    QList<Power> power;
};

// The battery's history as a line: percent over the last days, outside power shaded.
class BatteryChart : public QWidget
{
    Q_OBJECT
  public:
    explicit BatteryChart(QWidget *parent = nullptr);
    void setData(const QList<DeviceInfo::Power> &power, const QDateTime &until);
    QSize sizeHint() const override
    {
        return {420, 140};
    }

  protected:
    void paintEvent(QPaintEvent *e) override;

  private:
    QList<DeviceInfo::Power> power_;
    qint64 until_ = 0;
};

class DeviceTab : public Tab
{
    Q_OBJECT
  public:
    explicit DeviceTab(QWidget *parent = nullptr);
    void activate(bool reload) override;
    void reveal(const QString &) override {}

    // The summary's text; valid false if it is not one.
    static DeviceInfo parse(const QByteArray &json);
    // "3 days", "about 20 hours"
    static QString hoursText(int hours);
    DeviceInfo info() const
    {
        return info_;
    }

  signals:
    void readRequested();    // Read from Almanac
    void updatesRequested(); // Check for Updates…
    void firmwareRequested();

  private:
    void fill();

    DeviceInfo info_;
    QLabel *banner_, *title_, *sub_, *battery_, *card_, *flash_, *appsNote_;
    QProgressBar *cardBar_, *flashBar_;
    BatteryChart *chart_;
    QTreeWidget *apps_;
    QPushButton *read_, *updates_, *firmware_;
};
