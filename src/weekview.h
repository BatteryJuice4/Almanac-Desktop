// weekview.h — a week of the date book with the hours down the side (user, 2026-12-12): events are
// dragged to another time or day, their lower edge to another end, and an empty place is double-
// clicked for a new one. All-day events, birthdays and to-dos that are due stand at the top.
//
// It only shows and asks: CalendarTab changes the date book.
#pragma once

#include <QAbstractScrollArea>
#include <QDate>
#include <QList>

struct WeekItem {
    enum Kind { Event, Todo, Birthday } kind = Event;
    int ev = -1;   // the event's number in the date book
    QString id;    // a to-do's
    QString text;
    int day = 0;   // 0..6 in the week
    int start = -1, end = 0; // minutes after midnight; -1: at the top
    bool repeats = false, movable = true, late = false;
};

class WeekView : public QAbstractScrollArea
{
    Q_OBJECT
  public:
    explicit WeekView(QWidget *parent = nullptr);
    void setWeek(const QDate &first, const QList<WeekItem> &items);
    void setSelected(int ev, const QDate &day); // -1: none
    QDate first() const
    {
        return first_;
    }
    const QList<WeekItem> &items() const
    {
        return items_;
    }
    QRect rectOf(int item) const; // in the viewport; empty if it isn't shown
    QPoint pointAt(int day, int minute) const;
    static QDate weekOf(const QDate &d); // its first day, by the computer's language settings

  signals:
    void picked(int ev, const QDate &day);
    void opened(int ev); // double-clicked
    void todoPicked(const QString &id);
    void added(const QDate &day, int start); // -1: all day
    void moved(int ev, const QDate &from, const QDate &to, int start, int end); // start -1: all day
    void turned(int weeks); // the wheel with Ctrl, or the arrow keys

  protected:
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
    bool viewportEvent(QEvent *e) override; // tooltips

  private:
    struct Place {
        int lane = 0, lanes = 1; // beside others at the same time
    };
    void arrange();
    void measure();
    int gutter() const;
    int dayAt(int x) const;
    int minuteAt(int y) const;
    QRect column(int day) const;
    int itemAt(const QPoint &p, bool *edge = nullptr) const;
    QRect timed(int day, int start, int end, const Place &p) const;
    void drawItem(QPainter &p, const QRect &r, const WeekItem &it, bool selected) const;

    QDate first_, selectedDay_;
    QList<WeekItem> items_;
    QList<Place> places_;
    int top_ = 0;    // the height of the headings and what stands at the top
    int rows_ = 0;   // lines at the top
    int selected_ = -1;
    // dragging
    int drag_ = -1, dragDay_ = 0, dragStart_ = 0, dragEnd_ = 0, grab_ = 0;
    bool resizing_ = false, moving_ = false;
    QPoint from_;
};
