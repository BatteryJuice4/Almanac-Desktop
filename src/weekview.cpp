// weekview.cpp — see weekview.h.
#include "weekview.h"

#include <QApplication>
#include <QHelpEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QTextOption>
#include <QTime>
#include <QToolTip>

namespace
{
const int kHour = 44;    // pixels
const int kSnap = 15;    // minutes
const int kTopRows = 4;  // at most this many lines at the top; the rest is counted
const int kEdge = 6;     // of an event, to drag its end

QString clock(int minute)
{
    return QLocale().toString(QTime(0, 0).addSecs((minute % 1440) * 60), QLocale::ShortFormat);
}
} // namespace

WeekView::WeekView(QWidget *parent) : QAbstractScrollArea(parent)
{
    setObjectName("week");
    setFocusPolicy(Qt::StrongFocus);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setMinimumWidth(420);
    viewport()->setMouseTracking(true);
    setWeek(weekOf(QDate::currentDate()), {});
    verticalScrollBar()->setValue(7 * kHour + kHour / 2);
}

QDate WeekView::weekOf(const QDate &d)
{
    const int back = (d.dayOfWeek() - int(QLocale().firstDayOfWeek()) + 7) % 7;
    return d.addDays(-back);
}

void WeekView::setWeek(const QDate &first, const QList<WeekItem> &items)
{
    first_ = first;
    items_ = items;
    drag_ = -1;
    moving_ = resizing_ = false;
    arrange();
    measure();
    viewport()->update();
}

void WeekView::setSelected(int ev, const QDate &day)
{
    selected_ = ev;
    selectedDay_ = day;
    viewport()->update();
}

// Events at the same time stand beside each other.
void WeekView::arrange()
{
    places_ = QList<Place>(items_.size());
    int most = 0;
    for (int d = 0; d < 7; d++) {
        QList<int> day;
        int line = 0;
        for (int i = 0; i < items_.size(); i++) {
            if (items_[i].day == d && items_[i].start >= 0) {
                day << i;
            } else if (items_[i].day == d) {
                places_[i].lane = line++;
            }
        }
        most = qMax(most, line);
        std::stable_sort(day.begin(), day.end(), [this](int a, int b) {
            return items_[a].start != items_[b].start ? items_[a].start < items_[b].start : items_[a].end > items_[b].end;
        });
        QList<int> ends, group; // the lanes' ends; the events that touch one another
        int until = -1;
        const auto close = [&] {
            for (int i : group) {
                places_[i].lanes = int(ends.size());
            }
            group.clear();
            ends.clear();
        };
        for (int i : day) {
            const int start = items_[i].start, end = qMax(items_[i].end, start + 25); // as tall as it is drawn
            if (start >= until) {
                close();
            }
            int lane = 0;
            while (lane < ends.size() && ends[lane] > start) {
                lane++;
            }
            if (lane == ends.size()) {
                ends << end;
            } else {
                ends[lane] = end;
            }
            places_[i].lane = lane;
            group << i;
            until = qMax(until, end);
        }
        close();
    }
    rows_ = qMin(most, kTopRows);
}

void WeekView::measure()
{
    const int line = fontMetrics().height();
    top_ = 2 * line + 10 + rows_ * (line + 4) + 4;
    verticalScrollBar()->setRange(0, qMax(0, 24 * kHour - (viewport()->height() - top_)));
    verticalScrollBar()->setPageStep(qMax(kHour, viewport()->height() - top_));
    verticalScrollBar()->setSingleStep(kHour / 2);
}

void WeekView::resizeEvent(QResizeEvent *)
{
    measure();
}

int WeekView::gutter() const
{
    return fontMetrics().horizontalAdvance(clock(12 * 60 + 30)) + 12;
}

QRect WeekView::column(int day) const
{
    const int g = gutter(), w = viewport()->width() - g;
    const int l = g + w * day / 7, r = g + w * (day + 1) / 7;
    return QRect(l, 0, r - l, viewport()->height());
}

int WeekView::dayAt(int x) const
{
    const int g = gutter(), w = qMax(1, viewport()->width() - g);
    return qBound(0, (x - g) * 7 / w, 6);
}

