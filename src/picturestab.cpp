#include "picturestab.h"

#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImageReader>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPainter>
#include <QPixmapCache>
#include <QPushButton>
#include <QSplitter>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

#include "card.h"

namespace
{
constexpr QSize kThumb(96, 80);
enum { Path = Qt::UserRole, Sketch };

// When it was made, from the name the Almanac gives a photo, the note in a sketch, else the
// file's time.
QDateTime madeAt(const QFileInfo &f, bool sketch)
{
    QDateTime t;
    if (sketch) {
        // (read here: QImageReader::text() can't find a key with a space in it)
        static const QByteArray key("tEXtCreation Time\0", 18);
        QFile png(f.filePath());
        const QByteArray start = png.open(QIODevice::ReadOnly) ? png.read(4096) : QByteArray();
        const int at = int(start.indexOf(key));
        if (at >= 0) {
            t = QDateTime::fromString(QString::fromLatin1(start.mid(at + key.size(), 16)), "yyyy-MM-dd HH:mm");
        }
    } else {
        t = QDateTime::fromString(f.completeBaseName().left(17), "yyyy-MM-dd_HHmmss");
    }
    return t.isValid() ? t : f.lastModified();
}

QPixmap thumbnail(const QString &path)
{
    QImageReader r(path);
    r.setAutoTransform(true);
    const QSize s = r.size();
    if (s.isValid() && (s.width() > kThumb.width() * 4 || s.height() > kThumb.height() * 4)) {
        r.setScaledSize(s.scaled(kThumb * 2, Qt::KeepAspectRatio).expandedTo(QSize(1, 1))); // quick for JPEGs
    }
    const QImage img = r.read();
    QPixmap out(kThumb);
    out.fill(Qt::transparent);
    QPainter p(&out);
    if (img.isNull()) {
        p.setPen(Qt::gray);
        p.drawText(out.rect(), Qt::AlignCenter, "?");
    } else {
        const QImage small = img.scaled(kThumb, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        p.drawImage((kThumb.width() - small.width()) / 2, (kThumb.height() - small.height()) / 2, small);
    }
    return out;
}
} // namespace

PictureView::PictureView(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(200, 160);
}

void PictureView::show(const QImage &img, const QString &words)
{
    img_ = img;
    words_ = words;
    update();
}

void PictureView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    if (img_.isNull()) {
        p.drawText(rect(), Qt::AlignCenter | Qt::TextWordWrap, words_);
        return;
    }
    const QSize whole = img_.size();
    const int times = qMin(width() / whole.width(), height() / whole.height());
    const QSize s = times >= 1 ? whole * times : whole.scaled(size(), Qt::KeepAspectRatio);
    p.setRenderHint(QPainter::SmoothPixmapTransform, times < 1);
    p.drawImage(QRect(QPoint((width() - s.width()) / 2, (height() - s.height()) / 2), s), img_);
}

PicturesTab::PicturesTab(QWidget *parent) : Tab(parent)
{
    which_ = new QComboBox(this);
    which_->setObjectName("pictures-which");
    which_->addItems({tr("Sketches and Photos"), tr("Sketches"), tr("Photos")});
    list_ = new QListWidget(this);
    list_->setObjectName("pictures");
    list_->setViewMode(QListView::IconMode);
    list_->setMovement(QListView::Static);
    list_->setResizeMode(QListView::Adjust);
    list_->setIconSize(kThumb);
    list_->setGridSize(QSize(kThumb.width() + 36, kThumb.height() + 46));
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    auto *left = new QWidget(this);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    ll->addWidget(which_);
    ll->addWidget(list_);

    view_ = new PictureView(this);
    view_->setObjectName("picture");
    about_ = new QLabel(this);
    about_->setObjectName("picture-about");
    about_->setWordWrap(true);
    clip_ = new QPushButton(tr("Copy &Picture"), this);
    copy_ = new QPushButton(tr("Save a &Copy…"), this);
    open_ = new QPushButton(tr("&Open"), this);
    open_->setToolTip(tr("In this computer's own program for pictures."));
    auto *buttons = new QHBoxLayout;
    buttons->addStretch();
    buttons->addWidget(clip_);
    buttons->addWidget(copy_);
    buttons->addWidget(open_);
    auto *right = new QWidget(this);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(view_, 1);
    rl->addWidget(about_);
    rl->addLayout(buttons);
    auto *split = new QSplitter(this);
    split->addWidget(left);
    split->addWidget(right);
    split->setSizes({440, 500});
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(split);

    thumbs_ = new QTimer(this);
    thumbs_->setInterval(0);
    connect(thumbs_, &QTimer::timeout, this, &PicturesTab::nextThumbnails);
    connect(which_, &QComboBox::currentIndexChanged, this, [this] { fill(); });
    connect(list_, &QListWidget::currentItemChanged, this, &PicturesTab::showCurrent);
    connect(list_, &QListWidget::itemSelectionChanged, this,
            [this] { copy_->setEnabled(!list_->selectedItems().isEmpty()); });
    const auto open = [this] {
        if (!selected().isEmpty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(selected()));
        }
    };
    connect(list_, &QListWidget::itemActivated, this, open);
    connect(open_, &QPushButton::clicked, this, open);
    connect(clip_, &QPushButton::clicked, this, [this] { QGuiApplication::clipboard()->setImage(view_->image()); });
    connect(copy_, &QPushButton::clicked, this, &PicturesTab::saveCopies);
}

QString PicturesTab::selected() const
{
    return list_->currentItem() ? list_->currentItem()->data(Path).toString() : QString();
}

