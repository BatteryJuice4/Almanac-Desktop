// cryptbackup.cpp — see cryptbackup.h and docs/backup-format.md.
#include "cryptbackup.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QSettings>
#include <QtEndian>
#include <algorithm>

extern "C" {
#include "os/crypto.h"
#include "os/x25519.h"
}

namespace
{

constexpr char kMagic[8] = {'A', 'L', 'M', 'B', 'A', 'K', '0', '1'};
constexpr int kChunk = 1 << 20;      // plaintext bytes per sealed piece
constexpr int kHeaderMax = 16 * 1024;
const char kKeyAad[] = "almanac-backup-key";
const char kFileInfo[] = "almanac-backup";

QByteArray randomBytes(int n)
{
    QByteArray b(n, Qt::Uninitialized);
    QRandomGenerator *g = QRandomGenerator::system();
    for (int i = 0; i < n; i++) {
        b[i] = (char)(g->generate() & 0xff);
    }
    return b;
}

const uint8_t *u8(const QByteArray &b)
{
    return reinterpret_cast<const uint8_t *>(b.constData());
}

uint8_t *u8(QByteArray &b)
{
    return reinterpret_cast<uint8_t *>(b.data());
}

// The private key locked by a password: what settings and every backup header carry.
struct Locked {
    int iterations = 0;
    QByteArray salt, iv, sealed; // sealed = 32-byte key + 16-byte tag
    QJsonObject json() const
    {
        return {{"kdf", "pbkdf2-sha256"},
                {"iterations", iterations},
                {"salt", QString::fromLatin1(salt.toHex())},
                {"keyIv", QString::fromLatin1(iv.toHex())},
                {"lockedKey", QString::fromLatin1(sealed.toHex())}};
    }
    static Locked from(const QJsonObject &o)
    {
        Locked l;
        if (o.value("kdf").toString() != "pbkdf2-sha256") {
            return l;
        }
        l.iterations = o.value("iterations").toInt();
        l.salt = QByteArray::fromHex(o.value("salt").toString().toLatin1());
        l.iv = QByteArray::fromHex(o.value("keyIv").toString().toLatin1());
        l.sealed = QByteArray::fromHex(o.value("lockedKey").toString().toLatin1());
        return l;
    }
    bool valid() const
    {
        return iterations >= 1000 && iterations <= 10000000 && salt.size() == 16 && iv.size() == 12 &&
               sealed.size() == 48;
    }
};

QByteArray passKey(const QString &password, const Locked &l)
{
    QByteArray pw = password.toUtf8(), k(32, '\0');
    crypto_pbkdf2(pw.constData(), (size_t)pw.size(), l.salt.constData(), (size_t)l.salt.size(),
                  (uint32_t)l.iterations, u8(k), 32);
    crypto_wipe(pw.data(), (size_t)pw.size());
    return k;
}

Locked lock(const QByteArray &secret, const QString &password)
{
    Locked l;
    l.iterations = CryptBackup::kIterations;
    l.salt = randomBytes(16);
    l.iv = randomBytes(12);
    QByteArray k = passKey(password, l);
    l.sealed = QByteArray(48, '\0');
    crypto_gcm_seal(u8(k), u8(l.iv), kKeyAad, sizeof(kKeyAad) - 1, secret.constData(), 32, u8(l.sealed),
                    u8(l.sealed) + 32);
    crypto_wipe(k.data(), 32);
    return l;
}

// The private key, or empty if the password is wrong.
QByteArray unlock(const Locked &l, const QString &password)
{
    if (!l.valid()) {
        return {};
    }
    QByteArray k = passKey(password, l), secret(32, '\0');
    bool ok = crypto_gcm_open(u8(k), u8(l.iv), kKeyAad, sizeof(kKeyAad) - 1, l.sealed.constData(), 32,
                              u8(secret), u8(l.sealed) + 32);
    crypto_wipe(k.data(), 32);
    return ok ? secret : QByteArray();
}

// The file's own key from an X25519 shared secret and both public keys.
QByteArray fileKey(const QByteArray &shared, const QByteArray &ephemeral, const QByteArray &pub)
{
    QByteArray info = QByteArray(kFileInfo) + ephemeral + pub, k(32, '\0');
    crypto_hmac_sha256(shared.constData(), 32, info.constData(), (size_t)info.size(), u8(k));
    return k;
}

Locked savedLock()
{
    return Locked::from(QJsonDocument::fromJson(QSettings().value("backup/key").toByteArray()).object());
}

QByteArray savedPublic()
{
    return QByteArray::fromHex(QSettings().value("backup/public").toByteArray());
}

// ---- The plain stream inside -------------------------------------------------------------

// Seals what is written into 1 MB pieces: u32 length, u8 last, ciphertext, tag.
class Sealer
{
  public:
    Sealer(QIODevice *out, const QByteArray &key, const QByteArray &nonce, const QByteArray &headerHash)
        : out_(out), key_(key), nonce_(nonce), hash_(headerHash)
    {
        buf_.reserve(kChunk);
    }
    ~Sealer()
    {
        crypto_wipe(key_.data(), (size_t)key_.size());
        crypto_wipe(buf_.data(), (size_t)buf_.size());
    }
    bool write(const char *p, qint64 n)
    {
        while (n > 0) {
            qint64 room = kChunk - buf_.size(), take = std::min(room, n);
            buf_.append(p, (int)take);
            p += take;
            n -= take;
            if (buf_.size() == kChunk && !flush(false)) {
                return false;
            }
        }
        return true;
    }
    bool write(const QByteArray &b)
    {
        return write(b.constData(), b.size());
    }
    bool finish()
    {
        return flush(true);
    }

