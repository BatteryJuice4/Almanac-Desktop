#include "calendartab.h"

#include <QCalendarWidget>
#include <QCheckBox>
#include <QDateEdit>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTextCharFormat>
#include <QTimeEdit>
#include <QVBoxLayout>

#include "card.h"
#include "history.h"
#include "repeatedit.h"
#include "theme.h"

static const int kDayMax = 256; // events listed for one day

static bool isRepeating(const dbk_event_t &e)
{
    return e.freq != DBK_NONE || (e.flags & (DBK_F_CUSTOM | DBK_F_MOVED));
}

static QString minutes(int m)
{
    return QTime(0, 0).addSecs(m * 60).toString(QLocale().timeFormat(QLocale::ShortFormat));
}

// The day to show an event on: its next date from today if it repeats, else its own.
static int32_t dayOf(int i)
{
    dbk_event_t e = *dbk_db_get(i);
    dbk_to_local(&e);
    if (isRepeating(e) && !(e.flags & DBK_F_MOVED)) {
        const int32_t today = toDays(QDate::currentDate());
        const int32_t next = e.day < today ? dbk_next_start(&e, today) : e.day;
        return next == DBK_NO_DAY ? e.day : next;
    }
    return e.day;
}

CalendarTab::CalendarTab(QWidget *parent) : Tab(parent)
{
    banner_ = makeBanner(this);
    cal_ = new QCalendarWidget(this);
    cal_->setGridVisible(true);
    cal_->setObjectName("calendar");
    const auto weekend = [this] { // Qt's plain red is hard to read on the dark look
        QTextCharFormat f;
        f.setForeground(Theme::errorColor());
        cal_->setWeekdayTextFormat(Qt::Saturday, f);
        cal_->setWeekdayTextFormat(Qt::Sunday, f);
    };
    weekend();
    connect(Theme::instance(), &Theme::changed, this, weekend);
    day_ = new QListWidget(this);
    day_->setObjectName("day");

    auto *form = new QWidget(this);
    auto *fl = new QFormLayout(form);
    summary_ = new QLineEdit(form);
    summary_->setObjectName("event-summary");
    date_ = new QDateEdit(form);
    date_->setObjectName("event-date");
    date_->setCalendarPopup(true);
    untimed_ = new QCheckBox(tr("No time (all day)"), form);
    start_ = new QTimeEdit(form);
    end_ = new QTimeEdit(form);
    start_->setObjectName("event-start");
    end_->setObjectName("event-end");
    auto *times = new QHBoxLayout;
    times->addWidget(start_);
    times->addWidget(new QLabel(tr("to"), form));
    times->addWidget(end_);
    endNote_ = new QLabel(tr("the next day"), form);
    times->addWidget(endNote_);
    times->addWidget(untimed_);
    times->addStretch();
    note_ = new QPlainTextEdit(form);
    private_ = new QCheckBox(tr("&Private"), form);
    repeat_ = new RepeatEdit(form);
    alarm_ = new AlarmEdit(form);
    dateLabel_ = new QLabel(tr("Date:"), form);
    zone_ = new QLabel(form);
    zone_->setForegroundRole(QPalette::PlaceholderText);
    fl->addRow(tr("Event:"), summary_);
    fl->addRow(dateLabel_, date_);
    fl->addRow(tr("Time:"), times);
    fl->addRow(QString(), zone_);
    fl->addRow(QString(), alarm_);
    fl->addRow(tr("Repeat:"), repeat_);
    fl->addRow(tr("Note:"), note_);
    fl->addRow(QString(), private_);

    new_ = new QPushButton(tr("&New Event"), this);
    save_ = new QPushButton(tr("&Save"), this);
    save_->setObjectName("event-save");
    delete_ = new QPushButton(tr("&Delete"), this);
    separate_ = new QPushButton(tr("Se&parate This Date"), this);
    separate_->setToolTip(tr("Makes this one date an event of its own, to change it without the others"));
    separate_->setObjectName("event-separate");
    new_->setObjectName("event-new");
    delete_->setObjectName("event-delete");
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(separate_);
    buttons->addStretch();
    buttons->addWidget(new_);
    buttons->addWidget(delete_);
    buttons->addWidget(save_);

    auto *left = new QWidget(this);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->addWidget(cal_);
    ll->addWidget(day_);
    auto *right = new QWidget(this);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(form);
    rl->addLayout(buttons);
    auto *split = new QSplitter(this);
    split->addWidget(left);
    split->addWidget(right);
    split->setStretchFactor(1, 2);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(banner_);
    lay->addWidget(split);

    connect(cal_, &QCalendarWidget::selectionChanged, this, [this] {
        if (saveCurrent()) {
            fillDay();
        }
    });
    connect(cal_, &QCalendarWidget::currentPageChanged, this, [this] { markMonth(); });
    connect(day_, &QListWidget::currentItemChanged, this, [this](QListWidgetItem *it) {
        if (filling_) {
            return;
        }
        int ev = it ? it->data(Qt::UserRole).toInt() : -1;
        if (ev != cur_ && saveCurrent()) {
            show(ev);
        }
    });
    connect(summary_, &QLineEdit::textEdited, this, &CalendarTab::markDirty);
    connect(date_, &QDateEdit::dateChanged, this, [this](const QDate &d) {
        if (!filling_) {
            repeat_->setDate(d);
        }
        markDirty();
    });
    connect(start_, &QTimeEdit::timeChanged, this, [this](const QTime &t) {
        if (!filling_) { // as long as it was
            end_->setTime(end_->time().addSecs(startWas_.secsTo(t)));
        }
        startWas_ = t;
        showEnd();
        markDirty();
    });
    connect(end_, &QTimeEdit::timeChanged, this, [this] {
        showEnd();
        markDirty();
    });
    connect(repeat_, &RepeatEdit::changed, this, [this] {
        dateLabel_->setText(repeat_->repeats() ? tr("First date:") : tr("Date:"));
        markDirty();
    });
    connect(alarm_, &AlarmEdit::changed, this, &CalendarTab::markDirty);
    connect(note_, &QPlainTextEdit::textChanged, this, &CalendarTab::markDirty);
    connect(private_, &QCheckBox::toggled, this, &CalendarTab::markDirty);
    connect(untimed_, &QCheckBox::toggled, this, [this](bool on) {
        start_->setEnabled(!on && !summary_->isReadOnly());
        end_->setEnabled(!on && !summary_->isReadOnly());
        showEnd();
        markDirty();
    });
    connect(new_, &QPushButton::clicked, this, &CalendarTab::newEvent);
    connect(save_, &QPushButton::clicked, this, [this] {
        saved_ = -1;
        if (saveCurrent() && saved_ >= 0 && cur_ != saved_) { // it moved to another day: go along
            {
                QSignalBlocker quiet(cal_);
                cal_->setSelectedDate(fromDays(dayOf(saved_)));
            }
            markMonth();
            fillDay(saved_);
        }
    });
    connect(delete_, &QPushButton::clicked, this, &CalendarTab::deleteEvent);
    connect(separate_, &QPushButton::clicked, this, &CalendarTab::separateDate);
}

