// repeatedit.h — how an event repeats, and its reminder, as the device keeps them
// (dbk_event_t in os/firmware/apps/datebook/dbk_db.h). Everything the device's own event
// form can make and more of what its rules hold: every N weeks, several weekdays, the
// second Tuesday, an end date. A rule from another program that the device shows but
// cannot edit stays as it is unless another is chosen.
#pragma once

#include <QDate>
#include <QWidget>

#include "card.h"

class QCheckBox;
class QComboBox;
class QDateEdit;
class QLabel;
class QSpinBox;

class RepeatEdit : public QWidget
{
    Q_OBJECT
  public:
    explicit RepeatEdit(QWidget *parent = nullptr);
    // Shows an event's rule; `e` in local time (dbk_to_local), `until` too.
    void set(const dbk_event_t &e);
    // The event's first date changed: the rule's days move along, as on the device.
    void setDate(const QDate &d);
    // Writes the rule into `e` (local time, its day already set). The day moves on to the
    // first chosen weekday. False if the rule was not changed: `e` is left alone.
    bool apply(dbk_event_t *e) const;
    bool repeats() const;
    void setEditable(bool on);

  signals:
    void changed();

  private:
    void touched();
    void arrange();      // shows the controls this kind of rule needs
    void fillMonthly();  // "on day 12", "on the second Tuesday", "on the last Tuesday"
    void showNext();

    QComboBox *freq_, *monthly_;
    QWidget *details_, *days_, *end_;
    QSpinBox *every_;
    QLabel *unit_, *next_;
    QCheckBox *day_[7]; // Sunday first, as dbk_event_t::wdays
    QCheckBox *ends_;
    QDateEdit *until_;
    dbk_event_t e_{};
    QDate date_;
    bool touched_ = false, filling_ = false, editable_ = true;
};

class AlarmEdit : public QWidget
{
    Q_OBJECT
  public:
    explicit AlarmEdit(QWidget *parent = nullptr);
    void set(int minutes); // before the start, or DBK_NO_ALARM
    int minutes() const;

  signals:
    void changed();

  private:
    QCheckBox *on_;
    QSpinBox *n_;
    QComboBox *unit_;
    QLabel *before_;
};