int WeekView::minuteAt(int y) const
{
    return (y - top_ + verticalScrollBar()->value()) * 60 / kHour;
}

QPoint WeekView::pointAt(int day, int minute) const
{
    return QPoint(column(day).center().x(), top_ + minute * kHour / 60 - verticalScrollBar()->value());
}

QRect WeekView::timed(int day, int start, int end, const Place &p) const
{
    const QRect c = column(day).adjusted(2, 0, -4, 0);
    const int y0 = pointAt(day, start).y(), y1 = pointAt(day, qMin(end, 1440)).y();
    const int w = c.width() / p.lanes;
    return QRect(c.left() + p.lane * w, y0 + 1, w - (p.lanes > 1 ? 2 : 0), qMax(y1 - y0 - 1, fontMetrics().height() + 1));
}

QRect WeekView::rectOf(int i) const
{
    const WeekItem &it = items_[i];
    if (it.start >= 0) {
        return timed(it.day, it.start, it.end, places_[i]);
    }
    const int line = fontMetrics().height();
    if (places_[i].lane >= kTopRows) {
        return QRect();
    }
    const QRect c = column(it.day);
    return QRect(c.left() + 2, 2 * line + 10 + places_[i].lane * (line + 4), c.width() - 6, line + 2);
}

int WeekView::itemAt(const QPoint &p, bool *edge) const
{
    for (int i = int(items_.size()) - 1; i >= 0; i--) {
        const QRect r = rectOf(i);
        if ((items_[i].start >= 0) != (p.y() < top_) && r.contains(p)) {
            if (edge) {
                *edge = items_[i].start >= 0 && items_[i].movable && items_[i].end <= 1440 && p.y() > r.bottom() - kEdge;
            }
            return i;
        }
    }
    return -1;
}

void WeekView::drawItem(QPainter &p, const QRect &r, const WeekItem &it, bool selected) const
{
    const QPalette &pal = palette();
    QColor fill = pal.color(QPalette::Highlight), text = pal.color(QPalette::Text);
    if (it.kind != WeekItem::Event) {
        fill = pal.color(QPalette::Mid);
    }
    const QColor bar = fill;
    if (selected) {
        text = pal.color(QPalette::HighlightedText);
    } else { // a tint of it on the page
        const QColor base = pal.color(QPalette::Base);
        const auto mix = [](int a, int b) { return (a * 30 + b * 70) / 100; };
        fill = QColor(mix(fill.red(), base.red()), mix(fill.green(), base.green()), mix(fill.blue(), base.blue()));
    }
    p.fillRect(r, fill);
    p.fillRect(QRect(r.left(), r.top(), 3, r.height()), bar);
    const QRect in = r.adjusted(6, 0, -2, 0);
    QString t = it.kind == WeekItem::Todo ? QStringLiteral("☐ ") + it.text : it.text;
    if (it.repeats) {
        t += QStringLiteral(" ↻");
    }
    if (it.late) {
        QFont f = font();
        f.setBold(true);
        p.setFont(f);
    }
    p.setPen(text);
    const int line = fontMetrics().height();
    if (r.height() < 2 * line) {
        p.drawText(in, Qt::AlignVCenter | Qt::TextSingleLine, p.fontMetrics().elidedText(t, Qt::ElideRight, in.width()));
    } else {
        p.save();
        p.setClipRect(r, Qt::IntersectClip);
        QTextOption wrap(Qt::AlignTop);
        wrap.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        p.drawText(QRectF(in.adjusted(0, 2, 0, 0)), t + "\n" + clock(it.start), wrap);
        p.restore();
    }
    p.setFont(font());
}

