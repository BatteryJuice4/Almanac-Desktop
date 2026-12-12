#include "storeclient.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUrl>
#include <memory>
#include <vector>

#include "apps.h"

extern "C" {
#include "os/pkg.h"
#include "os/store.h"
}

static QByteArray sha256(const QByteArray &b)
{
    return QCryptographicHash::hash(b, QCryptographicHash::Sha256);
}

static bool sameSum(const QByteArray &data, const uint8_t want[32])
{
    return sha256(data) == QByteArray(reinterpret_cast<const char *>(want), 32);
}

StoreClient::StoreClient(const QString &dataDir, QObject *parent)
    : QObject(parent), dataDir_(dataDir), nam_(new QNetworkAccessManager(this))
{
    QFile f(dataDir_ + "/store.json");
    if (f.open(QIODevice::ReadOnly)) {
        QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
        for (const QJsonValue &v : o.value("sources").toArray()) {
            QJsonObject s = v.toObject();
            QByteArray key = QByteArray::fromHex(s.value("key").toString().toLatin1());
            if (key.size() == STORE_KEY_BYTES && !s.value("url").toString().isEmpty()) {
                sources_ << StoreSource{s.value("name").toString(), s.value("url").toString(), key};
            }
        }
    }
    loadCached();
}

QString StoreClient::sourceUrl(const QString &typed)
{
    char out[STORE_URL_MAX];
    if (!store_source_url(typed.trimmed().toUtf8().constData(), out, sizeof(out))) {
        return {};
    }
    return QString::fromUtf8(out);
}

QString StoreClient::fingerprint(const QByteArray &key)
{
    if (key.size() != STORE_KEY_BYTES) {
        return {};
    }
    char out[40];
    store_fingerprint(reinterpret_cast<const uint8_t *>(key.constData()), out);
    return QString::fromLatin1(out);
}

void StoreClient::save() const
{
    QJsonArray src;
    for (const StoreSource &s : sources_) {
        src.append(QJsonObject{{"name", s.name}, {"url", s.url}, {"key", QString::fromLatin1(s.key.toHex())}});
    }
    QDir().mkpath(dataDir_);
    QSaveFile f(dataDir_ + "/store.json");
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{"sources", src}}).toJson());
        f.commit();
    }
}

void StoreClient::addSource(const QString &name, const QString &url, const QByteArray &key)
{
    for (StoreSource &s : sources_) {
        if (s.url == url) {
            s = StoreSource{name, url, key};
            save();
            loadCached();
            return;
        }
    }
    sources_ << StoreSource{name, url, key};
    save();
}

void StoreClient::removeSource(const QString &url)
{
    for (int i = 0; i < sources_.size(); i++) {
        if (sources_[i].url == url) {
            sources_.removeAt(i);
            QFile::remove(cachePath(url, "json"));
            QFile::remove(cachePath(url, "sig"));
            save();
            loadCached();
            return;
        }
    }
}

QString StoreClient::cachePath(const QString &url, const char *ext) const
{
    QString h = QString::fromLatin1(sha256(url.toUtf8()).left(8).toHex());
    return dataDir_ + "/store-cache/" + h + "." + ext;
}

void StoreClient::loadCached()
{
    apps_.clear();
    std::vector<store_app_t> buf(kAppsMax);
    for (int s = 0; s < sources_.size(); s++) {
        QFile fi(cachePath(sources_[s].url, "json")), fs(cachePath(sources_[s].url, "sig"));
        if (!fi.open(QIODevice::ReadOnly) || !fs.open(QIODevice::ReadOnly)) {
            continue;
        }
        QByteArray text = fi.readAll(), sig = fs.readAll();
        if (sig.size() != STORE_SIG_BYTES ||
            !store_idx_signed(text.constData(), size_t(text.size()),
                              reinterpret_cast<const uint8_t *>(sig.constData()),
                              reinterpret_cast<const uint8_t *>(sources_[s].key.constData()))) {
            continue; // not its key's: never shown
        }
        store_idx_t idx;
        if (!store_idx_parse(text.constData(), size_t(text.size()), &idx, buf.data(), kAppsMax)) {
            continue;
        }
        for (int i = 0; i < idx.count; i++) {
            apps_ << StoreEntry{buf[size_t(i)], s};
        }
    }
    std::stable_sort(apps_.begin(), apps_.end(), [](const StoreEntry &a, const StoreEntry &b) {
        return QString::fromUtf8(a.app.name).compare(QString::fromUtf8(b.app.name), Qt::CaseInsensitive) < 0;
    });
}

