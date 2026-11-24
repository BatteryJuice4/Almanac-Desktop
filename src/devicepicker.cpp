#include "devicepicker.h"

#include <QBluetoothAddress>
#include <QBluetoothDeviceDiscoveryAgent>
#include <QBluetoothLocalDevice>
#include <QDialogButtonBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>

#include "link.h"

DevicePicker::DevicePicker(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Choose Your Almanac"));
    auto *lay = new QVBoxLayout(this);
    auto *help = new QLabel(tr("Turn Bluetooth on in the Almanac's Settings ▸ Bluetooth. The first "
                               "time, pair it: on the Almanac tap <b>Pair Phone</b>, then pair "
                               "from this computer's Bluetooth settings and type the passkey the "
                               "Almanac shows."),
                            this);
    help->setWordWrap(true);
    lay->addWidget(help);
    status_ = new QLabel(this);
    lay->addWidget(status_);
    list_ = new QListWidget(this);
    lay->addWidget(list_, 1);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    again_ = buttons->addButton(tr("Search Again"), QDialogButtonBox::ActionRole);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    ok_->setText(tr("Sync"));
    ok_->setEnabled(false);
    lay->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(again_, &QPushButton::clicked, this, &DevicePicker::search);
    connect(list_, &QListWidget::currentRowChanged, this, [this](int r) { ok_->setEnabled(r >= 0); });
    connect(list_, &QListWidget::itemDoubleClicked, this, &QDialog::accept);
    resize(420, 320);

    agent_ = new QBluetoothDeviceDiscoveryAgent(this);
    agent_->setLowEnergyDiscoveryTimeout(10000);
    connect(agent_, &QBluetoothDeviceDiscoveryAgent::deviceDiscovered, this, &DevicePicker::found);
    connect(agent_, &QBluetoothDeviceDiscoveryAgent::deviceUpdated, this,
            [this](const QBluetoothDeviceInfo &d, QBluetoothDeviceInfo::Fields) { found(d); });
    connect(agent_, &QBluetoothDeviceDiscoveryAgent::finished, this, [this] {
        again_->setEnabled(true);
        status_->setText(devices_.isEmpty() ? tr("No Almanac found. Is its Bluetooth on and is it "
                                                 "close by?")
                                            : tr("Choose your Almanac:"));
    });
    connect(agent_, &QBluetoothDeviceDiscoveryAgent::errorOccurred, this,
            [this](QBluetoothDeviceDiscoveryAgent::Error) {
                again_->setEnabled(true);
                status_->setText(tr("Bluetooth: %1").arg(agent_->errorString()));
            });
    search();
}

void DevicePicker::search()
{
    QBluetoothLocalDevice local;
    if (!local.isValid()) {
        status_->setText(tr("This computer has no Bluetooth adapter."));
        again_->setEnabled(true);
        return;
    }
    if (local.hostMode() == QBluetoothLocalDevice::HostPoweredOff) {
        status_->setText(tr("This computer's Bluetooth is off. Turn it on, then Search Again."));
        again_->setEnabled(true);
        return;
    }
    devices_.clear();
    list_->clear();
    ok_->setEnabled(false);
    again_->setEnabled(false);
    status_->setText(tr("Looking for Almanacs…"));
    agent_->start(QBluetoothDeviceDiscoveryAgent::LowEnergyMethod);
}

void DevicePicker::found(const QBluetoothDeviceInfo &d)
{
    if (!(d.coreConfigurations() & QBluetoothDeviceInfo::LowEnergyCoreConfiguration) ||
        !d.serviceUuids().contains(QBluetoothUuid(QString(pdalink::kBeamService)))) {
        return;
    }
    for (int i = 0; i < devices_.size(); i++) {
        if (devices_[i].address() == d.address() && devices_[i].deviceUuid() == d.deviceUuid()) {
            devices_[i] = d;
            list_->item(i)->setText(label(d));
            return;
        }
    }
    devices_ << d;
    list_->addItem(label(d));
    if (list_->count() == 1) {
        list_->setCurrentRow(0);
    }
}

QBluetoothDeviceInfo DevicePicker::device() const
{
    int r = list_->currentRow();
    return r >= 0 && r < devices_.size() ? devices_[r] : QBluetoothDeviceInfo();
}

QString DevicePicker::label(const QBluetoothDeviceInfo &d)
{
    QString name = d.name().isEmpty() ? tr("Almanac") : d.name();
    return d.address().isNull() ? name : tr("%1 (%2)").arg(name, d.address().toString());
}

QBluetoothDeviceInfo DevicePicker::remembered()
{
    QSettings s;
    QString addr = s.value("link/address").toString();
    if (addr.isEmpty()) {
        return {};
    }
    QBluetoothDeviceInfo d(QBluetoothAddress(addr), s.value("link/name").toString(), 0);
    d.setCoreConfigurations(QBluetoothDeviceInfo::LowEnergyCoreConfiguration);
    return d;
}

void DevicePicker::remember(const QBluetoothDeviceInfo &d)
{
    QSettings s;
    s.setValue("link/address", d.address().toString());
    s.setValue("link/name", d.name());
}
