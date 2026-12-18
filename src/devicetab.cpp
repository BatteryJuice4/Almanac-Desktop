// devicetab.cpp — see devicetab.h.
#include "devicetab.h"

#include <QFile>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "apps.h"
#include "card.h"
#include "storeclient.h"

static constexpr int kPlug = 6, kUnplug = 7; // pda.h's PDA_PWR_PLUG, PDA_PWR_UNPLUG
static constexpr qint64 kSpan = 7 * 86400;   // the chart shows a week

// ---- The summary -------------------------------------------------------------------------

DeviceInfo DeviceTab::parse(const QByteArray &json)
{
    DeviceInfo d;
    QJsonParseError err;
    QJsonObject o = QJsonDocument::fromJson(json, &err).object();
    if (err.error != QJsonParseError::NoError || o.value("format").toInt() < 1) {
        return d;
    }
    d.valid = true;
    d.time = QDateTime::fromSecsSinceEpoch(o.value("time").toInteger());
    d.name = o.value("name").toString();
    d.os = o.value("os").toString();
    d.api = o.value("api").toInt(-1);
    QJsonObject b = o.value("battery").toObject();
    d.percent = b.value("percent").toInt(-1);
    d.mv = b.value("mv").toInt(-1);
    d.hoursLeft = b.value("hours_left").toInt(-1);
    d.source = b.value("source").toString();
    d.charging = b.value("charging").toBool();
    d.full = b.value("full").toBool();
    QJsonObject c = o.value("card").toObject(), f = o.value("flash").toObject();
    d.cardTotal = c.value("total_kb").toInteger(-1);
    d.cardFree = c.value("free_kb").toInteger(-1);
    d.flashTotal = f.value("total_kb").toInteger(-1);
    d.flashFree = f.value("free_kb").toInteger(-1);
    for (const QJsonValue &v : o.value("apps").toArray()) {
        QJsonObject a = v.toObject();
        d.apps.append({a.value("id").toString(), a.value("name").toString(), a.value("version").toString(),
                       a.value("native").toBool()});
    }
    for (const QJsonValue &v : o.value("power").toArray()) {
        QJsonArray p = v.toArray();
        if (p.size() >= 3) {
            d.power.append({p[0].toInteger(), p[1].toInt(), p[2].toInt(-1)});
        }
    }
    return d;
}

QString DeviceTab::hoursText(int hours)
{
    if (hours < 0) {
        return {};
    }
    if (hours < 48) {
        return counted(hours, tr("about an hour"), tr("about %1 hours"));
    }
    return counted((hours + 12) / 24, tr("a day"), tr("about %1 days"));
}

static QString kbText(qint64 kb)
{
    if (kb >= 1024 * 1024) {
        return QObject::tr("%1 GB").arg(kb / (1024.0 * 1024.0), 0, 'f', 1);
    }
    if (kb >= 1024) {
        return QObject::tr("%1 MB").arg(kb / 1024.0, 0, 'f', kb >= 100 * 1024 ? 0 : 1);
    }
    return QObject::tr("%1 KB").arg(kb);
}

// ---- The chart -----------------------------------------------------------------------------

BatteryChart::BatteryChart(QWidget *parent) : QWidget(parent)
{
    setMinimumHeight(120);
}

void BatteryChart::setData(const QList<DeviceInfo::Power> &power, const QDateTime &until)
{
    power_ = power;
    until_ = until.toSecsSinceEpoch();
    update();
}