// An end before the start is on the next day.
void CalendarTab::showEnd()
{
    endNote_->setVisible(!untimed_->isChecked() && end_->time() < start_->time());
}

void CalendarTab::reveal(const QString &id)
{
    if (!saveCurrent() || Card::instance().use(Card::DateBook) < 0) {
        return;
    }
    const int i = dbk_db_find_uid(id.toUtf8().constData());
    if (i < 0) {
        return;
    }
    {
        QSignalBlocker quiet(cal_);
        cal_->setSelectedDate(fromDays(dayOf(i)));
    }
    markMonth();
    fillDay(i);
}

bool CalendarTab::saveFile(const QString &what)
{
    int r;
    {
        History::Change note(what, {Card::DateBook});
        r = dbk_db_save();
    }
    if (r < 0) {
        QMessageBox::warning(this, tr("Date Book"),
                             tr("Saving PDA/datebook.ics failed (%1).").arg(r));
    }
    return r >= 0;
}

void CalendarTab::markDirty()
{
    if (!filling_) {
        dirty_ = true;
        emit touched();
    }
}

void CalendarTab::activate(bool reload)
{
    int n = Card::instance().use(Card::DateBook, reload);
    if (n < 0) {
        setBanner(banner_, tr("Cannot read the date book (%1).").arg(n));
    } else if (!dbk_db_writable()) {
        setBanner(banner_, tr("PDA/datebook.ics could not be read completely. It is shown "
                              "read-only and will not be overwritten."));
    } else {
        setBanner(banner_, {});
    }
    markMonth();
    fillDay(reload ? -1 : cur_);
    int hidden = 0;
    for (int i = 0; hidesPrivate() && i < n; i++) {
        hidden += (dbk_db_get(i)->flags & DBK_F_PRIVATE) != 0;
    }
    emit status(withHidden(counted(qMax(n, 0) - hidden, tr("1 event"), tr("%1 events")), hidden));
}

