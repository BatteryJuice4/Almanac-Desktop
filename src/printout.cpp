// printout.cpp — see printout.h.
#include "printout.h"

#include <QComboBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QPageLayout>
#include <QPdfWriter>
#include <QPrintDialog>
#include <QPrinter>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "calendartab.h"
#include "card.h"
#include "tab.h"

namespace
{
const QMarginsF kMargins(40, 40, 40, 40); // points
const QColor kInk(Qt::black), kGrey(0x70, 0x70, 0x70), kRule(0xb0, 0xb0, 0xb0);

QFont font(int size, bool bold = false)
{
    QFont f("Sans Serif");
    f.setPixelSize(size); // a pixel is a point here
    f.setBold(bold);
    return f;
}

void text(QPainter *p, const QRectF &r, const QString &t, const QFont &f, int flags = Qt::AlignLeft, const QColor &c = kInk)
{
    p->setFont(f);
    p->setPen(c);
    p->drawText(r, flags | Qt::TextSingleLine, QFontMetricsF(f).elidedText(t, Qt::ElideRight, r.width()));
}

QString clock(int minute)
{
    return QLocale().toString(QTime(0, 0).addSecs((minute % 1440) * 60), QLocale::ShortFormat);
}

QString lineOf(const WeekItem &it)
{
    return it.start >= 0 ? clock(it.start) + " " + it.text : it.text;
}

void square(QPainter *p, double x, double y, double s)
{
    p->setPen(QPen(kInk, 0.8));
    p->setBrush(Qt::NoBrush);
    p->drawRect(QRectF(x, y, s, s));
}

QPageLayout layoutFor(Printout::What what)
{
    const bool inches = QLocale().measurementSystem() != QLocale::MetricSystem;
    return QPageLayout(QPageSize(inches ? QPageSize::Letter : QPageSize::A4),
                       Printout::landscape(what) ? QPageLayout::Landscape : QPageLayout::Portrait, kMargins, QPageLayout::Point);
}
} // namespace

Printout::Printout(What what, const QDate &day, const QSizeF &page) : size_(page)
{
    switch (what) {
    case Week:
        week(day);
        break;
    case Month:
        month(day);
        break;
    case Todos:
        todos();
        break;
    case Contacts:
        contacts();
        break;
    }
    if (pages_.isEmpty()) {
        pages_ << QList<Draw>();
    }
}

// Two columns of four: seven days, and the to-dos that are due or late.
void Printout::week(const QDate &day)
{
    Card::instance().use(Card::DateBook);
    const QDate first = WeekView::weekOf(day);
    const QList<WeekItem> items = weekItems(first, 7);
    QList<Draw> page;
    const QLocale loc;
    const QString title = loc.toString(first, "d MMMM") + QStringLiteral(" – ") + loc.toString(first.addDays(6), "d MMMM yyyy");
    const QSizeF size = size_;
    page << [title, size](QPainter *p) { text(p, QRectF(0, 0, size.width(), 20), title, font(16, true)); };
    const double top = 30, gap = 10, w = (size.width() - gap) / 2, h = (size.height() - top - 3 * gap) / 4;
    for (int d = 0; d < 8; d++) {
        const QRectF box(d < 4 ? 0 : w + gap, top + (d % 4) * (h + gap), w, h);
        QList<WeekItem> mine;
        for (const WeekItem &it : items) {
            if (d < 7 ? it.day == d && it.kind != WeekItem::Todo : it.kind == WeekItem::Todo) {
                mine << it;
            }
        }
        const QString head = d < 7 ? loc.toString(first.addDays(d), "dddd d") : QObject::tr("To do");
        page << [box, mine, head, d](QPainter *p) {
            text(p, QRectF(box.left(), box.top(), box.width(), 14), head, font(11, true));
            p->setPen(QPen(kInk, 0.8));
            p->drawLine(box.topLeft() + QPointF(0, 16), box.topRight() + QPointF(0, 16));
            const double line = 15;
            const int room = int((box.height() - 18) / line);
            for (int i = 0; i < room; i++) {
                const QRectF r(box.left(), box.top() + 18 + i * line, box.width(), line);
                if (i == room - 1 && mine.size() > room) {
                    text(p, r, QObject::tr("and %1 more").arg(mine.size() - i), font(9), Qt::AlignLeft | Qt::AlignVCenter, kGrey);
                } else if (i < mine.size()) {
                    const double in = d < 7 ? 0 : 13;
                    if (d == 7) {
                        square(p, r.left(), r.top() + 3.5, 8);
                    }
                    text(p, r.adjusted(in, 0, 0, 0), lineOf(mine[i]), font(9), Qt::AlignLeft | Qt::AlignVCenter);
                }
                p->setPen(QPen(kRule, 0.4)); // lines to write on
                p->drawLine(r.bottomLeft(), r.bottomRight());
            }
        };
    }
    pages_ << page;
}