void BatteryChart::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPalette &pal = palette();
    QRect r = rect().adjusted(34, 6, -8, -20);
    QColor grid = pal.color(QPalette::Mid), text = pal.color(QPalette::WindowText);
    p.setPen(text);
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    p.setFont(f);
    for (int pct : {0, 50, 100}) {
        int y = r.bottom() - r.height() * pct / 100;
        p.setPen(QPen(grid, 1, pct == 0 ? Qt::SolidLine : Qt::DotLine));
        p.drawLine(r.left(), y, r.right(), y);
        p.setPen(text);
        p.drawText(QRect(0, y - 8, r.left() - 4, 16), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("%1%").arg(pct));
    }
    qint64 from = until_ - kSpan;
    auto xOf = [&](qint64 t) { return r.left() + double(t - from) / kSpan * r.width(); };
    for (int day = 0; day <= 7; day++) { // a mark at each day, its name under it
        QDateTime d = QDateTime::fromSecsSinceEpoch(until_).date().addDays(-day).startOfDay();
        qint64 t = d.toSecsSinceEpoch();
        if (t < from) {
            break;
        }
        int x = int(xOf(t));
        p.setPen(QPen(grid, 1, Qt::DotLine));
        p.drawLine(x, r.top(), x, r.bottom());
        p.setPen(text);
        p.drawText(QRect(x + 2, r.bottom() + 2, 60, 16), Qt::AlignLeft, d.toString("ddd"));
    }
    if (power_.isEmpty() || until_ == 0) {
        p.drawText(r, Qt::AlignCenter, tr("No battery history yet"));
        return;
    }
    // Outside power: shaded from each plug-in to its unplugging.
    QColor shade = pal.color(QPalette::Highlight);
    shade.setAlpha(50);
    qint64 plugged = -1;
    for (const DeviceInfo::Power &e : power_) {
        if (e.kind == kPlug && plugged < 0) {
            plugged = e.time;
        } else if (e.kind == kUnplug && plugged >= 0) {
            p.fillRect(QRectF(QPointF(xOf(qMax(plugged, from)), r.top()), QPointF(xOf(e.time), r.bottom())), shade);
            plugged = -1;
        }
    }
    if (plugged >= 0) {
        p.fillRect(QRectF(QPointF(xOf(qMax(plugged, from)), r.top()), QPointF(r.right(), r.bottom())), shade);
    }
    QPainterPath line;
    bool started = false;
    for (const DeviceInfo::Power &e : power_) {
        if (e.percent < 0 || e.time < from || e.time > until_) {
            continue;
        }
        QPointF pt(xOf(e.time), r.bottom() - r.height() * e.percent / 100.0);
        if (started) {
            line.lineTo(pt);
        } else {
            line.moveTo(pt);
            started = true;
        }
    }
    p.setPen(QPen(pal.color(QPalette::Highlight).darker(110), 2));
    p.drawPath(line);
}

// ---- The page --------------------------------------------------------------------------------

DeviceTab::DeviceTab(QWidget *parent) : Tab(parent)
{
    auto *v = new QVBoxLayout(this);
    banner_ = makeBanner(this);
    v->addWidget(banner_);
    title_ = new QLabel;
    QFont big = title_->font();
    big.setPointSizeF(big.pointSizeF() * 1.4);
    big.setBold(true);
    title_->setFont(big);
    sub_ = new QLabel;
    sub_->setWordWrap(true);
    v->addWidget(title_);
    v->addWidget(sub_);

    auto *row = new QHBoxLayout;
    auto *batBox = new QGroupBox(tr("Battery"));
    auto *bv = new QVBoxLayout(batBox);
    battery_ = new QLabel;
    battery_->setWordWrap(true);
    chart_ = new BatteryChart;
    bv->addWidget(battery_);
    bv->addWidget(chart_, 1);
    row->addWidget(batBox, 3);

    auto *spaceBox = new QGroupBox(tr("Space"));
    auto *g = new QGridLayout(spaceBox);
    card_ = new QLabel;
    flash_ = new QLabel;
    cardBar_ = new QProgressBar;
    flashBar_ = new QProgressBar;
    for (QProgressBar *b : {cardBar_, flashBar_}) {
        b->setTextVisible(false);
        b->setMaximumHeight(10);
    }
    g->addWidget(new QLabel(tr("Memory card")), 0, 0);
    g->addWidget(card_, 0, 1, Qt::AlignRight);
    g->addWidget(cardBar_, 1, 0, 1, 2);
    g->addWidget(new QLabel(tr("Inside (settings)")), 2, 0);
    g->addWidget(flash_, 2, 1, Qt::AlignRight);
    g->addWidget(flashBar_, 3, 0, 1, 2);
    g->setRowStretch(4, 1);
    row->addWidget(spaceBox, 2);
    v->addLayout(row, 2);

    auto *appsBox = new QGroupBox(tr("Installed apps"));
    auto *av = new QVBoxLayout(appsBox);
    appsNote_ = new QLabel;
    appsNote_->setWordWrap(true);
    apps_ = new QTreeWidget;
    apps_->setObjectName("deviceApps");
    apps_->setRootIsDecorated(false);
    apps_->setHeaderLabels({tr("App"), tr("Version"), tr("Kind"), tr("Update")});
    apps_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    av->addWidget(appsNote_);
    av->addWidget(apps_);
    v->addWidget(appsBox, 3);

    auto *buttons = new QHBoxLayout;
    read_ = new QPushButton(tr("Read from Almanac"));
    read_->setToolTip(tr("Ask the paired Almanac for a fresh summary over Wi-Fi or Bluetooth"));
    updates_ = new QPushButton(tr("Check for Updates…"));
    firmware_ = new QPushButton(tr("Update Firmware…"));
    buttons->addWidget(read_);
    buttons->addStretch();
    buttons->addWidget(updates_);
    buttons->addWidget(firmware_);
    v->addLayout(buttons);
    connect(read_, &QPushButton::clicked, this, &DeviceTab::readRequested);
    connect(updates_, &QPushButton::clicked, this, &DeviceTab::updatesRequested);
    connect(firmware_, &QPushButton::clicked, this, &DeviceTab::firmwareRequested);
}

