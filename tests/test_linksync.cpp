// test_linksync.cpp — PDA Link packets, then sync over the protocol with the device
// simulator (pda-sim from the OS repo, through its TCP bridge `phone socket PORT`).
// Usage: test_linksync <work dir> <OS repo> [<pda-sim>]  (no simulator: packets only)
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <cstdio>

#include "card.h"
#include "link.h"
#include "linksync.h"
#include "records.h"
#include "wifilink.h"

#include <QProcessEnvironment>
#include <QSettings>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtEndian>

static int s_fail;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) {                                                                               \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c);            \
            s_fail++;                                                                             \
        }                                                                                         \
    } while (0)
#define CHECK_EQ(a, b)                                                                            \
    do {                                                                                          \
        long long a_ = (a), b_ = (b);                                                             \
        if (a_ != b_) {                                                                           \
            std::fprintf(stderr, "%s:%d: %s == %lld, expected %lld\n", __FILE__, __LINE__, #a,    \
                         a_, b_);                                                                 \
            s_fail++;                                                                             \
        }                                                                                         \
    } while (0)

static QString s_work, s_os, s_sim, s_dev, s_pc;
static int s_reads; // items the last session read from the device

static void put(const QString &root, const QString &rel, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(root + "/PDA/" + rel).absolutePath());
    QFile f(root + "/PDA/" + rel);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(text);
}

static rec::Recs recs(const QString &root, rec::Kind k)
{
    rec::Recs r;
    QString why;
    rec::Side(root).list(k, false, &r, &why);
    Card::instance().useFolder({});
    return r;
}

// True if both sides hold the same records (by ID and text) for every kind.
static bool same(const QString &a, const QString &b)
{
    bool ok = true;
    for (int k = 0; k < rec::KCount; k++) {
        rec::Recs x = recs(a, (rec::Kind)k), y = recs(b, (rec::Kind)k);
        if (x.keys() != y.keys()) {
            std::fprintf(stderr, "%s: ids differ: %s | %s\n", rec::kKindName[k],
                         qPrintable(x.keys().join(",")), qPrintable(y.keys().join(",")));
            ok = false;
            continue;
        }
        for (auto it = x.begin(); it != x.end(); ++it) {
            QByteArray tx = it->text, ty = y[it.key()].text;
            if (k == rec::KTodo) { /* each side stamps its own change time when it saves */
                static const QRegularExpression changed(", \"changed\": \"[^\"]*\"");
                tx = QString::fromUtf8(tx).remove(changed).toUtf8();
                ty = QString::fromUtf8(ty).remove(changed).toUtf8();
            }
            if (tx != ty) {
                std::fprintf(stderr, "%s %s differs:\n%s\n---\n%s\n", rec::kKindName[k],
                             qPrintable(it.key()), it->text.constData(), y[it.key()].text.constData());
                ok = false;
            }
        }
    }
    return ok;
}

// One session: starts the simulator on the device's data (pairing a phone afresh), syncs,
// and waits for it to finish. Returns the result.
static SyncResult session(bool *merged = nullptr)
{
    SyncResult res;
    quint16 port = (quint16)(20000 + QRandomGenerator::global()->bounded(20000));
    QFile in(s_os + "/tests/web/link.txt");
    CHECK(in.open(QIODevice::ReadOnly));
    QString script = s_work + "/link.txt";
    QFile out(script);
    CHECK(out.open(QIODevice::WriteOnly));
    out.write(in.readAll().replace("PORT", QByteArray::number(port)));
    out.close();
    QDir(s_dev + "/flash").removeRecursively(); /* settings: pair again; the card stays */

    QProcess sim;
    sim.setProcessChannelMode(QProcess::SeparateChannels);
    sim.start(s_sim, {"--headless", "--script", script, "--data-dir", s_dev});
    QByteArray err;
    while (!err.contains("phone socket: listening") && sim.state() != QProcess::NotRunning) {
        sim.waitForReadyRead(200);
        err += sim.readAllStandardError();
    }
    CHECK(err.contains("phone socket: listening"));

    TcpLinkTransport t(port);
    LinkClient client(&t);
    QString why;
    CHECK(client.open(5000, &why));
    LinkSync ls(&client, s_pc, s_work + "/state");
    bool ok = ls.start("test", &why) && ls.pull({}, &why);
    if (!ok) {
        std::fprintf(stderr, "session: %s\n", qPrintable(why));
        s_fail++;
    } else {
        bool merge = ls.firstSync() || ls.mergeNext();
        if (merged) {
            *merged = merge;
        }
        res = ls.run(merge, {});
        for (const QString &e : res.errors) {
            std::fprintf(stderr, "sync error: %s\n", qPrintable(e));
        }
        ls.finish();
    }
    s_reads = ls.itemsRead();
    CHECK(ls.deviceName().size() > 0);
    client.close();
    sim.waitForFinished(20000);
    err += sim.readAllStandardError();
    if (sim.exitCode() != 0) {
        std::fprintf(stderr, "simulator failed:\n%s\n", err.constData());
        s_fail++;
    }
    return res;
}

