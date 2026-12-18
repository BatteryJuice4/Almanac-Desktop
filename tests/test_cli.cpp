// test_cli.cpp — `almanac`, the command-line tool (src/cli.cpp), run as a person or script would:
// adding, listing, showing and finding records, import and export, sync, backups and restoring,
// voice memo text, and wrong use. Its settings go to a folder of its own (XDG_CONFIG_HOME etc.).
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <cstdio>

static int s_fail;
#define CHECK(c)                                                                                  \
    do {                                                                                          \
        if (!(c)) {                                                                               \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c);            \
            s_fail++;                                                                             \
        }                                                                                         \
    } while (0)

using L = QStringList;
static QString s_tool, s_dir;

struct Run {
    int code;
    QString out, err;
};

static Run run(const QStringList &args, const QByteArray &input = {}, const QStringList &env = {})
{
    QProcess p;
    QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
    e.insert("HOME", s_dir + "/home");
    e.insert("XDG_CONFIG_HOME", s_dir + "/home/config");
    e.insert("XDG_DATA_HOME", s_dir + "/home/data");
    e.insert("XDG_DOCUMENTS_DIR", s_dir + "/home/Documents");
    e.insert("QT_QPA_PLATFORM", "offscreen");
    e.remove("ALMANAC_CARD");
    for (const QString &kv : env) {
        e.insert(kv.section('=', 0, 0), kv.section('=', 1));
    }
    p.setProcessEnvironment(e);
    p.start(s_tool, args);
    p.write(input);
    p.closeWriteChannel();
    p.waitForFinished(120000);
    // (Windows ends lines with CR LF on standard output)
    Run r{p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1,
          QString::fromUtf8(p.readAllStandardOutput()).replace("\r\n", "\n"),
          QString::fromUtf8(p.readAllStandardError()).replace("\r\n", "\n")};
    if (qEnvironmentVariableIsSet("TEST_CLI_VERBOSE")) {
        std::fprintf(stderr, "$ almanac %s -> %d\n%s%s", qPrintable(args.join(' ')), r.code, qPrintable(r.out),
                     qPrintable(r.err));
    }
    return r;
}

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

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    if (argc < 3) {
        std::fprintf(stderr, "usage: test_cli ALMANAC DIR\n");
        return 2;
    }
    s_tool = argv[1];
    s_dir = argv[2];
    QDir(s_dir).removeRecursively();
    const QString card = s_dir + "/card", pc = s_dir + "/pc";
    QDir().mkpath(card + "/PDA");
    QDir().mkpath(pc + "/PDA");
    const QStringList c = {"--card", card};

    // Wrong use: status 2 and a hint; no card given and none remembered.
    Run r = run(L{"frobnicate"} + c);
    CHECK(r.code == 2 && r.err.contains("no command called frobnicate"));
    r = run(L{"list"});
    CHECK(r.code == 2 && r.err.contains("which card"));
    r = run(L{"list", "widgets"} + c);
    CHECK(r.code == 2);
    r = run(L{"--help"});
    CHECK(r.code == 0 && r.out.contains("almanac [--card DIR] COMMAND"));
    r = run(L{"info", "--card", s_dir + "/nowhere"});
    CHECK(r.code == 1 && r.err.contains("no PDA folder"));

    // Adding: a memo from the line and one from standard input; a to-do with a date.
    r = run(L{"add", "memo", "Groceries", "and", "milk"} + c);
    CHECK(r.code == 0 && r.out.trimmed().endsWith(".md"));
    const QString memo1 = r.out.trimmed();
    CHECK(get(card + "/PDA/memos/" + memo1) == "Groceries and milk\n");
    r = run(L{"add", "memo"} + c, "Packing list\n- tent\n- stove\n");
    CHECK(r.code == 0);
    r = run(L{"add", "todo", "Call", "the", "plumber", "--due", "2026-12-24", "--priority", "2"} + c);
    CHECK(r.code == 0 && !r.out.trimmed().isEmpty());
    const QString todoId = r.out.trimmed();
    CHECK(get(card + "/PDA/todo.json").contains("Call the plumber"));
    r = run(L{"add", "todo", "x", "--priority", "9"} + c);
    CHECK(r.code == 2);
    r = run(L{"add", "todo", "x", "--due", "tomorrow"} + c);
    CHECK(r.code == 2);

    // Import: contacts and an event.
    put(s_dir + "/in/people.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nFN:Ada Lovelace\r\nN:Lovelace;Ada;;;\r\n"
                                  "TEL:+44 20 1234\r\nEND:VCARD\r\nBEGIN:VCARD\r\nVERSION:3.0\r\nFN:Secret Agent\r\n"
                                  "N:Agent;Secret;;;\r\nCLASS:PRIVATE\r\nEND:VCARD\r\n");
    put(s_dir + "/in/party.ics", "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nBEGIN:VEVENT\r\nUID:party-1\r\n"
                                 "DTSTART:20261231T200000\r\nDTEND:20261231T235900\r\nSUMMARY:New Year party\r\n"
                                 "END:VEVENT\r\nEND:VCALENDAR\r\n");
    r = run(L{"import", s_dir + "/in/people.vcf", s_dir + "/in/party.ics"} + c);
    CHECK(r.code == 0 && r.out.contains("people.vcf: 2 added") && r.out.contains("party.ics: 1 added"));

    // Listing: private ones left out unless asked for; JSON with the records' text.
    r = run(L{"list", "contacts"} + c);
    CHECK(r.code == 0 && r.out.contains("Lovelace") && !r.out.contains("Agent") && r.err.contains("1 private record"));
    r = run(L{"list", "contacts", "--private"} + c);
    CHECK(r.out.contains("Agent"));
    r = run(L{"list", "todos", "--json"} + c);
    QJsonArray todos = QJsonDocument::fromJson(r.out.toUtf8()).array();
    CHECK(todos.size() == 1 && todos[0].toObject()["id"].toString() == todoId &&
          todos[0].toObject()["text"].toString().contains("\"priority\": 2"));
    r = run(L{"list", "memos"} + c);
    CHECK(r.out.count('\n') == 2 && r.out.contains(memo1 + "\tGroceries and milk"));
    r = run(L{"show", "todo", todoId} + c);
    CHECK(r.code == 0 && r.out.contains("Call the plumber"));
    r = run(L{"show", "todo", "nope"} + c);
    CHECK(r.code == 1);
    r = run(L{"list", "events"} + c);
    CHECK(r.out.contains("New Year party"));

    // Finding across kinds.
    r = run(L{"search", "PARTY"} + c);
    CHECK(r.code == 0 && r.out.startsWith("event\t") && r.out.count('\n') == 1);
    r = run(L{"search", "stove"} + c);
    CHECK(r.out.startsWith("memo\t"));

    r = run(L{"info", "--json"} + c);
    QJsonObject info = QJsonDocument::fromJson(r.out.toUtf8()).object();
    CHECK(info["records"].toObject()["Memos"].toInt() == 2 && info["records"].toObject()["Address"].toInt() == 2);
    put(card + "/PDA/.device.json", "{\"format\": 1, \"time\": 1797588000, \"name\": \"Pocket\", \"os\": \"v1.0\", "
                                    "\"battery\": {\"percent\": 66, \"hours_left\": 140}}");
    r = run(L{"info"} + c);
    CHECK(r.out.contains("Pocket, Almanac OS v1.0") && r.out.contains("66%, about 6 days left"));

    // Export, then sync with a folder on this computer: the card's records go over; a memo made
    // there comes back.
    r = run(L{"export", s_dir + "/out", "--no-private"} + c);
    CHECK(r.code == 0 && get(s_dir + "/out/Almanac Contacts.vcf").contains("Lovelace") &&
          !get(s_dir + "/out/Almanac Contacts.vcf").contains("Agent"));
    r = run(L{"sync", pc, "--dry-run"} + c);
    CHECK(r.code == 0 && r.out.contains("Would copy 0 to the card and 6 to this computer"));
    CHECK(!QFileInfo::exists(pc + "/PDA/memos/" + memo1));
    r = run(L{"sync", pc} + c);
    CHECK(r.code == 0 && r.out.contains("Copied 0 to the card and 6 to this computer"));
    CHECK(get(pc + "/PDA/memos/" + memo1) == "Groceries and milk\n");
    put(pc + "/PDA/memos/0100.md", "Written on the PC\n");
    r = run(L{"sync", pc} + c);
    CHECK(r.code == 0 && r.out.contains("Copied 1 to the card"));
    CHECK(run(L{"search", "Written on the PC"} + c).out.startsWith("memo\t"));
    r = run(L{"sync", card} + c);
    CHECK(r.code == 2);

    // Backups: made, listed, restored (the card backed up first).
    r = run(L{"backup", "--to", s_dir + "/backups"} + c);
    CHECK(r.code == 0 && QFileInfo(r.out.trimmed() + "/PDA/todo.json").exists());
    const QString backup = r.out.trimmed();
    r = run(L{"backups", "--in", s_dir + "/backups", "--json"});
    CHECK(QJsonDocument::fromJson(r.out.toUtf8()).array().size() == 1);
    QFile::remove(card + "/PDA/memos/" + memo1);
    r = run(L{"restore", backup, "--to", s_dir + "/backups"} + c);
    CHECK(r.code == 0 && r.err.contains("The card as it was:"));
    CHECK(get(card + "/PDA/memos/" + memo1) == "Groceries and milk\n");
    CHECK(QJsonDocument::fromJson(run(L{"backups", "--in", s_dir + "/backups", "--json"}).out.toUtf8()).array().size() == 2);
    r = run(L{"restore", s_dir + "/in"} + c);
    CHECK(r.code == 1);

    // Voice memos: the list and a recording's text.
    put(card + "/PDA/voice/Standup.wav", "RIFF");
    put(card + "/PDA/voice/Standup.txt", "Ship the release on Friday.\n");
    put(card + "/PDA/voice/Later.wav", "RIFF");
    r = run(L{"voice"} + c);
    CHECK(r.out == "Later\t-\nStandup\ttext\n");
    r = run(L{"text", "Standup"} + c);
    CHECK(r.code == 0 && r.out == "Ship the release on Friday.\n");
    CHECK(run(L{"text", "Later"} + c).code == 1);
    r = run(L{"transcribe", "--model", s_dir + "/in/party.ics"} + c);
    CHECK(r.code == 1);

    // Apps: none, then an unknown one cannot be uninstalled.
    r = run(L{"apps"} + c);
    CHECK(r.code == 0 && r.out.isEmpty());
    CHECK(run(L{"uninstall", "nothing"} + c).code == 1);

    // The card from the environment.
    r = run(L{"list", "memos"}, {}, {"ALMANAC_CARD=" + card});
    CHECK(r.code == 0 && r.out.contains("Groceries"));

    std::fprintf(stderr, s_fail ? "test_cli: %d failure(s)\n" : "test_cli: ok\n", s_fail);
    return s_fail ? 1 : 0;
}