bool CalendarTab::leave()
{
    return saveCurrent();
}

void CalendarTab::markMonth()
{
    cal_->setDateTextFormat(QDate(), QTextCharFormat()); // clear
    if (Card::instance().current() != Card::DateBook) {
        return;
    }
    QTextCharFormat busy;
    busy.setFontWeight(QFont::Bold);
    busy.setFontUnderline(true);
    QDate first(cal_->yearShown(), cal_->monthShown(), 1);
    static int16_t idx[kDayMax];
    const bool hide = hidesPrivate();
    for (QDate d = first.addDays(-7); d < first.addMonths(1).addDays(14); d = d.addDays(1)) {
        const int n = dbk_db_day(toDays(d), idx, nullptr, hide ? kDayMax : 1);
        for (int i = 0; i < n; i++) {
            if (!hide || !(dbk_db_get(idx[i])->flags & DBK_F_PRIVATE)) {
                cal_->setDateTextFormat(d, busy);
                break;
            }
        }
    }
}

void CalendarTab::fillDay(int selectEvent)
{
    filling_ = true;
    day_->clear();
    bool ok = Card::instance().current() == Card::DateBook;
    static int16_t idx[kDayMax], start[kDayMax];
    int n = ok ? dbk_db_day(toDays(cal_->selectedDate()), idx, start, kDayMax) : 0;
    QListWidgetItem *sel = nullptr;
    const bool hide = hidesPrivate();
    for (int i = 0; i < n; i++) {
        const dbk_event_t *e = dbk_db_get(idx[i]);
        if (hide && e->flags & DBK_F_PRIVATE) {
            continue;
        }
        QString when = start[i] == DBK_UNTIMED ? QStringLiteral("—") : minutes(start[i]);
        QString text = QString::fromUtf8(dbk_db_text(idx[i], DBK_T_SUMMARY));
        if (isRepeating(*e)) {
            text += QStringLiteral("  ↻");
        }
        auto *it = new QListWidgetItem(when + QStringLiteral("   ") + text, day_);
        it->setData(Qt::UserRole, (int)idx[i]);
        if (idx[i] == selectEvent || !sel) {
            sel = it;
        }
    }
    day_->setCurrentItem(sel);
    filling_ = false;
    show(sel ? sel->data(Qt::UserRole).toInt() : -1);
    new_->setEnabled(ok && dbk_db_writable());
}

void CalendarTab::show(int ev)
{
    filling_ = true;
    cur_ = ev;
    dirty_ = false;
    bool ok = Card::instance().current() == Card::DateBook;
    bool editable = ok && dbk_db_writable();
    bool series = false;
    if (ev >= 0 && ok) {
        dbk_event_t w = *dbk_db_get(ev);
        const int32_t own = w.day;
        dbk_to_local(&w);
        if (w.until != DBK_FOREVER) {
            w.until += w.day - own;
        }
        summary_->setText(QString::fromUtf8(dbk_db_text(ev, DBK_T_SUMMARY)));
        note_->setPlainText(QString::fromUtf8(dbk_db_text(ev, DBK_T_NOTE)));
        date_->setDate(fromDays(w.day));
        untimed_->setChecked(w.start == DBK_UNTIMED);
        start_->setTime(QTime(0, 0).addSecs((w.start == DBK_UNTIMED ? 9 * 60 : w.start) * 60));
        end_->setTime(
            QTime(0, 0).addSecs((w.start == DBK_UNTIMED ? 10 * 60 : (w.end % 1440)) * 60));
        private_->setChecked(w.flags & DBK_F_PRIVATE);
        series = isRepeating(w) && !(w.flags & DBK_F_MOVED);
        repeat_->set(w);
        alarm_->set(w.alarm);
        const QString zone = QString::fromUtf8(dbk_zone_name(&w));
        zone_->setText(w.flags & DBK_F_MOVED ? tr("One date of a repeating event, moved.")
                       : zone.isEmpty()      ? QString()
                                             : tr("Kept in the time zone %1.").arg(zone));
        if (w.flags & DBK_F_LOCKED) {
            editable = false;
            zone_->setText(tr("Its text is too long to edit here: it is kept as it is."));
        }
    } else {
        summary_->clear();
        note_->clear();
        date_->setDate(cal_->selectedDate());
        untimed_->setChecked(false);
        start_->setTime(QTime(9, 0));
        end_->setTime(QTime(10, 0));
        private_->setChecked(false);
        dbk_event_t w{};
        w.day = toDays(cal_->selectedDate());
        w.until = DBK_FOREVER;
        w.interval = 1;
        repeat_->set(w);
        alarm_->set(DBK_NO_ALARM);
        zone_->clear();
    }
    startWas_ = start_->time();
    showEnd();
    const bool moved = ev >= 0 && ok && (dbk_db_get(ev)->flags & DBK_F_MOVED);
    dateLabel_->setText(series ? tr("First date:") : tr("Date:"));
    zone_->setVisible(!zone_->text().isEmpty());
    repeat_->setEditable(editable && !moved);
    alarm_->setEnabled(editable);
    separate_->setVisible(series);
    separate_->setEnabled(editable);
    summary_->setReadOnly(!editable);
    note_->setReadOnly(!editable);
    date_->setEnabled(editable && !(series && (dbk_db_get(ev)->flags & DBK_F_CUSTOM)));
    untimed_->setEnabled(editable);
    start_->setEnabled(editable && !untimed_->isChecked());
    end_->setEnabled(editable && !untimed_->isChecked());
    private_->setEnabled(editable);
    save_->setEnabled(editable);
    delete_->setEnabled(ok && dbk_db_writable() && ev >= 0);
    filling_ = false;
}

