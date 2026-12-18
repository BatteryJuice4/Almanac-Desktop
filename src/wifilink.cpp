// wifilink.cpp — see wifilink.h.
#include "wifilink.h"

#include <QEventLoop>
#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <QSettings>
#include <QtEndian>

extern "C" {
#include "os/linksec.h"
}

namespace wifilink
{

// ---- Pairings ---------------------------------------------------------------------------

static QByteArray randomBytes(int n)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator *g = QRandomGenerator::system(); // the system's secure source
    for (int i = 0; i < n; i++) {
        b[i] = (char)(g->generate() & 0xff);
    }
    return b;
}

QByteArray clientId()
{
    QSettings s;
    QByteArray id = s.value("wifi/client-id").toByteArray();
    if (id.size() != 2 * LINKSEC_ID) {
        id = randomBytes(LINKSEC_ID).toHex();
        s.setValue("wifi/client-id", id);
    }
    return id;
}

QList<Pairing> pairings()
{
    QSettings s;
    QList<Pairing> out;
    s.beginGroup("wifi/pairings");
    for (const QString &id : s.childGroups()) {
        Pairing p;
        if (pairing(id.toLatin1(), &p)) {
            out.append(p);
        }
    }
    return out;
}

bool pairing(const QByteArray &deviceId, Pairing *out)
{
    QSettings s;
    s.beginGroup("wifi/pairings/" + QString::fromLatin1(deviceId));
    QByteArray key = QByteArray::fromHex(s.value("key").toByteArray());
    if (key.size() != LINKSEC_KEY) {
        return false;
    }
    out->deviceId = deviceId;
    out->key = key;
    out->name = s.value("name").toString();
    out->host = s.value("host").toString();
    out->port = (quint16)s.value("port", kPort).toUInt();
    return true;
}

void savePairing(const Pairing &p)
{
    QSettings s;
    s.beginGroup("wifi/pairings/" + QString::fromLatin1(p.deviceId));
    s.setValue("key", p.key.toHex());
    s.setValue("name", p.name);
    s.setValue("host", p.host);
    s.setValue("port", p.port);
}

void forget(const QByteArray &deviceId)
{
    QSettings().remove("wifi/pairings/" + QString::fromLatin1(deviceId));
}

QString codeText(quint32 code)
{
    return QStringLiteral("%1 %2").arg(code / 1000, 3, 10, QChar('0')).arg(code % 1000, 3, 10, QChar('0'));
}

// ---- Finding Almanacs (mDNS) ---------------------------------------------------------------

static void putName(QByteArray *out, const QByteArray &name)
{
    for (const QByteArray &label : name.split('.')) {
        if (!label.isEmpty()) {
            out->append((char)label.size());
            out->append(label);
        }
    }
    out->append('\0');
}

QByteArray Finder::question()
{
    QByteArray q;
    const char head[12] = {0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0}; // one question
    q.append(head, 12);
    putName(&q, kService);
    q.append("\x00\x0c\x00\x01", 4); // PTR, IN (a one-shot question: answers come to our port)
    return q;
}

Finder::Finder(QObject *parent) : QObject(parent)
{
    connect(&sock_, &QUdpSocket::readyRead, this, &Finder::readMore);
    connect(&timer_, &QTimer::timeout, this, &Finder::ask);
}

void Finder::start()
{
    stop();
    sock_.bind(QHostAddress(QHostAddress::AnyIPv4), 0);
    asked_ = 0;
    ask();
    timer_.start(1500);
}

void Finder::stop()
{
    timer_.stop();
    sock_.close();
}

void Finder::ask()
{
    if (asked_++ >= 4) {
        timer_.stop();
        return;
    }
    sock_.writeDatagram(question(), QHostAddress(QStringLiteral("224.0.0.251")), 5353);
}

void Finder::readMore()
{
    while (sock_.hasPendingDatagrams()) {
        QNetworkDatagram d = sock_.receiveDatagram();
        parse(d.data(), d.senderAddress());
    }
}