void Printout::month(const QDate &day)
{
    Card::instance().use(Card::DateBook);
    const QDate one(day.year(), day.month(), 1), first = WeekView::weekOf(one);
    const int weeks = int(first.daysTo(one.addMonths(1)) + 6) / 7;
    const QList<WeekItem> items = weekItems(first, weeks * 7);
    QList<Draw> page;
    const QLocale loc;
    const QSizeF size = size_;
    const double top = 44, w = size.width() / 7, h = (size.height() - top) / weeks;
    page << [=](QPainter *p) {
        text(p, QRectF(0, 0, size.width(), 22), loc.toString(one, "MMMM yyyy"), font(18, true));
        for (int d = 0; d < 7; d++) {
            text(p, QRectF(d * w, top - 14, w, 12), loc.dayName(first.addDays(d).dayOfWeek(), QLocale::ShortFormat),
                 font(9, true), Qt::AlignHCenter);
        }
    };
    for (int d = 0; d < weeks * 7; d++) {
        const QDate date = first.addDays(d);
        const QRectF box((d % 7) * w, top + (d / 7) * h, w, h);
        QStringList mine;
        for (const WeekItem &it : items) {
            if (it.day == d && it.kind != WeekItem::Todo) {
                mine << lineOf(it);
            }
        }
        const bool in = date.month() == one.month();
        page << [box, mine, date, in](QPainter *p) {
            p->setPen(QPen(kRule, 0.6));
            p->setBrush(Qt::NoBrush);
            p->drawRect(box);
            text(p, QRectF(box.left() + 3, box.top() + 2, box.width() - 6, 12), QString::number(date.day()), font(10, true),
                 Qt::AlignRight, in ? kInk : kRule);
            const double line = 10;
            const int room = int((box.height() - 16) / line);
            for (int i = 0; i < qMin(room, int(mine.size())); i++) {
                const bool more = i == room - 1 && mine.size() > room;
                text(p, QRectF(box.left() + 3, box.top() + 14 + i * line, box.width() - 6, line),
                     more ? QObject::tr("%1 more").arg(mine.size() - i) : mine[i], font(8), Qt::AlignLeft | Qt::AlignVCenter,
                     in && !more ? kInk : kGrey);
            }
        };
    }
    pages_ << page;
}

void Printout::todos()
{
    struct Row {
        QString text, due;
        int priority;
    };
    QList<Row> rows;
    if (Card::instance().use(Card::ToDo) >= 0) {
        for (int i = 0; i < todo_db_count(); i++) {
            const todo_t *t = todo_db_get(i);
            if (!t->done && !(t->priv && hidesPrivate())) {
                rows << Row{QString::fromUtf8(t->text),
                            t->due == TODO_NO_DUE ? QString() : QLocale().toString(fromDays(t->due), QLocale::ShortFormat), t->priority};
            }
        }
    }
    const double line = 18, top = 30;
    const QSizeF size = size_;
    const int room = qMax(1, int((size.height() - top) / line));
    for (int from = 0; from < qMax(1, int(rows.size())); from += room) {
        const QList<Row> mine = rows.mid(from, room);
        pages_ << QList<Draw>{[=](QPainter *p) {
            text(p, QRectF(0, 0, size.width(), 20), QObject::tr("To do"), font(16, true));
            text(p, QRectF(0, 4, size.width(), 14), QLocale().toString(QDate::currentDate(), QLocale::LongFormat), font(9), Qt::AlignRight,
                 kGrey);
            for (int i = 0; i < mine.size(); i++) {
                const QRectF r(0, top + i * line, size.width(), line);
                square(p, 1, r.top() + 4, 9);
                text(p, QRectF(18, r.top(), 12, line), QString::number(mine[i].priority), font(9, true), Qt::AlignVCenter, kGrey);
                text(p, r.adjusted(32, 0, -80, 0), mine[i].text, font(11), Qt::AlignVCenter);
                text(p, QRectF(size.width() - 76, r.top(), 76, line), mine[i].due, font(9), Qt::AlignRight | Qt::AlignVCenter);
                p->setPen(QPen(kRule, 0.4));
                p->drawLine(r.bottomLeft(), r.bottomRight());
            }
        }};
    }
}

