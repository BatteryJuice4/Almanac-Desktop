// link.h — the PDA Link protocol (the device repo's docs/link.md) from the PC side: messages,
// packets, and two ways to reach a device: Bluetooth LE (the real device) and TCP (the
// simulator's `phone socket PORT`, used by the tests).
#pragma once

#include <QBluetoothDeviceInfo>
#include <QByteArray>
#include <QList>
#include <QLowEnergyController>
#include <QLowEnergyService>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QTcpSocket>
#include <QTimer>

namespace pdalink
{

// GATT UUIDs (docs/link.md, docs/beam.md).
inline const char kBeamService[] = "{7d1b0001-5c3e-4a8f-9b2e-6f1d8a3c4e50}";
inline const char kLinkService[] = "{7d1b0010-5c3e-4a8f-9b2e-6f1d8a3c4e50}";
inline const char kRequestChar[] = "{7d1b0011-5c3e-4a8f-9b2e-6f1d8a3c4e50}";
inline const char kResponseChar[] = "{7d1b0012-5c3e-4a8f-9b2e-6f1d8a3c4e50}";
constexpr int kMaxMessage = 8192;

using Headers = QList<QPair<QByteArray, QByteArray>>;

struct Message {
    QByteArray first; // "PDA-LINK 1"
    Headers headers;
    QByteArray body;
    QByteArray value(const QByteArray &key) const;
    bool ok() const
    {
        return value("status") == "ok";
    }
};

// "PDA-LINK 1", the headers, a blank line and the body (with a length header if any).
QByteArray build(const Headers &headers, const QByteArray &body = {});
// False if it is not a whole message.
bool parse(const QByteArray &data, Message *out);

quint32 crc32(const QByteArray &data);
// START, DATA packets of at most `room` bytes after the type byte, END.
QList<QByteArray> toPackets(const QByteArray &message, int room);

// Puts packets back together.
class Reassembler
{
  public:
    enum Result { More, Done, Error };
    Result feed(const QByteArray &packet);
    QByteArray message() const
    {
        return msg_;
    }

  private:
    QByteArray msg_;
    int want_ = -1; // -1: waiting for START
};

} // namespace pdalink

// A connection that carries whole messages, one request at a time.
class LinkTransport : public QObject
{
    Q_OBJECT
  public:
    using QObject::QObject;
    virtual void start() = 0;
    virtual void send(const QByteArray &message) = 0;
    virtual void stop() = 0;

  signals:
    void ready();
    void received(const QByteArray &message);
    void failed(const QString &why);
};

// The simulator's TCP bridge: each message is a u32 little-endian length, then the bytes.
class TcpLinkTransport : public LinkTransport
{
    Q_OBJECT
  public:
    TcpLinkTransport(quint16 port, QObject *parent = nullptr);
    void start() override;
    void send(const QByteArray &message) override;
    void stop() override;

  private:
    void readMore();
    quint16 port_;
    QTcpSocket sock_;
    QByteArray buf_;
};

// A real Almanac over Bluetooth LE (GATT client). The computer must be paired with it
// first (the device's Settings ▸ Bluetooth ▸ Pair Phone, and the system's Bluetooth
// settings): the link's characteristics need an encrypted, bonded link.
class BleLinkTransport : public LinkTransport
{
    Q_OBJECT
  public:
    BleLinkTransport(const QBluetoothDeviceInfo &device, QObject *parent = nullptr);
    ~BleLinkTransport() override;
    void start() override;
    void send(const QByteArray &message) override;
    void stop() override;

  private:
    void serviceState(QLowEnergyService::ServiceState s);
    void writeNext();
    void fail(const QString &why);

    QBluetoothDeviceInfo device_;
    QPointer<QLowEnergyController> ctl_;
    QPointer<QLowEnergyService> svc_;
    QLowEnergyCharacteristic req_;
    pdalink::Reassembler asm_;
    QByteArray message_;          // being sent (kept to retry when the device is busy)
    QList<QByteArray> packets_;
    int retries_ = 0;
    bool ready_ = false;
};

// Requests and their responses, waited for in a local event loop (the window stays
// painted; callers show a progress dialog).
class LinkClient : public QObject
{
    Q_OBJECT
  public:
    explicit LinkClient(LinkTransport *t, QObject *parent = nullptr);
    // Connects. False (with a reason) on failure or after `timeoutMs`.
    bool open(int timeoutMs, QString *why);
    // Sends a request and waits for its response. False (with a reason) if the link
    // failed or timed out; an error response is still `true` (check resp->ok()).
    bool request(const pdalink::Headers &headers, const QByteArray &body, pdalink::Message *resp,
                 QString *why, int timeoutMs = 30000);
    void close();
    bool isOpen() const
    {
        return open_;
    }

  private:
    LinkTransport *t_;
    bool open_ = false;
};
