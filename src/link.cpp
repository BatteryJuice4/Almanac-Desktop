#include "link.h"

#include <QEventLoop>
#include <QHostAddress>
#include <QLowEnergyDescriptor>
#include <QtEndian>

extern "C" {
#include "os/crc32.h"
}

namespace pdalink
{

QByteArray Message::value(const QByteArray &key) const
{
    for (const auto &h : headers) {
        if (h.first == key) {
            return h.second;
        }
    }
    return {};
}

QByteArray build(const Headers &headers, const QByteArray &body)
{
    QByteArray m = "PDA-LINK 1\n";
    for (const auto &h : headers) {
        if (!h.second.isNull()) {
            m += h.first + ": " + h.second + "\n";
        }
    }
    if (!body.isEmpty()) {
        m += "length: " + QByteArray::number(body.size()) + "\n";
    }
    m += "\n";
    return m + body;
}

bool parse(const QByteArray &data, Message *out)
{
    *out = Message();
    int nl = data.indexOf('\n');
    if (nl < 0 || !data.startsWith("PDA-LINK ")) {
        return false;
    }
    out->first = data.left(nl);
    int p = nl + 1, length = 0;
    for (;;) {
        nl = data.indexOf('\n', p);
        if (nl < 0) {
            return false;
        }
        QByteArray line = data.mid(p, nl - p);
        if (line.endsWith('\r')) {
            line.chop(1);
        }
        p = nl + 1;
        if (line.isEmpty()) {
            break;
        }
        int colon = line.indexOf(':');
        if (colon > 0) {
            QByteArray k = line.left(colon), v = line.mid(colon + 1).trimmed();
            if (k == "length") {
                length = v.toInt();
            }
            out->headers << qMakePair(k, v);
        }
    }
    if (length < 0 || data.size() - p != length) {
        return false;
    }
    out->body = data.mid(p);
    return true;
}

quint32 crc32(const QByteArray &data)
{
    return crc32_update(0, data.constData(), (int)data.size());
}

QList<QByteArray> toPackets(const QByteArray &message, int room)
{
    QList<QByteArray> out;
    room = qMax(1, room);
    QByteArray start(5, '\0');
    start[0] = 0x01;
    qToLittleEndian<quint32>((quint32)message.size(), start.data() + 1);
    out << start;
    for (int at = 0; at < message.size(); at += room) {
        out << (QByteArray(1, 0x02) + message.mid(at, room));
    }
    QByteArray end(5, '\0');
    end[0] = 0x03;
    qToLittleEndian<quint32>(crc32(message), end.data() + 1);
    out << end;
    return out;
}

Reassembler::Result Reassembler::feed(const QByteArray &packet)
{
    if (packet.isEmpty()) {
        return Error;
    }
    switch (packet[0]) {
    case 0x01:
        if (packet.size() != 5) {
            return Error;
        }
        want_ = (int)qFromLittleEndian<quint32>(packet.constData() + 1);
        msg_.clear();
        if (want_ < 1 || want_ > kMaxMessage) {
            want_ = -1;
            return Error;
        }
        return More;
    case 0x02:
        if (want_ < 0 || msg_.size() + packet.size() - 1 > want_) {
            want_ = -1;
            return Error;
        }
        msg_ += packet.mid(1);
        return More;
    case 0x03: {
        bool good = want_ >= 0 && packet.size() == 5 && msg_.size() == want_ &&
                    qFromLittleEndian<quint32>(packet.constData() + 1) == crc32(msg_);
        want_ = -1;
        return good ? Done : Error;
    }
    default:
        return Error;
    }
}

} // namespace pdalink

// ---- TCP (the simulator) -------------------------------------------------------------

TcpLinkTransport::TcpLinkTransport(quint16 port, QObject *parent) : LinkTransport(parent), port_(port)
{
    connect(&sock_, &QTcpSocket::connected, this, &LinkTransport::ready);
    connect(&sock_, &QTcpSocket::readyRead, this, &TcpLinkTransport::readMore);
    connect(&sock_, &QTcpSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError) { emit failed(sock_.errorString()); });
}

