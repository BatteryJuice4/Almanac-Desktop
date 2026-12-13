// test_transfer.cpp — import from and export to other programs' files (src/transfer.h).
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <cstdio>

#include "card.h"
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
#define CHECK_EQ(a, b)                                                                            \
    do {                                                                                          \
        long long a_ = (a), b_ = (b);                                                             \
        if (a_ != b_) {                                                                           \
            std::fprintf(stderr, "%s:%d: %s == %lld, expected %lld\n", __FILE__, __LINE__, #a,    \
                         a_, b_);                                                                 \
            s_fail++;                                                                             \
        }                                                                                         \
    } while (0)

static QString s_work;

static QString file(const QString &name, const QByteArray &text)
{
    QString path = s_work + "/in/" + name;
    QDir().mkpath(s_work + "/in");
    QFile f(path);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(text);
    return path;
}

static QByteArray slurp(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

static rec::Recs recs(const QString &root, rec::Kind k)
{
    rec::Recs r;
    QString why;
    rec::Side(root).list(k, false, &r, &why);
    Card::instance().useFolder({});
    return r;
}

static bool hasTitle(const rec::Recs &r, const QString &title)
{
    for (const rec::Rec &x : r) {
        if (x.title == title) {
            return true;
        }
    }
    return false;
}

static const rec::Rec *byTitle(const rec::Recs &r, const QString &title)
{
    for (const rec::Rec &x : r) {
        if (x.title == title) {
            return &x;
        }
    }
    return nullptr;
}

static void expect(const transfer::ImportResult &r, int added, int updated, int unchanged, int line)
{
    if (r.added != added || r.updated != updated || r.unchanged != unchanged || !r.ok()) {
        std::fprintf(stderr, "line %d: added %d updated %d unchanged %d (expected %d %d %d) %s\n", line,
                     r.added, r.updated, r.unchanged, added, updated, unchanged,
                     qPrintable(r.errors.join("; ")));
        s_fail++;
    }
}
#define EXPECT(r, a, u, n) expect(r, a, u, n, __LINE__)

// Google Calendar's export: a zone, a weekly series with one date moved, an all-day event.
static const char kGoogleIcs[] =
    "BEGIN:VCALENDAR\r\nPRODID:-//Google Inc//Google Calendar 70.9054//EN\r\nVERSION:2.0\r\n"
    "CALSCALE:GREGORIAN\r\nMETHOD:PUBLISH\r\nX-WR-CALNAME:Work\r\n"
    "BEGIN:VTIMEZONE\r\nTZID:Europe/London\r\nX-LIC-LOCATION:Europe/London\r\n"
    "BEGIN:DAYLIGHT\r\nTZOFFSETFROM:+0000\r\nTZOFFSETTO:+0100\r\nTZNAME:BST\r\n"
    "DTSTART:19700329T010000\r\nRRULE:FREQ=YEARLY;BYMONTH=3;BYDAY=-1SU\r\nEND:DAYLIGHT\r\n"
    "BEGIN:STANDARD\r\nTZOFFSETFROM:+0100\r\nTZOFFSETTO:+0000\r\nTZNAME:GMT\r\n"
    "DTSTART:19701025T020000\r\nRRULE:FREQ=YEARLY;BYMONTH=10;BYDAY=-1SU\r\nEND:STANDARD\r\n"
    "END:VTIMEZONE\r\n"
    "BEGIN:VEVENT\r\nDTSTART;TZID=Europe/London:20261130T090000\r\n"
    "DTEND;TZID=Europe/London:20261130T093000\r\nRRULE:FREQ=WEEKLY;BYDAY=MO\r\n"
    "DTSTAMP:20261124T120000Z\r\nUID:standup-1@google.com\r\nSUMMARY:Stand-up\r\n"
    "DESCRIPTION:Daily\\, short.\r\nBEGIN:VALARM\r\nACTION:DISPLAY\r\nTRIGGER:-PT10M\r\n"
    "DESCRIPTION:Reminder\r\nEND:VALARM\r\nEND:VEVENT\r\n"
    "BEGIN:VEVENT\r\nDTSTART;TZID=Europe/London:20261207T100000\r\n"
    "DTEND;TZID=Europe/London:20261207T103000\r\nDTSTAMP:20261124T120000Z\r\n"
    "UID:standup-1@google.com\r\nRECURRENCE-ID;TZID=Europe/London:20261207T090000\r\n"
    "SUMMARY:Stand-up (late)\r\nEND:VEVENT\r\n"
    "BEGIN:VEVENT\r\nDTSTART;VALUE=DATE:20261225\r\nDTEND;VALUE=DATE:20261226\r\n"
    "DTSTAMP:20261124T120000Z\r\nUID:xmas-2026@google.com\r\nSUMMARY:Christmas\r\n"
    "END:VEVENT\r\nEND:VCALENDAR\r\n";

// Thunderbird's task export.
static const char kTbTasks[] =
    "BEGIN:VCALENDAR\r\nPRODID:-//Mozilla.org/NONSGML Mozilla Calendar V1.1//EN\r\nVERSION:2.0\r\n"
    "BEGIN:VTODO\r\nCREATED:20261120T100000Z\r\nLAST-MODIFIED:20261121T100000Z\r\n"
    "DTSTAMP:20261121T100000Z\r\nUID:3b1f-task-1\r\nSUMMARY:Renew passport\r\nPRIORITY:1\r\n"
    "DUE;VALUE=DATE:20261215\r\nRRULE:FREQ=MONTHLY;INTERVAL=2\r\nEND:VTODO\r\n"
    "BEGIN:VTODO\r\nDTSTAMP:20261121T100000Z\r\nUID:3b1f-task-2\r\nSUMMARY:Call the bank\r\n"
    "STATUS:COMPLETED\r\nCOMPLETED:20261122T090000Z\r\nCLASS:PRIVATE\r\nPRIORITY:9\r\nEND:VTODO\r\n"
    "END:VCALENDAR\r\n";

// Google Contacts' vCard export (3.0, no UID, a folded line, an "itemN." group).
static const char kGoogleVcf[] =
    "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Ada Lovelace\r\nN:Lovelace;Ada;;;\r\n"
    "EMAIL;TYPE=INTERNET;TYPE=HOME:ada@example.com\r\nTEL;TYPE=CELL:+44 20 7946 0018\r\n"
    "item1.ADR;TYPE=HOME:;;12 St James's Square;London;;SW1Y 4LB;United Kingdom\r\n"
    "item1.X-ABLabel:\r\nNOTE:Writes the first program for the Analytical Engine\\, and n\r\n"
    " otes on it.\r\nEND:VCARD\r\n"
    "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Grace Hopper\r\nN:Hopper;Grace;;;\r\nORG:US Navy\r\n"
    "TEL;TYPE=WORK:+1 555 0142\r\nEND:VCARD\r\n";

// Google Contacts' CSV export (the 2023 columns).
static const char kGoogleCsv[] =
    "First Name,Middle Name,Last Name,Phonetic First Name,Name Prefix,Name Suffix,Nickname,"
    "File As,Organization Name,Organization Title,Organization Department,Birthday,Notes,Photo,"
    "Labels,E-mail 1 - Label,E-mail 1 - Value,Phone 1 - Label,Phone 1 - Value,Phone 2 - Label,"
    "Phone 2 - Value,Address 1 - Label,Address 1 - Formatted,Address 1 - Street,Address 1 - City,"
    "Address 1 - PO Box,Address 1 - Region,Address 1 - Postal Code,Address 1 - Country\n"
    "Katherine,,Johnson,,,,,,NASA,Mathematician,,,,,* myContacts,* Home,kj@example.com,Mobile,"
    "+1 555 0100 ::: +1 555 0109,Work,+1 555 0101,Home,\"1 Main St\nHampton\",1 Main St,Hampton,,VA,"
    "23669,USA\n"
    ",,,,,,,,,,,,,,,,,,,,,,,,,,,,\n";

// Outlook's CSV export (quoted fields; a note with a comma and a line break).
static const char kOutlookCsv[] =
    "\"Title\",\"First Name\",\"Middle Name\",\"Last Name\",\"Suffix\",\"Company\",\"Department\","
    "\"Job Title\",\"Business Street\",\"Business City\",\"Business State\",\"Business Postal Code\","
    "\"Business Country/Region\",\"Business Phone\",\"Home Phone\",\"Mobile Phone\","
    "\"E-mail Address\",\"Notes\"\r\n"
    "\"Dr.\",\"Alan\",\"M.\",\"Turing\",\"\",\"Bletchley Park\",\"Hut 8\",\"Cryptanalyst\","
    "\"The Mansion\",\"Milton Keynes\",\"\",\"MK3 6EB\",\"United Kingdom\",\"+44 1908 640404\",\"\","
    "\"\",\"alan@example.org\",\"Met at the museum, 2026.\r\nLikes chess.\"\r\n";

// Thunderbird's CSV export.
static const char kTbCsv[] =
    "First Name,Last Name,Display Name,Nickname,Primary Email,Secondary Email,Screen Name,"
    "Work Phone,Home Phone,Fax Number,Pager Number,Mobile Number,Home Address,Home Address 2,"
    "Home City,Home State,Home ZipCode,Home Country,Work Address,Work Address 2,Work City,"
    "Work State,Work ZipCode,Work Country,Job Title,Department,Organization,Notes\n"
    "Margaret,Hamilton,Margaret Hamilton,,mh@example.com,,,,+1 555 0177,,,,,,,,,,,,Cambridge,MA,"
    ",USA,Director,,MIT,\n";

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    s_work = argc > 1 ? argv[1] : "test-transfer";
    QDir(s_work).removeRecursively();
    QString pc = s_work + "/pc", why;
    CHECK(Card::instance().open(pc, s_work + "/state", true, &why));
    Card::instance().useFolder({});
    using transfer::importFile;

    // Calendar: the series (with its moved date) is one record, plus Christmas.
    QString ics = file("work.ics", kGoogleIcs);
    EXPECT(importFile(pc, ics), 2, 0, 0);
    rec::Recs ev = recs(pc, rec::KEvent);
    CHECK_EQ(ev.size(), 2);
    CHECK(ev.contains("standup-1@google.com") && ev.contains("xmas-2026@google.com"));
    CHECK(ev.value("standup-1@google.com").text.contains("RECURRENCE-ID"));
    CHECK(ev.value("standup-1@google.com").text.contains("BEGIN:VTIMEZONE"));
    CHECK(!ev.value("xmas-2026@google.com").text.contains("BEGIN:VTIMEZONE"));
    // The same file again (Google stamps a new DTSTAMP each time): nothing changes.
    EXPECT(importFile(pc, file("work2.ics", QByteArray(kGoogleIcs).replace("20261124T120000Z", "20261201T080000Z"))),
           0, 0, 2);
    // A changed event is updated in place.
    EXPECT(importFile(pc, file("work3.ics", QByteArray(kGoogleIcs).replace("Christmas", "Christmas Day"))), 0, 1, 1);
    CHECK(recs(pc, rec::KEvent).value("xmas-2026@google.com").text.contains("Christmas Day"));
    CHECK_EQ(recs(pc, rec::KEvent).size(), 2);

    // Tasks become to-dos.
    EXPECT(importFile(pc, file("tasks.ics", kTbTasks)), 2, 0, 0);
    EXPECT(importFile(pc, file("tasks.ics", kTbTasks)), 0, 0, 2);
    {
        Card &c = Card::instance();
        c.useFolder(pc);
        CHECK_EQ(c.use(Card::ToDo), 2);
        for (int i = 0; i < todo_db_count(); i++) {
            const todo_t *t = todo_db_get(i);
            if (!strcmp(t->text, "Renew passport")) {
                CHECK(t->priority == 1 && !t->done && !t->priv && t->due == toDays(QDate(2026, 12, 15)));
            } else {
                CHECK(!strcmp(t->text, "Call the bank") && t->done && t->priv && t->priority == 5);
            }
        }
        c.useFolder({});
    }

    // Contacts from a vCard file (no UIDs: matched by name and e-mail/phone).
    QString vcf = file("contacts.vcf", kGoogleVcf);
    EXPECT(importFile(pc, vcf), 2, 0, 0);
    EXPECT(importFile(pc, vcf), 0, 0, 2);
    rec::Recs ct = recs(pc, rec::KContact);
    CHECK(hasTitle(ct, "Lovelace, Ada") || hasTitle(ct, "Ada Lovelace"));
    // Google CSV: phone labels, several values in a cell, an empty row.
    transfer::ImportResult g = importFile(pc, file("google.csv", kGoogleCsv));
    EXPECT(g, 1, 0, 0);
    CHECK_EQ(g.notes.size(), 1);
    // Outlook CSV and Thunderbird CSV.
    EXPECT(importFile(pc, file("outlook.csv", kOutlookCsv)), 1, 0, 0);
    EXPECT(importFile(pc, file("thunderbird.csv", kTbCsv)), 1, 0, 0);
    EXPECT(importFile(pc, file("outlook.csv", kOutlookCsv)), 0, 0, 1);
    // Another program's card (its own UID) for someone already here: fields filled in.
    EXPECT(importFile(pc, file("apple.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:apple-77\r\n"
                                            "N:Hopper;Grace;;;\r\nFN:Grace Hopper\r\n"
                                            "TEL;TYPE=WORK:+1 555 0142\r\nEMAIL:grace@example.com\r\n"
                                            "END:VCARD\r\n")),
           0, 1, 0);
    {
        Card &c = Card::instance();
        c.useFolder(pc);
        CHECK_EQ(c.use(Card::Address), 5);
        int seen = 0;
        for (int i = 0; i < addr_db_count(); i++) {
            QString last = QString::fromUtf8(addr_db_field(i, ADDR_LAST));
            if (last == "Johnson") {
                seen++;
                CHECK(!strcmp(addr_db_field(i, ADDR_MOBILE), "+1 555 0100"));
                CHECK(!strcmp(addr_db_field(i, ADDR_WORK), "+1 555 0101"));
                CHECK(!strcmp(addr_db_field(i, ADDR_CITY), "Hampton"));
                CHECK(!strcmp(addr_db_field(i, ADDR_COMPANY), "NASA"));
                CHECK(!strcmp(addr_db_field(i, ADDR_TITLE), "Mathematician"));
            } else if (last == "Turing") {
                seen++;
                CHECK(!strcmp(addr_db_field(i, ADDR_PREFIX), "Dr."));
                CHECK(!strcmp(addr_db_field(i, ADDR_WORK), "+44 1908 640404"));
                CHECK(!strcmp(addr_db_field(i, ADDR_ZIP), "MK3 6EB"));
                CHECK(!strcmp(addr_db_field(i, ADDR_NOTE), "Met at the museum, 2026.\nLikes chess."));
            } else if (last == "Hamilton") {
                seen++;
                CHECK(!strcmp(addr_db_field(i, ADDR_EMAIL), "mh@example.com"));
                CHECK(!strcmp(addr_db_field(i, ADDR_CITY), "Cambridge"));
                CHECK(!strcmp(addr_db_field(i, ADDR_COMPANY), "MIT"));
            } else if (last == "Hopper") {
                CHECK(!strcmp(addr_db_field(i, ADDR_EMAIL), "grace@example.com"));
                CHECK(!strcmp(addr_db_field(i, ADDR_COMPANY), "US Navy")); /* kept */
            } else if (last == "Lovelace") {
                seen++;
                CHECK(QString::fromUtf8(addr_db_field(i, ADDR_NOTE)).contains("and notes on it."));
            }
        }
        CHECK_EQ(seen, 4);
        c.useFolder({});
    }

    // Memos from text files; the same text twice is one memo.
    EXPECT(importFile(pc, file("ideas.txt", "Ideas\r\n\r\nA stylus silo.")), 1, 0, 0);
    EXPECT(importFile(pc, file("ideas-copy.txt", "Ideas\n\nA stylus silo.\n")), 0, 0, 1);
    CHECK(recs(pc, rec::KMemo).value("0001.md").text == "Ideas\n\nA stylus silo.\n");
    CHECK(!importFile(pc, file("photo.jpg", "\xFF\xD8\xFF")).ok());

    // Export everything, then import it into an empty folder: the same records.
    QStringList errors;
    QString out = s_work + "/out";
    QStringList written = transfer::exportTo(pc, out, transfer::ExportOptions(), &errors);
    CHECK(errors.isEmpty());
    CHECK_EQ(written.size(), 5);
    QByteArray cal = slurp(out + "/Almanac Calendar.ics");
    CHECK(cal.startsWith("BEGIN:VCALENDAR\r\n") && cal.endsWith("END:VCALENDAR\r\n"));
    CHECK_EQ(cal.count("BEGIN:VTIMEZONE"), 1);
    CHECK_EQ(cal.count("BEGIN:VEVENT"), 3);
    QByteArray csv = slurp(out + "/Almanac Contacts (Outlook).csv");
    CHECK(csv.startsWith("\xEF\xBB\xBFTitle,First Name,Middle Name,Last Name"));
    CHECK(csv.contains("\"Met at the museum, 2026.\nLikes chess.\""));
    CHECK_EQ(csv.count("\r\n"), 6);
    QByteArray todo = slurp(out + "/Almanac To Do.ics");
    CHECK_EQ(todo.count("RRULE:FREQ=MONTHLY;INTERVAL=2\r\n"), 1); /* it came in, and goes out */
    CHECK(todo.contains("SUMMARY:Renew passport\r\n") && todo.contains("CLASS:PRIVATE\r\n"));
    CHECK(QFile::exists(out + "/Almanac Memos/Ideas.txt"));

    QString back = s_work + "/back";
    CHECK(Card::instance().open(back, s_work + "/state", true, &why));
    Card::instance().useFolder({});
    EXPECT(importFile(back, out + "/Almanac Calendar.ics"), 2, 0, 0);
    EXPECT(importFile(back, out + "/Almanac To Do.ics"), 2, 0, 0);
    EXPECT(importFile(back, out + "/Almanac Contacts.vcf"), 5, 0, 0);
    EXPECT(importFile(back, out + "/Almanac Memos/Ideas.txt"), 1, 0, 0);
    CHECK(recs(back, rec::KEvent).keys() == recs(pc, rec::KEvent).keys());
    CHECK(recs(back, rec::KContact).keys() == recs(pc, rec::KContact).keys());
    CHECK(recs(back, rec::KTodo).keys() == recs(pc, rec::KTodo).keys());
    // The Outlook CSV into a folder that has the vCards: everyone is already there.
    EXPECT(importFile(back, out + "/Almanac Contacts (Outlook).csv"), 0, 0, 5);

    // Leaving out private records.
    transfer::ExportOptions opt;
    opt.skipPrivate = true;
    opt.calendar = opt.contactsVcf = opt.contactsCsv = opt.memos = false;
    errors.clear();
    transfer::exportTo(pc, s_work + "/out2", opt, &errors);
    QByteArray pub = slurp(s_work + "/out2/Almanac To Do.ics");
    CHECK(pub.contains("Renew passport") && !pub.contains("Call the bank"));
    (void)byTitle;

    std::printf(s_fail ? "FAILED\n" : "ok\n");
    return s_fail ? 1 : 0;
}