  private:
    bool flush(bool last)
    {
        uint8_t iv[12], head[5], tag[16];
        memcpy(iv, nonce_.constData(), 8);
        qToBigEndian<quint32>(count_++, iv + 8);
        QByteArray aad = hash_ + QByteArray(1, last ? '\1' : '\0');
        QByteArray ct(buf_.size(), Qt::Uninitialized);
        crypto_gcm_seal(u8(key_), iv, aad.constData(), (size_t)aad.size(), buf_.constData(), (size_t)buf_.size(),
                        ct.data(), tag);
        qToLittleEndian<quint32>((quint32)buf_.size(), head);
        head[4] = last ? 1 : 0;
        bool ok = out_->write((const char *)head, 5) == 5 && out_->write(ct) == ct.size() &&
                  out_->write((const char *)tag, 16) == 16;
        crypto_wipe(buf_.data(), (size_t)buf_.size());
        buf_.clear();
        return ok;
    }
    QIODevice *out_;
    QByteArray key_, nonce_, hash_, buf_;
    quint32 count_ = 0;
};

// Opens the pieces in order and hands out the plain bytes.
class Opener
{
  public:
    Opener(QIODevice *in, const QByteArray &key, const QByteArray &nonce, const QByteArray &headerHash)
        : in_(in), key_(key), nonce_(nonce), hash_(headerHash)
    {
    }
    ~Opener()
    {
        crypto_wipe(key_.data(), (size_t)key_.size());
        crypto_wipe(buf_.data(), (size_t)buf_.size());
    }
    // Exactly n bytes, or false (damaged, or the end came early).
    bool read(char *p, qint64 n)
    {
        while (n > 0) {
            if (at_ == buf_.size() && !next()) {
                return false;
            }
            qint64 take = std::min<qint64>(n, buf_.size() - at_);
            memcpy(p, buf_.constData() + at_, (size_t)take);
            at_ += (int)take;
            p += take;
            n -= take;
        }
        return true;
    }
    // The stream ended where its last piece ended, with nothing after it.
    bool finished()
    {
        while (!last_ && at_ == buf_.size()) { /* an empty last piece may follow a full one */
            if (!next()) {
                return false;
            }
        }
        return last_ && at_ == buf_.size() && in_->atEnd();
    }
    QString why;