void WeekView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    const QPalette &pal = palette();
    const int w = viewport()->width(), h = viewport()->height(), g = gutter(), line = fontMetrics().height();
    const QDate today = QDate::currentDate();
    QColor rule = pal.color(QPalette::Text), dim = pal.color(QPalette::PlaceholderText), tint = pal.color(QPalette::Highlight);
    rule.setAlpha(40);
    tint.setAlpha(22);
    p.fillRect(viewport()->rect(), pal.color(QPalette::Base));
    const int now = int(first_.daysTo(today));

    // the hours
    p.setClipRect(0, top_, w, h - top_);
    if (now >= 0 && now < 7) {
        p.fillRect(column(now), tint);
    }
    for (int hour = 0; hour <= 24; hour++) {
        const int y = pointAt(0, hour * 60).y();
        p.setPen(rule);
        p.drawLine(g, y, w, y);
        if (hour < 24) {
            p.setPen(dim);
            p.drawText(QRect(0, y + 1, g - 6, line), Qt::AlignRight, clock(hour * 60));
        }
    }
    for (int i = 0; i < items_.size(); i++) {
        if (items_[i].start >= 0 && !(moving_ && i == drag_)) {
            drawItem(p, rectOf(i), items_[i],
                     items_[i].ev == selected_ && first_.addDays(items_[i].day) == selectedDay_);
        }
    }
    if (now >= 0 && now < 7) {
        const QTime t = QTime::currentTime();
        const QRect c = column(now);
        p.setPen(QPen(QColor(0xe0, 0x50, 0x50), 2));
        const int y = pointAt(now, t.hour() * 60 + t.minute()).y();
        p.drawLine(c.left(), y, c.right(), y);
    }
    if (moving_ && items_[drag_].start >= 0) {
        WeekItem it = items_[drag_];
        it.start = dragStart_;
        it.end = dragEnd_;
        it.text += "  " + clock(dragStart_) + QStringLiteral("–") + clock(dragEnd_);
        drawItem(p, timed(dragDay_, dragStart_, dragEnd_, Place()), it, true);
    }

    // the headings
    p.setClipping(false);
    p.fillRect(0, 0, w, top_, pal.color(QPalette::Window));
    for (int d = 0; d < 7; d++) {
        const QDate day = first_.addDays(d);
        const QRect c = column(d);
        if (d == now) {
            p.fillRect(QRect(c.left(), 0, c.width(), 2 * line + 6), pal.color(QPalette::Highlight));
        }
        p.setPen(pal.color(d == now ? QPalette::HighlightedText : QPalette::WindowText));
        p.drawText(QRect(c.left(), 2, c.width(), line), Qt::AlignCenter, QLocale().dayName(day.dayOfWeek(), QLocale::ShortFormat));
        QFont f = font();
        f.setBold(true);
        p.setFont(f);
        p.drawText(QRect(c.left(), 2 + line, c.width(), line), Qt::AlignCenter, QString::number(day.day()));
        p.setFont(font());
        p.setPen(rule);
        p.drawLine(c.left(), 0, c.left(), h);
        int more = 0;
        for (int i = 0; i < items_.size(); i++) {
            more += items_[i].day == d && items_[i].start < 0 && places_[i].lane >= kTopRows - 1;
        }
        for (int i = 0; i < items_.size(); i++) {
            const WeekItem &it = items_[i];
            if (it.day != d || it.start >= 0 || places_[i].lane >= kTopRows) {
                continue;
            }
            if (more > 1 && places_[i].lane == kTopRows - 1) { // the last line says how many more
                p.setPen(dim);
                p.drawText(rectOf(i), Qt::AlignCenter, tr("%1 more").arg(more));
            } else {
                drawItem(p, rectOf(i), it, it.kind == WeekItem::Event && it.ev == selected_ && day == selectedDay_);
            }
        }
    }
    if (moving_ && items_[drag_].start < 0) {
        drawItem(p, rectOf(drag_).translated(column(dragDay_).left() - column(items_[drag_].day).left(), 0), items_[drag_], true);
    }
    p.setPen(rule);
    p.drawLine(0, top_ - 1, w, top_ - 1);
}

