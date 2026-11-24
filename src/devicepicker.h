// devicepicker.h — finds Almanacs nearby over Bluetooth LE (they advertise the beam
// service, docs/beam.md) and lets the user pick one.
#pragma once

#include <QBluetoothDeviceInfo>
#include <QDialog>

class QBluetoothDeviceDiscoveryAgent;
class QLabel;
class QListWidget;
class QPushButton;

class DevicePicker : public QDialog
{
    Q_OBJECT
  public:
    explicit DevicePicker(QWidget *parent = nullptr);
    QBluetoothDeviceInfo device() const;

    // The device used last (QSettings), or an invalid one.
    static QBluetoothDeviceInfo remembered();
    static void remember(const QBluetoothDeviceInfo &d);
    // "Name (address)" for messages.
    static QString label(const QBluetoothDeviceInfo &d);

  private:
    void search();
    void found(const QBluetoothDeviceInfo &d);

    QBluetoothDeviceDiscoveryAgent *agent_;
    QList<QBluetoothDeviceInfo> devices_;
    QLabel *status_;
    QListWidget *list_;
    QPushButton *again_, *ok_;
};