// Over Wi-Fi: the simulator listens on a real port (--link-port), Desktop pairs with it (the
// script taps Pair once the code shows), then syncs through the sealed transport.
static SyncResult wifiSession(bool pairFirst, bool *merged)
{
    SyncResult res;
    quint16 port = (quint16)(20000 + QRandomGenerator::global()->bounded(20000));
    QProcess sim;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("PDA_SIM_REAL_NET", "1");
    sim.setProcessEnvironment(env);
    sim.setProcessChannelMode(QProcess::SeparateChannels);
    QString script = s_os + "/tests/web/desksync.txt";
    if (!pairFirst) { /* already paired: only the sync */
        QFile in(script);
        CHECK(in.open(QIODevice::ReadOnly));
        QByteArray t = in.readAll();
        t = t.left(t.indexOf("tap 102 224")) + "app memo\nwait 50\ndesktop await left\nwait 50\n";
        script = s_work + "/desksync2.txt";
        QFile out(script);
        CHECK(out.open(QIODevice::WriteOnly));
        out.write(t);
    }
    sim.start(s_sim, {"--headless", "--script", script, "--data-dir", s_dev, "--link-port",
                      QString::number(port)});
    QByteArray err;
    while (!err.contains("Wi-Fi sync listening") && sim.state() != QProcess::NotRunning) {
        sim.waitForReadyRead(200);
        err += sim.readAllStandardError();
    }
    CHECK(err.contains("Wi-Fi sync listening"));

    QString why;
    wifilink::Pairing p;
    if (pairFirst) {
        quint32 shown = 1000000;
        bool ok = wifilink::pair(
            "127.0.0.1", port, "test pc",
            [&](quint32 code, const QString &device) {
                shown = code;
                CHECK(!device.isEmpty());
                return true;
            },
            &p, &why);
        if (!ok) {
            std::fprintf(stderr, "pairing: %s\n", qPrintable(why));
        }
        CHECK(ok && shown < 1000000 && p.key.size() == 32 && p.deviceId.size() == 16);
        CHECK(wifilink::pairings().size() == 1);
    } else {
        CHECK(wifilink::pairings().size() == 1);
        p = wifilink::pairings().value(0);
        p.port = port; /* the simulator listens on a new port each time */
    }
    wifilink::Transport t(p);
    LinkClient client(&t);
    CHECK(client.open(8000, &why));
    LinkSync ls(&client, s_pc, s_work + "/wifistate");
    bool ok = ls.start("test", &why) && ls.pull({}, &why);
    if (!ok) {
        std::fprintf(stderr, "wi-fi session: %s\n", qPrintable(why));
        s_fail++;
    } else {
        *merged = ls.firstSync() || ls.mergeNext();
        res = ls.run(*merged, {});
        for (const QString &e : res.errors) {
            std::fprintf(stderr, "sync error: %s\n", qPrintable(e));
        }
        ls.finish();
        pdalink::Message m; /* the Device page's summary, sealed like the rest */
        CHECK(client.request({{"op", "device"}}, {}, &m, &why) && m.ok());
        QJsonObject info = QJsonDocument::fromJson(m.body).object();
        CHECK(info.value("format").toInt() == 1 && info.value("battery").isObject());
        CHECK(info.value("name").toString() == t.deviceName());
    }
    CHECK(t.deviceName().size() > 0);
    client.close();
    sim.waitForFinished(30000);
    err += sim.readAllStandardError();
    if (sim.exitCode() != 0 || !ok || getenv("SHOW_SIM")) {
        std::fprintf(stderr, "simulator (exit %d):\n%s\n", sim.exitCode(), err.constData());
        s_fail += sim.exitCode() != 0;
    }
    return res;
}

