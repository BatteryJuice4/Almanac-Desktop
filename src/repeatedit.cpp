#include "repeatedit.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include "theme.h"

static const int kCustom = -1; // the first choice, for a rule the device only shows

static int weekday(const QDate &d)
{
    return d.dayOfWeek() % 7; // 0 = Sunday, as the device counts them
}

static QWidget *row(QWidget *parent, const QList<QWidget *> &items)
{
    auto *w = new QWidget(parent);
    auto *l = new QHBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    for (QWidget *i : items) {
        l->addWidget(i);
    }
    l->addStretch();
    return w;
}

RepeatEdit::RepeatEdit(QWidget *parent) : QWidget(parent)
{
    freq_ = new QComboBox(this);
    freq_->setObjectName("repeat-freq");
    every_ = new QSpinBox(this);
    every_->setObjectName("repeat-every");
    every_->setRange(1, 255);
    unit_ = new QLabel(this);
    monthly_ = new QComboBox(this);
    monthly_->setObjectName("repeat-monthly");
    monthly_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    QList<QWidget *> boxes;
    const QLocale loc;
    for (int i = 0; i < 7; i++) {
        day_[i] = new QCheckBox(loc.dayName(i ? i : 7, QLocale::ShortFormat), this);
        day_[i]->setObjectName(QString("repeat-day%1").arg(i));
        connect(day_[i], &QCheckBox::toggled, this, &RepeatEdit::touched);
    }
    for (int i = 0; i < 7; i++) {
        boxes << day_[(loc.firstDayOfWeek() + i) % 7];
    }
    days_ = row(this, boxes);
    details_ = row(this, {new QLabel(tr("Every"), this), every_, unit_, monthly_});
    ends_ = new QCheckBox(tr("Ends on"), this);
    ends_->setObjectName("repeat-ends");
    until_ = new QDateEdit(this);
    until_->setObjectName("repeat-until");
    until_->setCalendarPopup(true);
    end_ = row(this, {ends_, until_});
    next_ = new QLabel(this);
    next_->setObjectName("repeat-next");
    next_->setWordWrap(true);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    auto *top = new QHBoxLayout;
    top->addWidget(freq_);
    top->addWidget(details_, 1);
    lay->addLayout(top);
    lay->addWidget(days_);
    lay->addWidget(end_);
    lay->addWidget(next_);

    connect(freq_, &QComboBox::currentIndexChanged, this, [this] {
        if (filling_) {
            return;
        }
        if (freq_->currentData().toInt() == DBK_WEEKLY) { // on the event's own weekday
            bool any = false;
            for (auto *d : day_) {
                any |= d->isChecked();
            }
            if (!any) {
                QSignalBlocker quiet(day_[weekday(date_)]);
                day_[weekday(date_)]->setChecked(true);
            }
        }
        arrange();
        touched();
    });
    connect(every_, &QSpinBox::valueChanged, this, [this] {
        arrange();
        touched();
    });
    connect(monthly_, &QComboBox::currentIndexChanged, this, &RepeatEdit::touched);
    connect(ends_, &QCheckBox::toggled, this, [this](bool on) {
        until_->setEnabled(on && editable_);
        touched();
    });
    connect(until_, &QDateEdit::dateChanged, this, &RepeatEdit::touched);
}