  private:
    bool next()
    {
        if (last_) {
            why = QObject::tr("The backup ends too early.");
            return false;
        }
        uint8_t head[5], tag[16], iv[12];
        if (in_->read((char *)head, 5) != 5) {
            why = QObject::tr("The backup is cut short.");
            return false;
        }
        quint32 n = qFromLittleEndian<quint32>(head);
        if (n > (quint32)kChunk || head[4] > 1) {
            why = QObject::tr("The backup is damaged.");
            return false;
        }
        QByteArray ct = in_->read(n);
        if ((quint32)ct.size() != n || in_->read((char *)tag, 16) != 16) {
            why = QObject::tr("The backup is cut short.");
            return false;
        }
        memcpy(iv, nonce_.constData(), 8);
        qToBigEndian<quint32>(count_++, iv + 8);
        QByteArray aad = hash_ + QByteArray(1, (char)head[4]);
        crypto_wipe(buf_.data(), (size_t)buf_.size());
        buf_.resize((int)n);
        if (!crypto_gcm_open(u8(key_), iv, aad.constData(), (size_t)aad.size(), ct.constData(), n, buf_.data(),
                             tag)) {
            why = QObject::tr("The backup is damaged or was changed.");
            return false;
        }
        last_ = head[4] == 1;
        at_ = 0;
        return true;
    }
    QIODevice *in_;
    QByteArray key_, nonce_, hash_, buf_;
    int at_ = 0;
    quint32 count_ = 0;
    bool last_ = false;
};

// The header: magic, u32 length, JSON. Returns the JSON object and the hash the pieces are tied to.
bool readHeader(QIODevice *in, QJsonObject *o, QByteArray *hash)
{
    char magic[8], len[4];
    if (in->read(magic, 8) != 8 || memcmp(magic, kMagic, 8) != 0 || in->read(len, 4) != 4) {
        return false;
    }
    quint32 n = qFromLittleEndian<quint32>(len);
    if (n == 0 || n > (quint32)kHeaderMax) {
        return false;
    }
    QByteArray json = in->read(n);
    if ((quint32)json.size() != n) {
        return false;
    }
    QJsonParseError err;
    *o = QJsonDocument::fromJson(json, &err).object();
    if (err.error != QJsonParseError::NoError || o->value("almanacBackup").toInt() != 1 ||
        o->value("encrypted").toInt() != 1) {
        return false;
    }
    *hash = QCryptographicHash::hash(QByteArray(kMagic, 8) + QByteArray(len, 4) + json, QCryptographicHash::Sha256);
    return true;
}

// The file key, from the header and the password; empty if the password is wrong.
QByteArray keyFor(const QJsonObject &o, const QString &password)
{
    QByteArray secret = unlock(Locked::from(o.value("key").toObject()), password);
    QByteArray eph = QByteArray::fromHex(o.value("ephemeral").toString().toLatin1());
    QByteArray pub = QByteArray::fromHex(o.value("public").toString().toLatin1());
    if (secret.size() != 32 || eph.size() != 32 || pub.size() != 32) {
        return {};
    }
    QByteArray shared(32, '\0');
    bool ok = x25519(u8(shared), u8(secret), u8(eph));
    crypto_wipe(secret.data(), 32);
    QByteArray k = ok ? fileKey(shared, eph, pub) : QByteArray();
    crypto_wipe(shared.data(), 32);
    return k;
}

// A path from the backup that stays inside PDA/.
bool safePath(const QString &rel)
{
    if (rel.isEmpty() || rel.startsWith('/') || rel.contains('\\') || rel.contains(':') || rel.size() > 1024) {
        return false;
    }
    for (const QString &part : rel.split('/')) {
        if (part.isEmpty() || part == "." || part == "..") {
            return false;
        }
    }
    return true;
}

} // namespace

// ---- The key --------------------------------------------------------------------------------

bool CryptBackup::enabled()
{
    return savedLock().valid() && savedPublic().size() == 32;
}

