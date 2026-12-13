// calendartab.h — Date Book (PDA/datebook.ics).
#pragma once

#include <QTime>

#include "card.h"
#include "tab.h"
#include "weekview.h"

class QCalendarWidget;
class QCheckBox;
class QDateEdit;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTimeEdit;
class AlarmEdit;
class QSplitter;
class QToolButton;
class RepeatEdit;

// The birthdays shown on a day (private ones only if those are shown), and "Ada turns 36".
QList<bday_t> birthdaysOn(int32_t day);
QString birthdayText(const bday_t &b, int32_t day);

// What the week (and print) shows on `days` days from `first`.
QList<WeekItem> weekItems(const QDate &first, int days);

class CalendarTab : public Tab
{
    Q_OBJECT
  public:
    explicit CalendarTab(QWidget *parent = nullptr);
    void activate(bool reload) override;
    bool leave() override;
    void reveal(const QString &id) override;
    bool edited() const override
    {
        return dirty_;
    }

    // The week with hours instead of the day's list (kept for the next start).
    void setWeek(bool on);
    bool showsWeek() const
    {
        return inWeek_;
    }
    QDate day() const; // the one chosen

  signals:
    void todoPicked(const QString &id); // a to-do in the week

  private:
    void fillWeek();
    void moveEvent(int ev, const QDate &from, const QDate &to, int start, int end);
    void goTo(const QDate &d);
    bool makeSeparate(const QDate &shown);
    void fillDay(int selectEvent = -1);
    void markMonth();
    void show(int ev);
    bool saveCurrent();
    void newEvent();
    void deleteEvent();
    void separateDate();
    bool saveFile(const QString &what);
    void showEnd();
    void markDirty();

    QLabel *banner_;
    QCalendarWidget *cal_;
    QListWidget *day_;
    WeekView *week_;
    QWidget *left_, *form_, *weekSide_;
    QSplitter *split_;
    QToolButton *dayB_, *weekB_;
    QLabel *weekTitle_;
    bool inWeek_ = false;
    QLineEdit *summary_;
    QDateEdit *date_;
    QCheckBox *untimed_;
    QTimeEdit *start_, *end_;
    QPlainTextEdit *note_;
    QCheckBox *private_;
    QLabel *dateLabel_, *endNote_, *zone_;
    RepeatEdit *repeat_;
    AlarmEdit *alarm_;
    QPushButton *new_, *save_, *delete_, *separate_;
    QTime startWas_; // the end moves along with the start
    int cur_ = -1; // event shown, -1 = a new one
    int saved_ = -1; // the event saveCurrent() saved
    bool dirty_ = false;
    bool filling_ = false;
};
