// cli.cpp — `almanac`, Almanac Desktop on the command line (docs/cli.md): a card's records,
// adding memos and to-dos, import and export, sync, backups, apps and voice memo text, for scripts
// and for people who live in a terminal. The same code as the window (records.h, sync.h,
// backup.h, transfer.h, apps.h, transcribe.h), and the same settings and sync state.
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTextStream>
#include <atomic>
#include <cstdio>

#include "apps.h"
#include "backup.h"
#include "card.h"
#include "cryptbackup.h"
#include "dav.h"
#include "devicetab.h"
#include "records.h"
#include "sync.h"
#include "transcribe.h"
#include "transfer.h"

extern "C" {
#include "apps/memo/memo_db.h"
#include "apps/todo/todo_db.h"
#include "os/dt.h"
}

namespace
{

QTextStream out(stdout), err(stderr);

const char kUsage[] = R"(almanac — Almanac Desktop on the command line

Usage: almanac [--card DIR] COMMAND [ARGS] [--json]

The card is DIR (the card, or a folder holding PDA/), else $ALMANAC_CARD, else the folder
Almanac Desktop opened last.

Records
  info                         what is on the card, and the device's last summary
  list memos|contacts|events|todos [--private]
                               one line each: ID, then its title (--json: all fields)
  show KIND ID                 a record as it is stored (Markdown, vCard, iCalendar, JSON)
  search TEXT                  records holding TEXT, in every kind
  add memo [TEXT]              a new memo (TEXT, or what comes on standard input)
  add todo TEXT [--due YYYY-MM-DD] [--priority 1-5]

Files
  import FILE...               .ics, .vcf, .csv (Google, Outlook, Thunderbird), memos as .txt/.md
  export DIR [--no-private]    the calendar and to-dos as .ics, contacts as .vcf and Outlook
                               .csv, memos as text files
  sync PCDIR [--merge] [--dry-run]
                               two-way sync between a folder on this computer and the card
  backup [--to DIR]            a dated backup (encrypted when Desktop's setting is on)
  backups [--in DIR]           the backups, newest first
  restore BACKUP               replace the card's PDA folder with BACKUP (the card is backed up
                               first; an encrypted one asks for its password, or takes
                               $ALMANAC_BACKUP_PASSWORD)

Apps
  apps                         the card apps installed
  install PACKAGE              a .pda file or folder
  uninstall ID

Calendar and contacts accounts (CalDAV, CardDAV; added in Almanac Desktop)
  accounts                     the accounts and what each keeps in step
  dav-sync [ACCOUNT...]        sync the card with these accounts (all without names); an
                               account that keeps no password takes $ALMANAC_DAV_PASSWORD

Voice memos
  voice                        the recordings and whether they have text
  transcribe [NAME...] [--all] [--model FILE] [--language CODE]
                               text for the named recordings (or all without text), worked
                               out on this computer
  text NAME                    a recording's text

Encrypted private records (the card's Security ▸ Encrypt) are shown as "Encrypted" unless
$ALMANAC_PRIVATE_PASSWORD holds the Security password or the recovery code.

Exit status: 0 done, 1 failed, 2 wrong use.
)";

struct Args {
    QStringList pos;
    QMap<QString, QString> opt; // --name value, or "1" for a switch
    bool has(const QString &n) const
    {
        return opt.contains(n);
    }
    QString value(const QString &n, const QString &dflt = {}) const
    {
        return opt.value(n, dflt);
    }
};

const QStringList kValued = {"card", "due", "priority", "to", "in", "model", "language"};

int fail(const QString &why)
{
    err << "almanac: " << why << Qt::endl;
    return 1;
}

int usage(const QString &why)
{
    err << "almanac: " << why << "\n(almanac --help shows how to use it)" << Qt::endl;
    return 2;
}

void printJson(const QJsonValue &v)
{
    out << (v.isArray() ? QJsonDocument(v.toArray()) : QJsonDocument(v.toObject())).toJson(QJsonDocument::Indented);
    out.flush();
}

bool kindOf(const QString &word, rec::Kind *k)
{
    static const QMap<QString, rec::Kind> kinds = {
        {"memo", rec::KMemo},     {"memos", rec::KMemo},   {"contact", rec::KContact}, {"contacts", rec::KContact},
        {"address", rec::KContact}, {"event", rec::KEvent}, {"events", rec::KEvent},   {"datebook", rec::KEvent},
        {"todo", rec::KTodo},     {"todos", rec::KTodo},   {"to-do", rec::KTodo},      {"to-dos", rec::KTodo}};
    if (!kinds.contains(word.toLower())) {
        return false;
    }
    *k = kinds.value(word.toLower());
    return true;
}

bool isPrivate(rec::Kind k, const QByteArray &text)
{
    if (k == rec::KMemo) {
        return text.startsWith(MEMO_PRIVATE_MARK);
    }
    if (k == rec::KTodo) {
        return text.contains("\"private\": true") || text.contains("\"private\":true");
    }
    static const QRegularExpression cls("\\nCLASS:(?!PUBLIC)", QRegularExpression::CaseInsensitiveOption);
    return cls.match(QString::fromUtf8(text)).hasMatch(); // the device: CLASS other than PUBLIC
}

QString root()
{
    return Card::instance().root();
}

// ---- Records ------------------------------------------------------------------------------

int cmdList(const Args &a)
{
    rec::Kind k;
    if (a.pos.size() != 2 || !kindOf(a.pos[1], &k)) {
        return usage("list memos|contacts|events|todos");
    }
    rec::Side side(root(), false);
    rec::Recs recs;
    QString why;
    if (!side.list(k, false, &recs, &why)) {
        return fail(why);
    }
    const bool json = a.has("json"), withPrivate = a.has("private");
    QJsonArray all;
    int hidden = 0;
    for (auto it = recs.cbegin(); it != recs.cend(); ++it) {
        bool priv = isPrivate(k, it->text);
        if (priv && !withPrivate) {
            hidden++;
            continue;
        }
        if (json) {
            all.append(QJsonObject{{"id", it.key()},
                                   {"title", it->title},
                                   {"private", priv},
                                   {"text", QString::fromUtf8(it->text)}});
        } else {
            out << it.key() << '\t' << it->title << '\n';
        }
    }
    if (json) {
        printJson(all);
    }
    out.flush();
    if (hidden && !json) {
        err << hidden << (hidden == 1 ? " private record" : " private records") << " left out (--private shows them)"
            << Qt::endl;
    }
    return 0;
}

int cmdShow(const Args &a)
{
    rec::Kind k;
    if (a.pos.size() != 3 || !kindOf(a.pos[1], &k)) {
        return usage("show KIND ID");
    }
    rec::Side side(root(), false);
    rec::Recs recs;
    QString why;
    if (!side.list(k, false, &recs, &why)) {
        return fail(why);
    }
    if (!recs.contains(a.pos[2])) {
        return fail(QString("no %1 with the ID %2").arg(rec::kKindName[k], a.pos[2]));
    }
    QByteArray t = recs.value(a.pos[2]).text;
    out.flush();
    std::fwrite(t.constData(), 1, (size_t)t.size(), stdout);
    if (!t.endsWith('\n')) {
        std::fputc('\n', stdout);
    }
    return 0;
}

int cmdSearch(const Args &a)
{
    if (a.pos.size() < 2) {
        return usage("search TEXT");
    }
    const QString needle = a.pos.mid(1).join(' ');
    QJsonArray all;
    rec::Side side(root(), false);
    for (rec::Kind k : {rec::KMemo, rec::KContact, rec::KEvent, rec::KTodo}) {
        rec::Recs recs;
        QString why;
        if (!side.list(k, false, &recs, &why)) {
            err << "almanac: " << why << Qt::endl;
            continue;
        }
        for (auto it = recs.cbegin(); it != recs.cend(); ++it) {
            if (isPrivate(k, it->text) && !a.has("private")) {
                continue;
            }
            if (!it->title.contains(needle, Qt::CaseInsensitive) &&
                !QString::fromUtf8(it->text).contains(needle, Qt::CaseInsensitive)) {
                continue;
            }
            if (a.has("json")) {
                all.append(QJsonObject{{"kind", rec::kKindName[k]}, {"id", it.key()}, {"title", it->title}});
            } else {
                out << rec::kKindName[k] << '\t' << it.key() << '\t' << it->title << '\n';
            }
        }
    }
    if (a.has("json")) {
        printJson(all);
    }
    out.flush();
    return 0;
}

int cmdAdd(const Args &a)
{
    if (a.pos.size() < 2) {
        return usage("add memo [TEXT] | add todo TEXT");
    }
    const QString what = a.pos[1].toLower();
    QString text = a.pos.mid(2).join(' ');
    if (what == "memo") {
        if (text.isEmpty()) {
            QTextStream in(stdin);
            text = in.readAll();
        }
        QByteArray utf = text.trimmed().toUtf8() + "\n";
        if (utf.trimmed().isEmpty()) {
            return usage("add memo: no text");
        }
        if (utf.size() >= MEMO_TEXT_MAX) {
            return fail(QString("a memo holds at most %1 bytes").arg(MEMO_TEXT_MAX - 1));
        }
        if (Card::instance().use(Card::Memos, true) < 0) {
            return fail("the memos could not be read");
        }
        int i = memo_db_save(-1, utf.constData());
        if (i < 0) {
            return fail("the memo could not be saved");
        }
        out << QString::fromUtf8(memo_db_name(i)) << Qt::endl;
        return 0;
    }
    if (what == "todo" || what == "to-do") {
        if (text.isEmpty()) {
            return usage("add todo TEXT");
        }
        todo_t t{};
        QByteArray utf = text.toUtf8();
        if (utf.size() >= TODO_TEXT_MAX) {
            return fail(QString("a to-do holds at most %1 bytes").arg(TODO_TEXT_MAX - 1));
        }
        memcpy(t.text, utf.constData(), (size_t)utf.size());
        bool ok = true;
        t.priority = (uint8_t)a.value("priority", "1").toInt(&ok);
        if (!ok || t.priority < 1 || t.priority > 5) {
            return usage("--priority takes 1 to 5");
        }
        t.due = TODO_NO_DUE;
        if (a.has("due")) {
            QDate d = QDate::fromString(a.value("due"), Qt::ISODate);
            if (!d.isValid()) {
                return usage("--due takes a date like 2026-12-24");
            }
            t.due = dt_days_from_civil(d.year(), d.month(), d.day());
        }
        if (Card::instance().use(Card::ToDo, true) < 0) {
            return fail("the to-do list could not be read");
        }
        int at = todo_db_add(&t);
        if (at < 0) {
            return fail(QString("the list is full (%1 items)").arg(TODO_MAX));
        }
        QString id = QString::fromUtf8(todo_db_get(at)->id);
        if (todo_db_save() < 0) {
            return fail("the to-do list could not be saved");
        }
        out << id << Qt::endl;
        return 0;
    }
    return usage("add memo or add todo (events and contacts: import a .ics or .vcf)");
}

int cmdInfo(const Args &a)
{
    QJsonObject o{{"card", root()}};
    rec::Side side(root(), false);
    QJsonObject counts;
    for (rec::Kind k : {rec::KMemo, rec::KContact, rec::KEvent, rec::KTodo}) {
        rec::Recs recs;
        QString why;
        counts[rec::kKindLabel[k]] = side.list(k, false, &recs, &why) ? recs.size() : -1;
    }
    o["records"] = counts;
    o["apps"] = (int)Apps::installed(root()).size();
    o["recordings"] = (int)QDir(root() + "/PDA/voice").entryList({"*.wav", "*.WAV"}, QDir::Files).size();
    QFile f(root() + "/PDA/.device.json");
    DeviceInfo d = f.open(QIODevice::ReadOnly) ? DeviceTab::parse(f.readAll()) : DeviceInfo();
    if (d.valid) {
        o["device"] = QJsonObject{{"name", d.name},
                                  {"os", d.os},
                                  {"as_of", d.time.toString(Qt::ISODate)},
                                  {"battery_percent", d.percent},
                                  {"hours_left", d.hoursLeft},
                                  {"card_free_kb", d.cardFree}};
    }
    if (a.has("json")) {
        printJson(o);
        return 0;
    }
    out << "Card:        " << root() << '\n';
    for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
        out << QString("%1:").arg(it.key()).leftJustified(13) << it.value().toInt() << '\n';
    }
    out << "Apps:        " << o["apps"].toInt() << '\n' << "Recordings:  " << o["recordings"].toInt() << '\n';
    if (d.valid) {
        out << "Device:      " << d.name << ", Almanac OS " << d.os << " (as of "
            << QLocale().toString(d.time, QLocale::ShortFormat) << ")\n";
        if (d.percent >= 0) {
            out << "Battery:     " << d.percent << "%";
            if (d.hoursLeft > 0) {
                out << ", " << DeviceTab::hoursText(d.hoursLeft) << " left";
            }
            out << '\n';
        }
    }
    out.flush();
    return 0;
}