// A name at `pos`, following compression pointers; pos moves past it. Empty on error.
static QByteArray readName(const QByteArray &p, int *pos)
{
    QByteArray name;
    int at = *pos, jumps = 0;
    bool jumped = false;
    while (at < p.size()) {
        quint8 n = (quint8)p[at];
        if (n == 0) {
            if (!jumped) {
                *pos = at + 1;
            }
            return name.isEmpty() ? QByteArray(".") : name;
        }
        if ((n & 0xc0) == 0xc0) {
            if (at + 1 >= p.size() || ++jumps > 16) {
                return {};
            }
            if (!jumped) {
                *pos = at + 2;
            }
            jumped = true;
            at = ((n & 0x3f) << 8) | (quint8)p[at + 1];
            continue;
        }
        if (at + 1 + n > p.size()) {
            return {};
        }
        if (!name.isEmpty()) {
            name += '.';
        }
        name += p.mid(at + 1, n);
        at += 1 + n;
    }
    return {};
}

void Finder::parse(const QByteArray &p, const QHostAddress &from)
{
    if (p.size() < 12 || !((quint8)p[2] & 0x80)) { // answers only
        return;
    }
    int counts = qFromBigEndian<quint16>(p.constData() + 6) + qFromBigEndian<quint16>(p.constData() + 8) +
                 qFromBigEndian<quint16>(p.constData() + 10);
    int qd = qFromBigEndian<quint16>(p.constData() + 4), pos = 12;
    for (int i = 0; i < qd; i++) {
        if (readName(p, &pos).isEmpty()) {
            return;
        }
        pos += 4;
    }
    QByteArray instance, target, id;
    quint16 port = 0;
    QHostAddress addr;
    for (int i = 0; i < counts && pos < p.size(); i++) {
        QByteArray name = readName(p, &pos);
        if (name.isEmpty() || pos + 10 > p.size()) {
            return;
        }
        quint16 type = qFromBigEndian<quint16>(p.constData() + pos);
        int len = qFromBigEndian<quint16>(p.constData() + pos + 8);
        int data = pos + 10;
        if (data + len > p.size()) {
            return;
        }
        if (type == 12 && name.compare(kService, Qt::CaseInsensitive) == 0) { // PTR
            int at = data;
            instance = readName(p, &at);
        } else if (type == 33 && len >= 7) { // SRV
            port = qFromBigEndian<quint16>(p.constData() + data + 4);
            int at = data + 6;
            target = readName(p, &at);
        } else if (type == 16) { // TXT
            for (int at = data; at < data + len;) {
                int n = (quint8)p[at];
                QByteArray item = p.mid(at + 1, n);
                if (item.startsWith("id=")) {
                    id = item.mid(3);
                }
                at += 1 + n;
            }
        } else if (type == 1 && len == 4) { // A
            addr = QHostAddress(qFromBigEndian<quint32>(p.constData() + data));
        }
        pos = data + len;
    }
    if (instance.isEmpty()) {
        return;
    }
    Found f;
    QByteArray suffix = QByteArray(".") + kService;
    f.name = QString::fromUtf8(instance.endsWith(suffix) ? instance.left(instance.size() - suffix.size())
                                                         : instance);
    f.host = (addr.isNull() ? from : addr).toString();
    f.port = port ? port : kPort;
    f.deviceId = id;
    emit found(f);
}

// ---- Frames on a socket, waited for ------------------------------------------------------

static QByteArray framed(const QByteArray &bytes)
{
    char len[4];
    qToLittleEndian<quint32>((quint32)bytes.size(), len);
    return QByteArray(len, 4) + bytes;
}

// Sends a plain message and waits for one frame back. False with a reason.
static bool call(QTcpSocket &sock, QByteArray &buf, const QByteArray &msg, pdalink::Message *resp,
                 int timeoutMs, QString *why)
{
    sock.write(framed(msg));
    QEventLoop loop;
    QTimer t;
    t.setSingleShot(true);
    QObject::connect(&t, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&sock, &QTcpSocket::readyRead, &loop, &QEventLoop::quit);
    QObject::connect(&sock, &QTcpSocket::disconnected, &loop, &QEventLoop::quit);
    t.start(timeoutMs);
    for (;;) {
        buf += sock.readAll();
        if (buf.size() >= 4) {
            quint32 n = qFromLittleEndian<quint32>(buf.constData());
            if (n > 64 * 1024) {
                *why = QObject::tr("The Almanac sent something this program does not understand.");
                return false;
            }
            if ((quint32)buf.size() >= 4 + n) {
                QByteArray m = buf.mid(4, (int)n);
                buf.remove(0, 4 + (int)n);
                if (!pdalink::parse(m, resp)) {
                    *why = QObject::tr("The Almanac sent something this program does not understand.");
                    return false;
                }
                return true;
            }
        }
        if (!t.isActive() || sock.state() != QAbstractSocket::ConnectedState) {
            *why = sock.state() != QAbstractSocket::ConnectedState
                       ? QObject::tr("The Almanac closed the connection.")
                       : QObject::tr("The Almanac did not answer in time.");
            return false;
        }
        loop.exec();
    }
}

