// test_store.cpp — the store client (src/storeclient.h) against the OS repo's test source
// (os/tests/ui/store/v1, v2 and other: signed with test keys by os/tools/mkstoretest.sh),
// served by a small local web server: adding a source by its key, the signed lists, pages
// with their versions and what's new, icons, installing on a card with the device's code,
// updates, an earlier version, a second source, a list its key didn't sign.
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

#include "apps.h"
#include "storeclient.h"

// Serves files from `root` at http://127.0.0.1:PORT/store/..., `other` at /other/..., or
// `override` for a path.
class WebServer : public QObject
{
    Q_OBJECT
  public:
    QTcpServer server;
    QString root, other;
    QMap<QString, QByteArray> override;
    QStringList asked;

    WebServer()
    {
        server.listen(QHostAddress::LocalHost);
        connect(&server, &QTcpServer::newConnection, this, [this]() {
            QTcpSocket *s = server.nextPendingConnection();
            connect(s, &QTcpSocket::readyRead, this, [this, s]() {
                QByteArray req = s->readAll();
                QString path = QString::fromLatin1(req.split(' ').value(1));
                asked << path;
                QByteArray body;
                int status = 200;
                if (override.contains(path)) {
                    body = override[path];
                } else {
                    bool o = path.startsWith("/other/");
                    QFile f(o ? other + path.mid(6) : root + path.mid(QString("/store").size()));
                    if ((o || path.startsWith("/store/")) && !path.contains("..") && f.open(QIODevice::ReadOnly)) {
                        body = f.readAll();
                    } else {
                        status = 404;
                    }
                }
                s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nConnection: close\r\n"
                         "Content-Length: " + QByteArray::number(body.size()) + "\r\n\r\n" + body);
                s->disconnectFromHost();
            });
        });
    }
    QString url() const
    {
        return QString("http://127.0.0.1:%1/store/").arg(server.serverPort());
    }
};

static QString s_work, s_os; // from the command line (QtTest would read them as test names)

class TestStore : public QObject
{
    Q_OBJECT
    QString work_, os_;

  private slots:
    void initTestCase()
    {
        QVERIFY2(!s_work.isEmpty(), "usage: test_store WORKDIR OS_DIR");
        work_ = s_work;
        os_ = s_os;
        QDir(work_).removeRecursively();
        QVERIFY(QDir().mkpath(work_ + "/card/PDA"));
    }

    void addresses()
    {
        QCOMPARE(StoreClient::sourceUrl("www.test/store"), QString("https://www.test/store/"));
        QCOMPARE(StoreClient::sourceUrl("github.com/ann/apps"),
                 QString("https://raw.githubusercontent.com/ann/apps/HEAD/almanac/"));
        QCOMPARE(StoreClient::sourceUrl(""), QString());
    }