// ---- Files ---------------------------------------------------------------------------------

int cmdImport(const Args &a)
{
    if (a.pos.size() < 2) {
        return usage("import FILE...");
    }
    int bad = 0;
    for (const QString &file : a.pos.mid(1)) {
        transfer::ImportResult r = transfer::importFile(root(), file);
        out << QFileInfo(file).fileName() << ": " << r.added << " added, " << r.updated << " changed, "
            << r.unchanged << " already there\n";
        for (const QString &n : r.notes) {
            out << "  " << n << '\n';
        }
        for (const QString &e : r.errors) {
            err << "almanac: " << QFileInfo(file).fileName() << ": " << e << Qt::endl;
        }
        bad += r.ok() ? 0 : 1;
    }
    out.flush();
    return bad ? 1 : 0;
}

int cmdExport(const Args &a)
{
    if (a.pos.size() != 2) {
        return usage("export DIR");
    }
    transfer::ExportOptions opt;
    opt.skipPrivate = a.has("no-private");
    QDir().mkpath(a.pos[1]);
    QStringList errors;
    for (const QString &p : transfer::exportTo(root(), a.pos[1], opt, &errors)) {
        out << p << '\n';
    }
    out.flush();
    for (const QString &e : errors) {
        err << "almanac: " << e << Qt::endl;
    }
    return errors.isEmpty() ? 0 : 1;
}