bool CryptBackup::enable(const QString &password, QString *why)
{
    if (password.isEmpty()) {
        *why = QObject::tr("The password is empty.");
        return false;
    }
    QByteArray secret = randomBytes(32), pub(32, '\0');
    x25519_public(u8(pub), u8(secret));
    Locked l = lock(secret, password);
    crypto_wipe(secret.data(), 32);
    QSettings s;
    s.setValue("backup/key", QJsonDocument(l.json()).toJson(QJsonDocument::Compact));
    s.setValue("backup/public", pub.toHex());
    return true;
}

void CryptBackup::disable()
{
    QSettings s;
    s.remove("backup/key");
    s.remove("backup/public");
}

bool CryptBackup::checkPassword(const QString &password)
{
    QByteArray secret = unlock(savedLock(), password);
    bool ok = secret.size() == 32;
    if (ok) {
        crypto_wipe(secret.data(), 32);
    }
    return ok;
}

bool CryptBackup::changePassword(const QString &oldPassword, const QString &newPassword, QString *why)
{
    QByteArray secret = unlock(savedLock(), oldPassword);
    if (secret.size() != 32) {
        *why = QObject::tr("The password now in use was not typed right.");
        return false;
    }
    if (newPassword.isEmpty()) {
        *why = QObject::tr("The new password is empty.");
        crypto_wipe(secret.data(), 32);
        return false;
    }
    Locked l = lock(secret, newPassword);
    crypto_wipe(secret.data(), 32);
    QSettings().setValue("backup/key", QJsonDocument(l.json()).toJson(QJsonDocument::Compact));
    return true;
}

// ---- Making one -------------------------------------------------------------------------------