    void flow()
    {
        WebServer web;
        web.root = os_ + "/tests/ui/store/v1";
        QString card = work_ + "/card", data = work_ + "/data";
        StoreClient c(data);
        QCOMPARE(c.apps().size(), 0);

        // its key, and the fingerprint almanac-store printed for the test key
        QSignalSpy key(&c, &StoreClient::keyFetched);
        c.fetchKey(web.url());
        QVERIFY(key.wait(5000));
        QVERIFY2(key[0][2].toString().isEmpty(), qPrintable(key[0][2].toString()));
        QByteArray k = key[0][1].toByteArray();
        QCOMPARE(StoreClient::fingerprint(k), QString("zcpc xfhk zdhk vmkd qzth mmcd rdwh zwph"));
        c.addSource("Test Apps", web.url(), k);

        // the signed list
        QSignalSpy ref(&c, &StoreClient::refreshed);
        c.refresh();
        QVERIFY(ref.wait(5000));
        QCOMPARE(ref[0][0].toStringList(), QStringList());
        QCOMPARE(c.apps().size(), 3);
        int tiles = -1;
        for (int i = 0; i < c.apps().size(); i++) {
            if (QString(c.apps()[i].app.id) == "tiles") {
                tiles = i;
            }
        }
        QVERIFY(tiles >= 0);
        QCOMPARE(QString(c.apps()[tiles].app.version), QString("1.0"));

        // its page and icon, checked against the list
        QSignalSpy page(&c, &StoreClient::pageReady);
        c.fetchPage(tiles);
        QVERIFY(page.wait(5000));
        StorePage p1 = page[0][1].value<StorePage>();
        QVERIFY2(page[0][2].toString().isEmpty(), qPrintable(page[0][2].toString()));
        QVERIFY(p1.description.contains("fifteen puzzle"));
        QCOMPARE(p1.versions.size(), 1);
        QSignalSpy icon(&c, &StoreClient::iconReady);
        c.fetchIcon(tiles);
        QVERIFY(icon.wait(5000));
        const QImage tile = icon[0][1].value<QImage>(); // 24 x 24 in the middle of 32 x 32
        QCOMPARE(tile.size(), QSize(32, 32));
        QCOMPARE(tile.pixel(4, 4), qRgb(255, 255, 255));
        QCOMPARE(tile.pixel(5, 5), qRgb(0, 0, 0));

        // installed with the device's code; it came from this source
        QSignalSpy inst(&c, &StoreClient::installed);
        c.install(tiles, card);
        QVERIFY(inst.wait(5000));
        QVERIFY2(inst[0][1].toBool(), qPrintable(inst[0][2].toString()));
        QFile m(card + "/PDA/apps/tiles.pda/manifest.json");
        QVERIFY(m.open(QIODevice::ReadOnly));
        QVERIFY(m.readAll().contains("\"version\": \"1.0\""));
        m.close(); // Windows moves no folder with an open file in it
        QVERIFY(!QFile::exists(card + "/PDA/.cache/store/download.pda"));
        // where it came from: on the card, where the device's Store reads it
        QCOMPARE(Apps::origin(card, "tiles"), web.url());
        QFile og(card + "/PDA/apps/.origins.json");
        QVERIFY(og.open(QIODevice::ReadOnly));
        QVERIFY(og.readAll().contains(("\"tiles\": \"" + web.url() + "\"").toUtf8()));
        og.close();
        QList<AppPackage> on = Apps::installed(card);
        QCOMPARE(on.size(), 1);
        QVERIFY(!c.isUpdate(tiles, on[0].version, Apps::origin(card, "tiles")));

        // Tiles 1.1: an update from the same source
        web.root = os_ + "/tests/ui/store/v2";
        c.refresh();
        QVERIFY(ref.wait(5000));
        QCOMPARE(ref[1][0].toStringList(), QStringList());
        for (int i = 0; i < c.apps().size(); i++) {
            if (QString(c.apps()[i].app.id) == "tiles") {
                tiles = i;
            }
        }
        QCOMPARE(QString(c.apps()[tiles].app.version), QString("1.1"));
        QVERIFY(c.isUpdate(tiles, "1.0", Apps::origin(card, "tiles")));
        QVERIFY(!c.isUpdate(tiles, "1.0", "https://elsewhere.test/"));

        // its page lists 1.1 and 1.0, with what's new in each
        c.fetchPage(tiles);
        QVERIFY(page.wait(5000));
        StorePage p2 = page[1][1].value<StorePage>();
        QCOMPARE(p2.versions.size(), 2);
        QCOMPARE(p2.versions[0].version, QString("1.1"));
        QCOMPARE(p2.versions[1].version, QString("1.0"));
        QVERIFY(p2.changes.contains("Shuffle"));
        QVERIFY(p2.versions[0].changes.contains("Shuffle"));
        QCOMPARE(p2.versions[1].changes, QString("The first version."));
        QCOMPARE(p2.versions[1].date, QString("2026-12-10"));
        c.install(tiles, card);
        QVERIFY(inst.wait(5000));
        QVERIFY2(inst[1][1].toBool(), qPrintable(inst[1][2].toString()));
        QCOMPARE(Apps::installed(card)[0].version, QString("1.1"));

        // back to 1.0, its package checked against the page's sum
        c.install(tiles, card, p2.versions[1]);
        QVERIFY(inst.wait(5000));
        QVERIFY2(inst[2][1].toBool(), qPrintable(inst[2][2].toString()));
        QCOMPARE(Apps::installed(card)[0].version, QString("1.0"));
        StoreVersion bad = p2.versions[1];
        bad.sha256[0] = char(bad.sha256[0] ^ 1);
        c.install(tiles, card, bad);
        QVERIFY(inst.wait(5000));
        QVERIFY(!inst[3][1].toBool());
        c.install(tiles, card);
        QVERIFY(inst.wait(5000));
        QCOMPARE(Apps::installed(card)[0].version, QString("1.1"));

        // a package that isn't the one the list names is refused
        web.override["/store/pkg/units.1.0.pda"] = "not the package";
        int units = -1;
        for (int i = 0; i < c.apps().size(); i++) {
            if (QString(c.apps()[i].app.id) == "units") {
                units = i;
            }
        }
        c.install(units, card);
        QVERIFY(inst.wait(5000));
        QVERIFY(!inst[5][1].toBool());
        QCOMPARE(Apps::installed(card).size(), 1);

        // a second source with Tiles 1.2: the app is in both; installing from it moves its
        // origin there, and the first source no longer offers it as an update
        web.other = os_ + "/tests/ui/store/other";
        QString otherUrl = QString("http://127.0.0.1:%1/other/").arg(web.server.serverPort());
        c.fetchKey(otherUrl);
        QVERIFY(key.wait(5000));
        c.addSource("More Apps", otherUrl, key[1][1].toByteArray());
        c.refresh();
        QVERIFY(ref.wait(5000));
        QCOMPARE(ref[2][0].toStringList(), QStringList());
        int there = -1, copies = 0;
        for (int i = 0; i < c.apps().size(); i++) {
            if (QString(c.apps()[i].app.id) == "tiles") {
                copies++;
                if (c.apps()[i].source == 1) {
                    there = i;
                }
            }
        }
        QCOMPARE(copies, 2);
        QCOMPARE(QString(c.apps()[there].app.version), QString("1.2"));
        QVERIFY(!c.isUpdate(there, "1.1", Apps::origin(card, "tiles")));
        c.install(there, card);
        QVERIFY(inst.wait(5000));
        QVERIFY2(inst[6][1].toBool(), qPrintable(inst[6][2].toString()));
        QCOMPARE(Apps::installed(card)[0].version, QString("1.2"));
        QCOMPARE(Apps::origin(card, "tiles"), otherUrl);
        c.removeSource(otherUrl);
        Apps::setOrigin(card, "tiles", web.url());
        for (int i = 0; i < c.apps().size(); i++) {
            if (QString(c.apps()[i].app.id) == "tiles") {
                tiles = i;
            }
        }

        // v1's list with v2's signature: refused, the last good list kept
        QFile v1(os_ + "/tests/ui/store/v1/index.json");
        QVERIFY(v1.open(QIODevice::ReadOnly));
        web.override["/store/index.json"] = v1.readAll();
        c.refresh();
        QVERIFY(ref.wait(5000));
        QCOMPARE(ref[3][0].toStringList().size(), 1);
        QVERIFY(ref[3][0].toStringList()[0].contains("not signed by its key"));
        QCOMPARE(QString(c.apps()[tiles].app.version), QString("1.1"));

        // a source whose key is another's: its cached list is never shown
        StoreClient again(data);
        QCOMPARE(again.sources().size(), 1);
        QCOMPARE(again.apps().size(), 3);
        QCOMPARE(Apps::origin(card, "tiles"), web.url());
        again.addSource("Test Apps", web.url(), QByteArray(32, 'x'));
        QCOMPARE(again.apps().size(), 0);
        again.removeSource(web.url());
        QCOMPARE(StoreClient(data).sources().size(), 0);

        // a package from a file came from nowhere; deleting forgets too
        QString why;
        QVERIFY2(Apps::installFile(os_ + "/tests/ui/store/v2/pkg/tiles.1.1.pda", card, {}, &why), qPrintable(why));
        QCOMPARE(Apps::origin(card, "tiles"), QString());
        Apps::setOrigin(card, "tiles", web.url());
        QVERIFY(Apps::remove("tiles", card, &why));
        QCOMPARE(Apps::origin(card, "tiles"), QString());
    }

    void dropped()
    {
        // Apps on Card's Install App... with a .pda file
        QString card = work_ + "/card2";
        QVERIFY(QDir().mkpath(card + "/PDA"));
        QString why;
        QVERIFY2(Apps::installFile(os_ + "/tests/ui/store/v1/pkg/units.1.0.pda", card, {}, &why), qPrintable(why));
        QCOMPARE(Apps::installed(card).size(), 1);
        QVERIFY(!Apps::installFile(os_ + "/tests/ui/store/v1/index.json", card, {}, &why));
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc >= 3) {
        s_work = QString::fromLocal8Bit(argv[1]);
        s_os = QString::fromLocal8Bit(argv[2]);
    }
    TestStore t;
    // through a file: on Windows Qt's tests write nothing where ctest can see it
    const QString said = s_work + "-said.txt";
    const int failed = QTest::qExec(&t, {"test_store", "-o", said + ",txt"});
    QFile f(said);
    if (f.open(QIODevice::ReadOnly)) {
        fputs(f.readAll().constData(), stdout);
    }
    return failed;
}
#include "test_store.moc"