void TcpLinkTransport::start()
{
    sock_.connectToHost(QHostAddress::LocalHost, port_);
}

void TcpLinkTransport::send(const QByteArray &message)
{
    char len[4];
    qToLittleEndian<quint32>((quint32)message.size(), len);
    sock_.write(len, 4);
    sock_.write(message);
}

void TcpLinkTransport::stop()
{
    sock_.disconnectFromHost();
    if (sock_.state() != QAbstractSocket::UnconnectedState) {
        sock_.waitForDisconnected(2000);
    }
}

void TcpLinkTransport::readMore()
{
    buf_ += sock_.readAll();
    while (buf_.size() >= 4) {
        quint32 n = qFromLittleEndian<quint32>(buf_.constData());
        if ((quint32)buf_.size() < 4 + n) {
            return;
        }
        QByteArray msg = buf_.mid(4, (int)n);
        buf_.remove(0, 4 + (int)n);
        emit received(msg);
    }
}

// ---- Bluetooth LE (the device) -------------------------------------------------------

BleLinkTransport::BleLinkTransport(const QBluetoothDeviceInfo &device, QObject *parent)
    : LinkTransport(parent), device_(device)
{
}

BleLinkTransport::~BleLinkTransport()
{
    stop();
}

void BleLinkTransport::fail(const QString &why)
{
    ready_ = false;
    emit failed(why);
}

void BleLinkTransport::start()
{
    ctl_ = QLowEnergyController::createCentral(device_, this);
    connect(ctl_, &QLowEnergyController::connected, ctl_, &QLowEnergyController::discoverServices);
    connect(ctl_, &QLowEnergyController::errorOccurred, this, [this](QLowEnergyController::Error) {
        fail(tr("Bluetooth: %1").arg(ctl_->errorString()));
    });
    connect(ctl_, &QLowEnergyController::disconnected, this,
            [this] { fail(tr("The Almanac disconnected.")); });
    connect(ctl_, &QLowEnergyController::discoveryFinished, this, [this] {
        svc_ = ctl_->createServiceObject(QBluetoothUuid(QString(pdalink::kLinkService)), this);
        if (!svc_) {
            fail(tr("This device has no PDA Link service (is it an Almanac?)."));
            return;
        }
        connect(svc_, &QLowEnergyService::stateChanged, this, &BleLinkTransport::serviceState);
        connect(svc_, &QLowEnergyService::characteristicChanged, this,
                [this](const QLowEnergyCharacteristic &, const QByteArray &v) {
                    switch (asm_.feed(v)) {
                    case pdalink::Reassembler::Done:
                        emit received(asm_.message());
                        break;
                    case pdalink::Reassembler::Error:
                        fail(tr("A damaged response came from the Almanac."));
                        break;
                    default:
                        break;
                    }
                });
        connect(svc_, &QLowEnergyService::characteristicWritten, this,
                [this](const QLowEnergyCharacteristic &, const QByteArray &) { writeNext(); });
        connect(svc_, &QLowEnergyService::descriptorWritten, this,
                [this](const QLowEnergyDescriptor &, const QByteArray &) {
                    if (!ready_) {
                        ready_ = true;
                        emit ready();
                    }
                });
        connect(svc_, &QLowEnergyService::errorOccurred, this, [this](QLowEnergyService::ServiceError e) {
            if (e == QLowEnergyService::CharacteristicWriteError && !message_.isEmpty() && retries_ < 10) {
                /* Refused: most often "busy" (0x80; the device's buffer holds a beam). */
                retries_++;
                QTimer::singleShot(1000, this, [this] {
                    if (!message_.isEmpty()) {
                        packets_ = pdalink::toPackets(message_, ctl_->mtu() - 4);
                        writeNext();
                    }
                });
            } else if (e == QLowEnergyService::DescriptorWriteError ||
                       e == QLowEnergyService::CharacteristicWriteError) {
                fail(tr("The Almanac refused the connection. Pair this computer with it first: "
                        "on the Almanac, Settings ▸ Bluetooth ▸ Pair Phone, then pair from this "
                        "computer's Bluetooth settings and type the passkey it shows."));
            } else {
                fail(tr("Bluetooth error talking to the Almanac (%1).").arg((int)e));
            }
        });
        svc_->discoverDetails();
    });
    ctl_->connectToDevice();
}