void RepeatEdit::set(const dbk_event_t &e)
{
    filling_ = true;
    e_ = e;
    date_ = fromDays(e.day);
    touched_ = false;
    const bool custom = e.flags & DBK_F_CUSTOM;
    freq_->clear();
    if (custom) {
        char rule[200];
        dbk_rule_text(&e, rule, sizeof(rule));
        freq_->addItem(tr("As it is: %1").arg(QString::fromUtf8(rule)), kCustom);
    }
    freq_->addItem(tr("Does not repeat"), DBK_NONE);
    freq_->addItem(tr("Daily"), DBK_DAILY);
    freq_->addItem(tr("Weekly"), DBK_WEEKLY);
    freq_->addItem(tr("Monthly"), DBK_MONTHLY);
    freq_->addItem(tr("Yearly"), DBK_YEARLY);
    freq_->setCurrentIndex(freq_->findData(custom ? kCustom : int(e.freq)));
    every_->setValue(custom || !e.interval ? 1 : e.interval);
    const bool weekly = !custom && e.freq == DBK_WEEKLY;
    const unsigned mask = weekly ? (e.wdays ? e.wdays : 1u << weekday(date_)) : 0;
    for (int i = 0; i < 7; i++) {
        day_[i]->setChecked(mask & (1u << i));
    }
    fillMonthly();
    if (!custom && e.freq == DBK_MONTHLY && e.mweek) {
        int at = monthly_->findData(int(e.mweek));
        if (at < 0) { // not what its own first date says: shown as it is
            monthly_->addItem(tr("on another weekday"), int(e.mweek));
            at = monthly_->count() - 1;
            monthly_->setItemData(at, int(e.wdays), Qt::UserRole + 1);
        }
        monthly_->setCurrentIndex(at);
    }
    const bool ends = !custom && e.freq != DBK_NONE && e.until != DBK_FOREVER;
    ends_->setChecked(ends);
    until_->setDate(ends ? fromDays(e.until) : date_.addYears(1));
    until_->setEnabled(ends && editable_);
    filling_ = false;
    arrange();
    showNext();
}

void RepeatEdit::fillMonthly()
{
    QSignalBlocker quiet(monthly_);
    const int was = monthly_->count() ? monthly_->currentData().toInt() : 0;
    const QString day = QLocale().dayName(date_.dayOfWeek());
    const QStringList nth = {tr("first"), tr("second"), tr("third"), tr("fourth"), tr("fifth")};
    const int week = (date_.day() - 1) / 7 + 1;
    monthly_->clear();
    monthly_->addItem(tr("on day %1").arg(date_.day()), 0);
    monthly_->addItem(tr("on the %1 %2").arg(nth[week - 1], day), week);
    if (date_.day() + 7 > date_.daysInMonth()) {
        monthly_->addItem(tr("on the last %1").arg(day), -1);
    }
    int at = monthly_->findData(was);
    if (at < 0) {
        at = was ? 1 : 0; // still by weekday, of another week
    }
    monthly_->setCurrentIndex(at);
}

void RepeatEdit::setDate(const QDate &d)
{
    if (!d.isValid() || d == date_) {
        return;
    }
    const int shift = int(((date_.daysTo(d) % 7) + 7) % 7);
    date_ = d;
    e_.day = toDays(d);
    filling_ = true;
    bool was[7];
    for (int i = 0; i < 7; i++) {
        was[i] = day_[i]->isChecked();
    }
    for (int i = 0; i < 7; i++) {
        day_[(i + shift) % 7]->setChecked(was[i]);
    }
    fillMonthly();
    filling_ = false;
    const int f = freq_->currentData().toInt();
    touched_ = touched_ || f > DBK_NONE; // written anew, as the device does
    showNext();
}

bool RepeatEdit::repeats() const
{
    return freq_->currentData().toInt() != DBK_NONE;
}

bool RepeatEdit::apply(dbk_event_t *e) const
{
    const int f = freq_->currentData().toInt();
    if (!touched_ || f == kCustom) {
        return false;
    }
    e->freq = uint8_t(f);
    e->interval = uint8_t(f == DBK_NONE ? 1 : every_->value());
    e->until = f != DBK_NONE && ends_->isChecked() ? toDays(until_->date()) : DBK_FOREVER;
    e->wdays = 0;
    e->mweek = 0;
    if (f == DBK_WEEKLY) {
        for (int i = 0; i < 7; i++) {
            e->wdays |= uint8_t(day_[i]->isChecked() ? 1u << i : 0);
        }
        if (!e->wdays) {
            e->wdays = uint8_t(1u << weekday(fromDays(e->day)));
        }
        while (!(e->wdays & (1u << weekday(fromDays(e->day))))) {
            e->day++; // the first date is one of its days
        }
    } else if (f == DBK_MONTHLY && monthly_->currentData().toInt()) {
        e->mweek = int8_t(monthly_->currentData().toInt());
        const QVariant other = monthly_->currentData(Qt::UserRole + 1);
        e->wdays = uint8_t(other.isValid() ? other.toInt() : 1 << weekday(fromDays(e->day)));
    }
    if (e->until != DBK_FOREVER && e->until < e->day) {
        e->until = e->day;
    }
    e->flags = uint8_t((e->flags & ~DBK_F_CUSTOM) | DBK_F_NEWRULE);
    return true;
}

