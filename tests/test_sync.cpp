// test_sync.cpp — two-way sync between a PC folder and a card folder (src/sync.h).
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <cstdio>

#include "card.h"
#include "sync.h"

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

static QString s_pc, s_card, s_base;

static void put(const QString &root, const QString &rel, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(root + "/PDA/" + rel).absolutePath());
    QFile f(root + "/PDA/" + rel);
    CHECK(f.open(QIODevice::WriteOnly));
    f.write(text);
}

static QByteArray get(const QString &root, const QString &rel)
{
    QFile f(root + "/PDA/" + rel);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

static void edit(const QString &root, const QString &rel, const QByteArray &from, const QByteArray &to)
{
    QByteArray t = get(root, rel);
    CHECK(t.contains(from));
    put(root, rel, t.replace(from, to));
}

static int memos(const QString &root)
{
    return QDir(root + "/PDA/memos").entryList({"*.md"}, QDir::Files).size();
}

static SyncResult sync(bool merge = false)
{
    SyncResult r = Sync(s_pc, s_card, s_base).run(merge);
    for (const QString &e : r.errors) {
        std::fprintf(stderr, "sync error: %s\n", qPrintable(e));
    }
    CHECK(r.ok());
    if (getenv("SYNC_LOG")) {
        for (const QString &l : r.log) {
            std::fprintf(stderr, "  log: %s\n", qPrintable(l));
        }
    }
    return r;
}

static const QByteArray kAda = "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:ada-1\r\nN:Okafor;Ada;;;\r\n"
                               "FN:Ada Okafor\r\nTEL;TYPE=WORK:+1 555 0100\r\nEND:VCARD\r\n";
static const QByteArray kLars = "BEGIN:VCARD\nVERSION:3.0\nUID:lars-1\nN:Berg;Lars;;;\nFN:Lars "
                                "Berg\nTEL;TYPE=HOME:555-2000\nX-CUSTOM:kept\nEND:VCARD\n";
static const QByteArray kSeries =
    "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\n"
    "BEGIN:VEVENT\r\nUID:series-1\r\nDTSTART:20261102T090000\r\nDTEND:20261102T093000\r\n"
    "RRULE:FREQ=WEEKLY\r\nSUMMARY:Standup\r\nEND:VEVENT\r\n"
    "BEGIN:VEVENT\r\nUID:series-1\r\nRECURRENCE-ID:20261109T090000\r\n"
    "DTSTART:20261109T100000\r\nDTEND:20261109T103000\r\nSUMMARY:Standup (moved)\r\n"
    "END:VEVENT\r\nEND:VCALENDAR\r\n";
static const QByteArray kTodo = "[\n  {\"id\": \"todo-1\", \"text\": \"Order samples\", "
                                "\"done\": false, \"priority\": 2}\n]\n";

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QString dir = argc > 1 ? argv[1] : QDir::tempPath() + "/almanac-test-sync";
    QDir(dir).removeRecursively();
    s_pc = dir + "/pc";
    s_card = dir + "/card";
    s_base = dir + "/pc/.almanac-sync.tsv";
    QDir().mkpath(s_pc + "/PDA");
    QDir().mkpath(s_card + "/PDA");
    QString why;
    CHECK(Card::instance().open(s_pc, dir + "/state", false, &why));

    // ---- First sync: a merge. Different copies of a memo with the same name: both kept.
    put(s_card, "contacts.vcf", kAda);
    put(s_card, "memos/0001.md", "Card memo\nfrom the device\n");
    put(s_card, "todo.json", kTodo);
    put(s_card, "datebook.ics", kSeries);
    put(s_pc, "contacts.vcf", kLars);
    put(s_pc, "memos/0001.md", "PC memo\n");
    put(s_pc, "memos/0002.md", "Second\n");
    CHECK(Sync(s_pc, s_card, s_base).firstSync());
    SyncResult r = sync(true);
    CHECK_EQ(r.conflicts, 1); /* 0001.md */
    CHECK_EQ(r.toPc, 3);      /* Ada, the series, the to-do */
    CHECK_EQ(r.toCard, 2);    /* Lars, 0002.md */
    for (const QString &side : {s_pc, s_card}) {
        QByteArray v = get(side, "contacts.vcf");
        CHECK(v.contains("UID:ada-1") && v.contains("UID:lars-1") && v.contains("X-CUSTOM:kept"));
        CHECK_EQ(memos(side), 3);
        CHECK(get(side, "memos/0001.md") == "Card memo\nfrom the device\n"); /* the card's keeps the name */
        CHECK(get(side, "memos/0001-pc.md") == "PC memo\n");
        CHECK(get(side, "todo.json").contains("todo-1"));
        CHECK_EQ(get(side, "datebook.ics").count("UID:series-1"), 2); /* with its moved date */
    }
    CHECK(!Sync(s_pc, s_card, s_base).firstSync());

    // ---- Nothing changed: nothing to do (IDs and checksums are stable).
    CHECK_EQ(sync().changes(), 0);

    // ---- A change on the card goes to the PC; a deletion on the PC goes to the card.
    edit(s_card, "contacts.vcf", "+1 555 0100", "+1 555 0199");
    put(s_pc, "contacts.vcf", get(s_pc, "contacts.vcf").replace(kLars, ""));
    CHECK(!get(s_pc, "contacts.vcf").contains("lars-1"));
    r = sync();
    CHECK_EQ(r.toPc, 1);
    CHECK_EQ(r.deletedCard, 1);
    CHECK(get(s_pc, "contacts.vcf").contains("+1 555 0199"));
    CHECK(!get(s_card, "contacts.vcf").contains("lars-1"));
    CHECK_EQ(sync().changes(), 0);

    // ---- Changed on both sides: both kept; the PC's copy gets a new ID on both sides.
    edit(s_card, "todo.json", "Order samples", "Order samples today");
    edit(s_pc, "todo.json", "Order samples", "Order 10 samples");
    r = sync();
    CHECK_EQ(r.conflicts, 1);
    for (const QString &side : {s_pc, s_card}) {
        QByteArray t = get(side, "todo.json");
        CHECK(t.contains("Order samples today") && t.contains("Order 10 samples"));
        CHECK_EQ(t.count("\"id\""), 2);
    }
    CHECK(get(s_pc, "todo.json").indexOf("todo-1") >= 0);
    CHECK_EQ(sync().changes(), 0);

    // ---- Deleted on the card but changed on the PC: the changed memo comes back.
    QFile::remove(s_card + "/PDA/memos/0002.md");
    put(s_pc, "memos/0002.md", "Second, edited\n");
    r = sync();
    CHECK_EQ(r.toCard, 1);
    CHECK(get(s_card, "memos/0002.md") == "Second, edited\n");
    // ...and deleted on the card, unchanged on the PC: deleted on the PC too.
    QFile::remove(s_card + "/PDA/memos/0002.md");
    r = sync();
    CHECK_EQ(r.deletedPc, 1);
    CHECK(!QFile::exists(s_pc + "/PDA/memos/0002.md"));

    // ---- A series edited on the PC (here: its moved date) replaces the card's copy whole.
    edit(s_pc, "datebook.ics", "Standup (moved)", "Standup (moved again)");
    r = sync();
    CHECK_EQ(r.toCard, 1);
    QByteArray ics = get(s_card, "datebook.ics");
    CHECK(ics.contains("Standup (moved again)") && ics.count("UID:series-1") == 2);
    CHECK_EQ(sync().changes(), 0);

    // ---- A new contact on the PC without a UID: it is given one, and both sides agree.
    put(s_pc, "contacts.vcf",
        get(s_pc, "contacts.vcf") + "BEGIN:VCARD\nVERSION:3.0\nN:Nguyen;Bao;;;\nFN:Bao Nguyen\nEND:VCARD\n");
    r = sync();
    CHECK_EQ(r.toCard, 1);
    CHECK(get(s_card, "contacts.vcf").contains("Bao Nguyen"));
    CHECK_EQ(sync().changes(), 0);

    // ---- Another card (none of the records the last sync left): flagged as unfamiliar.
    for (int i = 0; i < 4; i++) {
        put(s_pc, "memos/x" + QString::number(i) + ".md", "x\n");
    }
    sync();
    QString other = dir + "/other";
    put(other, "memos/0001.md", "Someone else's\n");
    QStringList odd = Sync(s_pc, other, s_base).unfamiliarKinds();
    CHECK(odd.contains("Memos"));
    CHECK(Sync(s_pc, s_card, s_base).unfamiliarKinds().isEmpty());

    // ---- Mail and texts: new ones copied, a text read on the device changes on the PC, a
    // message deleted on the device goes from the PC, the device's caches stay.
    const QByteArray eml = "From: Ann <ann@x.org>\r\nSubject: Hedge day\r\n\r\nBring gloves.\r\n";
    put(s_card, "mail/home/Inbox/41.eml", eml);
    put(s_card, "mail/home/Inbox/state.json", "{\"uidvalidity\":7,\"unseen\":[41]}");
    put(s_card, "mail/home/Inbox/.cache", "x");
    put(s_card, "sms/messages.jsonl",
        "{\"num\":\"+44770\",\"time\":200,\"unread\":true,\"text\":\"On my way\"}\n"
        "{\"num\":\"+44770\",\"time\":100,\"out\":true,\"text\":\"Where?\"}\n");
    put(s_pc, "sms/messages.jsonl", "{\"num\":\"+44111\",\"time\":150,\"text\":\"From the PC copy\"}\n");
    r = sync();
    CHECK_EQ(r.toPc, 4); /* the message, state.json, two texts */
    CHECK_EQ(r.toCard, 1);
    CHECK(get(s_pc, "mail/home/Inbox/41.eml") == eml);
    CHECK(get(s_pc, "mail/home/Inbox/.cache").isEmpty());
    CHECK(r.log.join("\n").contains("Hedge day"));
    for (const QString &side : {s_pc, s_card}) {
        const QList<QByteArray> lines = get(side, "sms/messages.jsonl").split('\n');
        CHECK_EQ(lines.size(), 4); /* three and the last line's end */
        CHECK(lines[0].contains("Where?") && lines[1].contains("From the PC") && lines[2].contains("On my way"));
    }
    CHECK_EQ(sync().changes(), 0);
    edit(s_card, "sms/messages.jsonl", "\"unread\":true,", "              ");
    QFile::remove(s_card + "/PDA/mail/home/Inbox/41.eml");
    r = sync();
    CHECK_EQ(r.toPc, 1);
    CHECK_EQ(r.deletedPc, 1);
    CHECK(!get(s_pc, "sms/messages.jsonl").contains("unread"));
    CHECK(!QFile::exists(s_pc + "/PDA/mail/home/Inbox/41.eml"));
    CHECK_EQ(sync().changes(), 0);

    // ---- Card apps' files: the manifest's "sync" names them; others and hidden ones stay;
    // a change goes across, a file changed on both sides is kept twice, a deletion follows.
    put(s_card, "apps/journal.pda/manifest.json",
        "{\"name\": \"Journal\", \"sync\": [\"*.md\", \"notes/*.txt\", \"../x\"]}");
    put(s_card, "apps/other.pda/manifest.json", "{\"name\": \"Other\"}");
    put(s_card, "appdata/journal/2026-12-16.md", "# Wednesday\n");
    put(s_card, "appdata/journal/notes/ideas.txt", "boats\n");
    put(s_card, "appdata/journal/cache.bin", "x");
    put(s_card, "appdata/journal/.state.md", "x");
    put(s_card, "appdata/other/data.md", "x");
    put(s_pc, "appdata/journal/2026-12-15.md", "# Tuesday\n");
    r = sync();
    CHECK_EQ(r.toPc, 2);
    CHECK_EQ(r.toCard, 1);
    CHECK(get(s_pc, "appdata/journal/notes/ideas.txt") == "boats\n");
    CHECK(get(s_card, "appdata/journal/2026-12-15.md") == "# Tuesday\n");
    CHECK(!QFile::exists(s_pc + "/PDA/appdata/journal/cache.bin"));
    CHECK(!QFile::exists(s_pc + "/PDA/appdata/journal/.state.md"));
    CHECK(!QFile::exists(s_pc + "/PDA/appdata/other/data.md"));
    CHECK(r.log.join("\n").contains("Journal: notes/ideas.txt"));
    CHECK_EQ(sync().changes(), 0);
    put(s_pc, "appdata/journal/2026-12-16.md", "# Wednesday, on the PC\n");
    put(s_card, "appdata/journal/2026-12-16.md", "# Wednesday, on the device\n");
    QFile::remove(s_pc + "/PDA/appdata/journal/notes/ideas.txt");
    r = sync();
    CHECK_EQ(r.conflicts, 1);
    CHECK_EQ(r.deletedCard, 1);
    for (const QString &side : {s_pc, s_card}) {
        CHECK(get(side, "appdata/journal/2026-12-16.md") == "# Wednesday, on the device\n");
        CHECK(get(side, "appdata/journal/2026-12-16-pc.md") == "# Wednesday, on the PC\n");
    }
    CHECK(!QFile::exists(s_card + "/PDA/appdata/journal/notes/ideas.txt"));
    CHECK_EQ(sync().changes(), 0);

    std::fprintf(stderr, s_fail ? "test_sync: %d failure(s)\n" : "test_sync: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