void BleLinkTransport::serviceState(QLowEnergyService::ServiceState s)
{
    if (s != QLowEnergyService::RemoteServiceDiscovered) {
        return;
    }
    req_ = svc_->characteristic(QBluetoothUuid(QString(pdalink::kRequestChar)));
    QLowEnergyCharacteristic resp = svc_->characteristic(QBluetoothUuid(QString(pdalink::kResponseChar)));
    if (!req_.isValid() || !resp.isValid()) {
        fail(tr("The Almanac's PDA Link service is incomplete."));
        return;
    }
    QLowEnergyDescriptor cccd =
        resp.descriptor(QBluetoothUuid::DescriptorType::ClientCharacteristicConfiguration);
    if (!cccd.isValid()) {
        fail(tr("The Almanac's PDA Link service is incomplete."));
        return;
    }
    svc_->writeDescriptor(cccd, QLowEnergyCharacteristic::CCCDEnableNotification);
}

void BleLinkTransport::send(const QByteArray &message)
{
    message_ = message;
    retries_ = 0;
    packets_ = pdalink::toPackets(message, ctl_ ? ctl_->mtu() - 4 : 19);
    writeNext();
}

void BleLinkTransport::writeNext()
{
    if (!svc_) {
        return;
    }
    if (packets_.isEmpty()) {
        message_.clear(); /* all written: the response comes as notifications */
        return;
    }
    svc_->writeCharacteristic(req_, packets_.takeFirst(), QLowEnergyService::WriteWithResponse);
}

void BleLinkTransport::stop()
{
    ready_ = false;
    if (ctl_) {
        ctl_->disconnect(this);
        ctl_->disconnectFromDevice();
        ctl_->deleteLater();
    }
}

// ---- Requests ------------------------------------------------------------------------

LinkClient::LinkClient(LinkTransport *t, QObject *parent) : QObject(parent), t_(t) {}

bool LinkClient::open(int timeoutMs, QString *why)
{
    QEventLoop loop;
    bool ok = false;
    QString err = tr("No answer from the Almanac.");
    auto c1 = connect(t_, &LinkTransport::ready, &loop, [&] {
        ok = true;
        loop.quit();
    });
    auto c2 = connect(t_, &LinkTransport::failed, &loop, [&](const QString &w) {
        err = w;
        loop.quit();
    });
    QTimer::singleShot(timeoutMs, &loop, &QEventLoop::quit);
    t_->start();
    loop.exec();
    disconnect(c1);
    disconnect(c2);
    open_ = ok;
    if (!ok) {
        *why = err;
    }
    return ok;
}

bool LinkClient::request(const pdalink::Headers &headers, const QByteArray &body, pdalink::Message *resp,
                         QString *why, int timeoutMs)
{
    if (!open_) {
        *why = tr("Not connected to the Almanac.");
        return false;
    }
    QByteArray msg = pdalink::build(headers, body);
    if (msg.size() > pdalink::kMaxMessage) {
        resp->headers = {{"status", "error"}, {"error", "too-big"}};
        return true;
    }
    QEventLoop loop;
    QByteArray got;
    bool done = false;
    QString err = tr("The Almanac did not answer in time.");
    auto c1 = connect(t_, &LinkTransport::received, &loop, [&](const QByteArray &m) {
        got = m;
        done = true;
        loop.quit();
    });
    auto c2 = connect(t_, &LinkTransport::failed, &loop, [&](const QString &w) {
        err = w;
        loop.quit();
    });
    QTimer timer;
    timer.setSingleShot(true);
    connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    timer.start(timeoutMs);
    t_->send(msg);
    loop.exec();
    disconnect(c1);
    disconnect(c2);
    if (!done) {
        open_ = false;
        *why = err;
        return false;
    }
    if (!pdalink::parse(got, resp)) {
        open_ = false;
        *why = tr("A response from the Almanac could not be read.");
        return false;
    }
    return true;
}

void LinkClient::close()
{
    if (open_) {
        t_->stop();
    }
    open_ = false;
}