BackupInfo CryptBackup::create(const QString &cardRoot, const QString &folder, QString *why,
                               const BackupProgress &progress)
{
    const QString src = cardRoot + "/PDA";
    if (!QFileInfo(src).isDir()) {
        *why = QObject::tr("%1 has no PDA folder.").arg(cardRoot);
        return {};
    }
    const Locked locked = savedLock();
    const QByteArray pub = savedPublic();
    if (!locked.valid() || pub.size() != 32) {
        *why = QObject::tr("Encrypted backups are not set up (File ▸ Encrypt Backups…).");
        return {};
    }
    // What to put in: every folder and file under PDA/ (links left out), sorted.
    QStringList dirs, files;
    qint64 total = 0;
    QDir base(src);
    QDirIterator it(src, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        QFileInfo fi = it.fileInfo();
        if (fi.isSymLink()) {
            continue;
        }
        (fi.isDir() ? dirs : files) << base.relativeFilePath(fi.absoluteFilePath());
        total += fi.isDir() ? 0 : fi.size();
    }
    dirs.sort();
    files.sort();
    QDir().mkpath(folder);
    if (!Backup::enoughRoom(folder, total, why)) {
        return {};
    }
    BackupInfo b;
    b.when = QDateTime::currentDateTime();
    b.source = QDir(cardRoot).absolutePath();
    b.files = (int)files.size();
    b.bytes = total;
    b.encrypted = true;
    QString name = b.when.toString("yyyy-MM-dd HH.mm.ss");
    for (int n = 2; QFileInfo::exists(folder + "/" + name + kExtension); n++) {
        name = b.when.toString("yyyy-MM-dd HH.mm.ss") + QString(" (%1)").arg(n);
    }
    b.path = QDir(folder).absoluteFilePath(name + kExtension);

    // This file's key: a fresh X25519 key with the saved public one.
    QByteArray eph = randomBytes(32), ephPub(32, '\0'), shared(32, '\0');
    x25519_public(u8(ephPub), u8(eph));
    if (!x25519(u8(shared), u8(eph), u8(pub))) {
        *why = QObject::tr("The backup key is not right; turn encryption off and on again.");
        return {};
    }
    crypto_wipe(eph.data(), 32);
    QByteArray key = fileKey(shared, ephPub, pub);
    crypto_wipe(shared.data(), 32);
    QByteArray nonce = randomBytes(8);

    QJsonObject h{{"almanacBackup", 1},
                  {"encrypted", 1},
                  {"made", b.when.toUTC().toString(Qt::ISODate)},
                  {"files", b.files},
                  {"bytes", b.bytes},
                  {"cipher", "aes-256-gcm"},
                  {"public", QString::fromLatin1(pub.toHex())},
                  {"ephemeral", QString::fromLatin1(ephPub.toHex())},
                  {"nonce", QString::fromLatin1(nonce.toHex())},
                  {"key", locked.json()}};
    QByteArray json = QJsonDocument(h).toJson(QJsonDocument::Compact);
    char len[4];
    qToLittleEndian<quint32>((quint32)json.size(), len);
    QByteArray hash =
        QCryptographicHash::hash(QByteArray(kMagic, 8) + QByteArray(len, 4) + json, QCryptographicHash::Sha256);

    QSaveFile out(b.path);
    if (!out.open(QIODevice::WriteOnly)) {
        *why = QObject::tr("Cannot write %1.").arg(b.path);
        return {};
    }
    out.write(kMagic, 8);
    out.write(len, 4);
    out.write(json);
    Sealer seal(&out, key, nonce, hash);
    crypto_wipe(key.data(), 32);
    auto entry = [&](char kind, const QString &rel) {
        QByteArray p = ("PDA/" + rel).toUtf8();
        char head[3] = {kind, 0, 0};
        qToLittleEndian<quint16>((quint16)p.size(), head + 1);
        return seal.write(head, 3) && seal.write(p);
    };
    bool ok = true;
    for (const QString &d : dirs) {
        ok = ok && entry('D', d);
    }
    qint64 done = 0;
    for (const QString &f : files) {
        if (!ok) {
            break;
        }
        QFile in(src + "/" + f);
        QFileInfo fi(in);
        if (!in.open(QIODevice::ReadOnly)) {
            *why = QObject::tr("Could not read %1.").arg(f);
            ok = false;
            break;
        }
        char meta[16];
        qToLittleEndian<qint64>(fi.lastModified().toMSecsSinceEpoch(), meta);
        qToLittleEndian<qint64>(fi.size(), meta + 8);
        ok = entry('F', f) && seal.write(meta, 16);
        qint64 left = fi.size();
        while (ok && left > 0) {
            QByteArray part = in.read(std::min<qint64>(left, 1 << 20));
            if (part.isEmpty()) {
                *why = QObject::tr("Could not read %1.").arg(f);
                ok = false;
                break;
            }
            ok = seal.write(part);
            left -= part.size();
            crypto_wipe(part.data(), (size_t)part.size());
        }
        done += fi.size();
        if (ok && progress && !progress(done, total)) {
            *why = QObject::tr("Cancelled.");
            ok = false;
        }
    }
    ok = ok && seal.write("E", 1) && seal.finish();
    if (!ok || !out.commit()) {
        if (why->isEmpty()) {
            *why = QObject::tr("Could not write %1 (is the disk full?).").arg(b.path);
        }
        out.cancelWriting();
        return {};
    }
    return b;
}

QList<BackupInfo> CryptBackup::list(const QString &folder)
{
    QList<BackupInfo> out;
    for (const QFileInfo &fi : QDir(folder).entryInfoList({QString("*") + kExtension}, QDir::Files)) {
        QFile f(fi.absoluteFilePath());
        QJsonObject o;
        QByteArray hash;
        if (!f.open(QIODevice::ReadOnly) || !readHeader(&f, &o, &hash)) {
            continue;
        }
        BackupInfo b;
        b.path = fi.absoluteFilePath();
        b.when = QDateTime::fromString(o.value("made").toString(), Qt::ISODate).toLocalTime();
        b.files = o.value("files").toInt();
        b.bytes = (qint64)o.value("bytes").toDouble();
        b.encrypted = true;
        out << b;
    }
    return out;
}

bool CryptBackup::opens(const QString &file, const QString &password)
{
    QFile f(file);
    QJsonObject o;
    QByteArray hash;
    if (!f.open(QIODevice::ReadOnly) || !readHeader(&f, &o, &hash)) {
        return false;
    }
    QByteArray k = keyFor(o, password);
    bool ok = k.size() == 32;
    crypto_wipe(k.data(), (size_t)k.size());
    return ok;
}

