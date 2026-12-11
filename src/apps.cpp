#include "apps.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QObject>

#include "backup.h"
#include "card.h"

#include <vector>

extern "C" {
#include "os/pkg.h"
#include "os/pkgzip.h"
#include "os/store.h"
#include "pda.h"
}

int Apps::deviceApi()
{
    return PDA_API_VERSION;
}

static void fill(AppPackage *out, const pkg_info_t &info)
{
    out->id = QString::fromUtf8(info.id);
    out->name = QString::fromUtf8(info.name);
    out->version = QString::fromUtf8(info.version);
    out->author = QString::fromUtf8(info.author);
    out->api = info.api;
}

bool Apps::readPackage(const QString &folder, AppPackage *out, QString *why)
{
    QFileInfo fi(folder);
    QString name = fi.fileName();
    if (!fi.isDir() || !name.endsWith(".pda")) {
        *why = QObject::tr("An app is a folder whose name ends in .pda (for example "
                           "tiles.pda).");
        return false;
    }
    QByteArray id = name.left(name.size() - 4).toUtf8();
    if (!pkg_valid_id(id.constData())) {
        *why = QObject::tr("\"%1\" is not a valid app name: up to %2 characters of a-z, 0-9, "
                           "- and _.")
                   .arg(name)
                   .arg(PKG_ID_MAX);
        return false;
    }
    // The device code reads it as /sd/<name>: point /sd at the folder holding it.
    Card::instance().useFolder(fi.absolutePath());
    pkg_info_t info;
    bool ok = pkg_read_manifest(("/sd/" + name).toUtf8().constData(), id.constData(), &info);
    Card::instance().useFolder({});
    if (!ok) {
        *why = QObject::tr("%1 has no main.lua, or its manifest.json is missing or not valid "
                           "(it needs at least \"api\").")
                   .arg(name);
        return false;
    }
    fill(out, info);
    out->path = fi.absoluteFilePath();
    if (out->api > PDA_API_VERSION) {
        *why = QObject::tr("%1 needs a newer Almanac system (app API %2; this version knows %3).")
                   .arg(out->name)
                   .arg(out->api)
                   .arg(PDA_API_VERSION);
        return false;
    }
    return true;
}

QList<AppPackage> Apps::installed(const QString &cardRoot)
{
    QList<AppPackage> out;
    Card::instance().useFolder(cardRoot);
    pkg_scan();
    for (int i = 0; i < pkg_count(); i++) {
        const pkg_t *p = pkg_get(i);
        AppPackage a;
        fill(&a, p->info);
        a.path = cardRoot + "/PDA/apps/" + a.id + ".pda";
        if (p->has_icon) {
            QImage img(PKG_ICON, PKG_ICON, QImage::Format_Mono);
            img.setColor(0, qRgb(255, 255, 255));
            img.setColor(1, qRgb(0, 0, 0));
            for (int y = 0; y < PKG_ICON; y++) {
                memcpy(img.scanLine(y), p->icon + y * (PKG_ICON / 8), PKG_ICON / 8);
            }
            a.icon = img;
        }
        out << a;
    }
    Card::instance().useFolder({});
    return out;
}

bool Apps::install(const AppPackage &pkg, const QString &cardRoot, QString *why)
{
    QString apps = cardRoot + "/PDA/apps";
    QString dest = apps + "/" + pkg.id + ".pda";
    bool replacing = QFileInfo(dest).isDir();
    if (QDir(pkg.path).canonicalPath() == QDir(dest).canonicalPath()) {
        *why = QObject::tr("%1 is already installed on this card.").arg(pkg.name);
        return false;
    }
    // Names the device does not list (they do not end in .pda).
    QString incoming = dest + ".installing", old = dest + ".old";
    QDir(incoming).removeRecursively();
    QDir().mkpath(apps);
    if (!Backup::copyFolder(pkg.path, incoming, why)) {
        QDir(incoming).removeRecursively();
        return false;
    }
    QDir(old).removeRecursively();
    QDir d(apps);
    if (replacing && !d.rename(pkg.id + ".pda", pkg.id + ".pda.old")) {
        QDir(incoming).removeRecursively();
        *why = QObject::tr("Could not replace the installed %1.").arg(pkg.name);
        return false;
    }
    if (!d.rename(pkg.id + ".pda.installing", pkg.id + ".pda")) {
        if (replacing) {
            d.rename(pkg.id + ".pda.old", pkg.id + ".pda");
        }
        QDir(incoming).removeRecursively();
        *why = QObject::tr("Could not install %1.").arg(pkg.name);
        return false;
    }
    QDir(old).removeRecursively();
    return true;
}

// The device's store service, with its working memory lent for one call, on a card.
template <typename F> static auto withStore(const QString &cardRoot, F f)
{
    std::vector<char> work(store_work_size());
    Card::instance().useFolder(cardRoot);
    store_begin(work.data());
    auto r = f();
    store_end();
    Card::instance().useFolder({});
    return r;
}

QString Apps::origin(const QString &cardRoot, const QString &id)
{
    return withStore(cardRoot, [&] {
        char url[STORE_URL_MAX];
        return store_origin(id.toUtf8().constData(), url, sizeof(url)) ? QString::fromUtf8(url)
                                                                       : QString();
    });
}

void Apps::setOrigin(const QString &cardRoot, const QString &id, const QString &url)
{
    withStore(cardRoot, [&] {
        QByteArray u = url.toUtf8();
        store_set_origin(id.toUtf8().constData(), url.isEmpty() ? nullptr : u.constData());
        return 0;
    });
}

bool Apps::installFile(const QString &file, const QString &cardRoot, QString id, QString *why)
{
    if (id.isEmpty()) {
        char buf[PKG_ID_MAX + 1];
        if (!pkgzip_id_of(QFileInfo(file).fileName().toUtf8().constData(), buf, sizeof(buf))) {
            *why = QObject::tr("A package file is named after its app: tally.pda or "
                               "tally.1.2.pda.");
            return false;
        }
        id = QString::fromUtf8(buf);
    }
    QString cache = cardRoot + "/PDA/.cache/store";
    QString copy = cache + "/download.pda";
    QDir().mkpath(cache);
    QFile::remove(copy);
    if (!QFile::copy(file, copy)) {
        *why = QObject::tr("Could not copy %1 to the card.").arg(file);
        return false;
    }
    std::vector<unsigned char> work(PKGZIP_WORK_SIZE);
    Card::instance().useFolder(cardRoot);
    int rc = pkgzip_install("/sd/PDA/.cache/store/download.pda", id.toUtf8().constData(),
                            work.data(), work.size());
    Card::instance().useFolder({});
    QFile::remove(copy);
    if (rc != PKGZIP_OK) {
        *why = QObject::tr("%1 was not installed: %2.").arg(QFileInfo(file).fileName(),
                                                          QString::fromUtf8(pkgzip_error(rc)));
        return false;
    }
    setOrigin(cardRoot, id, {});
    return true;
}

bool Apps::remove(const QString &id, const QString &cardRoot, QString *why)
{
    Card::instance().useFolder(cardRoot);
    int rc = pkg_remove(id.toUtf8().constData());
    Card::instance().useFolder({});
    if (rc < 0) {
        *why = QObject::tr("Could not delete %1 (error %2).").arg(id).arg(rc);
        return false;
    }
    setOrigin(cardRoot, id, {});
    return true;
}