// Two columns: a name, and under it what there is of phones, e-mail and address.
void Printout::contacts()
{
    const double colGap = 18, w = (size_.width() - colGap) / 2, top = 30, line = 11;
    const int col = int(size_.height() - top);
    const QSizeF size = size_;
    QList<Draw> page;
    const auto head = [size](QPainter *p) { text(p, QRectF(0, 0, size.width(), 20), QObject::tr("Contacts"), font(16, true)); };
    double x = 0, y = 0;
    const int n = Card::instance().use(Card::Address);
    for (int pos = 0; pos < n; pos++) {
        const int rec = addr_db_sorted(pos);
        if (addr_db_private(rec) && hidesPrivate()) {
            continue;
        }
        const auto field = [rec](int f) { return QString::fromUtf8(addr_db_field(rec, f)).simplified(); };
        char name[160];
        addr_db_name(rec, name, sizeof(name));
        QStringList lines;
        const auto add = [&](const QString &label, const QString &v) {
            if (!v.isEmpty()) {
                lines << label + v;
            }
        };
        add(QObject::tr("Work: "), field(ADDR_WORK));
        add(QObject::tr("Home: "), field(ADDR_HOME));
        add(QObject::tr("Mobile: "), field(ADDR_MOBILE));
        add(QObject::tr("Other: "), field(ADDR_OTHER));
        add(QString(), field(ADDR_EMAIL));
        add(QString(), field(ADDR_STREET));
        QStringList city;
        for (const QString &c : {field(ADDR_CITY), (field(ADDR_STATE) + " " + field(ADDR_ZIP)).simplified(), field(ADDR_COUNTRY)}) {
            if (!c.isEmpty()) {
                city << c;
            }
        }
        add(QString(), city.join(", "));
        char born[32];
        bday_show(addr_db_field(rec, ADDR_BDAY), born, sizeof(born));
        add(QObject::tr("Birthday: "), QString::fromUtf8(born));
        const double h = 14 + lines.size() * line + 6;
        if (y + h > col && y > 0) {
            y = 0;
            x += w + colGap;
            if (x > size_.width()) { // both columns are full
                x = 0;
                page.prepend(head);
                pages_ << page;
                page.clear();
            }
        }
        page << [=, who = name[0] ? QString::fromUtf8(name) : QObject::tr("(no name)")](QPainter *p) {
            text(p, QRectF(x, top + y, w, 13), who, font(10, true));
            for (int i = 0; i < lines.size(); i++) {
                text(p, QRectF(x + 8, top + y + 13 + i * line, w - 8, line), lines[i], font(9));
            }
        };
        y += h;
    }
    if (!page.isEmpty() || pages_.isEmpty()) {
        page.prepend(head);
        pages_ << page;
    }
}

void Printout::draw(QPainter *p, int page) const
{
    for (const Draw &d : pages_.value(page)) {
        d(p);
    }
}

bool Printout::print(QPagedPaintDevice *to) const
{
    QPainter p;
    if (!p.begin(to)) {
        return false;
    }
    const double scale = to->logicalDpiX() / 72.0;
    for (int i = 0; i < pages(); i++) {
        if (i && !to->newPage()) {
            return false;
        }
        p.save();
        p.scale(scale, scale);
        draw(&p, i);
        p.restore();
    }
    return p.end();
}

// ---- The dialog ------------------------------------------------------------------------------