// ---- Restoring ---------------------------------------------------------------------------------

bool CryptBackup::restore(const QString &file, const QString &password, const QString &cardRoot, QString *why,
                          const BackupProgress &progress)
{
    QFile in(file);
    QJsonObject o;
    QByteArray hash;
    if (!in.open(QIODevice::ReadOnly) || !readHeader(&in, &o, &hash)) {
        *why = QObject::tr("%1 is not an encrypted Almanac backup.").arg(file);
        return false;
    }
    QByteArray key = keyFor(o, password);
    QByteArray nonce = QByteArray::fromHex(o.value("nonce").toString().toLatin1());
    if (key.size() != 32 || nonce.size() != 8) {
        *why = QObject::tr("The password does not open this backup.");
        return false;
    }
    const qint64 total = (qint64)o.value("bytes").toDouble();
    if (!Backup::enoughRoom(cardRoot, total, why)) {
        return false;
    }
    Opener open(&in, key, nonce, hash);
    crypto_wipe(key.data(), 32);
    return Backup::replaceFolder(
        cardRoot,
        [&](const QString &incoming, QString *w) {
            if (!QDir().mkpath(incoming)) {
                *w = QObject::tr("Cannot create %1.").arg(incoming);
                return false;
            }
            qint64 done = 0;
            for (;;) {
                char head[3];
                if (!open.read(head, 1)) {
                    *w = open.why;
                    return false;
                }
                if (head[0] == 'E') {
                    break;
                }
                if ((head[0] != 'D' && head[0] != 'F') || !open.read(head + 1, 2)) {
                    *w = open.why.isEmpty() ? QObject::tr("The backup is damaged.") : open.why;
                    return false;
                }
                QByteArray p(qFromLittleEndian<quint16>(head + 1), Qt::Uninitialized);
                if (!open.read(p.data(), p.size())) {
                    *w = open.why;
                    return false;
                }
                QString rel = QString::fromUtf8(p);
                if (!rel.startsWith("PDA/") || !safePath(rel.mid(4))) {
                    *w = QObject::tr("The backup holds a name that is not allowed: %1").arg(rel);
                    return false;
                }
                QString dst = incoming + "/" + rel.mid(4);
                if (head[0] == 'D') {
                    if (!QDir().mkpath(dst)) {
                        *w = QObject::tr("Cannot create %1.").arg(dst);
                        return false;
                    }
                    continue;
                }
                char meta[16];
                if (!open.read(meta, 16)) {
                    *w = open.why;
                    return false;
                }
                qint64 mtime = qFromLittleEndian<qint64>(meta), size = qFromLittleEndian<qint64>(meta + 8);
                if (size < 0 || size > total) {
                    *w = QObject::tr("The backup is damaged.");
                    return false;
                }
                QDir().mkpath(QFileInfo(dst).absolutePath());
                QFile out(dst);
                if (!out.open(QIODevice::WriteOnly)) {
                    *w = QObject::tr("Cannot write %1.").arg(dst);
                    return false;
                }
                QByteArray part;
                for (qint64 left = size; left > 0;) {
                    part.resize((int)std::min<qint64>(left, 1 << 20));
                    if (!open.read(part.data(), part.size())) {
                        *w = open.why;
                        return false;
                    }
                    if (out.write(part) != part.size()) {
                        *w = QObject::tr("Could not write %1 (is the card full?).").arg(rel);
                        return false;
                    }
                    left -= part.size();
                }
                out.setFileTime(QDateTime::fromMSecsSinceEpoch(mtime), QFileDevice::FileModificationTime);
                out.close();
                done += size;
                if (progress && !progress(done, total)) {
                    *w = QObject::tr("Cancelled.");
                    return false;
                }
            }
            if (!open.finished()) {
                *w = open.why.isEmpty() ? QObject::tr("The backup has something after its end.") : open.why;
                return false;
            }
            return true;
        },
        why);
}
