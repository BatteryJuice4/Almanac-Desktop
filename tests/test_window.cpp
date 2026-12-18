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
#include <QPainter>
#include <QPointer>
#include <QProcess>
#include <QPushButton>
#include <QScrollBar>
#include <QSettings>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>
#include <QStatusBar>
#include <QStandardPaths>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimeEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidget>
#include <functional>

#include "bookstab.h"
#include "finder.h"
#include "history.h"
#include "devicetab.h"
#include "wifipicker.h"
#include "mainwindow.h"
#include "picturestab.h"
#include "backup.h"
#include "cleanup.h"
#include "printout.h"
#include "repeatedit.h"
#include "sync.h"
#include "theme.h"
#include "weekview.h"
#include "voicetab.h"
#include "transcribe.h"
#include "davdialog.h"
#include "records.h"
#include "contactstab.h"
#include <QComboBox>
#include <QListWidget>
#include <QPlainTextEdit>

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

    // A picture the Sketch Pad's way: 240 x 200, with its time inside.
    static void sketch(const QString &path, const QString &made, Qt::GlobalColor ink)
    {
        QImage img(240, 200, QImage::Format_RGB32);
        img.fill(Qt::white);
        QPainter p(&img);
        p.setPen(QPen(ink, 3));
        p.drawEllipse(40, 30, 150, 120);
        p.end();
        img.setText("Creation Time", made);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QVERIFY(img.save(path));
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
        // a dialog nobody answers would hold a test for Qt's five minutes: say what it is and close it
        auto *watch = new QTimer(this);
        connect(watch, &QTimer::timeout, this, [last = QPointer<QWidget>(), ticks = 0]() mutable {
            QWidget *w = QApplication::activeModalWidget();
            ticks = w && w == last ? ticks + 1 : 0;
            last = w;
            if (ticks < 20) {
                return;
            }
            const auto *box = qobject_cast<QMessageBox *>(w);
            QTest::qFail(qPrintable("a dialog was left open: " + w->windowTitle() + (box ? ": " + box->text() : QString())), __FILE__, __LINE__);
            ticks = 0;
            w->close();
        });
        watch->start(1000);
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

    void pictures()
    {
        const QString pda = card_ + "/PDA/";
        sketch(pda + "sketches/0001.png", "2026-12-01 09:00", Qt::black);
        sketch(pda + "sketches/0002.png", "2026-12-10 18:30", Qt::red);
        QImage photo(640, 480, QImage::Format_RGB32);
        photo.fill(Qt::darkCyan);
        QDir().mkpath(pda + "photos");
        QVERIFY(photo.save(pda + "photos/2026-12-05_120000.jpg"));
        put(pda + "photos/broken.jpg", "not a picture");
        put(pda + "photos/notes.txt", "left out");
        MainWindow w;
        openDay(w, QDate(2026, 12, 8));
        w.findChild<QTabWidget *>()->setCurrentIndex(4);
        auto *list = child<QListWidget>(w, "pictures");
        auto *which = child<QComboBox>(w, "pictures-which");
        auto *view = child<PictureView>(w, "picture");
        QCOMPARE(list->count(), 4);
        QStringList order; // newest first: by the times inside them, not the files'
        for (int i = 0; i < 4; i++) {
            order << list->item(i)->toolTip();
        }
        order.removeAll("broken.jpg"); // (its file was made just now)
        QCOMPARE(order, QStringList({"0002.png", "2026-12-05_120000.jpg", "0001.png"}));
        for (int i = 0; i < 4; i++) {
            list->setCurrentRow(i);
            QCOMPARE(view->image().isNull(), list->item(i)->toolTip() == "broken.jpg");
        }
        which->setCurrentIndex(2);
        QCOMPARE(list->count(), 2);
        which->setCurrentIndex(1);
        QCOMPARE(list->count(), 2);
        QCOMPARE(view->image().size(), QSize(240, 200));
        QCOMPARE(w.statusBar()->currentMessage(), QString("2 sketches"));
        which->setCurrentIndex(0);
        QTRY_VERIFY(list->item(3)->icon().pixmap(96, 80).toImage().pixelColor(48, 40).alpha() > 0);
        static_cast<Tab *>(w.findChild<QTabWidget *>()->currentWidget())->reveal(pda + "sketches/0002.png");
        shot(w, "pictures");
    }

    void books()
    {
        // names as the card and the device take them
        QCOMPARE(BooksTab::cardName("Who? What: A/B.epub"), QString("Who_ What_ A_B.epub"));
        const QString longest = BooksTab::cardName(QString("\u00e9").repeated(80) + ".txt");
        QVERIFY(longest.endsWith(".txt"));
        QVERIFY(longest.toUtf8().size() < HAL_FS_NAME_MAX);
        QVERIFY(BooksTab::isBook("a.TXT") && BooksTab::isBook("b.xhtml") && !BooksTab::isBook("c.pdf") && !BooksTab::isBook(".md"));

        const QString dir = card_ + "/PDA/books/";
        put(dir + "Fern.txt", QByteArray(1000, 'a'));
        put(dir + "bookmarks/Fern.txt.json", "{\"at\": 250, \"marks\": [{\"at\": 100, \"name\": \"x\"}]}");
        put(tmp_.path() + "/in/Moss.md", "# Moss\n");
        put(tmp_.path() + "/in/Fern.txt", "new");
        put(tmp_.path() + "/in/scan.pdf", "%PDF");
        MainWindow w;
        openDay(w, QDate(2026, 12, 8));
        w.findChild<QTabWidget *>()->setCurrentIndex(5);
        auto *tab = w.findChild<BooksTab *>();
        auto *list = child<QTreeWidget>(w, "books");
        QCOMPARE(list->topLevelItemCount(), 1);
        QCOMPARE(list->topLevelItem(0)->text(3), QString("25 %"));
        tab->add({tmp_.path() + "/in/Moss.md", dir + "Fern.txt"}); // the card's own: left alone
        QCOMPARE(list->topLevelItemCount(), 2);
        QCOMPARE(get(dir + "Moss.md"), QByteArray("# Moss\n"));
        QCOMPARE(list->topLevelItem(1)->text(1), QString("Markdown"));
        // one that is there is asked about, and what Reader can't open is said
        then([](QDialog *d) { press(d, "No"); });
        tab->add({tmp_.path() + "/in/Fern.txt"});
        QCOMPARE(get(dir + "Fern.txt").size(), 1000);
        then([](QDialog *d) { press(d, "Yes"); });
        tab->add({tmp_.path() + "/in/Fern.txt"});
        QCOMPARE(get(dir + "Fern.txt"), QByteArray("new"));
        QString said;
        then([&said](QDialog *d) {
            said = qobject_cast<QMessageBox *>(d)->text();
            d->close();
        });
        tab->add({tmp_.path() + "/in/scan.pdf"});
        QVERIFY(said.contains("scan.pdf"));
        QCOMPARE(list->topLevelItemCount(), 2);
        shot(w, "books");
        // the records are read again after a tab that has none
        w.findChild<QTabWidget *>()->setCurrentIndex(3);
        QCOMPARE(w.findChild<QTabWidget *>()->currentWidget()->findChild<QListWidget *>()->count(), 1);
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

    // Birthdays: typed as on the device, shown on their day.
    void birthdays()
    {
        put(card_ + "/PDA/contacts.vcf",
            "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:b1\r\nN:Moe;Tor;;;\r\nFN:Tor Moe\r\nEND:VCARD\r\n");
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        auto *tabs = w.findChild<QTabWidget *>();
        tabs->setCurrentIndex(1);
        auto *born = child<QLineEdit>(w, "contact-birthday");
        born->setFocus();
        QTest::keyClicks(born, "12/20/1990");
        tabs->setCurrentIndex(0); // saves it
        QVERIFY(get(card_ + "/PDA/contacts.vcf").contains("BDAY:1990-12-20"));
        auto *cal = child<QCalendarWidget>(w, "calendar");
        QVERIFY(cal->dateTextFormat(QDate(2026, 12, 20)).fontUnderline());
        cal->setSelectedDate(QDate(2026, 12, 20));
        auto *day = child<QListWidget>(w, "day");
        QVERIFY2(day->count() >= 1 && day->item(0)->text().contains("Tor Moe turns 36"),
                 qPrintable(day->count() ? day->item(0)->text() : "empty"));
        tabs->setCurrentIndex(1);
        QCOMPARE(born->text(), QString("12/20/1990"));
    }

    // A to-do that repeats goes on to its next date when it is ticked off.
    void repeatingTodos()
    {
        const QDate today = QDate::currentDate();
        put(card_ + "/PDA/todo.json", "[{\"id\":\"r1\",\"text\":\"Water plants\",\"priority\":1,\"done\":false,\"due\":\"" +
                                          today.toString(Qt::ISODate).toUtf8() + "\"}]");
        MainWindow w;
        openDay(w, today);
        auto *tabs = w.findChild<QTabWidget *>();
        tabs->setCurrentIndex(2);
        auto *table = w.findChild<QTableWidget *>();
        then([](QDialog *d) {
            auto *units = d->findChild<QComboBox *>("todo-repeat");
            units->setCurrentIndex(2); // weeks
            d->findChild<QSpinBox *>()->setValue(2);
            d->accept();
        });
        emit table->cellDoubleClicked(0, 4);
        QCOMPARE(table->item(0, 4)->text(), QString("Every 2 weeks"));
        QVERIFY(get(card_ + "/PDA/todo.json").contains("INTERVAL=2"));
        table->item(0, 0)->setCheckState(Qt::Checked);
        QCOMPARE(table->rowCount(), 2); // the done one, and the next
        QStringList due;
        for (int r = 0; r < 2; r++) {
            due << table->item(r, 2)->text() + (table->item(r, 0)->checkState() == Qt::Checked ? " done" : "");
        }
        due.sort();
        QCOMPARE(due, (QStringList{today.toString(Qt::ISODate) + " done", today.addDays(14).toString(Qt::ISODate)}));
        // ticked by mistake
        for (int r = 0; r < 2; r++) {
            if (table->item(r, 0)->checkState() == Qt::Checked) {
                table->item(r, 0)->setCheckState(Qt::Unchecked);
                break;
            }
        }
        QCOMPARE(table->rowCount(), 1);
        QCOMPARE(table->item(0, 2)->text(), today.toString(Qt::ISODate));
    }

    void week()
    {
        put(card_ + "/PDA/datebook.ics",
            calendar({"UID:a\nDTSTART:20261209T090000\nDTEND:20261209T103000\nSUMMARY:Dentist",
                      "UID:b\nDTSTART:20261209T093000\nDTEND:20261209T110000\nSUMMARY:Call the roofer",
                      "UID:c\nDTSTART:20261201T140000\nDTEND:20261201T150000\nRRULE:FREQ=WEEKLY\nSUMMARY:Choir",
                      "UID:d\nDTSTART;VALUE=DATE:20261210\nDTEND;VALUE=DATE:20261212\nSUMMARY:Fair"}));
        put(card_ + "/PDA/todo.json", "[{\"id\":\"w1\",\"text\":\"Post letter\",\"priority\":1,\"done\":false,"
                                      "\"due\":\"2026-12-11\"}]");
        MainWindow w;
        openDay(w, QDate(2026, 12, 8)); // a Tuesday
        child<QToolButton>(w, "show-week")->click();
        auto *week = child<WeekView>(w, "week");
        QVERIFY(week->isVisible());
        QTest::qWait(50);
        const auto find = [&](const QString &text) {
            for (int i = 0; i < week->items().size(); i++) {
                if (week->items()[i].text == text) {
                    return i;
                }
            }
            return -1;
        };
        const int col = int(week->first().daysTo(QDate(2026, 12, 9)));
        QCOMPARE(week->items()[find("Dentist")].day, col);
        // at the same time: beside each other
        QVERIFY(!week->rectOf(find("Dentist")).intersects(week->rectOf(find("Call the roofer"))));
        int fair = 0;
        for (const WeekItem &it : week->items()) {
            fair += it.text == "Fair";
        }
        QCOMPARE(fair, 2); // both its days
        QCOMPARE(week->items()[find("Post letter")].kind, WeekItem::Todo);
        shot(w, "week");
        const auto drag = [&](const QPoint &from, const QPoint &to) {
            QWidget *v = week->viewport();
            QTest::mousePress(v, Qt::LeftButton, {}, from);
            QTest::mouseMove(v, (from + to) / 2);
            QTest::mouseMove(v, to);
            QTest::mouseRelease(v, Qt::LeftButton, {}, to);
        };
        // a day later and two hours down
        QPoint at = week->rectOf(find("Dentist")).topLeft() + QPoint(8, 8);
        drag(at, at + QPoint(week->pointAt(col + 1, 0).x() - week->pointAt(col, 0).x(),
                             week->pointAt(0, 120).y() - week->pointAt(0, 0).y()));
        QVERIFY2(ics().contains("DTSTART:20261210T110000") && ics().contains("DTEND:20261210T123000"), ics().constData());
        QCOMPARE(child<QLineEdit>(w, "event-summary")->text(), QString("Dentist"));
        QCOMPARE(child<QDateEdit>(w, "event-date")->date(), QDate(2026, 12, 10));
        // its end, by its lower edge
        const QRect r = week->rectOf(find("Dentist"));
        at = QPoint(r.center().x(), r.bottom() - 2);
        drag(at, at + QPoint(0, week->pointAt(0, 60).y() - week->pointAt(0, 0).y()));
        QVERIFY2(ics().contains("DTSTART:20261210T110000") && ics().contains("DTEND:20261210T133000"), ics().constData());
        week->verticalScrollBar()->setValue(week->verticalScrollBar()->value() + 4 * 44); // the afternoon in sight
        // one date of a series, in one step of undo
        const QByteArray was = ics();
        then([](QDialog *d) { press(d, "This Date"); });
        at = week->rectOf(find("Choir")).topLeft() + QPoint(8, 8);
        drag(at, at + QPoint(0, week->pointAt(0, 60).y() - week->pointAt(0, 0).y()));
        QVERIFY2(ics().contains("EXDATE") && ics().contains(":20261208T150000"), ics().constData());
        QVERIFY(ics().contains("DTSTART:20261201T140000"));
        action(w, "Undo Move")->trigger();
        QCOMPARE(ics(), was);
        // every date: the series' first date moves along
        then([](QDialog *d) { press(d, "Every Date"); });
        at = week->rectOf(find("Choir")).topLeft() + QPoint(8, 8);
        drag(at, at + QPoint(week->pointAt(1, 0).x() - week->pointAt(0, 0).x(), 0));
        QVERIFY2(ics().contains("DTSTART:20261202T140000") && !ics().contains("EXDATE"), ics().constData());
        // a double-click in an empty place: a new event there
        QTest::mouseDClick(week->viewport(), Qt::LeftButton, {}, week->pointAt(col, 16 * 60 + 10));
        QCOMPARE(child<QTimeEdit>(w, "event-start")->time(), QTime(16, 0));
        QCOMPARE(child<QDateEdit>(w, "event-date")->date(), QDate(2026, 12, 9));
        QTest::keyClicks(child<QLineEdit>(w, "event-summary"), "Tea");
        child<QPushButton>(w, "event-save")->click();
        QVERIFY(ics().contains(":20261209T160000") && find("Tea") >= 0);
        // a to-do opens in its own tab
        QTest::mouseClick(week->viewport(), Qt::LeftButton, {}, week->rectOf(find("Post letter")).center());
        QTRY_COMPARE(w.findChild<QTabWidget *>()->currentIndex(), 2);
        w.findChild<QTabWidget *>()->setCurrentIndex(0);
        child<QToolButton>(w, "cal-on")->click();
        QCOMPARE(week->first(), WeekView::weekOf(QDate(2026, 12, 16)));
        child<QToolButton>(w, "show-day")->click();
        QVERIFY(!week->isVisible() && child<QListWidget>(w, "day")->isVisible());
    }

    void prints()
    {
        QByteArray people;
        for (int i = 0; i < 80; i++) {
            people += "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:p" + QByteArray::number(i) + "\r\nN:Person" +
                      QByteArray::number(100 + i) + ";Ann;;;\r\nFN:Ann\r\nTEL;TYPE=CELL:555-0" + QByteArray::number(100 + i) +
                      "\r\nEMAIL:ann@mail.example\r\nEND:VCARD\r\n";
        }
        put(card_ + "/PDA/contacts.vcf", people);
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        const int events = child<QListWidget>(w, "day")->count();
        QVERIFY(events > 0);
        const QString file = tmp_.path() + "/out.pdf";
        QString seen;
        then([&](QDialog *d) {
            auto *p = qobject_cast<PrintDialog *>(d);
            auto *what = d->findChild<QComboBox *>("print-what");
            const char *names[] = {"week", "month", "todos", "contacts"};
            for (int i = 0; i < 4; i++) {
                what->setCurrentIndex(i);
                QVERIFY(!d->findChild<QLabel *>("print-preview")->pixmap().isNull());
                shot(*d, QString("print-") + names[i]);
                QString why;
                QVERIFY2(p->savePdf(file, &why), qPrintable(why));
                seen += QString::number(get(file).count("/Type /Page\n")) + " ";
            }
            d->reject();
        });
        action(w, "Print")->trigger();
        QCOMPARE(seen, QString("1 1 1 3 "));
        // the tab goes on where it was
        QCOMPARE(child<QListWidget>(w, "day")->count(), events);
        QVERIFY(!child<QLineEdit>(w, "event-summary")->text().isEmpty());
        QString why;
        PrintDialog d(Printout::Week, QDate(2026, 12, 9));
        QVERIFY(!d.savePdf("/no/such/folder/x.pdf", &why) && !why.isEmpty());
    }

    // Contacts that are there twice: found, joined with nothing lost, kept apart for good.
    void cleansUpContacts()
    {
        const auto vcard = [](const char *uid, const char *lines) {
            return QByteArray("BEGIN:VCARD\nVERSION:3.0\n") + (*uid ? "UID:" + QByteArray(uid) + "\n" : "") + lines + "\nEND:VCARD\n";
        };
        QByteArray was = vcard("a", "N:Berg;Ann;;;\nFN:Ann Berg\nTEL;TYPE=CELL:+1 555 010 1234\nNOTE:Met in Oslo") +
                         vcard("b", "N:Berg;Änn;;;\nFN:Änn Berg\nTEL;TYPE=CELL:(555) 010-1234\nTEL;TYPE=WORK:555-010-9999\n"
                                    "EMAIL:ann@mail.example\nEMAIL:ann.old@mail.example\nBDAY:1990-05-21\n"
                                    "PHOTO;ENCODING=b:AAAA\n BBBB\nitem1.URL:https://ann.example\nitem1.X-ABLabel:Home page\n"
                                    "ADR;TYPE=HOME:;;1 Main St;Oslo;;0150;\nADR;TYPE=WORK:;;9 Dock Rd;Bergen;;5003;") +
                         vcard("c", "N:Moe;Tor;;;\nFN:Tor Moe\nTEL;TYPE=HOME:555 010 7777") +
                         vcard("d", "N:Moe;Liv;;;\nFN:Liv Moe\nTEL;TYPE=HOME:555 010 7777") +
                         vcard("", "N:Ek;Per;;;\nFN:Per Ek\nEMAIL:per@mail.example") +
                         vcard("", "N:;;;;\nFN:\nORG:Ek Boats\nEMAIL:PER@mail.example") +
                         vcard("g", "N:Ny;Ida;;;\nFN:Ida Ny\nTEL;TYPE=WORK:555 010 4000");
        was.replace("\n", "\r\n");
        put(card_ + "/PDA/contacts.vcf", was);
        const QString backups = tmp_.path() + "/backups";
        QSettings().setValue("backup/folder", backups);
        MainWindow w;
        openDay(w, QDate(2026, 12, 12));
        w.findChild<QTabWidget *>()->setCurrentIndex(1);
        QStringList seen;
        const auto title = [](QDialog *d) { return d->findChild<QLabel *>("cleanup-title")->text(); };
        then([&](QDialog *d) {
            seen << title(d);
            auto *t = d->findChild<QTableWidget *>("cleanup-table");
            shot(*d, "cleanup");
            seen << t->item(ADDR_MOBILE, 2)->text() << t->item(ADDR_WORK, 2)->text() << t->item(ADDR_NOTE, 2)->text()
                 << t->item(ADDR_BDAY, 2)->text();
            t->item(ADDR_TITLE, 2)->setText("Captain");
            d->findChild<QPushButton *>("cleanup-join")->click();
            seen << title(d);
            d->findChild<QPushButton *>("cleanup-join")->click(); // Per Ek and his company, by the e-mail
            seen << title(d);
            d->findChild<QPushButton *>("cleanup-keep")->click(); // Tor and Liv live together
            seen << title(d);
            d->accept();
        });
        QAction *clean = action(w, "Clean Up Contacts");
        clean->trigger();
        QCOMPARE(seen, (QStringList{"1 of 3 likely doubles", "(555) 010-1234", "555-010-9999", "Met in Oslo", "5/21/1990",
                                    "1 of 2 likely doubles", "One likely double", "Done: no more doubles."}));
        const QByteArray now = get(card_ + "/PDA/contacts.vcf");
        QCOMPARE(now.count("BEGIN:VCARD"), 5);
        for (const char *kept : {"UID:b\r\n", "TITLE:Captain", "NOTE:Met in Oslo", "EMAIL:ann.old@mail.example", "PHOTO;ENCODING=b:AAAA",
                                 "item1.URL:https://ann.example", "9 Dock Rd", "1 Main St", "ORG:Ek Boats", "BDAY:1990-05-21"}) {
            QVERIFY2(now.contains(kept), kept + now);
        }
        QVERIFY(!now.contains("UID:a\r\n"));
        QVERIFY2(now.contains("UID:c\r\n") && now.contains("UID:d\r\n"), now.constData());
        // one backup, and each join can be undone
        QCOMPARE(QDir(backups).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
        QAction *undo = action(w, "Undo");
        undo->trigger();
        undo->trigger();
        QCOMPARE(get(card_ + "/PDA/contacts.vcf"), was);
        // the pair that was kept stays so; the other way round the photo moves over
        put(card_ + "/PDA/contacts.vcf", QByteArray(was).replace("TITLE", "X").replace("NOTE:Met in Oslo",
            "TITLE:Mate\r\nORG:Dock\r\nEMAIL:new@mail.example\r\nADR:;;2 Hill St;Oslo;;;Norway\r\nNOTE:Met in Oslo\r\nTEL;TYPE=WORK:555 010 5555\r\nTEL;TYPE=HOME:555 010 6666"));
        seen.clear();
        then([&](QDialog *d) {
            seen << title(d);
            auto *t = d->findChild<QTableWidget *>("cleanup-table");
            seen << t->item(ADDR_NOTE, 2)->text() << t->item(ADDR_OTHER, 2)->text();
            d->findChild<QCheckBox *>("cleanup-backup")->setChecked(false);
            d->findChild<QPushButton *>("cleanup-join")->click();
            d->accept();
        });
        clean->trigger();
        QCOMPARE(seen, (QStringList{"1 of 2 likely doubles", "Met in Oslo\nann@mail.example\n1 Main St, Oslo, 0150", "555-010-9999"}));
        const QByteArray second = get(card_ + "/PDA/contacts.vcf");
        const QByteArray ann = second.mid(second.indexOf("UID:a\r\n"));
        const QByteArray card = ann.left(ann.indexOf("END:VCARD"));
        for (const char *kept : {"PHOTO;ENCODING=b:AAAA\r\n BBBB\r\n", "jitem1.URL:https://ann.example\r\njitem1.X-ABLabel:Home page\r\n",
                                 "9 Dock Rd", "EMAIL:ann.old@mail.example", "2 Hill St"}) {
            QVERIFY2(card.contains(kept), kept + card);
        }
        QVERIFY(!second.contains("UID:b\r\n"));
        QCOMPARE(QDir(backups).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(), 1);
        QVERIFY(w.findChild<QTabWidget *>()->currentWidget()->findChild<QListWidget *>()->count() == 6);
    }

    // What changed between backups, this program's and the device's own, and taking one back.
    void whatChanged()
    {
        const QString pda = card_ + "/PDA";
        const QString backups = tmp_.path() + "/backups2";
        QSettings().setValue("backup/folder", backups);
        QDir(pda + "/memos").removeRecursively();
        QDir().mkpath(pda + "/memos");
        put(pda + "/memos/0001.md", "Shopping\neggs\n");
        put(pda + "/contacts.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nN:Ek;Per;;;\r\nFN:Per Ek\r\nEND:VCARD\r\n"
                                   "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:t\r\nN:Moe;Tor;;;\r\nFN:Tor Moe\r\nTEL;TYPE=HOME:1\r\nEND:VCARD\r\n");
        const QByteArray dentist = "UID:d\nDTSTART:20261217T100000\nDTEND:20261217T110000\nSUMMARY:Dentist";
        put(pda + "/datebook.ics", calendar({dentist, "UID:f\nDTSTART:20261220T100000\nDTEND:20261220T110000\nSUMMARY:Fair"}));
        put(pda + "/todo.json", "[{\"id\":\"t1\",\"text\":\"Post letter\",\"priority\":2,\"done\":false}]");
        // the device's own backup of the night before, made by its own code
        QDir(pda + "/backup").removeRecursively();
        QProcess zip;
        zip.setWorkingDirectory(pda);
        QDir().mkpath(pda + "/backup");
        zip.start("python3", {"-c", "import zipfile,os\nz=zipfile.ZipFile('backup/2026-01-02.zip','w')\n"
                                    "[z.write(f) for f in ['contacts.vcf','datebook.ics','todo.json','memos/0001.md']]\n"
                                    "z.writestr('settings.json','{}')\nz.writestr('../evil.md','x')\nz.writestr('memos/../../evil.md','x')\nz.close()"});
        if (!zip.waitForFinished() || zip.exitCode() != 0) {
            QSKIP("no python3 to make the ZIP file");
        }
        const QByteArray zipWas = get(pda + "/backup/2026-01-02.zip");
        // a day later: the dentist moved, a memo changed, a to-do came
        put(pda + "/datebook.ics", calendar({"UID:d\nDTSTAMP:20260103T000000Z\nDTSTART:20261218T140000\nDTEND:20261218T150000\nSUMMARY:Dentist",
                                             "UID:f\nDTSTART:20261220T100000\nDTEND:20261220T110000\nSUMMARY:Fair\nDTSTAMP:20260103T000000Z"}));
        put(pda + "/memos/0001.md", "Shopping\neggs and milk\n");
        put(pda + "/todo.json", "[{\"id\":\"t1\",\"text\":\"Post letter\",\"priority\":2,\"done\":false,\"changed\":\"2026-01-03T00:00:00Z\"},"
                                "{\"id\":\"t2\",\"text\":\"Buy stamps\",\"priority\":2,\"done\":false}]");
        QString why;
        QVERIFY2(!Backup::create(card_, backups, &why).path.isEmpty(), qPrintable(why));
        // and since then Tor went
        put(pda + "/contacts.vcf", "BEGIN:VCARD\r\nVERSION:3.0\r\nN:Ek;Per;;;\r\nFN:Per Ek\r\nEND:VCARD\r\n");

        MainWindow w;
        openDay(w, QDate(2026, 12, 18));
        const auto rows = [](QDialog *d) {
            QStringList out;
            const auto *t = d->findChild<QTreeWidget *>("change-list");
            for (int i = 0; i < t->topLevelItemCount(); i++) {
                for (int j = 0; j < t->topLevelItem(i)->childCount(); j++) {
                    const QTreeWidgetItem *it = t->topLevelItem(i)->child(j);
                    out << t->topLevelItem(i)->text(0) + "/" + it->text(0) + "/" + it->text(1);
                }
            }
            return out;
        };
        const auto pick = [](QDialog *d, int kind, int row) {
            auto *t = d->findChild<QTreeWidget *>("change-list");
            t->setCurrentItem(t->topLevelItem(kind)->child(row));
            auto *b = d->findChild<QPushButton *>("change-back");
            const bool can = b->isEnabled();
            b->click();
            return can;
        };
        QStringList first, second, after;
        bool ok[3] = {};
        then([&](QDialog *d) {
            auto *days = d->findChild<QListWidget *>("change-days");
            QCOMPARE(days->count(), 2);
            first = rows(d);
            ok[0] = pick(d, 0, 0); // Tor comes back: nothing is left of that day
            QCOMPARE(days->count(), 1);
            second = rows(d);
            shot(*d, "changes");
            ok[1] = pick(d, 0, 0); // the dentist is on Thursday again
            ok[2] = pick(d, 1, 0); // and the stamps go
            days->setCurrentRow(0);
            after = rows(d);
            d->reject();
        });
        action(w, "What Changed")->trigger();
        QCOMPARE(first, (QStringList{"Address/Moe, Tor/Deleted"}));
        QVERIFY2(second.size() == 3, qPrintable(second.join(" ## ")));
        QVERIFY2(second[0].startsWith("Date Book/Dentist/When: Thu 17 Dec") && second[0].contains("→ Fri 18 Dec"),
                 qPrintable(second[0]));
        QCOMPARE(second[1], QString("To Do/Buy stamps/New"));
        QCOMPARE(second[2], QString("Memos/Shopping/Line 2: eggs → eggs and milk"));
        QVERIFY(ok[0] && ok[1] && ok[2]);
        QVERIFY(get(pda + "/contacts.vcf").contains("UID:t\r\n"));
        QVERIFY(ics().contains("DTSTART:20261217T100000") && !ics().contains("20261218T14"));
        QVERIFY(!get(pda + "/todo.json").contains("stamps"));
        QCOMPARE(get(pda + "/backup/2026-01-02.zip"), zipWas);
        QVERIFY(!QFile::exists(tmp_.path() + "/evil.md") && !QFile::exists(card_ + "/evil.md"));
        // three steps, back again
        for (int i = 0; i < 3; i++) {
            action(w, "Undo")->trigger();
        }
        QVERIFY(ics().contains("DTSTART:20261218T140000") && get(pda + "/todo.json").contains("stamps"));
        QVERIFY(!get(pda + "/contacts.vcf").contains("UID:t\r\n"));
        QDir(pda + "/backup").removeRecursively();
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

    // File > Sync over Wi-Fi's dialog: a computer paired before is listed (not seen on the
    // network now), can be synced with or forgotten; one given by address is not paired yet.
    void wifiPicker()
    {
        wifilink::Pairing p;
        p.deviceId = "0123456789abcdef";
        p.name = "Ray's Almanac";
        p.host = "192.168.1.23";
        p.key = QByteArray(32, 'k');
        wifilink::savePairing(p);
        WifiPicker d;
        d.resize(460, 320);
        d.show();
        auto *list = d.findChild<QListWidget *>();
        QVERIFY(list);
        QCOMPARE(list->count(), 1);
        QVERIFY(list->item(0)->text().contains("Ray's Almanac"));
        QVERIFY(list->item(0)->text().contains("paired, not seen now"));
        QPushButton *sync = nullptr, *forget = nullptr;
        for (QPushButton *b : d.findChildren<QPushButton *>()) {
            if (b->text() == "Sync") {
                sync = b;
            } else if (b->text() == "Forget") {
                forget = b;
            }
        }
        QVERIFY(sync && sync->isEnabled() && forget && forget->isEnabled());
        shot(d, "wifi_picker");
        sync->click();
        QCOMPARE(d.result(), (int)QDialog::Accepted);
        QCOMPARE(d.chosen().deviceId, QByteArray("0123456789abcdef"));
        wifilink::Pairing again;
        QVERIFY(WifiPicker::remembered(&again));
        wifilink::forget(p.deviceId);
        QVERIFY(!WifiPicker::remembered(&again));
        QVERIFY(wifilink::clientId().size() == 16);
        QCOMPARE(wifilink::clientId(), wifilink::clientId()); /* made once */
    }

    // The Voice tab: the card's recordings with their text; the text corrected and saved beside
    // the recording; a new memo with a link to it and its text.
    // Encrypted private records (the OS's docs/private.md): shut and read-only until unlocked, then
    // shown and edited, sealed again on saving; syncs copy them sealed, unlocked or not.
    void encryptedRecords()
    {
        put(card_ + "/PDA/contacts.vcf",
            "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:c1\r\nN:Lind;Eva;;;\r\nFN:Eva Lind\r\nEND:VCARD\r\n"
            "BEGIN:VCARD\r\nVERSION:3.0\r\nUID:spy\r\nN:Hale;Nathan;;;\r\nFN:Nathan Hale\r\nCLASS:PRIVATE\r\nEND:VCARD\r\n");
        put(card_ + "/PDA/todo.json", "[{\"id\":\"t1\",\"text\":\"Buy cafe filters\",\"priority\":2},"
                                      "{\"id\":\"t2\",\"text\":\"Hide the letters\",\"priority\":1,\"private\":true}]");
        put(card_ + "/PDA/memos/0002.md", QByteArray(MEMO_PRIVATE_MARK) + "\nPlans\nmeet at dawn\n");
        QString why;
        Card &c = Card::instance();
        QVERIFY(c.open(card_, tmp_.path() + "/state", false, &why));
        char code[SEAL_CODE_LEN + 1];
        QVERIFY(seal_enable("hunter2", code)); // as Security ▸ Encrypt does
        QVERIFY(c.use(Card::Address, true) >= 0 && addr_db_reseal() > 0 && addr_db_save() >= 0);
        QVERIFY(c.use(Card::ToDo, true) >= 0 && todo_db_reseal() == 0 && todo_db_save() >= 0);
        QVERIFY(c.use(Card::Memos, true) >= 0 && memo_db_reseal() > 0);
        c.use(Card::None);
        seal_forget();
        QVERIFY(!get(card_ + "/PDA/contacts.vcf").contains("Hale") && get(card_ + "/PDA/contacts.vcf").contains("@@SEALED1:"));
        QVERIFY(!get(card_ + "/PDA/todo.json").contains("letters"));
        QVERIFY(!get(card_ + "/PDA/memos/0002.md").contains("dawn"));

        MainWindow w;
        openDay(w, QDate(2026, 12, 8));
        auto *tabs = w.findChild<QTabWidget *>();
        auto *unlock = w.findChild<QAction *>("unlock-private");
        auto *lock = w.findChild<QAction *>("lock-private");
        QVERIFY(unlock->isVisible() && !lock->isVisible());
        QCOMPARE(child<QLabel>(w, "seal-state")->text(), QString("🔒 Private records locked"));
        tabs->setCurrentIndex(1);
        auto *people = w.findChild<ContactsTab *>()->findChild<QListWidget *>();
        QStringList names;
        for (int i = 0; i < people->count(); i++) {
            names << people->item(i)->text();
        }
        QVERIFY(names.contains("🔒 Encrypted") && names.contains("Lind, Eva"));
        shot(w, "encrypted_locked");

        // Unlocked (what File ▸ Unlock Private Records… does with the password).
        QVERIFY(seal_unlock_password("hunter2"));
        w.reload();
        names.clear();
        for (int i = 0; i < people->count(); i++) {
            names << people->item(i)->text();
        }
        QVERIFY(names.contains("Hale, Nathan") || names.contains("Nathan Hale"));
        tabs->setCurrentIndex(2);
        QVERIFY(todo_db_count() == 2);
        bool found = false;
        for (int i = 0; i < todo_db_count(); i++) {
            found |= QString::fromUtf8(todo_db_get(i)->text) == "Hide the letters" && !todo_db_get(i)->shut;
        }
        QVERIFY(found);
        // Edited here: saved sealed again.
        QVERIFY(c.use(Card::Memos, true) >= 0);
        int priv = -1;
        for (int i = 0; i < memo_db_count(); i++) {
            priv = memo_db_private(i) ? i : priv;
        }
        QVERIFY(priv >= 0 && !memo_db_shut(priv));
        QVERIFY(memo_db_save_ex(priv, "Plans\nmeet at noon instead\n", true) >= 0);
        QByteArray file;
        for (const QFileInfo &fi : QDir(card_ + "/PDA/memos").entryInfoList(QDir::Files)) {
            file += get(fi.absoluteFilePath());
        }
        QVERIFY(!file.contains("noon") && file.contains("@@SEALED1:"));

        // A sync while unlocked: the computer's folder gets them sealed, and a second sync finds
        // nothing to do; the key is back afterwards.
        const QString pc = tmp_.path() + "/pc";
        Sync sync(pc, card_, tmp_.path() + "/state/base.tsv");
        SyncResult r = sync.run(true);
        QVERIFY(r.ok());
        QVERIFY(seal_ready());
        QVERIFY(QFileInfo::exists(pc + "/PDA/contacts.vcf"));
        QVERIFY(!get(pc + "/PDA/contacts.vcf").contains("Hale") && get(pc + "/PDA/contacts.vcf").contains("@@SEALED1:"));
        QCOMPARE(get(pc + "/PDA/contacts.vcf").count("BEGIN:VCARD"), 2);
        QVERIFY(get(pc + "/PDA/todo.json").contains("t2"));
        QVERIFY(!get(pc + "/PDA/todo.json").contains("letters"));
        QByteArray pcMemos;
        for (const QFileInfo &fi : QDir(pc + "/PDA/memos").entryInfoList(QDir::Files)) {
            pcMemos += get(fi.absoluteFilePath());
        }
        QVERIFY(!pcMemos.contains("noon"));
        Sync again(pc, card_, tmp_.path() + "/state/base.tsv");
        QCOMPARE(again.run(false).changes(), 0);
        c.useFolder({});

        // Locked again.
        lock->trigger();
        QVERIFY(!seal_ready() && unlock->isVisible() && !lock->isVisible());
    }

    void davDialogs()
    {
        dav::Account a;
        a.name = "Home server";
        a.url = "https://cloud.example.org";
        a.user = "ray";
        a.password = "secret";
        a.events = "https://cloud.example.org/dav/cal/ray/personal/";
        a.contacts = "https://cloud.example.org/dav/card/ray/contacts/";
        DavAccountDialog d(a);
        d.show();
        QCOMPARE(child<QComboBox>(d, "davEvents")->currentData().toString(), a.events);
        QCOMPARE(child<QComboBox>(d, "davTodos")->currentIndex(), 0); // not synced
        QCOMPARE(d.account().contacts, a.contacts);
        shot(d, "dav_account");
        dav::save(&a);
        a.lastSync = QDateTime(QDate(2026, 12, 18), QTime(9, 30)).toSecsSinceEpoch();
        a.lastResult = "2 sent, 5 received, 0 deleted here, 1 deleted there, 0 kept twice";
        dav::save(&a);
        DavAccountsDialog list;
        list.show();
        QCOMPARE(child<QListWidget>(list, "davAccounts")->count(), 1);
        QVERIFY(child<QListWidget>(list, "davAccounts")->item(0)->text().startsWith("Home server — Date Book, Address"));
        shot(list, "dav_accounts");
        dav::remove(a.id);
        QVERIFY(dav::accounts().isEmpty());
    }

    void voiceTab()
    {
        const QString dir = card_ + "/PDA/voice/";
        auto wav = [](double seconds) { // 16 kHz 16-bit mono silence
            QByteArray d = "RIFF____WAVEfmt ";
            const quint32 n = quint32(seconds * 16000) * 2;
            auto u32 = [&](quint32 v) { for (int i = 0; i < 4; i++) d.append(char(v >> (8 * i))); };
            auto u16 = [&](quint16 v) { d.append(char(v)); d.append(char(v >> 8)); };
            u32(16); u16(1); u16(1); u32(16000); u32(32000); u16(2); u16(16);
            d += "data"; u32(n);
            return d + QByteArray(int(n), '\0');
        };
        put(dir + "2026-12-06_15-30-12.wav", wav(42));
        put(dir + "2026-12-06_15-30-12.txt", "Remember to buy milk.\n\nAnd call the plumber about the kitchen tap.\n");
        put(dir + "Standup notes.wav", wav(95));
        MainWindow w;
        openDay(w, QDate(2026, 12, 8));
        auto *tabs = w.findChild<QTabWidget *>();
        QCOMPARE(tabs->tabText(6), QString("Voice"));
        tabs->setCurrentIndex(6);
        auto *tab = w.findChild<VoiceTab *>();
        auto *list = child<QTreeWidget>(w, "voiceList");
        QCOMPARE(list->topLevelItemCount(), 2);
        QTreeWidgetItem *memo = nullptr, *standup = nullptr;
        for (int i = 0; i < 2; i++) {
            QTreeWidgetItem *it = list->topLevelItem(i);
            (it->text(0) == "Standup notes" ? standup : memo) = it;
        }
        QVERIFY(memo && standup);
        QCOMPARE(memo->text(2), QString("0:42"));
        QCOMPARE(standup->text(2), QString("1:35"));
        QVERIFY(memo->text(3).startsWith("Remember to buy milk. And call"));
        QCOMPARE(standup->text(3), QString("—"));
        // corrected by hand: saved beside the recording when leaving it
        list->setCurrentItem(memo);
        auto *text = child<QPlainTextEdit>(w, "voiceText");
        QVERIFY(text->toPlainText().startsWith("Remember to buy milk."));
        text->setPlainText("Remember to buy oat milk.\n\nAnd call the plumber about the kitchen tap.");
        text->document()->setModified(true);
        list->setCurrentItem(standup);
        QCOMPARE(get(dir + "2026-12-06_15-30-12.txt"),
                 QByteArray("Remember to buy oat milk.\n\nAnd call the plumber about the kitchen tap.\n"));
        list->setCurrentItem(memo);
        shot(w, "voice_tab");
        // a new memo: the title, the link the device writes, the text
        const QString name = tab->makeMemo(dir + "2026-12-06_15-30-12.wav");
        QVERIFY(!name.isEmpty());
        QCOMPARE(get(card_ + "/PDA/memos/" + name),
                 QByteArray("Voice memo 2026-12-06_15-30-12\n\n[Voice memo: 2026-12-06_15-30-12 (0:42)]"
                            "(../voice/2026-12-06_15-30-12.wav)\n\nRemember to buy oat milk.\n\nAnd call the "
                            "plumber about the kitchen tap.\n"));
        QString why;
        QVERIFY(Transcribe::readWav(dir + "Standup notes.wav", &why).size() == 95 * 16000);
    }

    // The Device page: the summary the device left on the card (os/devinfo.c), a week of
    // battery history, space, and the card's apps.
    void deviceTab()
    {
        const qint64 now = QDateTime::currentSecsSinceEpoch();
        QByteArray power;
        int pct = 90;
        for (int h = 7 * 24; h >= 0; h -= 3) { // a reading every 3 hours, charged each Sunday
            const qint64 t = now - h * 3600;
            if (h == 4 * 24) {
                power += QByteArray("[") + QByteArray::number(t) + ", 6, " + QByteArray::number(pct) + "], ";
                pct = 100;
                power += QByteArray("[") + QByteArray::number(t + 7200) + ", 7, 100], ";
            }
            power += QByteArray("[") + QByteArray::number(t) + ", 8, " + QByteArray::number(pct) + "], ";
            pct = qMax(5, pct - 1);
        }
        power.chop(2);
        put(card_ + "/PDA/.device.json",
            "{\"format\": 1, \"time\": " + QByteArray::number(now) +
                ", \"name\": \"Ray's Almanac\", \"os\": \"v1.0\", \"api\": 62, \"battery\": {\"percent\": "
                "52, \"mv\": 3800, \"source\": \"battery\", \"charging\": false, \"full\": false, "
                "\"hours_left\": 130}, \"card\": {\"total_kb\": 31154688, \"free_kb\": 20000000}, "
                "\"flash\": {\"total_kb\": 8192, \"free_kb\": 6000}, \"apps\": [{\"id\": \"tally\", "
                "\"name\": \"Tally\", \"version\": \"1.0\", \"native\": false}], \"power\": [" +
                power + "], \"later\": \"a key this version does not know\"}\n");
        DeviceInfo d = DeviceTab::parse(get(card_ + "/PDA/.device.json"));
        QVERIFY(d.valid);
        QCOMPARE(d.name, QString("Ray's Almanac"));
        QCOMPARE(d.percent, 52);
        QCOMPARE(d.apps.size(), 1);
        QVERIFY(d.power.size() > 50);
        QVERIFY(!DeviceTab::parse("{\"name\": \"no format\"}").valid);
        QCOMPARE(DeviceTab::hoursText(130), QString("about 5 days"));
        QCOMPARE(DeviceTab::hoursText(20), QString("about 20 hours"));

        MainWindow w;
        openDay(w, QDate(2026, 12, 8));
        auto *tabs = w.findChild<QTabWidget *>();
        QCOMPARE(tabs->tabText(7), QString("Device"));
        tabs->setCurrentIndex(7);
        auto *tab = w.findChild<DeviceTab *>();
        QVERIFY(tab && tab->info().valid);
        bool saw = false;
        for (QLabel *l : tab->findChildren<QLabel *>()) {
            saw |= l->text().contains("52%") && l->text().contains("about 5 days left");
        }
        QVERIFY(saw);
        // no apps folder on this card: the summary's list
        auto *apps = child<QTreeWidget>(w, "deviceApps");
        QCOMPARE(apps->topLevelItemCount(), 1);
        QCOMPARE(apps->topLevelItem(0)->text(0), QString("Tally"));
        shot(w, "device_tab");
    }
};

QTEST_MAIN(TestWindow)
#include "test_window.moc"
