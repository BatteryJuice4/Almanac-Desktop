// calendartab.h — Date Book (PDA/datebook.ics).
#pragma once

#include <QTime>

#include "tab.h"

class QCalendarWidget;
class QCheckBox;
class QDateEdit;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTimeEdit;
class AlarmEdit;
class RepeatEdit;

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

  private:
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
