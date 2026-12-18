// test_dav.cpp — calendar and contacts accounts (src/dav.h) against tests/dav_server.py: finding
// the collections, the first sync, changes on either side, deletions, both sides changed, private
// and encrypted records, and a wrong password.
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QThread>
#include <cstdio>

#include "card.h"
#include "dav.h"
#include "records.h"
#include "transfer.h"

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
    f.open(QIODevice::WriteOnly);
    f.write(text);
}

static QByteArray get(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray("<missing>");
}

static QStringList filesIn(const QString &dir)
{
    QStringList out = QDir(dir).entryList(QDir::Files, QDir::Name);
    return out;
}

static rec::Recs listOf(const QString &root, rec::Kind k)
{
    rec::Side side(root);
    rec::Recs r;
    QString why;
    side.list(k, false, &r, &why);
    return r;
}

static void import(const QString &root, const QString &dir, const QString &name, const QByteArray &text)
{
    put(dir + "/" + name, text);
    transfer::ImportResult r = transfer::importFile(root, dir + "/" + name);
    if (!r.ok()) {
        std::fprintf(stderr, "import %s: %s\n", qPrintable(name), qPrintable(r.errors.join("; ")));
    }
}

static QByteArray event(const char *uid, const char *summary, const char *day = "20261224")
{
    return QByteArray("BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:") + uid + "\r\nDTSTAMP:20261201T100000Z\r\n" +
           "LAST-MODIFIED:20261201T100000Z\r\nDTSTART:" + day + "T180000\r\nDTEND:" + day +
           "T190000\r\nSUMMARY:" + summary + "\r\nEND:VEVENT\r\nEND:VCALENDAR\r\n";
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName("AlmanacTest");
    QCoreApplication::setApplicationName("test_dav");
    if (argc < 4) {
        std::fprintf(stderr, "usage: test_dav PYTHON SERVER.py DIR\n");
        return 2;
    }
    const QString dir = argv[3];
    QDir(dir).removeRecursively();
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir + "/settings");
    const QString srvData = dir + "/server", root = dir + "/pc", state = dir + "/state", in = dir + "/in";
    QDir().mkpath(srvData);

    QProcess server;
    server.start(argv[1], {argv[2], srvData});
    if (!server.waitForReadyRead(20000)) {
        std::fprintf(stderr, "test_dav: the server did not start\n");
        return 1;
    }
    const QString base = "http://127.0.0.1:" + QString::fromLatin1(server.readLine().trimmed());
    const QString cal = srvData + "/dav/cal/ray/personal", tasks = srvData + "/dav/cal/ray/tasks",
                  book = srvData + "/dav/card/ray/contacts";

    // Finding the collections from the server's address (through .well-known) and a wrong password.
    QList<dav::Collection> cols;
    QString why;
    CHECK(!dav::discover(base, "ray", "wrong", &cols, &why) && why.contains("user name"));
    CHECK(dav::discover(base, "ray", "secret", &cols, &why));
    CHECK(cols.size() == 3);
    QString personal, taskList, contacts;
    for (const dav::Collection &c : cols) {
        if (c.name == "Personal") {
            personal = c.href;
            CHECK(c.calendar && c.components == QStringList({"VEVENT", "VTODO"}));
        } else if (c.name == "Tasks") {
            taskList = c.href;
        } else if (c.name == "Contacts") {
            contacts = c.href;
            CHECK(c.addressBook && !c.calendar);
        }
    }
    CHECK(personal.endsWith("/dav/cal/ray/personal/") && !taskList.isEmpty() && !contacts.isEmpty());
    QList<dav::Collection> one; // a collection's own address finds it too
    CHECK(dav::discover(contacts, "ray", "secret", &one, &why) && !one.isEmpty() && one[0].href == contacts);

    // A folder with an event, two contacts (one private), a to-do and a sub-item.
    CHECK(Card::instance().open(root, state, true, &why));
    import(root, in, "a.ics", event("party-1", "Winter party"));
    import(root, in, "people.vcf",
           "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:ada-1\r\nFN:Ada Lovelace\r\nN:Lovelace;Ada;;;\r\nREV:20261201T100000Z\r\n"
           "END:VCARD\r\nBEGIN:VCARD\r\nVERSION:3.0\r\nUID:spy-1\r\nFN:Secret Agent\r\nN:Agent;Secret;;;\r\n"
           "CLASS:PRIVATE\r\nEND:VCARD\r\n");
    import(root, in, "t.ics",
           "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VTODO\r\nUID:todo-1\r\nSUMMARY:Buy a tree\r\nPRIORITY:3\r\n"
           "DUE;VALUE=DATE:20261220\r\nEND:VTODO\r\nBEGIN:VTODO\r\nUID:todo-2\r\nSUMMARY:Lights\r\n"
           "RELATED-TO:todo-1\r\nEND:VTODO\r\nEND:VCALENDAR\r\n");
    CHECK(listOf(root, rec::KContact).size() == 2 && listOf(root, rec::KTodo).size() == 2);

    dav::Account a;
    a.name = "Home server";
    a.url = base;
    a.user = "ray";
    a.password = "secret";
    a.events = personal;
    a.todos = taskList;
    a.contacts = contacts;
    dav::save(&a);
    CHECK(!a.id.isEmpty() && dav::accounts().size() == 1 && dav::accounts()[0].password == "secret");

    // The first sync: all but the private contact go up; the sub-item keeps its parent.
    dav::Result r = dav::sync(a, {}, root, state);
    CHECK(r.errors.isEmpty());
    CHECK(r.up == 4 && r.down == 0);
    CHECK(filesIn(cal) == QStringList({"party-1.ics"}) && filesIn(tasks).size() == 2 && filesIn(book) == QStringList({"ada-1.vcf"}));
    CHECK(get(cal + "/party-1.ics").contains("SUMMARY:Winter party"));
    CHECK(get(tasks + "/todo-2.ics").contains("RELATED-TO;RELTYPE=PARENT:todo-1"));
    CHECK(get(tasks + "/todo-1.ics").contains("DUE;VALUE=DATE:20261220"));
    // Nothing changed: nothing happens.
    r = dav::sync(a, {}, root, state);
    CHECK(r.errors.isEmpty() && r.up == 0 && r.down == 0 && r.deletedHere == 0 && r.deletedThere == 0);

    // Changes on the server: a new event, a contact changed, a to-do deleted; an event the phone
    // put in the tasks list's calendar is not a to-do and is left alone.
    QThread::msleep(1100);
    put(cal + "/new-event.ics", event("lunch-7", "Lunch with Grace", "20261228"));
    put(book + "/ada-1.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:ada-1\r\nFN:Ada King\r\nN:King;Ada;;;\r\nREV:20261210T100000Z\r\nEND:VCARD\r\n");
    QFile::remove(tasks + "/todo-2.ics");
    put(tasks + "/stray.ics", event("stray-1", "Not a task"));
    r = dav::sync(a, {}, root, state);
    CHECK(r.errors.isEmpty());
    CHECK(r.down == 2 && r.deletedHere == 1 && r.up == 0);
    rec::Recs events = listOf(root, rec::KEvent);
    CHECK(events.contains("lunch-7") && events.value("lunch-7").title.contains("Lunch with Grace"));
    CHECK(listOf(root, rec::KContact).value("ada-1").title.contains("King"));
    CHECK(!listOf(root, rec::KTodo).contains("todo-2") && listOf(root, rec::KTodo).contains("todo-1"));
    CHECK(!listOf(root, rec::KEvent).contains("stray-1"));
    r = dav::sync(a, {}, root, state);
    CHECK(r.errors.isEmpty() && r.up == 0 && r.down == 0 && r.deletedHere == 0 && r.deletedThere == 0);

    // A change here goes up; a deletion here deletes there.
    import(root, in, "b.ics", event("party-1", "Winter party at Grace's"));
    rec::Side side(root);
    rec::Ops gone;
    gone.remove << "lunch-7";
    CHECK(side.apply(rec::KEvent, gone, &why));
    r = dav::sync(a, {}, root, state);
    CHECK(r.errors.isEmpty() && r.up == 1 && r.deletedThere == 1);
    CHECK(get(cal + "/party-1.ics").contains("Grace's") && !QFileInfo::exists(cal + "/new-event.ics"));

    // Both sides changed: both kept (the server's as a new record here, which then goes up).
    put(book + "/ada-1.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:ada-1\r\nFN:Ada Byron\r\nN:Byron;Ada;;;\r\nEND:VCARD\r\n");
    import(root, in, "c.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:ada-1\r\nFN:Countess Lovelace\r\nN:Lovelace;Countess;;;\r\nEND:VCARD\r\n");
    r = dav::sync(a, {}, root, state);
    CHECK(r.errors.isEmpty() && r.conflicts == 1);
    rec::Recs people = listOf(root, rec::KContact);
    CHECK(people.size() == 3);
    CHECK(people.value("ada-1").title.contains("Countess") && get(book + "/ada-1.vcf").contains("Countess"));
    bool byron = false;
    for (const rec::Rec &p : people) {
        byron |= p.title.contains("Byron");
    }
    CHECK(byron);
    r = dav::sync(a, {}, root, state);
    CHECK(r.errors.isEmpty() && r.up == 1 && filesIn(book).size() == 2); // the kept copy goes up

    // Private records only when the account says so; an encrypted one never.
    a.privateToo = true;
    r = dav::sync(a, {}, root, state);
    CHECK(r.up == 1 && QFileInfo::exists(book + "/spy-1.vcf"));
    import(root, in, "d.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:sealed-1\r\nFN:@@SEALED1:AAAA\r\nN:;;;;\r\nCLASS:PRIVATE\r\nEND:VCARD\r\n");
    r = dav::sync(a, {}, root, state);
    CHECK(r.up == 0 && !QFileInfo::exists(book + "/sealed-1.vcf"));

    // A wrong password: said, nothing changed.
    dav::Account bad = a;
    bad.password = "nope";
    r = dav::sync(bad, {}, root, state);
    CHECK(r.errors.size() == 3 && r.errors[0].contains("user name"));

    server.closeWriteChannel();
    server.waitForFinished(5000);
    std::fprintf(stderr, s_fail ? "test_dav: %d failure(s)\n" : "test_dav: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
