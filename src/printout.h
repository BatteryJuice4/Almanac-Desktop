// printout.h — the calendar, to-dos and contacts on paper or as a PDF (user, 2026-12-13): a week
// as a planner page with room to write, a month, the to-dos left to do, a phone list.
//
// Pages are drawn in points (1/72 inch) whatever they end up on, so the preview, a printer and a
// PDF are alike. Private records are left out while they are hidden (View ▸ Hide Private Records).
#pragma once

#include <QDate>
#include <QDialog>
#include <QList>
#include <QPainter>
#include <QSizeF>
#include <functional>

class QComboBox;
class QDateEdit;
class QLabel;
class QPagedPaintDevice;
class QPushButton;

class Printout
{
  public:
    enum What { Week, Month, Todos, Contacts };
    // `page`: the room inside the margins, in points. Reads the records from the open card
    // (Card::use): the tab shown has to be activated again after.
    Printout(What what, const QDate &day, const QSizeF &page);
    static bool landscape(What what)
    {
        return what == Month;
    }
    int pages() const
    {
        return int(pages_.size());
    }
    void draw(QPainter *p, int page) const; // the origin at the top left inside the margins
    // All pages on a printer or PDF writer whose layout is set. False if it can't be drawn on.
    bool print(QPagedPaintDevice *to) const;

  private:
    using Draw = std::function<void(QPainter *)>;
    void week(const QDate &day);
    void month(const QDate &day);
    void todos();
    void contacts();

    QSizeF size_;
    QList<QList<Draw>> pages_;
};

class PrintDialog : public QDialog
{
    Q_OBJECT
  public:
    PrintDialog(Printout::What what, const QDate &day, QWidget *parent = nullptr);
    bool savePdf(const QString &file, QString *why);

  private:
    void preview();
    void toPrinter();
    Printout::What what() const;

    QComboBox *what_;
    QDateEdit *day_;
    QLabel *picture_, *info_;
};
