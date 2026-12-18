// wifilink.h — PDA Link over Wi-Fi (the device repo's docs/link.md "Over Wi-Fi"): finding
// Almanacs on the network by mDNS, pairing once with a 6-digit code both people compare, and
// an encrypted transport for LinkSync. The cryptography is the device's own C
// (os/linksec.c), so both ends run the same code.
#pragma once

#include <QByteArray>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QString>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <functional>
#include <memory>

#include "link.h"

namespace wifilink
{

constexpr quint16 kPort = 4744;
inline const char kService[] = "_almanac-link._tcp.local";

// An Almanac this computer paired with (kept in QSettings, "wifi/<device id>/...").
struct Pairing {
    QByteArray deviceId; // 16 hex digits
    QString name;        // the device's name when last seen
    QString host;        // its address when last seen
    quint16 port = kPort;
    QByteArray key;      // the pairing key, 32 bytes
};

// This computer's id (16 hex digits, made once).
QByteArray clientId();
QList<Pairing> pairings();
bool pairing(const QByteArray &deviceId, Pairing *out);
void savePairing(const Pairing &p);
void forget(const QByteArray &deviceId);

// One Almanac found on the network.
struct Found {
    QString name;
    QString host;
    quint16 port = kPort;
    QByteArray deviceId;
};

// Asks the network for Almanacs (an mDNS question for _almanac-link._tcp, sent a few times);
// each answer arrives as found(). The answers come to our own port, so this works beside the
// system's own mDNS service.
class Finder : public QObject
{
    Q_OBJECT
  public:
    explicit Finder(QObject *parent = nullptr);
    void start();
    void stop();
    // For the tests: one answer packet, as if it came from `from`.
    void parseForTest(const QByteArray &packet, const QHostAddress &from)
    {
        parse(packet, from);
    }
    static QByteArray question();

  signals:
    void found(const wifilink::Found &f);

  private:
    void ask();
    void readMore();
    void parse(const QByteArray &packet, const QHostAddress &from);
    QUdpSocket sock_;
    QTimer timer_;
    int asked_ = 0;
};

// The 6-digit code as people read it: "123 456".
QString codeText(quint32 code);

// Pairs with the Almanac at host:port. `confirm` is called with the code and the device's name
// once both ends have worked it out; it returns true if the person says the Almanac shows the
// same number. Then the Almanac's person must tap Pair too. Waits in a local event loop; the
// pairing is saved when it succeeds.
bool pair(const QString &host, quint16 port, const QString &clientName,
          const std::function<bool(quint32 code, const QString &deviceName)> &confirm,
          Pairing *out, QString *why);

// Messages sealed with the session's keys, each a u32 little-endian length and the bytes.
class Transport : public LinkTransport
{
    Q_OBJECT
  public:
    Transport(const Pairing &p, QObject *parent = nullptr);
    ~Transport() override;
    void start() override;
    void send(const QByteArray &message) override;
    void stop() override;
    QString deviceName() const
    {
        return device_;
    }

  private:
    void readMore();
    void frame(const QByteArray &bytes);
    Pairing p_;
    QTcpSocket sock_;
    QByteArray buf_;
    QByteArray nonce_;
    QString device_;
    struct Session;
    std::unique_ptr<Session> s_;
    bool sealed_ = false;
};

} // namespace wifilink