void PicturesTab::activate(bool)
{
    Card::instance().use(Card::None, true);
    fill();
}

void PicturesTab::fill()
{
    struct Picture {
        QFileInfo file;
        bool sketch;
        QDateTime made;
    };
    const QString was = selected();
    const QString pda = Card::instance().root() + "/PDA/";
    QList<Picture> found;
    const auto look = [&](const QString &folder, const QStringList &kinds, bool sketch) {
        for (const QFileInfo &f : QDir(pda + folder).entryInfoList(kinds, QDir::Files)) {
            found << Picture{f, sketch, madeAt(f, sketch)};
        }
    };
    if (Card::instance().isOpen() && which_->currentIndex() != 2) {
        look("sketches", {"*.png"}, true);
    }
    const int sketches = int(found.size());
    if (Card::instance().isOpen() && which_->currentIndex() != 1) {
        look("photos", {"*.jpg", "*.jpeg", "*.png"}, false);
    }
    std::stable_sort(found.begin(), found.end(), [](const Picture &a, const Picture &b) { return a.made > b.made; });

    QPixmap blank(kThumb);
    blank.fill(Qt::transparent);
    {
        QSignalBlocker quiet(list_);
        list_->clear();
        for (const Picture &f : found) {
            auto *it = new QListWidgetItem(QIcon(blank), QLocale().toString(f.made, QLocale::ShortFormat), list_);
            it->setData(Path, f.file.filePath());
            it->setData(Sketch, f.sketch);
            it->setToolTip(f.file.fileName());
        }
    }
    next_ = 0;
    thumbs_->start();
    if (list_->count()) {
        list_->setCurrentRow(0);
        reveal(was);
    }
    showCurrent();
    copy_->setEnabled(!list_->selectedItems().isEmpty());
    const int photos = int(found.size()) - sketches;
    const QString s = counted(sketches, tr("1 sketch"), tr("%1 sketches"));
    const QString p = counted(photos, tr("1 photo"), tr("%1 photos"));
    emit status(which_->currentIndex() == 1 ? s : which_->currentIndex() == 2 ? p : tr("%1, %2").arg(s, p));
}

// Small pictures are made a few at a time, so a full card opens at once.
void PicturesTab::nextThumbnails()
{
    QElapsedTimer t;
    t.start();
    while (next_ < list_->count() && t.elapsed() < 20) {
        auto *it = list_->item(next_++);
        const QFileInfo f(it->data(Path).toString());
        const QString key = QString("%1|%2|%3").arg(f.filePath()).arg(f.size()).arg(f.lastModified().toMSecsSinceEpoch());
        QPixmap pix;
        if (!QPixmapCache::find(key, &pix)) {
            pix = thumbnail(f.filePath());
            QPixmapCache::insert(key, pix);
        }
        it->setIcon(QIcon(pix));
    }
    if (next_ >= list_->count()) {
        thumbs_->stop();
    }
}

void PicturesTab::showCurrent()
{
    const auto *it = list_->currentItem();
    QImage img;
    if (!it) {
        view_->show({}, tr("No pictures on the card. Sketch Pad's drawings, the camera's photos and pictures of "
                           "the screen show up here."));
        about_->clear();
    } else {
        const QFileInfo f(it->data(Path).toString());
        QImageReader r(f.filePath());
        r.setAutoTransform(true);
        img = r.read();
        view_->show(img, tr("This picture can't be shown: it is damaged, or of another kind."));
        about_->setText(img.isNull() ? f.fileName()
                                     : tr("%1, %2 × %3, %4")
                                           .arg(f.fileName())
                                           .arg(img.width())
                                           .arg(img.height())
                                           .arg(QLocale().formattedDataSize(f.size())));
    }
    clip_->setEnabled(!img.isNull());
    open_->setEnabled(it);
}

void PicturesTab::reveal(const QString &path)
{
    for (int i = 0; i < list_->count(); i++) {
        if (list_->item(i)->data(Path).toString() == path) {
            list_->setCurrentRow(i);
            return;
        }
    }
}

void PicturesTab::saveCopies()
{
    const auto items = list_->selectedItems();
    if (items.isEmpty()) {
        return;
    }
    const QString home = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    QStringList failed;
    const auto copy = [&failed](const QString &from, const QString &to) {
        const QString why = copyOut(from, to);
        if (!why.isEmpty()) {
            failed << tr("%1: %2").arg(QFileInfo(to).fileName(), why);
        }
    };
    if (items.size() == 1) {
        const QString from = items[0]->data(Path).toString();
        const QString to = QFileDialog::getSaveFileName(this, tr("Save a Copy"),
                                                        QDir(home).filePath(QFileInfo(from).fileName()));
        if (!to.isEmpty()) {
            copy(from, to);
        }
    } else {
        const QString folder = QFileDialog::getExistingDirectory(this, tr("Save Copies In"), home);
        for (const auto *it : folder.isEmpty() ? QList<QListWidgetItem *>() : items) {
            // never over a file that is there: "0001 (2).png"
            const QFileInfo f(it->data(Path).toString());
            QString to = QDir(folder).filePath(f.fileName());
            for (int n = 2; QFileInfo::exists(to); n++) {
                to = QDir(folder).filePath(QString("%1 (%2).%3").arg(f.completeBaseName()).arg(n).arg(f.suffix()));
            }
            copy(f.filePath(), to);
        }
    }
    if (!failed.isEmpty()) {
        QMessageBox::warning(this, tr("Save a Copy"), tr("Not saved:") + "\n\n" + failed.join('\n'));
    }
}