bool CalendarTab::saveCurrent()
{
    if (!dirty_ || Card::instance().use(Card::DateBook) < 0 || !dbk_db_writable()) {
        return true;
    }
    QByteArray summary = summary_->text().simplified().toUtf8();
    QByteArray note = note_->toPlainText().toUtf8();
    dirty_ = false;
    if (summary.isEmpty()) {
        if (cur_ < 0 && note.trimmed().isEmpty()) {
            return true; // an empty new event: nothing to keep
        }
        QMessageBox::information(this, tr("Date Book"), tr("An event needs a description."));
        dirty_ = true;
        return false;
    }
    dbk_event_t w{};
    if (cur_ >= 0) {
        w = *dbk_db_get(cur_);
        dbk_to_local(&w);
    } else {
        w.until = DBK_FOREVER;
        w.alarm = DBK_NO_ALARM;
        w.interval = 1;
        w.freq = DBK_NONE;
        w.zone = DBK_ZONE_FLOAT;
    }
    const int32_t was = w.day; // in local time, as everything up to dbk_from_local()
    if (cur_ >= 0 && w.until != DBK_FOREVER) {
        w.until += w.day - dbk_db_get(cur_)->day;
    }
    w.day = toDays(date_->date());
    repeat_->apply(&w);
    if (w.freq != DBK_NONE && !(w.flags & DBK_F_NEWRULE) && w.day != was) {
        w.flags |= DBK_F_NEWRULE; // (the rule's own days may name the old date)
    }
    w.alarm = (int16_t)alarm_->minutes();
    if (untimed_->isChecked()) {
        if (w.start != DBK_UNTIMED) {
            w.span = 1;
        }
        w.start = DBK_UNTIMED;
        w.end = 0;
    } else {
        int s = start_->time().hour() * 60 + start_->time().minute();
        int e = end_->time().hour() * 60 + end_->time().minute();
        w.start = (int16_t)s;
        w.end = (int16_t)(e < s ? e + 1440 : e);
        w.span = 1;
    }
    if (private_->isChecked()) {
        w.flags |= DBK_F_PRIVATE;
    } else {
        w.flags &= (uint8_t)~DBK_F_PRIVATE;
    }
    int at = cur_;
    if (cur_ >= 0) {
        dbk_event_t *e = dbk_db_get(cur_);
        const int32_t local = w.day;
        dbk_from_local(&w); // back to the event's own zone
        const int32_t k = w.day - local; // a day apart there: the rule's days are too
        if (w.until != DBK_FOREVER) {
            w.until += k;
        }
        if (k && w.flags & DBK_F_NEWRULE && w.wdays &&
            (w.freq == DBK_WEEKLY || (w.freq == DBK_MONTHLY && w.mweek))) {
            const int by = ((k % 7) + 7) % 7;
            w.wdays = (uint8_t)(((w.wdays << by) | (w.wdays >> (7 - by))) & 0x7f);
        }
        uint32_t text = e->text;
        uint8_t keep = e->flags & DBK_F_LOCKED;
        *e = w;
        e->text = text;
        e->flags = (uint8_t)(e->flags | keep | DBK_F_DIRTY);
        if (!dbk_db_set_text(cur_, summary.constData(), note.constData())) {
            QMessageBox::warning(this, tr("Date Book"), tr("Not enough memory for this change."));
            return false;
        }
    } else if ((at = dbk_db_add(&w, summary.constData(), note.constData())) < 0) {
        QMessageBox::warning(this, tr("Date Book"), tr("The date book is full."));
        return false;
    }
    if (!saveFile(cur_ < 0 ? tr("New Event") : tr("Change to \"%1\"").arg(summary_->text().simplified().left(40)))) {
        return false;
    }
    saved_ = at;
    markMonth();
    QListWidgetItem *picked = day_->currentItem();
    int pickedEv = picked ? picked->data(Qt::UserRole).toInt() : at;
    fillDay(pickedEv == cur_ || pickedEv < 0 ? at : pickedEv);
    return true;
}