void DeviceTab::activate(bool)
{
    QFile f(Card::instance().root() + "/PDA/.device.json");
    info_ = f.open(QIODevice::ReadOnly) ? parse(f.read(1 << 20)) : DeviceInfo();
    fill();
}

void DeviceTab::fill()
{
    const DeviceInfo &d = info_;
    const QString root = Card::instance().root();
    if (!d.valid) {
        banner_->setText(tr("Nothing from the Almanac yet. Its summary comes with a USB sync, or "
                            "after a sync over Wi-Fi or Bluetooth; Read from Almanac asks for one now."));
        banner_->show();
    } else if (d.time.daysTo(QDateTime::currentDateTime()) >= 2) {
        banner_->setText(tr("This is from %1. Read from Almanac for how it is now.")
                             .arg(QLocale().toString(d.time, QLocale::ShortFormat)));
        banner_->show();
    } else {
        banner_->hide();
    }
    title_->setText(d.valid && !d.name.isEmpty() ? d.name : tr("Almanac"));
    sub_->setText(d.valid ? tr("Almanac OS %1, for apps revision %2. As of %3.")
                                .arg(d.os, QString::number(d.api), QLocale().toString(d.time, QLocale::ShortFormat))
                          : QString());

    QString bat;
    if (d.percent >= 0) {
        bat = tr("%1%").arg(d.percent);
        if (d.full) {
            bat += tr(", charged");
        } else if (d.charging) {
            bat += tr(", charging");
        } else if (d.source == "usb") {
            bat += tr(", on USB power");
        } else if (d.source == "pad") {
            bat += tr(", on the charging pad");
        }
        if (d.hoursLeft >= 0 && d.source == "battery") {
            bat += tr("; %1 left at the usual rate").arg(hoursText(d.hoursLeft));
        }
    } else {
        bat = d.valid ? tr("Not known") : QString();
    }
    battery_->setText(bat);
    chart_->setData(d.power, d.valid ? d.time : QDateTime());

    auto space = [](QLabel *l, QProgressBar *b, qint64 total, qint64 left) {
        if (total > 0 && left >= 0) {
            l->setText(tr("%1 free of %2").arg(kbText(left), kbText(total)));
            b->setRange(0, 1000);
            b->setValue(int((total - left) * 1000 / total));
        } else {
            l->setText(tr("Not known"));
            b->setRange(0, 1000);
            b->setValue(0);
        }
    };
    space(card_, cardBar_, d.cardTotal, d.cardFree);
    space(flash_, flashBar_, d.flashTotal, d.flashFree);

    // The apps: from the card's own folder when it is here (the newest), else from the summary.
    QList<DeviceInfo::App> list;
    bool fromCard = !root.isEmpty() && QFileInfo(root + "/PDA/apps").isDir();
    if (fromCard) {
        for (const AppPackage &a : Apps::installed(root)) {
            list.append({a.id, a.name, a.version, QFileInfo(a.path + "/app.bin").exists()});
        }
    } else {
        list = d.apps;
    }
    StoreClient store(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    store.loadCached();
    apps_->clear();
    int updates = 0;
    for (const DeviceInfo::App &a : list) {
        QString newer;
        const QString from = fromCard ? Apps::origin(root, a.id) : QString();
        for (int i = 0; i < store.apps().size(); i++) {
            if (QString::fromUtf8(store.apps()[i].app.id) == a.id && store.isUpdate(i, a.version, from)) {
                newer = store.newest(i).version;
            }
        }
        updates += !newer.isEmpty();
        auto *item = new QTreeWidgetItem(
            {a.name.isEmpty() ? a.id : a.name, a.version, a.native ? tr("Native") : tr("Lua"), newer});
        apps_->addTopLevelItem(item);
    }
    for (int c = 1; c < 4; c++) {
        apps_->resizeColumnToContents(c);
    }
    QString note = list.isEmpty() ? tr("No apps installed from the card.")
                                  : counted(int(list.size()), tr("1 app"), tr("%1 apps"));
    if (updates) {
        note += tr("; %1 can be updated (from the store lists last read).").arg(updates);
    }
    appsNote_->setText(note);
    emit status(d.valid ? tr("Device summary from %1").arg(QLocale().toString(d.time, QLocale::ShortFormat))
                        : tr("No device summary yet"));
}
