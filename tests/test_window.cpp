// test_window.cpp — the window with a card open: events that repeat and remind, undo and
// redo, search in everything, what a sync says it will do, and the looks.
// DESKTOP_SHOT_DIR=DIR saves pictures of some of it.
#include <QCalendarWidget>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QStatusBar>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeEdit>
#include <QTimer>
#include <QTreeWidget>
#include <functional>

#include "finder.h"
#include "history.h"
#include "mainwindow.h"
#include "repeatedit.h"
#include "sync.h"
#include "theme.h"

static void put(const QString &path, const QByteArray &text)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(text);
}

static QByteArray get(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

static QByteArray calendar(const QList<QByteArray> &events)
{
    QByteArray t = "BEGIN:VCALENDAR\r\nVERSION:2.0\r\n";
    for (QByteArray e : events) {
        t += "BEGIN:VEVENT\r\n" + e.replace("\n", "\r\n") + "\r\nEND:VEVENT\r\n";
    }
    return t + "END:VCALENDAR\r\n";
}

// Does `f` with the dialog that opens next.
static void then(std::function<void(QDialog *)> f, int tries = 100)
{
    QTimer::singleShot(20, [f, tries] {
        if (auto *d = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
            f(d);
        } else if (tries) {
            then(f, tries - 1);
        }
    });
}

static void press(QDialog *d, const QString &text)
{
    for (auto *b : d->findChildren<QPushButton *>()) {
        if (QString(b->text()).remove('&') == text) {
            b->click();
            return;
        }
    }
    QFAIL(qPrintable("no button " + text));
}

class TestWindow : public QObject
{
    Q_OBJECT

    QTemporaryDir tmp_;
    QString card_;

    template <typename T> static T *child(QWidget &w, const char *name)
    {
        return w.findChild<T *>(name);
    }
    QAction *action(MainWindow &w, const QString &start)
    {
        for (QAction *a : w.findChildren<QAction *>()) {
            if (QString(a->text()).remove('&').startsWith(start)) {
                return a;
            }
        }
        return nullptr;
    }
    static void shot(QWidget &w, const QString &name)
    {
        const QString dir = qEnvironmentVariable("DESKTOP_SHOT_DIR");
        if (!dir.isEmpty()) {
            QTest::qWait(50);
            w.grab().save(dir + "/" + name + ".png");
        }
    }
    QByteArray ics() const
    {
        return get(card_ + "/PDA/datebook.ics");
    }
    // Opens the window on the card, on a day.
    void openDay(MainWindow &w, const QDate &d)
    {
        w.resize(980, 680);
        w.show();
        QVERIFY(w.openCard(card_, false));
        child<QCalendarWidget>(w, "calendar")->setSelectedDate(d);
    }

  private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName("Almanac");
        QCoreApplication::setApplicationName("Almanac Desktop Test");
        QStandardPaths::setTestModeEnabled(true);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, tmp_.path());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        Theme::apply(Theme::Dark);
    }

    void init()
    {
        QSettings().clear();
        card_ = tmp_.path() + "/card";
        QDir(card_).removeRecursively();
        put(card_ + "/PDA/datebook.ics",
            calendar({"UID:choir\nDTSTART:20261201T183000\nDTEND:20261201T200000\nSUMMARY:Choir\n"
                      "DESCRIPTION:Bring the caf\xc3\xa9 music\nRRULE:FREQ=WEEKLY;INTERVAL=2;BYDAY=TU,TH",
                      "UID:train\nDTSTART:20261212T220000\nDTEND:20261213T010000\nSUMMARY:Night train",
                      "UID:odd\nDTSTART:20261203T090000\nDTEND:20261203T100000\nSUMMARY:Board\n"
                      "RRULE:FREQ=YEARLY;BYWEEKNO=49;BYDAY=TH"}));
        put(card_ + "/PDA/contacts.vcf",
            "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:c1\r\nN:Lind;Eva;;;\r\nFN:Eva Lind\r\nORG:Caf\xc3\xa9 Orkney\r\nEND:VCARD\r\n");
        put(card_ + "/PDA/todo.json", "[{\"id\":\"t1\",\"text\":\"Buy cafe filters\",\"priority\":2}]");
        put(card_ + "/PDA/memos/0001.md", "Shopping\nmilk\n");
    }

    // What the editor makes is what the device's rules say.
    void repeats()
    {
        RepeatEdit r;
        dbk_event_t e{};
        e.day = toDays(QDate(2026, 12, 8)); // a Tuesday, the second
        e.until = DBK_FOREVER;
        e.interval = 1;
        r.set(e);
        QVERIFY(!r.repeats());
        dbk_event_t w = e;
        QVERIFY(!r.apply(&w)); // untouched
        auto *freq = r.findChild<QComboBox *>("repeat-freq");
        auto *every = r.findChild<QSpinBox *>("repeat-every");
        const auto pick = [freq](int f) { freq->setCurrentIndex(freq->findData(f)); };
        pick(DBK_WEEKLY);
        every->setValue(3);
        QVERIFY(r.apply(&w));
        QCOMPARE(int(w.freq), int(DBK_WEEKLY));
        QCOMPARE(int(w.interval), 3);
        QCOMPARE(int(w.wdays), 1 << 2); // its own day
        // another day: the event starts on the first of them
        r.findChild<QCheckBox *>("repeat-day2")->setChecked(false);
        r.findChild<QCheckBox *>("repeat-day5")->setChecked(true);
        w = e;
        QVERIFY(r.apply(&w));
        QCOMPARE(int(w.wdays), 1 << 5);
        QCOMPARE(fromDays(w.day), QDate(2026, 12, 11));
        // the second Tuesday, until a date
        r.set(e);
        pick(DBK_MONTHLY);
        auto *monthly = r.findChild<QComboBox *>("repeat-monthly");
        QCOMPARE(monthly->count(), 2);
        monthly->setCurrentIndex(1);
        r.findChild<QCheckBox *>("repeat-ends")->setChecked(true);
        r.findChild<QDateEdit *>("repeat-until")->setDate(QDate(2027, 2, 1));
        w = e;
        QVERIFY(r.apply(&w));
        QCOMPARE(int(w.mweek), 2);
        QCOMPARE(fromDays(dbk_next_start(&w, e.day + 1)), QDate(2027, 1, 12));
        QCOMPARE(dbk_next_start(&w, toDays(QDate(2027, 1, 13))), DBK_NO_DAY);
        // the date moves: the last Tuesday is offered, and the rule follows
        r.setDate(QDate(2026, 12, 29));
        QCOMPARE(monthly->count(), 3);
        // not repeating after all
        pick(DBK_NONE);
        w = e;
        w.freq = DBK_MONTHLY;
        QVERIFY(r.apply(&w));
        QCOMPARE(int(w.freq), int(DBK_NONE));
        QCOMPARE(w.until, DBK_FOREVER);

        AlarmEdit a;
        for (int m : {int(DBK_NO_ALARM), 0, 5, 90, 120, 2880, 20160}) {
            a.set(m);
            QCOMPARE(a.minutes(), m);
        }
    }

    void editsRepeatsAndAlarms()
    {
        MainWindow w;
        openDay(w, QDate(2026, 12, 15));
        auto *day = child<QListWidget>(w, "day");
        QCOMPARE(day->count(), 1);
        QCOMPARE(child<QDateEdit>(w, "event-date")->date(), QDate(2026, 12, 1)); // its first
        QVERIFY(child<QCheckBox>(w, "repeat-day2")->isChecked() && child<QCheckBox>(w, "repeat-day4")->isChecked());
        QCOMPARE(child<QSpinBox>(w, "repeat-every")->value(), 2);
        shot(w, "repeat");
        // every week, with a reminder two hours before
        child<QSpinBox>(w, "repeat-every")->setValue(1);
        child<QCheckBox>(w, "alarm-on")->setChecked(true);
        child<QSpinBox>(w, "alarm-n")->setValue(2);
        child<QComboBox>(w, "alarm-unit")->setCurrentIndex(1);
        child<QPushButton>(w, "event-save")->click();
        QByteArray t = ics();
        QVERIFY2(t.contains("RRULE:FREQ=WEEKLY;BYDAY=TU,TH\r\n"), t.constData());
        QVERIFY2(t.contains("TRIGGER:-PT2H") || t.contains("TRIGGER:-PT120M"), t.constData());
        QVERIFY(t.contains("RRULE:FREQ=YEARLY;BYWEEKNO=49;BYDAY=TH\r\n")); // the others as they were
        child<QCalendarWidget>(w, "calendar")->setSelectedDate(QDate(2026, 12, 8));
        QCOMPARE(day->count(), 1);

        // a rule the device only shows stays, also when something else is changed
        child<QCalendarWidget>(w, "calendar")->setSelectedDate(QDate(2026, 12, 3));
        day->setCurrentRow(0);
        QVERIFY(child<QLineEdit>(w, "event-summary")->text() == "Board");
        QVERIFY(child<QComboBox>(w, "repeat-freq")->currentText().startsWith("As it is"));
        child<QCheckBox>(w, "alarm-on")->setChecked(true);
        child<QPushButton>(w, "event-save")->click();
        QVERIFY2(ics().contains("RRULE:FREQ=YEARLY;BYWEEKNO=49;BYDAY=TH\r\n"), ics().constData());
        QCOMPARE(ics().count("BEGIN:VALARM"), 2);
    }

    void pastMidnight()
    {
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        auto *start = child<QTimeEdit>(w, "event-start"), *end = child<QTimeEdit>(w, "event-end");
        QCOMPARE(end->time(), QTime(1, 0));
        child<QLineEdit>(w, "event-summary")->setText("Night train home"); // (setText is not an edit)
        child<QCheckBox>(w, "alarm-on")->setChecked(true);
        child<QPushButton>(w, "event-save")->click();
        QVERIFY2(ics().contains("SUMMARY:Night train home\r\n"), ics().constData());
        QVERIFY2(ics().contains("DTEND:20261213T010000\r\n"), ics().constData()); // still the next day
        // earlier: as long as before
        start->setTime(QTime(20, 30));
        QCOMPARE(end->time(), QTime(23, 30));
        child<QPushButton>(w, "event-save")->click();
        QVERIFY2(ics().contains("DTEND:20261212T233000\r\n"), ics().constData());
    }

    void oneDateOfASeries()
    {
        MainWindow w;
        openDay(w, QDate(2026, 12, 17));
        auto *day = child<QListWidget>(w, "day");
        child<QPushButton>(w, "event-separate")->click();
        QCOMPARE(day->count(), 1); // once, not twice
        QCOMPARE(child<QDateEdit>(w, "event-date")->date(), QDate(2026, 12, 17));
        QCOMPARE(child<QComboBox>(w, "repeat-freq")->currentData().toInt(), int(DBK_NONE));
        QVERIFY(child<QPushButton>(w, "event-separate")->isHidden());
        QVERIFY2(ics().contains("EXDATE"), ics().constData());
        QCOMPARE(ics().count("SUMMARY:Choir\r\n"), 2);
        // deleting one date leaves the others
        child<QCalendarWidget>(w, "calendar")->setSelectedDate(QDate(2026, 12, 15));
        then([](QDialog *d) { press(d, "This Date"); });
        child<QPushButton>(w, "event-delete")->click();
        QCOMPARE(day->count(), 0);
        child<QCalendarWidget>(w, "calendar")->setSelectedDate(QDate(2026, 12, 29));
        QCOMPARE(day->count(), 1);
    }

    // One date of a series, moved by another program: edited and deleted on its own.
    void movedDate()
    {
        put(card_ + "/PDA/datebook.ics",
            calendar({"UID:club\nDTSTART:20261201T180000\nDTEND:20261201T190000\nSUMMARY:Club\nRRULE:FREQ=WEEKLY",
                      "UID:club\nRECURRENCE-ID:20261208T180000\nDTSTART:20261209T180000\nDTEND:20261209T190000\n"
                      "SUMMARY:Club moved"}));
        MainWindow w;
        openDay(w, QDate(2026, 12, 9));
        auto *day = child<QListWidget>(w, "day");
        QCOMPARE(day->count(), 1);
        QVERIFY(child<QPushButton>(w, "event-separate")->isHidden());
        QVERIFY(!child<QComboBox>(w, "repeat-freq")->isEnabled());
        then([](QDialog *d) { press(d, "Yes"); });
        child<QPushButton>(w, "event-delete")->click();
        QVERIFY(w.openCard(card_, false)); // read again
        for (const auto &[d, n] : {std::pair{8, 0}, {9, 0}, {15, 1}}) {
            child<QCalendarWidget>(w, "calendar")->setSelectedDate(QDate(2026, 12, d));
            QCOMPARE(day->count(), n);
        }
    }

    void undoAndRedo()
    {
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        const QByteArray was = ics();
        QAction *undo = action(w, "Undo"), *redo = action(w, "Redo");
        QVERIFY(undo && redo && !undo->isEnabled() && !redo->isEnabled());
        then([](QDialog *d) { press(d, "Yes"); });
        child<QPushButton>(w, "event-delete")->click();
        const QByteArray without = ics();
        QVERIFY(!without.contains("Night train"));
        QVERIFY(undo->isEnabled() && undo->text().contains("Night train"));
        // from another tab: back to the one it belongs to
        auto *tabs = w.findChild<QTabWidget *>();
        tabs->setCurrentIndex(3);
        undo->trigger();
        QCOMPARE(ics(), was);
        QCOMPARE(tabs->currentIndex(), 0);
        QCOMPARE(child<QListWidget>(w, "day")->count(), 1);
        redo->trigger();
        QCOMPARE(ics(), without);
        undo->trigger();
        // what is being typed counts as a change
        QVERIFY(!undo->isEnabled());
        child<QCheckBox>(w, "alarm-on")->setChecked(true);
        QVERIFY(undo->isEnabled() && !redo->isEnabled());
        undo->trigger();
        QCOMPARE(ics(), was);
        QVERIFY(!child<QCheckBox>(w, "alarm-on")->isChecked());
        // Ctrl+Z in a field with nothing of its own to undo
        redo->trigger();
        QVERIFY(ics() != was);
        auto *summary = child<QLineEdit>(w, "event-summary");
        w.activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(&w));
        summary->setFocus();
        QVERIFY(summary->hasFocus());
        QVERIFY(!summary->isUndoAvailable());
        QTest::keyClick(summary, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(ics(), was);
        // written by something else since: left alone, and said
        redo->trigger();
        put(card_ + "/PDA/datebook.ics", was + "\r\n");
        QString said;
        then([&said](QDialog *d) {
            said = qobject_cast<QMessageBox *>(d)->text();
            d->accept();
        });
        undo->trigger();
        QVERIFY2(said.contains("changed by something else"), qPrintable(said));
        QCOMPARE(ics(), was + "\r\n");
        QVERIFY(!undo->isEnabled());
    }

    void undoesMemosAndTodos()
    {
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        QAction *undo = action(w, "Undo"), *redo = action(w, "Redo");
        auto *tabs = w.findChild<QTabWidget *>();
        tabs->setCurrentIndex(2);
        const QByteArray was = get(card_ + "/PDA/todo.json");
        auto *table = w.findChild<QTableWidget *>();
        table->item(0, 0)->setCheckState(Qt::Checked);
        QVERIFY(get(card_ + "/PDA/todo.json") != was);
        undo->trigger();
        QCOMPARE(get(card_ + "/PDA/todo.json"), was);
        // a file that came, and goes, and comes
        {
            History::Change note("New Memo", {Card::Memos});
            put(card_ + "/PDA/memos/0002.md", "New\n");
        }
        undo->trigger();
        QVERIFY(!QFile::exists(card_ + "/PDA/memos/0002.md"));
        QCOMPARE(tabs->currentIndex(), 3);
        redo->trigger();
        QCOMPARE(get(card_ + "/PDA/memos/0002.md"), QByteArray("New\n"));
    }

    void findsEverything()
    {
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        w.findEverywhere("cafe"); // accents and case do not matter
        auto *found = child<QListWidget>(w, "found");
        QVERIFY(found->isVisible());
        QStringList rows;
        for (int i = 0; i < found->count(); i++) {
            rows << found->item(i)->text().simplified();
        }
        QCOMPARE(rows.size(), 6); // three headings, three records
        QVERIFY(rows[1].startsWith("Choir") && rows[1].contains("music"));
        QVERIFY(rows[3].contains("Eva") && rows[5].contains("filters"));
        w.findEverywhere("music choir"); // every word, anywhere in it
        QCOMPARE(found->count(), 2);
        w.findEverywhere("nothing like it");
        QCOMPARE(found->count(), 0);
        // Enter opens the first one: its next date
        w.findEverywhere("orkney");
        auto *field = child<QLineEdit>(w, "find-everywhere");
        QTest::keyClick(field, Qt::Key_Return);
        auto *tabs = w.findChild<QTabWidget *>();
        QVERIFY(tabs->isVisible() && field->text().isEmpty());
        QCOMPARE(tabs->currentIndex(), 1);
        w.findEverywhere("night");
        QTest::keyClick(field, Qt::Key_Return);
        QCOMPARE(tabs->currentIndex(), 0);
        QCOMPARE(child<QLineEdit>(w, "event-summary")->text(), QString("Night train"));
        // Escape goes back, and the tab still works
        w.findEverywhere("milk");
        QTest::keyClick(field, Qt::Key_Escape);
        QVERIFY(tabs->isVisible());
        QVERIFY(!child<QLineEdit>(w, "event-summary")->text().isEmpty());
    }

    // View ▸ Hide Private Records: out of every list and the search, never deleted or changed.
    void hidesPrivate()
    {
        put(card_ + "/PDA/datebook.ics",
            calendar({"UID:a\nDTSTART:20261212T090000\nDTEND:20261212T100000\nSUMMARY:Secret plan\nCLASS:PRIVATE",
                      "UID:b\nDTSTART:20261212T110000\nDTEND:20261212T120000\nSUMMARY:Open day",
                      "UID:c\nDTSTART:20261213T110000\nDTEND:20261213T120000\nSUMMARY:Secret lunch\nCLASS:PRIVATE"}));
        put(card_ + "/PDA/contacts.vcf",
            "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:c1\r\nN:Lind;Eva;;;\r\nFN:Eva Lind\r\nCLASS:PRIVATE\r\nEND:VCARD\r\n"
            "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:c2\r\nN:Moe;Tor;;;\r\nFN:Tor Moe\r\nEND:VCARD\r\n");
        put(card_ + "/PDA/todo.json", "[{\"id\":\"t1\",\"text\":\"Secret gift\",\"priority\":1,\"done\":true,\"private\":true},"
                                      "{\"id\":\"t2\",\"text\":\"Post letter\",\"priority\":2,\"done\":true}]");
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        auto *tabs = w.findChild<QTabWidget *>();
        auto *hide = child<QAction>(w, "hide-private");
        const auto lists = [&](int tab) { // what the tab's list shows
            tabs->setCurrentIndex(tab);
            QStringList out;
            if (auto *t = tabs->widget(tab)->findChild<QTableWidget *>()) {
                for (int r = 0; r < t->rowCount(); r++) {
                    if (!t->isRowHidden(r)) {
                        out << t->item(r, 3)->text();
                    }
                }
                return out.join('|');
            }
            for (auto *l : tabs->widget(tab)->findChildren<QListWidget *>()) {
                for (int r = 0; r < l->count(); r++) {
                    if (!l->item(r)->isHidden()) {
                        out << l->item(r)->text();
                    }
                }
            }
            return out.join('|');
        };
        QVERIFY(lists(0).contains("Secret plan"));
        const auto busy = [&](int day) {
            return child<QCalendarWidget>(w, "calendar")->dateTextFormat(QDate(2026, 12, day)).fontUnderline();
        };
        QVERIFY(busy(13));
        hide->trigger();
        QVERIFY(!lists(0).contains("Secret") && lists(0).contains("Open day"));
        QCOMPARE(child<QLineEdit>(w, "event-summary")->text(), QString("Open day"));
        QVERIFY(busy(12) && !busy(13));
        QVERIFY(w.statusBar()->currentMessage().contains("2 private"));
        QCOMPARE(lists(1).count("Eva"), 0);
        QVERIFY(lists(1).contains("Moe"));
        QCOMPARE(lists(2), QString("Post letter"));
        w.findEverywhere("secret");
        auto *found = child<QListWidget>(w, "found");
        QCOMPARE(found->count(), 0);
        hide->trigger(); // also while searching
        QVERIFY(found->count() > 0);
        hide->trigger();
        QCOMPARE(found->count(), 0);
        w.findEverywhere("");
        // deleting takes only what is shown, also with everything selected
        auto *table = tabs->widget(2)->findChild<QTableWidget *>();
        tabs->setCurrentIndex(2);
        table->selectAll();
        then([](QDialog *d) { qobject_cast<QMessageBox *>(d)->button(QMessageBox::Yes)->click(); });
        for (QPushButton *b : tabs->widget(2)->findChildren<QPushButton *>()) {
            if (b->text().remove('&').startsWith("Delete")) {
                b->click();
                break;
            }
        }
        const QByteArray left = get(card_ + "/PDA/todo.json");
        QVERIFY(left.contains("Secret gift") && !left.contains("Post letter"));
        hide->trigger();
        QCOMPARE(lists(2), QString("Secret gift"));
        QVERIFY(ics().contains("Secret plan"));
    }

    void syncSaysWhatItWillDo()
    {
        const QString other = tmp_.path() + "/other";
        QDir(other).removeRecursively();
        put(other + "/PDA/memos/0009.md", "Packing\nboots\n");
        const QByteArray was = ics();
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        QStringList tops;
        then([&](QDialog *d) { // the first time: only adds
            auto *tree = d->findChild<QTreeWidget *>();
            for (int i = 0; tree && i < tree->topLevelItemCount(); i++) {
                tops << tree->topLevelItem(i)->text(0);
            }
            press(d, "Cancel");
        });
        w.syncWithCard(other);
        QCOMPARE(tops, (QStringList{"Copy to the Almanac: 6", "Copy to the PC: 1"}));
        QVERIFY(!QFile::exists(other + "/PDA/datebook.ics")); // canceled: nothing happened
        QVERIFY(!QFile::exists(card_ + "/PDA/memos/0009.md"));
        QCOMPARE(ics(), was);
        then([&](QDialog *d) { press(d, "Merge"); });
        w.syncWithCard(other);
        QVERIFY(QFile::exists(other + "/PDA/datebook.ics") && QFile::exists(card_ + "/PDA/memos/0009.md"));
        // later: a deletion is named before it happens
        QFile::remove(other + "/PDA/memos/0009.md");
        tops.clear();
        QString line;
        then([&](QDialog *d) {
            auto *tree = d->findChild<QTreeWidget *>();
            if (tree && tree->topLevelItemCount()) {
                tops << tree->topLevelItem(0)->text(0);
                line = tree->topLevelItem(0)->child(0)->text(0);
            }
            shot(*d, "sync");
            d->findChild<QCheckBox *>()->setChecked(false);
            press(d, "Sync");
        });
        // (the result of the sync before is still on the screen)
        for (QWidget *t : QApplication::topLevelWidgets()) {
            if (auto *m = qobject_cast<QMessageBox *>(t)) {
                delete m;
            }
        }
        w.syncWithCard(other);
        QCOMPARE(tops, QStringList{"Delete on the PC (deleted on the Almanac): 1"});
        QCOMPARE(line, QString("Packing"));
        QVERIFY(!QFile::exists(card_ + "/PDA/memos/0009.md"));
        QCOMPARE(QSettings().value("sync/preview").toBool(), false);
    }

    // A plan and the sync after it say the same.
    void planMatchesSync()
    {
        const QString other = tmp_.path() + "/plan";
        QDir(other).removeRecursively();
        put(other + "/PDA/todo.json", "[{\"text\":\"No ID yet\",\"priority\":1}]");
        put(other + "/PDA/memos/0001.md", "Shopping\nbread\n");
        Card &c = Card::instance();
        QString why;
        QVERIFY(c.open(card_, tmp_.path() + "/state", false, &why));
        Sync s(card_, other, tmp_.path() + "/plan.tsv");
        QFile::remove(tmp_.path() + "/plan.tsv");
        const SyncResult p = s.plan(true);
        QVERIFY(!get(other + "/PDA/todo.json").contains("\"id\"")); // nothing written
        QVERIFY(!QFile::exists(tmp_.path() + "/plan.tsv"));
        const SyncResult r = s.run(true);
        QVERIFY(p.ok() && r.ok());
        QCOMPARE(p.log, r.log);
        QCOMPARE(p.steps.size(), r.steps.size());
        QCOMPARE(int(p.steps.size()), r.changes());
        QCOMPARE(r.conflicts, 1);
    }

    void looks()
    {
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        action(w, "Light")->trigger();
        QVERIFY(!Theme::isDark());
        QCOMPARE(QSettings().value("ui/theme").toString(), QString("light"));
        action(w, "Dark")->trigger();
        QVERIFY(Theme::isDark());
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