static bool connectTo(QTcpSocket &sock, const QString &host, quint16 port, QString *why)
{
    sock.connectToHost(host, port);
    QEventLoop loop;
    QTimer t;
    t.setSingleShot(true);
    QObject::connect(&t, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&sock, &QTcpSocket::connected, &loop, &QEventLoop::quit);
    QObject::connect(&sock, &QTcpSocket::errorOccurred, &loop, &QEventLoop::quit);
    t.start(8000);
    if (sock.state() != QAbstractSocket::ConnectedState) {
        loop.exec();
    }
    if (sock.state() != QAbstractSocket::ConnectedState) {
        *why = QObject::tr("Could not reach %1. Check that the Almanac is on, joined to the same "
                           "Wi-Fi network, and that Settings, Desktop Sync is on.\n\n%2")
                   .arg(host, sock.errorString());
        return false;
    }
    return true;
}

static QString refusal(const pdalink::Message &m)
{
    QByteArray e = m.value("error");
    if (e == "refused") {
        return QObject::tr("The Almanac did not accept the pairing. On the Almanac, open Settings, "
                           "Desktop Sync, Pair Computer... first, and tap Pair when the numbers match.");
    }
    if (e == "busy") {
        return QObject::tr("The Almanac is busy with another sync. Try again when it is done.");
    }
    QByteArray msg = m.value("message");
    return msg.isEmpty() ? QObject::tr("The Almanac said: %1").arg(QString::fromUtf8(e)) : QString::fromUtf8(msg);
}

bool pair(const QString &host, quint16 port, const QString &clientName,
          const std::function<bool(quint32, const QString &)> &confirm, Pairing *out, QString *why)
{
    QTcpSocket sock;
    QByteArray buf;
    if (!connectTo(sock, host, port, why)) {
        return false;
    }
    linksec_pair_t ps;
    QByteArray rnd = randomBytes(LINKSEC_RANDOM);
    linksec_pair_begin(&ps, false, (const uint8_t *)rnd.constData());
    struct Wipe {
        linksec_pair_t *p;
        ~Wipe()
        {
            linksec_pair_end(p);
        }
    } wipe{&ps};
    char hex[2 * LINKSEC_KEY + 1];
    linksec_hex(ps.pub, LINKSEC_KEY, hex);

    pdalink::Message m;
    if (!call(sock, buf,
              pdalink::build({{"op", "pair"}, {"client", clientName.toUtf8()}, {"client-id", clientId()},
                              {"key", hex}}),
              &m, 15000, why)) {
        return false;
    }
    if (!m.ok()) {
        *why = refusal(m);
        return false;
    }
    QByteArray key = QByteArray::fromHex(m.value("key")), commit = QByteArray::fromHex(m.value("commit"));
    if (key.size() != LINKSEC_KEY || commit.size() != 32 ||
        !linksec_pair_peer(&ps, (const uint8_t *)key.constData())) {
        *why = QObject::tr("The Almanac's answer was not right. Try again.");
        return false;
    }
    linksec_pair_commit(&ps, (const uint8_t *)commit.constData());
    QString device = QString::fromUtf8(m.value("name"));
    QByteArray deviceId = m.value("device-id");

    char nhex[2 * LINKSEC_NONCE + 1];
    linksec_hex(ps.nonce, LINKSEC_NONCE, nhex);
    if (!call(sock, buf, pdalink::build({{"op", "pair-nonce"}, {"nonce", nhex}}), &m, 15000, why)) {
        return false;
    }
    QByteArray nonce = QByteArray::fromHex(m.value("nonce"));
    if (!m.ok() || nonce.size() != LINKSEC_NONCE || !linksec_pair_nonce(&ps, (const uint8_t *)nonce.constData())) {
        // The device's nonce does not match what it committed to: someone in between.
        *why = m.ok() ? QObject::tr("The pairing was not safe (the Almanac's answers did not "
                                    "match). Nothing was paired.")
                      : refusal(m);
        return false;
    }
    quint32 code = linksec_pair_code(&ps);
    if (!confirm(code, device)) {
        *why = QObject::tr("Not paired: the numbers were not the same.");
        return false;
    }
    // Waits for the Almanac's person to tap Pair.
    if (!call(sock, buf, pdalink::build({{"op", "pair-done"}}), &m, 180000, why)) {
        return false;
    }
    if (!m.ok()) {
        *why = refusal(m);
        return false;
    }
    Pairing p;
    p.deviceId = m.value("device-id").isEmpty() ? deviceId : m.value("device-id");
    p.name = device;
    p.host = host;
    p.port = port;
    p.key.resize(LINKSEC_KEY);
    linksec_pair_key(&ps, (uint8_t *)p.key.data());
    savePairing(p);
    sock.disconnectFromHost();
    *out = p;
    return true;
}