void RepeatEdit::setEditable(bool on)
{
    editable_ = on;
    for (QWidget *w : {static_cast<QWidget *>(freq_), details_, days_, end_}) {
        w->setEnabled(on);
    }
    until_->setEnabled(on && ends_->isChecked());
}

void RepeatEdit::touched()
{
    if (filling_) {
        return;
    }
    touched_ = true;
    showNext();
    emit changed();
}

void RepeatEdit::arrange()
{
    const int f = freq_->currentData().toInt(), n = every_->value();
    details_->setVisible(f > DBK_NONE);
    days_->setVisible(f == DBK_WEEKLY);
    monthly_->setVisible(f == DBK_MONTHLY);
    end_->setVisible(f > DBK_NONE);
    unit_->setText(f == DBK_DAILY     ? (n == 1 ? tr("day") : tr("days"))
                   : f == DBK_WEEKLY  ? (n == 1 ? tr("week, on") : tr("weeks, on"))
                   : f == DBK_MONTHLY ? (n == 1 ? tr("month") : tr("months"))
                                      : (n == 1 ? tr("year") : tr("years")));
}

// The next dates, worked out by the device's own code: what it will show.
void RepeatEdit::showNext()
{
    dbk_event_t e = e_;
    apply(&e);
    QStringList dates;
    if (repeats()) {
        int32_t from = qMax(e.day, toDays(QDate::currentDate()));
        for (int i = 0; i < 4; i++) {
            int32_t d = dbk_next_start(&e, from);
            if (d == DBK_NO_DAY) {
                break;
            }
            dates << QLocale().toString(fromDays(d), "ddd d MMM yyyy");
            from = d + 1;
        }
    }
    QPalette p = palette();
    p.setColor(QPalette::WindowText, Theme::dimColor());
    next_->setPalette(p);
    next_->setVisible(repeats());
    next_->setText(dates.isEmpty() ? tr("No more dates.") : tr("Next: %1").arg(dates.join(", ")));
}

// ---- The reminder ------------------------------------------------------------------------

AlarmEdit::AlarmEdit(QWidget *parent) : QWidget(parent)
{
    on_ = new QCheckBox(tr("Alarm"), this);
    on_->setObjectName("alarm-on");
    n_ = new QSpinBox(this);
    n_->setObjectName("alarm-n");
    unit_ = new QComboBox(this);
    unit_->setObjectName("alarm-unit");
    unit_->addItem(tr("minutes"), 1);
    unit_->addItem(tr("hours"), 60);
    unit_->addItem(tr("days"), 1440);
    before_ = new QLabel(tr("before"), this);
    auto *l = new QHBoxLayout(this);
    l->setContentsMargins(0, 0, 0, 0);
    for (QWidget *w : {static_cast<QWidget *>(on_), static_cast<QWidget *>(n_),
                       static_cast<QWidget *>(unit_), static_cast<QWidget *>(before_)}) {
        l->addWidget(w);
    }
    l->addStretch();
    set(DBK_NO_ALARM);
    const auto show = [this] {
        n_->setEnabled(on_->isChecked());
        unit_->setEnabled(on_->isChecked());
    };
    connect(on_, &QCheckBox::toggled, this, [this, show] {
        show();
        emit changed();
    });
    connect(n_, &QSpinBox::valueChanged, this, &AlarmEdit::changed);
    connect(unit_, &QComboBox::currentIndexChanged, this, [this] {
        n_->setMaximum(INT16_MAX / unit_->currentData().toInt()); // the device's limit
        emit changed();
    });
}

void AlarmEdit::set(int minutes)
{
    const bool on = minutes >= 0;
    const int unit = !on || minutes == 0 || minutes % 60 ? 1 : minutes % 1440 ? 60 : 1440;
    QSignalBlocker a(on_), b(n_), c(unit_);
    on_->setChecked(on);
    unit_->setCurrentIndex(unit_->findData(unit));
    n_->setRange(0, INT16_MAX / unit);
    n_->setValue(on ? minutes / unit : 10);
    n_->setEnabled(on);
    unit_->setEnabled(on);
}

int AlarmEdit::minutes() const
{
    return on_->isChecked() ? n_->value() * unit_->currentData().toInt() : DBK_NO_ALARM;
}