// An mDNS answer as lwIP's responder sends it: PTR, SRV, TXT and A.
static void mdnsAnswer()
{
    QByteArray p;
    p.append("\x00\x00\x84\x00\x00\x00\x00\x04\x00\x00\x00\x00", 12);
    auto name = [&](const QList<QByteArray> &labels) {
        for (const QByteArray &l : labels) {
            p.append((char)l.size());
            p.append(l);
        }
        p.append('\0');
    };
    auto rr = [&](quint16 type, const QByteArray &data) {
        char h[10] = {0};
        qToBigEndian<quint16>(type, h);
        qToBigEndian<quint16>(1, h + 2);
        qToBigEndian<quint32>(120, h + 4);
        qToBigEndian<quint16>((quint16)data.size(), h + 8);
        p.append(h, 10);
        p.append(data);
    };
    name({"_almanac-link", "_tcp", "local"});
    QByteArray inst;
    inst.append((char)7).append("Almanac").append("\xc0\x0c", 2); /* pointer to the service */
    int instAt = (int)p.size() + 10;
    rr(12, inst);
    p.append("\xc0", 1).append((char)instAt); /* the instance name, by pointer */
    QByteArray srv("\x00\x00\x00\x00\x12\x88", 6);
    srv.append((char)7).append("almanac").append((char)5).append("local").append('\0');
    rr(33, srv);
    p.append("\xc0", 1).append((char)instAt);
    rr(16, QByteArray("\x13id=0123456789abcdef\x03v=1", 24));
    name({"almanac", "local"});
    rr(1, QByteArray("\xc0\xa8\x01\x17", 4));
    wifilink::Finder f;
    QList<wifilink::Found> got;
    QObject::connect(&f, &wifilink::Finder::found, [&](const wifilink::Found &x) { got.append(x); });
    f.parseForTest(p, QHostAddress("10.0.0.9"));
    CHECK_EQ(got.size(), 1);
    if (!got.isEmpty()) {
        CHECK(got[0].name == "Almanac");
        CHECK(got[0].host == "192.168.1.23");
        CHECK_EQ(got[0].port, 4744);
        CHECK(got[0].deviceId == "0123456789abcdef");
    }
    CHECK(wifilink::Finder::question().size() == 12 + 26 + 4);
    CHECK(wifilink::codeText(7042) == "007 042");
}

