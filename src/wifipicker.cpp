// wifipicker.cpp — see wifipicker.h.
#include "wifipicker.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHostInfo>
#include <QInputDialog>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

WifiPicker::WifiPicker(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Sync over Wi-Fi"));
    auto *v = new QVBoxLayout(this);
    auto *intro = new QLabel(tr("Almanacs on this network with Settings, Desktop Sync turned on. "
                                "Pair one once; after that it syncs whenever both are on."));
    intro->setWordWrap(true);
    v->addWidget(intro);
    list_ = new QListWidget;
    list_->setMinimumSize(380, 160);
    v->addWidget(list_);
    status_ = new QLabel;
    v->addWidget(status_);
    auto *row = new QHBoxLayout;
    auto *again = new QPushButton(tr("Look Again"));
    auto *byAddr = new QPushButton(tr("Add by Address…"));
    pair_ = new QPushButton(tr("Pair…"));
    forget_ = new QPushButton(tr("Forget"));
    row->addWidget(again);
    row->addWidget(byAddr);
    row->addStretch();
    row->addWidget(pair_);
    row->addWidget(forget_);
    v->addLayout(row);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Cancel);
    sync_ = box->addButton(tr("Sync"), QDialogButtonBox::AcceptRole);
    v->addWidget(box);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(sync_, &QPushButton::clicked, this, &WifiPicker::syncSelected);
    connect(again, &QPushButton::clicked, this, &WifiPicker::search);
    connect(byAddr, &QPushButton::clicked, this, &WifiPicker::addByAddress);
    connect(pair_, &QPushButton::clicked, this, &WifiPicker::pairSelected);
    connect(forget_, &QPushButton::clicked, this, &WifiPicker::forgetSelected);
    connect(list_, &QListWidget::currentRowChanged, this, &WifiPicker::updateButtons);
    connect(list_, &QListWidget::itemDoubleClicked, this, [this] {
        wifilink::Pairing p;
        int i = current();
        if (i >= 0 && wifilink::pairing(rows_[i].deviceId, &p)) {
            syncSelected();
        } else {
            pairSelected();
        }
    });
    connect(&finder_, &wifilink::Finder::found, this, &WifiPicker::found);
    for (const wifilink::Pairing &p : wifilink::pairings()) {
        rows_.append({p.name, p.host, p.port, p.deviceId, false});
    }
    refill();
    search();
}

bool WifiPicker::remembered(wifilink::Pairing *out)
{
    QByteArray id = QSettings().value("wifi/last").toByteArray();
    return !id.isEmpty() && wifilink::pairing(id, out);
}

void WifiPicker::search()
{
    status_->setText(tr("Looking for Almanacs…"));
    finder_.start();
    QTimer::singleShot(6500, this, [this] {
        bool any = false;
        for (const Row &r : rows_) {
            any |= r.seen;
        }
        status_->setText(any ? tr("Choose an Almanac.")
                             : tr("None found. Is Desktop Sync on, on the Almanac? You can also add "
                                  "it by the address it shows there."));
    });
}

void WifiPicker::found(const wifilink::Found &f)
{
    for (Row &r : rows_) {
        if ((!f.deviceId.isEmpty() && r.deviceId == f.deviceId) || (r.host == f.host && r.port == f.port)) {
            r.name = f.name;
            r.host = f.host;
            r.port = f.port;
            if (!f.deviceId.isEmpty()) {
                r.deviceId = f.deviceId;
            }
            r.seen = true;
            wifilink::Pairing p;
            if (wifilink::pairing(r.deviceId, &p) && (p.host != r.host || p.port != r.port || p.name != r.name)) {
                p.host = r.host; // it moved: remember where
                p.port = r.port;
                p.name = r.name;
                wifilink::savePairing(p);
            }
            refill();
            return;
        }
    }
    rows_.append({f.name, f.host, f.port, f.deviceId, true});
    refill();
}