void WeekView::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton) {
        return;
    }
    const QPoint at = e->position().toPoint();
    bool edge = false;
    const int i = itemAt(at, &edge);
    drag_ = -1;
    if (i < 0) {
        return;
    }
    const WeekItem it = items_[i]; // (picking it may fill the week again)
    if (it.kind == WeekItem::Todo) {
        emit todoPicked(it.id);
        return;
    }
    if (it.kind == WeekItem::Birthday) {
        return;
    }
    emit picked(it.ev, first_.addDays(it.day));
    if (it.ev != selected_ || !it.movable) {
        return; // (it could not be left: what is being edited has no text)
    }
    for (int k = 0; k < items_.size(); k++) {
        if (items_[k].kind == it.kind && items_[k].ev == it.ev && items_[k].day == it.day) {
            drag_ = k;
        }
    }
    from_ = at;
    resizing_ = edge;
    dragDay_ = it.day;
    dragStart_ = it.start;
    dragEnd_ = it.end;
    grab_ = it.start >= 0 ? minuteAt(at.y()) - it.start : 0;
}

void WeekView::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint at = e->position().toPoint();
    if (drag_ < 0 || !(e->buttons() & Qt::LeftButton)) {
        bool edge = false;
        const int i = itemAt(at, &edge);
        viewport()->setCursor(edge ? Qt::SizeVerCursor : i >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
        return;
    }
    if (!moving_ && (at - from_).manhattanLength() < QApplication::startDragDistance()) {
        return;
    }
    moving_ = true;
    const WeekItem &it = items_[drag_];
    const auto snap = [](int m) { return (m + kSnap / 2) / kSnap * kSnap; };
    if (it.start < 0) {
        dragDay_ = dayAt(at.x());
    } else if (resizing_) {
        dragEnd_ = qBound(it.start + kSnap, snap(minuteAt(at.y())), 1440);
    } else {
        dragDay_ = dayAt(at.x());
        dragStart_ = qBound(0, snap(qMax(0, minuteAt(at.y()) - grab_)), 1440 - kSnap);
        dragEnd_ = dragStart_ + it.end - it.start;
    }
    if (it.start >= 0) { // past the edge: on to other hours
        auto *bar = verticalScrollBar();
        if (at.y() < top_ + 10) {
            bar->setValue(bar->value() - 12);
        } else if (at.y() > viewport()->height() - 10) {
            bar->setValue(bar->value() + 12);
        }
    }
    viewport()->update();
}

void WeekView::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton || drag_ < 0) {
        return;
    }
    const WeekItem it = items_[drag_];
    const bool was = moving_;
    const int day = dragDay_, start = dragStart_, end = dragEnd_;
    drag_ = -1;
    moving_ = resizing_ = false;
    viewport()->update();
    if (was && (day != it.day || start != it.start || end != it.end)) {
        emit moved(it.ev, first_.addDays(it.day), first_.addDays(day), start, end);
    }
}

void WeekView::mouseDoubleClickEvent(QMouseEvent *e)
{
    const QPoint at = e->position().toPoint();
    const int i = itemAt(at);
    if (i >= 0) {
        if (items_[i].kind == WeekItem::Event) {
            emit opened(items_[i].ev);
        }
    } else if (at.x() >= gutter()) {
        emit added(first_.addDays(dayAt(at.x())), at.y() < top_ ? -1 : qBound(0, minuteAt(at.y()) / 30 * 30, 1410));
    }
}

void WeekView::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && drag_ >= 0) {
        drag_ = -1; // let go without moving it
        moving_ = resizing_ = false;
        viewport()->update();
    } else if (e->key() == Qt::Key_Left || e->key() == Qt::Key_Right) {
        emit turned(e->key() == Qt::Key_Left ? -1 : 1);
    } else {
        QAbstractScrollArea::keyPressEvent(e);
    }
}

bool WeekView::viewportEvent(QEvent *e)
{
    if (e->type() == QEvent::ToolTip) {
        auto *h = static_cast<QHelpEvent *>(e);
        const int i = itemAt(h->pos());
        if (i >= 0) {
            const WeekItem &it = items_[i];
            QToolTip::showText(h->globalPos(),
                               it.start < 0 ? it.text : clock(it.start) + QStringLiteral("–") + clock(it.end) + "\n" + it.text, this);
        } else {
            QToolTip::hideText();
        }
        return true;
    }
    return QAbstractScrollArea::viewportEvent(e);
}
