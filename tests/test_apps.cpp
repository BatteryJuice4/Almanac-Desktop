// test_apps.cpp — installing and deleting Lua apps on a card (src/apps.h), and checking
// firmware files (src/firmware.h).
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QtEndian>
#include <cstdio>

#include "apps.h"
#include "card.h"
#include "firmware.h"

static int s_fail;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) {                                                                               \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c);            \
            s_fail++;                                                                             \
        }                                                                                         \
    } while (0)

static void put(const QString &path, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(text);
}

static void makeApp(const QString &dir, const QByteArray &manifest)
{
    put(dir + "/main.lua", "return {}\n");
    put(dir + "/manifest.json", manifest);
}

// A UF2 file of `n` blocks of `family` from address `addr` (an E10 block first if `e10`).
static void makeUf2(const QString &path, quint32 family, quint32 addr, int n, bool e10 = true)
{
    QByteArray out;
    auto block = [&](quint32 flags, quint32 a, quint32 fam, int no, int total) {
        QByteArray b(512, '\0');
        quint32 w[8] = {0x0A324655, 0x9E5D5157, flags, a, 256, (quint32)no, (quint32)total, fam};
        for (int i = 0; i < 8; i++) {
            qToLittleEndian(w[i], b.data() + i * 4);
        }
        qToLittleEndian<quint32>(0x0AB16F30, b.data() + 508);
        out += b;
    };
    if (e10) {
        block(0xa000, 0x10ffff00, 0xe48bff57, 0, 2);
    }
    for (int i = 0; i < n; i++) {
        block(0x2000, addr + i * 256, family, i, n);
    }
    put(path, out);
}

int main(int argc, char **argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    QString dir = argc > 1 ? argv[1] : QDir::tempPath() + "/almanac-test-apps";
    QString examples = argc > 2 ? argv[2] : QString();
    QDir(dir).removeRecursively();
    QString card = dir + "/card", src = dir + "/src";
    QDir().mkpath(card + "/PDA");
    QString why;
    CHECK(Card::instance().open(card, dir + "/state", false, &why));

    // ---- The SDK's example app installs and is listed with its icon.
    AppPackage tiles;
    CHECK(Apps::readPackage(examples + "/tiles.pda", &tiles, &why));
    CHECK(tiles.id == "tiles" && tiles.name == "Tiles" && tiles.api == 1);
    CHECK(Apps::install(tiles, card, &why));
    QList<AppPackage> in = Apps::installed(card);
    CHECK(in.size() == 1 && in[0].id == "tiles" && !in[0].icon.isNull());
    CHECK(QFileInfo::exists(card + "/PDA/apps/tiles.pda/main.lua"));
    CHECK(!QFileInfo::exists(card + "/PDA/apps/tiles.pda.installing"));

    // ---- Replacing keeps the app's data; the new version's files replace the old ones.
    put(card + "/PDA/appdata/tiles/best.json", "{\"moves\": 31}");
    put(card + "/PDA/apps/tiles.pda/old-only.lua", "-- from 1.0\n");
    makeApp(src + "/v2/tiles.pda", "{\"name\": \"Tiles\", \"version\": \"2.0\", \"api\": 1}");
    AppPackage v2;
    CHECK(Apps::readPackage(src + "/v2/tiles.pda", &v2, &why));
    CHECK(Apps::install(v2, card, &why));
    in = Apps::installed(card);
    CHECK(in.size() == 1 && in[0].version == "2.0");
    CHECK(!QFileInfo::exists(card + "/PDA/apps/tiles.pda/old-only.lua"));
    CHECK(QFileInfo::exists(card + "/PDA/appdata/tiles/best.json"));
    CHECK(!QFileInfo::exists(card + "/PDA/apps/tiles.pda.old"));

    // ---- Packages the device would not list are refused.
    AppPackage bad;
    makeApp(src + "/Bad Name.pda", "{\"api\": 1}");
    CHECK(!Apps::readPackage(src + "/Bad Name.pda", &bad, &why));
    makeApp(src + "/future.pda", "{\"name\": \"Future\", \"api\": 99}");
    CHECK(!Apps::readPackage(src + "/future.pda", &bad, &why) && why.contains("newer"));
    put(src + "/nolua.pda/manifest.json", "{\"api\": 1}");
    CHECK(!Apps::readPackage(src + "/nolua.pda", &bad, &why));
    makeApp(src + "/noapi.pda", "{\"name\": \"No API\"}");
    CHECK(!Apps::readPackage(src + "/noapi.pda", &bad, &why));
    makeApp(src + "/plain", "{\"api\": 1}");
    CHECK(!Apps::readPackage(src + "/plain", &bad, &why));
    CHECK(Apps::installed(card).size() == 1);

    // ---- The device lists at most maxApps(): a new one beyond that is refused.
    for (int i = 1; i < Apps::maxApps(); i++) {
        QDir().mkpath(card + QString("/PDA/apps/app%1.pda").arg(i));
    }
    makeApp(src + "/onemore.pda", "{\"api\": 1}");
    AppPackage more;
    CHECK(Apps::readPackage(src + "/onemore.pda", &more, &why));
    CHECK(!Apps::install(more, card, &why));
    CHECK(Apps::install(v2, card, &why)); /* replacing is still fine */
    for (int i = 1; i < Apps::maxApps(); i++) {
        QDir(card + QString("/PDA/apps/app%1.pda").arg(i)).removeRecursively();
    }

    // ---- Delete removes the app and its data.
    CHECK(Apps::remove("tiles", card, &why));
    CHECK(Apps::installed(card).isEmpty());
    CHECK(!QFileInfo::exists(card + "/PDA/apps/tiles.pda"));
    CHECK(!QFileInfo::exists(card + "/PDA/appdata/tiles"));

    // ---- Firmware files.
    makeUf2(dir + "/good.uf2", 0xe48bff59, 0x10000000, 40);
    Uf2Info u = Firmware::check(dir + "/good.uf2");
    CHECK(u.ok && u.blocks == 41 && u.bytes == 40 * 256 && u.highest == 0x10000000 + 40 * 256);
    makeUf2(dir + "/rp2040.uf2", 0xe48bff56, 0x10000000, 4, false);
    CHECK(!Firmware::check(dir + "/rp2040.uf2").ok);
    makeUf2(dir + "/riscv.uf2", 0xe48bff5a, 0x10000000, 4);
    CHECK(!Firmware::check(dir + "/riscv.uf2").ok);
    makeUf2(dir + "/settings.uf2", 0xe48bff59, 0x10F00000 - 512, 4); /* into /flash */
    CHECK(!Firmware::check(dir + "/settings.uf2").ok);
    makeUf2(dir + "/partial.uf2", 0xe48bff59, 0x10010000, 4);
    CHECK(!Firmware::check(dir + "/partial.uf2").ok);
    put(dir + "/text.uf2", QByteArray(1024, 'x'));
    CHECK(!Firmware::check(dir + "/text.uf2").ok);
    put(dir + "/odd.uf2", QByteArray(700, '\0'));
    CHECK(!Firmware::check(dir + "/odd.uf2").ok);
    CHECK(!Firmware::check(dir + "/missing.uf2").ok);
    // Firmware::install to a stand-in boot drive.
    QDir().mkpath(dir + "/RP2350");
    CHECK(Firmware::install(dir + "/good.uf2", dir + "/RP2350", &why));
    CHECK(QFileInfo(dir + "/RP2350/good.uf2").size() == 41 * 512);

    std::fprintf(stderr, s_fail ? "test_apps: %d failure(s)\n" : "test_apps: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