void WifiPicker::refill()
{
    int keep = list_->currentRow();
    list_->clear();
    for (const Row &r : rows_) {
        wifilink::Pairing p;
        bool paired = wifilink::pairing(r.deviceId, &p);
        QString state = paired ? (r.seen ? tr("paired") : tr("paired, not seen now")) : tr("not paired");
        list_->addItem(QStringLiteral("%1   (%2, %3)").arg(r.name.isEmpty() ? r.host : r.name, r.host, state));
    }
    list_->setCurrentRow(keep >= 0 && keep < list_->count() ? keep : (list_->count() ? 0 : -1));
    updateButtons();
}

int WifiPicker::current() const
{
    int i = list_->currentRow();
    return i >= 0 && i < rows_.size() ? i : -1;
}

void WifiPicker::updateButtons()
{
    int i = current();
    wifilink::Pairing p;
    bool paired = i >= 0 && wifilink::pairing(rows_[i].deviceId, &p);
    pair_->setEnabled(i >= 0);
    forget_->setEnabled(paired);
    sync_->setEnabled(paired);
    sync_->setDefault(paired);
}

void WifiPicker::addByAddress()
{
    bool ok = false;
    QString text = QInputDialog::getText(this, tr("Add by Address"),
                                         tr("The address the Almanac shows in Settings, Desktop Sync:"),
                                         QLineEdit::Normal, {}, &ok)
                       .trimmed();
    if (!ok || text.isEmpty()) {
        return;
    }
    quint16 port = wifilink::kPort;
    int colon = text.lastIndexOf(':');
    if (colon > 0 && !text.contains("::")) {
        port = (quint16)text.mid(colon + 1).toUInt();
        text = text.left(colon);
    }
    rows_.append({QString(), text, port ? port : wifilink::kPort, QByteArray(), false});
    refill();
    list_->setCurrentRow(list_->count() - 1);
}

void WifiPicker::pairSelected()
{
    int i = current();
    if (i < 0) {
        return;
    }
    Row r = rows_[i];
    QMessageBox wait(QMessageBox::Information, tr("Pair"),
                     tr("On the Almanac, open Settings, Desktop Sync and tap Pair Computer…, then "
                        "click Continue."),
                     QMessageBox::Cancel, this);
    wait.addButton(tr("Continue"), QMessageBox::AcceptRole);
    if (wait.exec() == QMessageBox::Cancel) {
        return;
    }
    status_->setText(tr("Pairing…"));
    const QString me = tr("Almanac Desktop on %1").arg(QHostInfo::localHostName());
    QString why;
    wifilink::Pairing p;
    bool ok = wifilink::pair(
        r.host, r.port, me,
        [this](quint32 code, const QString &device) {
            QMessageBox ask(QMessageBox::Question, tr("Pair"),
                            tr("Does %1 show this number?\n\n%2\n\nIf it does, click Yes here and "
                               "tap Pair on the Almanac.")
                                .arg(device.isEmpty() ? tr("the Almanac") : device, wifilink::codeText(code)),
                            QMessageBox::Yes | QMessageBox::No, this);
            QFont f = ask.font();
            f.setPointSizeF(f.pointSizeF() * 1.3);
            ask.setFont(f);
            return ask.exec() == QMessageBox::Yes;
        },
        &p, &why);
    if (!ok) {
        status_->setText(tr("Not paired."));
        QMessageBox::warning(this, tr("Pair"), why);
        return;
    }
    rows_[i].deviceId = p.deviceId;
    rows_[i].name = p.name;
    status_->setText(tr("Paired with %1.").arg(p.name));
    refill();
}

void WifiPicker::forgetSelected()
{
    int i = current();
    if (i < 0) {
        return;
    }
    if (QMessageBox::question(this, tr("Forget"),
                              tr("Forget %1? It must be paired again to sync.").arg(rows_[i].name)) !=
        QMessageBox::Yes) {
        return;
    }
    wifilink::forget(rows_[i].deviceId);
    if (!rows_[i].seen) {
        rows_.removeAt(i);
    }
    refill();
}

void WifiPicker::syncSelected()
{
    int i = current();
    if (i < 0 || !wifilink::pairing(rows_[i].deviceId, &chosen_)) {
        return;
    }
    QSettings().setValue("wifi/last", chosen_.deviceId);
    finder_.stop();
    accept();
}