void CalendarTab::newEvent()
{
    if (!saveCurrent()) {
        return;
    }
    filling_ = true;
    day_->setCurrentItem(nullptr);
    filling_ = false;
    show(-1);
    summary_->setFocus();
}

// Where the date of the event shown on `day` starts (an all-day one may last several).
static int32_t startOf(const dbk_event_t &e, int32_t day)
{
    for (int k = 0; e.start == DBK_UNTIMED && k < e.span; k++) {
        if (dbk_starts_on(&e, day - k)) {
            return day - k;
        }
    }
    return day;
}

void CalendarTab::separateDate()
{
    if (cur_ < 0 || !saveCurrent() || cur_ < 0) {
        return;
    }
    const dbk_event_t e = *dbk_db_get(cur_);
    const int32_t day = startOf(e, toDays(cal_->selectedDate()));
    const QByteArray summary(dbk_db_text(cur_, DBK_T_SUMMARY)), note(dbk_db_text(cur_, DBK_T_NOTE));
    dbk_event_t w = e;
    dbk_to_local(&w);
    w.day = day;
    w.freq = DBK_NONE;
    w.interval = 1;
    w.wdays = 0;
    w.mweek = 0;
    w.until = DBK_FOREVER;
    w.flags &= DBK_F_PRIVATE;
    w.zone = DBK_ZONE_FLOAT;
    if (!dbk_db_exclude(cur_, day)) {
        QMessageBox::warning(this, tr("Date Book"), tr("Not enough memory for this change."));
        return;
    }
    const int at = dbk_db_add(&w, summary.constData(), note.constData());
    if (at < 0) {
        QMessageBox::warning(this, tr("Date Book"), tr("The date book is full."));
        Card::instance().use(Card::DateBook, true); // without the exclusion
        fillDay();
        return;
    }
    saveFile(tr("Separate a Date of \"%1\"").arg(QString::fromUtf8(summary).left(40)));
    markMonth();
    fillDay(at);
    emit status(tr("This date is an event of its own now. The others stay as they are."));
}

void CalendarTab::deleteEvent()
{
    if (cur_ < 0 || Card::instance().use(Card::DateBook) < 0) {
        return;
    }
    const dbk_event_t e = *dbk_db_get(cur_);
    const QString what = QString::fromUtf8(dbk_db_text(cur_, DBK_T_SUMMARY));
    const QDate day = cal_->selectedDate();
    bool one = false;
    if (isRepeating(e) && !(e.flags & DBK_F_MOVED)) {
        QMessageBox box(QMessageBox::Question, tr("Date Book"),
                        tr("\"%1\" repeats. Delete only %2, or every date?")
                            .arg(what, QLocale().toString(day, QLocale::ShortFormat)),
                        QMessageBox::Cancel, this);
        QPushButton *oneB = box.addButton(tr("This Date"), QMessageBox::AcceptRole);
        QPushButton *allB = box.addButton(tr("Every Date"), QMessageBox::DestructiveRole);
        box.setDefaultButton(oneB);
        box.exec();
        if (box.clickedButton() != oneB && box.clickedButton() != allB) {
            return;
        }
        one = box.clickedButton() == oneB;
    } else if (QMessageBox::question(this, tr("Date Book"), tr("Delete \"%1\"?").arg(what)) != QMessageBox::Yes) {
        return;
    }
    if (one) {
        dbk_db_exclude(cur_, startOf(e, toDays(day)));
    } else {
        dbk_db_remove(cur_);
    }
    dirty_ = false;
    saveFile(one ? tr("Delete a Date of \"%1\"").arg(what.left(40)) : tr("Delete \"%1\"").arg(what.left(40)));
    cur_ = -1;
    markMonth();
    fillDay();
}