bool StoreClient::isUpdate(int i, const QString &installedVersion, const QString &from) const
{
    if (i < 0 || i >= apps_.size() || installedVersion.isEmpty()) {
        return false;
    }
    const StoreEntry &e = apps_[i];
    return !e.app.too_new && from == sources_[e.source].url &&
           store_version_cmp(e.app.version, installedVersion.toUtf8().constData()) > 0;
}

void StoreClient::get(const QString &url, qint64 limit,
                      std::function<void(const QByteArray &, const QString &)> done)
{
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, "AlmanacDesktop/0.1");
    req.setMaximumRedirectsAllowed(3);
    req.setTransferTimeout(60000);
    pending_++;
    QNetworkReply *r = nam_->get(req);
    auto body = std::make_shared<QByteArray>();
    auto tooBig = std::make_shared<bool>(false);
    connect(r, &QNetworkReply::readyRead, this, [r, body, tooBig, limit]() {
        body->append(r->readAll());
        if (body->size() > limit) {
            *tooBig = true;
            r->abort();
        }
    });
    connect(r, &QNetworkReply::finished, this, [this, r, body, tooBig, done]() {
        r->deleteLater();
        pending_--;
        body->append(r->readAll());
        int status = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (*tooBig) {
            done({}, tr("it sent more than it should"));
        } else if (r->error() != QNetworkReply::NoError) {
            done({}, status ? tr("it answered %1").arg(status) : r->errorString());
        } else {
            done(*body, {});
        }
    });
}

void StoreClient::fetchKey(const QString &url)
{
    get(url + "key.pub", 200, [this, url](const QByteArray &body, const QString &error) {
        QByteArray key = QByteArray::fromHex(body.trimmed());
        if (!error.isEmpty()) {
            emit keyFetched(url, {}, tr("Could not get its key: %1.").arg(error));
        } else if (key.size() != STORE_KEY_BYTES || body.trimmed().size() != 64) {
            emit keyFetched(url, {}, tr("That address has no app store key (key.pub)."));
        } else {
            emit keyFetched(url, key, {});
        }
    });
}

void StoreClient::refresh()
{
    errors_.clear();
    refreshFrom(0);
}

void StoreClient::refreshFrom(int s)
{
    if (s >= sources_.size()) {
        loadCached();
        emit refreshed(errors_);
        return;
    }
    const StoreSource src = sources_[s];
    auto fail = [this, s, src](const QString &why) {
        errors_ << tr("%1: %2. The last list is kept.").arg(src.name, why);
        refreshFrom(s + 1);
    };
    get(src.url + "index.json", kIndexMax, [this, s, src, fail](const QByteArray &text, const QString &e1) {
        if (!e1.isEmpty()) {
            fail(tr("could not get its list (%1)").arg(e1));
            return;
        }
        get(src.url + "index.sig", STORE_SIG_BYTES, [this, s, src, text, fail](const QByteArray &sig, const QString &e2) {
            if (!e2.isEmpty()) {
                fail(tr("could not get its list's signature (%1)").arg(e2));
                return;
            }
            if (sig.size() != STORE_SIG_BYTES ||
                !store_idx_signed(text.constData(), size_t(text.size()),
                                  reinterpret_cast<const uint8_t *>(sig.constData()),
                                  reinterpret_cast<const uint8_t *>(src.key.constData()))) {
                fail(tr("its list is not signed by its key, so it was refused"));
                return;
            }
            QDir().mkpath(dataDir_ + "/store-cache");
            QSaveFile fi(cachePath(src.url, "json")), fs(cachePath(src.url, "sig"));
            if (fi.open(QIODevice::WriteOnly) && fs.open(QIODevice::WriteOnly)) {
                fi.write(text);
                fs.write(sig);
                fi.commit();
                fs.commit();
            }
            refreshFrom(s + 1);
        });
    });
}