// ---- The sealed transport -------------------------------------------------------------------

struct Transport::Session {
    linksec_session_t s;
    ~Session()
    {
        linksec_session_end(&s);
    }
};

Transport::Transport(const Pairing &p, QObject *parent) : LinkTransport(parent), p_(p)
{
    connect(&sock_, &QTcpSocket::connected, this, [this] {
        nonce_ = randomBytes(LINKSEC_NONCE);
        sock_.write(framed(pdalink::build({{"op", "session"}, {"client-id", clientId()}, {"nonce", nonce_.toHex()}})));
    });
    connect(&sock_, &QTcpSocket::readyRead, this, &Transport::readMore);
    connect(&sock_, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError e) {
        emit failed(e == QAbstractSocket::RemoteHostClosedError ? tr("The Almanac closed the connection.")
                                                                : sock_.errorString());
    });
}

Transport::~Transport() = default;

void Transport::start()
{
    sock_.connectToHost(p_.host, p_.port);
}

void Transport::send(const QByteArray &message)
{
    if (!s_) {
        return;
    }
    QByteArray out(message.size() + LINKSEC_TAG, Qt::Uninitialized);
    int n = linksec_seal(&s_->s, (const uint8_t *)message.constData(), (int)message.size(), (uint8_t *)out.data());
    sock_.write(framed(out.left(n)));
}

void Transport::stop()
{
    sock_.disconnectFromHost();
    if (sock_.state() != QAbstractSocket::UnconnectedState) {
        sock_.waitForDisconnected(2000);
    }
    s_.reset();
}

void Transport::readMore()
{
    buf_ += sock_.readAll();
    while (buf_.size() >= 4) {
        quint32 n = qFromLittleEndian<quint32>(buf_.constData());
        if (n > 64 * 1024) {
            emit failed(tr("The Almanac sent something this program does not understand."));
            sock_.abort();
            return;
        }
        if ((quint32)buf_.size() < 4 + n) {
            return;
        }
        QByteArray f = buf_.mid(4, (int)n);
        buf_.remove(0, 4 + (int)n);
        frame(f);
    }
}

void Transport::frame(const QByteArray &bytes)
{
    if (!s_) { // the answer to "session", the last plain message
        pdalink::Message m;
        QByteArray nd;
        if (!pdalink::parse(bytes, &m)) {
            emit failed(tr("The Almanac sent something this program does not understand."));
            return;
        }
        nd = QByteArray::fromHex(m.value("nonce"));
        if (!m.ok() || nd.size() != LINKSEC_NONCE) {
            emit failed(m.value("error") == "not-paired"
                            ? tr("This computer is not paired with the Almanac any more (it was "
                                 "forgotten there). Pair it again.")
                            : refusal(m));
            return;
        }
        device_ = QString::fromUtf8(m.value("name"));
        s_ = std::make_unique<Session>();
        linksec_session(&s_->s, (const uint8_t *)p_.key.constData(), (const uint8_t *)nonce_.constData(),
                        (const uint8_t *)nd.constData(), false);
        emit ready();
        return;
    }
    QByteArray out(bytes.size(), Qt::Uninitialized);
    int n = linksec_open(&s_->s, (const uint8_t *)bytes.constData(), (int)bytes.size(), (uint8_t *)out.data());
    if (n < 0) {
        emit failed(tr("A message from the Almanac did not check out; the connection was closed."));
        sock_.abort();
        return;
    }
    emit received(out.left(n));
}

} // namespace wifilink
