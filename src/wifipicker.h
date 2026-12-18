// wifipicker.h — File ▸ Sync over Wi-Fi…: the Almanacs on the network (found by mDNS) and those
// paired before, pairing a new one with the code both screens show, forgetting one, and choosing
// the one to sync with. An Almanac can also be given by address (host[:port]).
#pragma once

#include <QDialog>

#include "wifilink.h"

class QLabel;
class QListWidget;
class QPushButton;

class WifiPicker : public QDialog
{
    Q_OBJECT
  public:
    explicit WifiPicker(QWidget *parent = nullptr);
    // The paired Almanac chosen (valid when accepted).
    wifilink::Pairing chosen() const
    {
        return chosen_;
    }
    // The Almanac used last, if still paired.
    static bool remembered(wifilink::Pairing *out);

  private:
    struct Row {
        QString name, host;
        quint16 port;
        QByteArray deviceId; // empty if not known (given by address)
        bool seen;           // on the network now
    };
    void search();
    void found(const wifilink::Found &f);
    void refill();
    void addByAddress();
    void pairSelected();
    void forgetSelected();
    void syncSelected();
    void updateButtons();
    int current() const;

    wifilink::Finder finder_;
    QList<Row> rows_;
    QLabel *status_;
    QListWidget *list_;
    QPushButton *pair_, *forget_, *sync_;
    wifilink::Pairing chosen_;
};