static void packets()
{
    using namespace pdalink;
    CHECK_EQ(crc32("123456789"), 0xcbf43926u);
    QByteArray body = "héllo\nworld";
    QByteArray msg = build({{"op", "put"}, {"kind", "memo"}, {"id", QByteArray()}}, body);
    Message m;
    CHECK(parse(msg, &m));
    CHECK(m.value("op") == "put" && m.value("id").isNull() && m.body == body);
    CHECK(!parse(msg.left(msg.size() - 1), &m)); /* body shorter than its length */
    for (int room : {1, 19, 243}) {
        Reassembler r;
        Reassembler::Result last = Reassembler::Error;
        for (const QByteArray &p : toPackets(msg, room)) {
            last = r.feed(p);
        }
        CHECK(last == Reassembler::Done && r.message() == msg);
    }
    QList<QByteArray> bad = toPackets(msg, 19);
    bad[1][3] = bad[1][3] ^ 1;
    Reassembler r;
    Reassembler::Result last = Reassembler::More;
    for (const QByteArray &p : bad) {
        last = r.feed(p);
    }
    CHECK(last == Reassembler::Error);
    CHECK(r.feed(QByteArray("\x02x", 2)) == Reassembler::Error); /* DATA before START */
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 3) {
        std::fprintf(stderr, "usage: test_linksync <work dir> <OS repo> [<pda-sim>]\n");
        return 2;
    }
    s_work = argv[1];
    s_os = argv[2];
    QSettings::setDefaultFormat(QSettings::IniFormat); /* the test's own pairings */
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, s_work + "/settings");
    QCoreApplication::setOrganizationName("AlmanacTest");
    QCoreApplication::setApplicationName("test_linksync");
    packets();
    mdnsAnswer();
    if (argc < 4) {
        std::printf("packets ok; no simulator given, protocol sync not tested\n");
        return s_fail ? 1 : 0;
    }
    s_sim = argv[3];
    QDir(s_work).removeRecursively();
    QDir().mkpath(s_work);
    s_dev = s_work + "/device";
    s_pc = s_work + "/pc";
    QString why;
    CHECK(Card::instance().open(s_pc, s_work + "/pcstate", true, &why));
    Card::instance().useFolder({});

    // The device's card and the PC's copy before the first sync. Both have a memo
    // 0001.md (different ones: the merge keeps both, the PC's under the device's next
    // name on both sides).
    put(s_dev + "/sd", "memos/0001.md", "Device memo\n\nwritten on the PDA\n");
    put(s_dev + "/sd", "contacts.vcf",
        "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:dev-c1\r\nN:Lovelace;Ada;;;\r\nFN:Ada Lovelace\r\n"
        "TEL;TYPE=CELL:555-0101\r\nEND:VCARD\r\n");
    put(s_dev + "/sd", "datebook.ics",
        "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\nBEGIN:VEVENT\r\nUID:dev-e1\r\n"
        "DTSTART:20261125T100000\r\nDTEND:20261125T110000\r\nSUMMARY:Design review\r\n"
        "END:VEVENT\r\nBEGIN:VEVENT\r\nUID:dev-e2\r\nDTSTART:20261130T090000\r\n"
        "DTEND:20261130T093000\r\nSUMMARY:Stand-up\r\nRRULE:FREQ=WEEKLY\r\nEND:VEVENT\r\n"
        "BEGIN:VEVENT\r\nUID:dev-e2\r\nRECURRENCE-ID:20261207T090000\r\n"
        "DTSTART:20261207T100000\r\nDTEND:20261207T103000\r\nSUMMARY:Stand-up (moved)\r\n"
        "END:VEVENT\r\nEND:VCALENDAR\r\n");
    put(s_dev + "/sd", "todo.json",
        "[{\"id\": \"dev-t1\", \"text\": \"Buy milk\", \"done\": false, \"priority\": 2}]\n");
    put(s_pc, "memos/0001.md", "PC memo\n\nwritten on the computer\n");
    put(s_pc, "contacts.vcf",
        "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:pc-c1\r\nN:Hopper;Grace;;;\r\nFN:Grace Hopper\r\n"
        "END:VCARD\r\n");

    // 1. The first sync merges: everything on both sides, alike.
    bool merged = false;
    SyncResult r = session(&merged);
    CHECK(merged && r.ok());
    CHECK(same(s_pc, s_dev + "/sd"));
    CHECK(recs(s_dev + "/sd", rec::KContact).contains("pc-c1"));
    CHECK(recs(s_pc, rec::KEvent).contains("dev-e2"));
    CHECK_EQ(recs(s_dev + "/sd", rec::KMemo).size(), 2);
    CHECK_EQ(recs(s_pc, rec::KTodo).size(), 1);

    // 2. Nothing changed: nothing to do.
    r = session(&merged);
    CHECK(!merged && r.ok());
    CHECK_EQ(r.changes(), 0);
    CHECK_EQ(s_reads, 0); /* no kind changed: the copy from last time is used */
    CHECK(same(s_pc, s_dev + "/sd"));

    // 3. Changes on both sides: the PC edits the to-do and deletes Grace; the device
    // gets a new contact and loses the PC's memo.
    {
        QFile f(s_pc + "/PDA/todo.json");
        CHECK(f.open(QIODevice::ReadOnly));
        QByteArray t = f.readAll().replace("Buy milk", "Buy oat milk");
        f.close();
        put(s_pc, "todo.json", t);
        Card &c = Card::instance();
        c.useFolder(s_pc);
        CHECK(c.use(Card::Address) == 2);
        for (int i = 0; i < addr_db_count(); i++) {
            if (!strcmp(addr_db_field(i, ADDR_UID), "pc-c1")) {
                addr_db_remove(i);
            }
        }
        CHECK(addr_db_save() >= 0);
        c.useFolder({});
        QFile v(s_dev + "/sd/PDA/contacts.vcf");
        CHECK(v.open(QIODevice::Append));
        v.write("BEGIN:VCARD\r\nVERSION:3.0\r\nUID:dev-c2\r\nN:Rivera;Sam;;;\r\nFN:Sam Rivera\r\n"
                "END:VCARD\r\n");
        v.close();
        QString pcMemo;
        for (const QString &id : recs(s_dev + "/sd", rec::KMemo).keys()) {
            if (recs(s_dev + "/sd", rec::KMemo)[id].text.startsWith("PC memo")) {
                pcMemo = id;
            }
        }
        CHECK(!pcMemo.isEmpty() && QFile::remove(s_dev + "/sd/PDA/memos/" + pcMemo));
        put(s_pc, "memos/0100.md", "<!-- private -->\nSecret plans\n");
    }
    r = session(&merged);
    CHECK(!merged && r.ok());
    CHECK_EQ(r.toCard, 2);      // the to-do and the private memo
    CHECK_EQ(r.deletedCard, 1); // Grace
    CHECK_EQ(r.toPc, 1);        // Sam
    CHECK_EQ(r.deletedPc, 1);   // the memo
    CHECK(same(s_pc, s_dev + "/sd"));
    CHECK(recs(s_dev + "/sd", rec::KTodo).value("dev-t1").text.contains("Buy oat milk"));
    CHECK(!recs(s_dev + "/sd", rec::KContact).contains("pc-c1"));
    CHECK(recs(s_pc, rec::KContact).contains("dev-c2"));
    CHECK_EQ(recs(s_pc, rec::KMemo).size(), 2);
    {
        bool privOnDevice = false;
        for (const rec::Rec &m : recs(s_dev + "/sd", rec::KMemo)) {
            privOnDevice |= m.text == "<!-- private -->\nSecret plans\n";
        }
        CHECK(privOnDevice); /* still private, under the name the device gave it */
        CHECK(!QFile::exists(s_pc + "/PDA/memos/0100.md"));
    }

    // 4. Over Wi-Fi: pair, then sync a memo written on the PC; then again, already paired.
    QSettings().remove("wifi");
    put(s_pc, "memos/0200.md", "Over the air\n\nsent by Wi-Fi\n");
    r = wifiSession(true, &merged);
    CHECK(merged && r.ok()); /* a new device key: its first sync merges */
    CHECK(same(s_pc, s_dev + "/sd"));
    {
        bool there = false;
        for (const rec::Rec &m : recs(s_dev + "/sd", rec::KMemo)) {
            there |= m.text.startsWith("Over the air");
        }
        CHECK(there);
    }
    put(s_pc, "todo.json", "[]\n");
    r = wifiSession(false, &merged);
    CHECK(!merged && r.ok());
    CHECK_EQ(recs(s_dev + "/sd", rec::KTodo).size(), 0);
    CHECK(same(s_pc, s_dev + "/sd"));

    std::printf(s_fail ? "FAILED\n" : "ok\n");
    return s_fail ? 1 : 0;
}