int cmdSync(const Args &a)
{
    if (a.pos.size() != 2) {
        return usage("sync PCDIR");
    }
    QString pc = Card::findRoot(a.pos[1]);
    if (pc.isEmpty()) {
        return fail(QString("%1 has no PDA folder (make one with Almanac Desktop, or copy the card's)").arg(a.pos[1]));
    }
    if (QDir(pc).canonicalPath() == QDir(root()).canonicalPath()) {
        return usage("the folder on this computer and the card are the same folder");
    }
    // The window's sync state for this folder (mainwindow.cpp), so both know what changed.
    QString key = QCryptographicHash::hash(QDir(pc).canonicalPath().toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/sync/" + key + ".tsv";
    QDir().mkpath(QFileInfo(base).absolutePath());
    Sync sync(pc, root(), base);
    const QString mergeKey = "sync/merge-next/" + QString(QCryptographicHash::hash(QDir(root()).canonicalPath().toUtf8(),
                                                                                   QCryptographicHash::Sha1)
                                                              .toHex()
                                                              .left(16));
    QSettings s;
    const bool merge = a.has("merge") || sync.firstSync() || s.value(mergeKey).toBool();
    SyncResult r = a.has("dry-run") ? sync.plan(merge) : sync.run(merge);
    for (const QString &l : r.log) {
        out << l << '\n';
    }
    out << (a.has("dry-run") ? "Would copy " : "Copied ") << r.toCard << " to the card and " << r.toPc
        << " to this computer; deleted " << r.deletedCard << " on the card and " << r.deletedPc
        << " here; kept both of " << r.conflicts << (merge ? " (a merge: nothing deleted)" : "") << ".\n";
    out.flush();
    for (const QString &e : r.errors) {
        err << "almanac: " << e << Qt::endl;
    }
    if (!a.has("dry-run") && r.errors.isEmpty()) {
        s.remove(mergeKey);
        s.setValue("sync/card", root());
    }
    return r.errors.isEmpty() ? 0 : 1;
}

QString backupFolder(const Args &a, const QString &opt)
{
    return a.value(opt, QSettings().value("backup/folder", Backup::defaultFolder()).toString());
}

int cmdBackup(const Args &a)
{
    QString why;
    QString folder = backupFolder(a, "to");
    BackupInfo b = CryptBackup::enabled() ? CryptBackup::create(root(), folder, &why)
                                          : Backup::create(root(), folder, &why);
    if (b.path.isEmpty()) {
        return fail(why);
    }
    out << b.path << Qt::endl;
    err << b.files << " files, " << QLocale().formattedDataSize(b.bytes) << (b.encrypted ? ", encrypted" : "")
        << Qt::endl;
    return 0;
}

QList<BackupInfo> allBackups(const QString &folder)
{
    QList<BackupInfo> all = Backup::list(folder) + CryptBackup::list(folder);
    std::sort(all.begin(), all.end(), [](const BackupInfo &x, const BackupInfo &y) { return x.when > y.when; });
    return all;
}

int cmdBackups(const Args &a)
{
    QJsonArray arr;
    for (const BackupInfo &b : allBackups(backupFolder(a, "in"))) {
        if (a.has("json")) {
            arr.append(QJsonObject{{"path", b.path},
                                   {"made", b.when.toString(Qt::ISODate)},
                                   {"files", b.files},
                                   {"bytes", b.bytes},
                                   {"encrypted", b.encrypted}});
        } else {
            out << b.when.toString("yyyy-MM-dd HH:mm") << '\t' << b.files << " files\t"
                << (b.encrypted ? "encrypted\t" : "\t") << b.path << '\n';
        }
    }
    if (a.has("json")) {
        printJson(arr);
    }
    out.flush();
    return 0;
}

QString readPassword()
{
    QString pw = qEnvironmentVariable("ALMANAC_BACKUP_PASSWORD");
    if (!pw.isEmpty()) {
        return pw;
    }
    err << "Backup password: " << Qt::flush;
#ifndef _WIN32
    std::system("stty -echo 2>/dev/null");
#endif
    QTextStream in(stdin);
    pw = in.readLine();
#ifndef _WIN32
    std::system("stty echo 2>/dev/null");
#endif
    err << Qt::endl;
    return pw;
}

int cmdRestore(const Args &a)
{
    if (a.pos.size() != 2) {
        return usage("restore BACKUP");
    }
    QString path = QFileInfo(a.pos[1]).absoluteFilePath();
    bool encrypted = path.endsWith(CryptBackup::kExtension);
    if (!encrypted && !QFileInfo(path + "/PDA").isDir()) {
        return fail(QString("%1 is not a backup").arg(a.pos[1]));
    }
    QString pw, why;
    if (encrypted) {
        pw = readPassword();
        if (!CryptBackup::opens(path, pw)) {
            return fail("that password does not open this backup");
        }
    }
    BackupInfo before = CryptBackup::enabled() ? CryptBackup::create(root(), backupFolder(a, "to"), &why)
                                               : Backup::create(root(), backupFolder(a, "to"), &why);
    if (before.path.isEmpty()) {
        return fail("the card could not be backed up first, so it was not changed: " + why);
    }
    err << "The card as it was: " << before.path << Qt::endl;
    Card::instance().useFolder({});
    bool ok = encrypted ? CryptBackup::restore(path, pw, root(), &why) : Backup::restore(path, root(), &why);
    if (!ok) {
        return fail("the card was not changed: " + why);
    }
    // The next sync with this card is a merge, as after a restore in the window.
    QSettings().setValue("sync/merge-next/" + QString(QCryptographicHash::hash(
                                                          QDir(root()).canonicalPath().toUtf8(), QCryptographicHash::Sha1)
                                                          .toHex()
                                                          .left(16)),
                         true);
    out << "Restored." << Qt::endl;
    return 0;
}

// ---- Apps ----------------------------------------------------------------------------------

int cmdApps(const Args &a)
{
    QJsonArray arr;
    for (const AppPackage &p : Apps::installed(root())) {
        if (a.has("json")) {
            arr.append(QJsonObject{{"id", p.id}, {"name", p.name}, {"version", p.version}, {"api", p.api}});
        } else {
            out << p.id << '\t' << p.name << '\t' << p.version << '\n';
        }
    }
    if (a.has("json")) {
        printJson(arr);
    }
    out.flush();
    return 0;
}

int cmdInstall(const Args &a)
{
    if (a.pos.size() != 2) {
        return usage("install PACKAGE");
    }
    QString why, file = a.pos[1];
    bool ok;
    if (QFileInfo(file).isDir()) {
        AppPackage p;
        ok = Apps::readPackage(file, &p, &why) && Apps::install(p, root(), &why);
    } else {
        ok = Apps::installFile(file, root(), QFileInfo(file).completeBaseName(), &why);
    }
    if (!ok) {
        return fail(why);
    }
    out << "Installed " << QFileInfo(file).completeBaseName() << '.' << Qt::endl;
    return 0;
}

int cmdUninstall(const Args &a)
{
    if (a.pos.size() != 2) {
        return usage("uninstall ID");
    }
    QString why;
    bool there = false;
    for (const AppPackage &p : Apps::installed(root())) {
        there |= p.id == a.pos[1];
    }
    if (!there) {
        return fail(QString("no app %1 is installed (almanac apps lists them)").arg(a.pos[1]));
    }
    return Apps::remove(a.pos[1], root(), &why) ? 0 : fail(why);
}

// ---- Voice memos ---------------------------------------------------------------------------

QString voicePath(const QString &name)
{
    QString n = name.endsWith(".wav", Qt::CaseInsensitive) ? name : name + ".wav";
    return root() + "/PDA/voice/" + QFileInfo(n).fileName();
}

int cmdVoice(const Args &a)
{
    QJsonArray arr;
    for (const QFileInfo &fi :
         QDir(root() + "/PDA/voice").entryInfoList({"*.wav", "*.WAV"}, QDir::Files, QDir::Name)) {
        bool text = QFileInfo::exists(Transcribe::textFile(fi.absoluteFilePath()));
        if (a.has("json")) {
            arr.append(QJsonObject{{"name", fi.completeBaseName()},
                                   {"recorded", fi.lastModified().toString(Qt::ISODate)},
                                   {"text", text}});
        } else {
            out << fi.completeBaseName() << '\t' << (text ? "text" : "-") << '\n';
        }
    }
    if (a.has("json")) {
        printJson(arr);
    }
    out.flush();
    return 0;
}

int cmdText(const Args &a)
{
    if (a.pos.size() != 2) {
        return usage("text NAME");
    }
    QFile f(Transcribe::textFile(voicePath(a.pos[1])));
    if (!f.open(QIODevice::ReadOnly)) {
        return fail(QString("%1 has no text yet (almanac transcribe %1)").arg(a.pos[1]));
    }
    out.flush();
    QByteArray t = f.readAll();
    std::fwrite(t.constData(), 1, (size_t)t.size(), stdout);
    return 0;
}

int cmdTranscribe(const Args &a)
{
    if (!Transcribe::available()) {
        return fail("this copy was built without speech recognition");
    }
    QString model = a.value("model", Transcribe::currentModelPath());
    if (model.isEmpty() || !Transcribe::isModelFile(model)) {
        return fail("no speech model: choose one in Almanac Desktop (Voice ▸ Speech Model…), or give --model FILE");
    }
    QStringList paths;
    for (const QString &n : a.pos.mid(1)) {
        paths << voicePath(n);
    }
    if (paths.isEmpty() || a.has("all")) {
        for (const QFileInfo &fi : QDir(root() + "/PDA/voice").entryInfoList({"*.wav", "*.WAV"}, QDir::Files, QDir::Name)) {
            if (!QFileInfo::exists(Transcribe::textFile(fi.absoluteFilePath())) && !paths.contains(fi.absoluteFilePath())) {
                paths << fi.absoluteFilePath();
            }
        }
    }
    if (paths.isEmpty()) {
        err << "Every recording has its text." << Qt::endl;
        return 0;
    }
    const QString lang = a.value("language", Transcribe::language());
    int bad = 0;
    for (const QString &p : paths) {
        QString why;
        QString name = QFileInfo(p).completeBaseName();
        err << name << "… " << Qt::flush;
        QVector<float> samples = Transcribe::readWav(p, &why);
        QString text = samples.isEmpty() ? QString() : Transcribe::run(samples, model, lang, &why);
        if (text.isEmpty()) {
            err << why << Qt::endl;
            bad++;
            continue;
        }
        QSaveFile f(Transcribe::textFile(p));
        if (!(f.open(QIODevice::WriteOnly) && f.write(text.toUtf8()) >= 0 && f.commit())) {
            err << "the text could not be saved" << Qt::endl;
            bad++;
            continue;
        }
        err << "done" << Qt::endl;
        out << name << '\t' << text.simplified() << Qt::endl;
    }
    return bad ? 1 : 0;
}

// ---- Calendar and contacts accounts ---------------------------------------------------------

int cmdAccounts(const Args &a)
{
    QJsonArray arr;
    for (const dav::Account &x : dav::accounts()) {
        QStringList what;
        if (!x.events.isEmpty()) {
            what << "events";
        }
        if (!x.todos.isEmpty()) {
            what << "todos";
        }
        if (!x.contacts.isEmpty()) {
            what << "contacts";
        }
        if (a.has("json")) {
            arr.append(QJsonObject{{"name", x.name}, {"url", x.url}, {"user", x.user}, {"events", x.events},
                                   {"todos", x.todos}, {"contacts", x.contacts}, {"password", !x.password.isEmpty()},
                                   {"lastSync", x.lastSync ? QDateTime::fromSecsSinceEpoch(x.lastSync).toString(Qt::ISODate) : QString()},
                                   {"lastResult", x.lastResult}});
        } else {
            out << x.name << '\t' << what.join(",") << '\t' << x.url << '\n';
        }
    }
    if (a.has("json")) {
        printJson(arr);
    }
    out.flush();
    return 0;
}

int cmdDavSync(const Args &a)
{
    QList<dav::Account> all = dav::accounts(), chosen;
    if (all.isEmpty()) {
        return fail("no accounts: add one in Almanac Desktop (File ▸ Calendar and Contacts Accounts…)");
    }
    for (const QString &n : a.pos.mid(1)) {
        bool found = false;
        for (const dav::Account &x : all) {
            if (x.name.compare(n, Qt::CaseInsensitive) == 0) {
                chosen << x;
                found = true;
            }
        }
        if (!found) {
            return fail(QString("no account called %1 (almanac accounts lists them)").arg(n));
        }
    }
    if (chosen.isEmpty()) {
        chosen = all;
    }
    const QString pw = qEnvironmentVariable("ALMANAC_DAV_PASSWORD");
    const QString stateDir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    int bad = 0;
    for (dav::Account &x : chosen) {
        if (x.password.isEmpty() && pw.isEmpty()) {
            err << x.name << ": no password kept; set ALMANAC_DAV_PASSWORD" << Qt::endl;
            bad++;
            continue;
        }
        dav::Result r = dav::sync(x, pw, root(), stateDir);
        if (a.has("verbose")) {
            for (const QString &l : r.log) {
                out << l << '\n';
            }
        }
        out << x.name << ": " << r.summary() << Qt::endl;
        for (const QString &e : r.errors) {
            err << x.name << ": " << e << Qt::endl;
        }
        x.lastSync = QDateTime::currentSecsSinceEpoch();
        x.lastResult = r.errors.isEmpty() ? r.summary() : "problems: " + r.errors.join(" ");
        dav::save(&x);
        bad += r.errors.isEmpty() ? 0 : 1;
    }
    return bad ? 1 : 0;
}

} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    // The window's names: the same settings, sync state, backups and speech model.
    QCoreApplication::setApplicationName("Almanac Desktop");
    QCoreApplication::setOrganizationName("Almanac");
    QCoreApplication::setApplicationVersion(ALMANAC_DESKTOP_VERSION);

    Args a;
    const QStringList raw = app.arguments().mid(1);
    for (int i = 0; i < raw.size(); i++) {
        const QString &s = raw[i];
        if (s == "--") {
            a.pos += raw.mid(i + 1);
            break;
        }
        if (s == "-h" || s == "--help" || s == "help") {
            out << kUsage;
            return 0;
        }
        if (s == "--version") {
            out << "almanac " << ALMANAC_DESKTOP_VERSION << Qt::endl;
            return 0;
        }
        if (s.startsWith("--")) {
            QString name = s.mid(2), value = "1";
            int eq = (int)name.indexOf('=');
            if (eq > 0) {
                value = name.mid(eq + 1);
                name = name.left(eq);
            } else if (kValued.contains(name)) {
                if (i + 1 >= raw.size()) {
                    return usage("--" + name + " needs a value");
                }
                value = raw[++i];
            }
            a.opt[name] = value;
        } else {
            a.pos << s;
        }
    }
    if (a.pos.isEmpty()) {
        out << kUsage;
        return 2;
    }
    static const QMap<QString, int (*)(const Args &)> cmds = {
        {"info", cmdInfo},       {"list", cmdList},       {"show", cmdShow},         {"search", cmdSearch},
        {"add", cmdAdd},         {"import", cmdImport},   {"export", cmdExport},     {"sync", cmdSync},
        {"backup", cmdBackup},   {"backups", cmdBackups}, {"restore", cmdRestore},   {"apps", cmdApps},
        {"install", cmdInstall}, {"uninstall", cmdUninstall}, {"voice", cmdVoice},   {"text", cmdText},
        {"transcribe", cmdTranscribe}, {"accounts", cmdAccounts}, {"dav-sync", cmdDavSync}};
    const QString cmd = a.pos[0];
    if (!cmds.contains(cmd)) {
        return usage(QString("no command called %1").arg(cmd));
    }
    if (cmd != "backups" && cmd != "accounts") { // every other command works on a card
        QString card = a.value("card", qEnvironmentVariable("ALMANAC_CARD", QSettings().value("card/last").toString()));
        if (card.isEmpty()) {
            return usage("which card? Give --card DIR or set ALMANAC_CARD");
        }
        QString why;
        if (Card::findRoot(card).isEmpty()) {
            return fail(QString("%1 has no Almanac data (no PDA folder)").arg(card));
        }
        if (!Card::instance().open(card, QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation), false,
                                   &why)) {
            return fail(why);
        }
        // Encrypted private records (the OS's docs/private.md) open with the Security password or
        // the recovery code; syncs copy them as they are either way.
        const QString pw = qEnvironmentVariable("ALMANAC_PRIVATE_PASSWORD");
        if (!pw.isEmpty() && seal_enabled()) {
            const QByteArray p = pw.toUtf8();
            if (!seal_unlock_password(p.constData()) && !seal_unlock_code(p.constData())) {
                return fail("ALMANAC_PRIVATE_PASSWORD does not open the private records");
            }
        }
    }
    return cmds.value(cmd)(a);
}