void StoreClient::fetchPage(int i)
{
    if (i < 0 || i >= apps_.size() || !apps_[i].app.has_page) {
        return;
    }
    const store_app_t a = apps_[i].app;
    QString url = sources_[apps_[i].source].url + "apps/" + QString::fromUtf8(a.id) + ".json";
    get(url, kPageMax, [this, i, a](const QByteArray &body, const QString &error) {
        StorePage page;
        page.versions << newest(i);
        if (!error.isEmpty()) {
            emit pageReady(i, page, tr("Could not get its page (%1).").arg(error));
            return;
        }
        if (!sameSum(body, a.page_sha256)) {
            emit pageReady(i, page, tr("Its page is not the one its list names, so it isn't shown."));
            return;
        }
        // read by the device's own code
        static store_page_t p;
        QByteArray text(int(kPageMax), '\0');
        if (!store_page_parse(body.constData(), size_t(body.size()), &p, text.data(), size_t(text.size()))) {
            emit pageReady(i, page, tr("Its page could not be read."));
            return;
        }
        auto at = [&text](uint32_t off) { return QString::fromUtf8(text.constData() + off); };
        page.description = at(p.description);
        page.changes = at(p.changes);
        if (p.nversions > 0) {
            page.versions.clear();
        } else {
            page.versions[0].changes = page.changes;
        }
        for (int k = 0; k < p.nversions; k++) {
            const store_ver_t &v = p.versions[k];
            StoreVersion sv;
            sv.version = QString::fromUtf8(v.version);
            sv.date = QString::fromUtf8(v.date);
            sv.changes = at(v.changes);
            sv.size = v.size;
            sv.sha256 = QByteArray(reinterpret_cast<const char *>(v.sha256), 32);
            sv.tooNew = v.too_new;
            if (sv.version == QString::fromUtf8(a.version)) { // the index signed this one itself
                sv.size = a.size;
                sv.sha256 = QByteArray(reinterpret_cast<const char *>(a.sha256), 32);
            }
            page.versions << sv;
        }
        emit pageReady(i, page, {});
    });
}

StoreVersion StoreClient::newest(int i) const
{
    StoreVersion v;
    if (i < 0 || i >= apps_.size()) {
        return v;
    }
    const store_app_t &a = apps_[i].app;
    v.version = QString::fromUtf8(a.version);
    v.date = QString::fromUtf8(a.updated);
    v.size = a.size;
    v.sha256 = QByteArray(reinterpret_cast<const char *>(a.sha256), 32);
    v.tooNew = a.too_new;
    return v;
}

void StoreClient::fetchIcon(int i)
{
    if (i < 0 || i >= apps_.size() || !apps_[i].app.has_icon) {
        return;
    }
    const store_app_t a = apps_[i].app;
    QString url = sources_[apps_[i].source].url + "icons/" + QString::fromUtf8(a.id) + ".pbm";
    get(url, kIconMax, [this, i, a](const QByteArray &body, const QString &error) {
        // read by the device's code: Qt before 6.5 or so can't read digits with no spaces between
        uint8_t bits[PKG_ICON * PKG_ICON / 8];
        if (error.isEmpty() && sameSum(body, a.icon_sha256) &&
            pkg_icon_from_pbm(reinterpret_cast<const uint8_t *>(body.constData()), int(body.size()), bits)) {
            QImage img(bits, PKG_ICON, PKG_ICON, PKG_ICON / 8, QImage::Format_Mono);
            img.setColorTable({qRgb(255, 255, 255), qRgb(0, 0, 0)}); // 1 is black
            emit iconReady(i, img.copy());
        }
    });
}

void StoreClient::install(int i, const QString &cardRoot, const StoreVersion &chosen)
{
    if (i < 0 || i >= apps_.size()) {
        return;
    }
    const store_app_t a = apps_[i].app;
    const StoreVersion v = chosen.version.isEmpty() ? newest(i) : chosen;
    const QString src = sources_[apps_[i].source].url;
    QString url = src + "pkg/" + QString::fromUtf8(a.id) + "." + v.version + ".pda";
    get(url, qint64(v.size), [this, i, a, v, src, cardRoot](const QByteArray &body, const QString &error) {
        if (!error.isEmpty()) {
            emit installed(i, false, tr("Could not download it (%1).").arg(error));
            return;
        }
        if (body.size() != qint64(v.size) || v.sha256.size() != 32 ||
            !sameSum(body, reinterpret_cast<const uint8_t *>(v.sha256.constData()))) {
            emit installed(i, false, tr("The download is not the package its list names, so it "
                                        "was not installed."));
            return;
        }
        QTemporaryDir tmp;
        QString file = tmp.path() + "/" + QString::fromUtf8(a.id) + ".pda";
        QFile f(file);
        if (!f.open(QIODevice::WriteOnly) || f.write(body) != body.size()) {
            emit installed(i, false, tr("Could not save the download."));
            return;
        }
        f.close();
        QString why;
        if (!Apps::installFile(file, cardRoot, QString::fromUtf8(a.id), &why)) {
            emit installed(i, false, why);
            return;
        }
        Apps::setOrigin(cardRoot, QString::fromUtf8(a.id), src);
        emit installed(i, true, {});
    });
}