PrintDialog::PrintDialog(Printout::What what, const QDate &day, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Print"));
    what_ = new QComboBox(this);
    what_->setObjectName("print-what");
    what_->addItem(tr("A week"), Printout::Week);
    what_->addItem(tr("A month"), Printout::Month);
    what_->addItem(tr("To-dos left to do"), Printout::Todos);
    what_->addItem(tr("Contacts"), Printout::Contacts);
    what_->setCurrentIndex(what_->findData(what));
    day_ = new QDateEdit(day, this);
    day_->setCalendarPopup(true);
    picture_ = new QLabel(this);
    picture_->setObjectName("print-preview");
    picture_->setAlignment(Qt::AlignCenter);
    picture_->setMinimumSize(420, 440);
    info_ = new QLabel(this);
    info_->setForegroundRole(QPalette::PlaceholderText);
    info_->setAlignment(Qt::AlignCenter);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto *printB = buttons->addButton(tr("&Print…"), QDialogButtonBox::ActionRole);
    auto *pdfB = buttons->addButton(tr("&Save as PDF…"), QDialogButtonBox::ActionRole);
    printB->setDefault(true);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(printB, &QPushButton::clicked, this, &PrintDialog::toPrinter);
    connect(pdfB, &QPushButton::clicked, this, [this] {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        QString file = QFileDialog::getSaveFileName(this, tr("Save as PDF"), dir + "/Almanac.pdf", tr("PDF files (*.pdf)"));
        if (file.isEmpty()) {
            return;
        }
        if (!file.endsWith(".pdf", Qt::CaseInsensitive)) {
            file += ".pdf";
        }
        QString why;
        if (savePdf(file, &why)) {
            accept();
        } else {
            QMessageBox::warning(this, tr("Save as PDF"), why);
        }
    });
    auto *form = new QFormLayout;
    form->addRow(tr("What:"), what_);
    form->addRow(tr("With the day:"), day_);
    auto *lay = new QVBoxLayout(this);
    lay->addLayout(form);
    lay->addWidget(picture_, 1);
    lay->addWidget(info_);
    lay->addWidget(buttons);
    const auto change = [this, form] {
        const bool dated = this->what() == Printout::Week || this->what() == Printout::Month;
        day_->setEnabled(dated);
        preview();
    };
    connect(what_, &QComboBox::currentIndexChanged, this, change);
    connect(day_, &QDateEdit::dateChanged, this, change);
    change();
}

Printout::What PrintDialog::what() const
{
    return Printout::What(what_->currentData().toInt());
}

// The first page, small.
void PrintDialog::preview()
{
    const QPageLayout l = layoutFor(what());
    const QRectF sheet = l.fullRect(QPageLayout::Point), in = l.paintRect(QPageLayout::Point);
    const Printout out(what(), day_->date(), in.size());
    const double dpr = devicePixelRatioF(), fit = qMin(420 / sheet.width(), 440 / sheet.height());
    QImage im((sheet.size() * fit * dpr).toSize(), QImage::Format_RGB32);
    im.fill(Qt::white);
    QPainter p(&im);
    p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    p.scale(fit * dpr, fit * dpr);
    p.translate(in.topLeft());
    out.draw(&p, 0);
    p.end();
    im.setDevicePixelRatio(dpr);
    picture_->setPixmap(QPixmap::fromImage(im));
    info_->setText(counted(out.pages(), tr("1 page"), tr("%1 pages")) + (hidesPrivate() ? tr(", without private records") : QString()));
}

bool PrintDialog::savePdf(const QString &file, QString *why)
{
    QPdfWriter pdf(file);
    pdf.setTitle(what_->currentText());
    pdf.setCreator("Almanac Desktop");
    pdf.setPageLayout(layoutFor(what()));
    pdf.setResolution(300);
    const Printout out(what(), day_->date(), pdf.pageLayout().paintRect(QPageLayout::Point).size());
    if (!out.print(&pdf)) {
        *why = tr("Cannot write %1.").arg(file);
        return false;
    }
    return true;
}

void PrintDialog::toPrinter()
{
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName("Almanac");
    printer.setPageLayout(layoutFor(what()));
    QPrintDialog d(&printer, this);
    d.setOptions(QAbstractPrintDialog::PrintToFile | QAbstractPrintDialog::PrintShowPageSize);
    if (d.exec() != QDialog::Accepted) {
        return;
    }
    const Printout out(what(), day_->date(), printer.pageLayout().paintRect(QPageLayout::Point).size());
    if (out.print(&printer)) {
        accept();
    } else {
        QMessageBox::warning(this, tr("Print"), tr("The printer didn't take it."));
    }
}
