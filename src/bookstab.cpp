#include "bookstab.h"

#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLocale>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <cstring>

#include "card.h"

extern "C" {
#include "apps/reader/reader_book.h"
#include "os/json.h"
}

#define BOOKS "/sd/PDA/books"

namespace
{
constexpr int kMost = 256; // the device's list (reader.c MAX_BOOKS)

enum { Title, Kind, Size, Read, Columns };

QString booksDir()
{
    return Card::instance().root() + "/PDA/books";
}

// How far it was read, in percent, from the place Reader keeps; -1: never opened, or the
// length of its text isn't known (an EPUB the device hasn't prepared since it changed).
int howFar(const hal_fs_entry_t &e, QString *title)
{
    uint32_t length = e.size;
    if (rb_needs_text(e.name)) {
        char toc[HAL_FS_PATH_MAX], text[HAL_FS_PATH_MAX], name[RB_TITLE];
        snprintf(toc, sizeof(toc), BOOKS "/.cache/toc/%s", e.name);
        snprintf(text, sizeof(text), BOOKS "/.cache/%s", e.name);
        hal_fs_entry_t st;
        if (!rb_toc_title(toc, e.size, e.mtime, name, sizeof(name)) || hal_fs_stat(text, &st) != 0) {
            return -1;
        }
        *title = QString::fromUtf8(name);
        length = st.size;
    }
    QFile f(booksDir() + "/bookmarks/" +
            QString::fromUtf8(QByteArray(e.name).left(HAL_FS_NAME_MAX - 6)) + ".json");
    if (!length || !f.open(QIODevice::ReadOnly)) {
        return -1;
    }
    const QByteArray state = f.read(64 * 1024);
    json_t j;
    json_init(&j, state.constData(), size_t(state.size()));
    char key[16];
    int32_t at = -1;
    if (json_obj_begin(&j)) {
        while (json_obj_key(&j, key, sizeof(key))) {
            if (!strcmp(key, "at")) {
                json_get_int(&j, &at);
            } else {
                json_skip(&j);
            }
        }
    }
    return at < 0 ? -1 : int(qMin<qint64>(at, length) * 100 / length);
}

class Row : public QTreeWidgetItem
{
  public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem &o) const override
    {
        const int c = treeWidget()->sortColumn();
        if (c == Size || c == Read) {
            return data(c, Qt::UserRole).toLongLong() < o.data(c, Qt::UserRole).toLongLong();
        }
        return text(c).localeAwareCompare(o.text(c)) < 0;
    }
};
} // namespace

bool BooksTab::isBook(const QString &name)
{
    const QString n = name.toLower();
    return !n.startsWith('.') && ((n.endsWith(".txt") && n.size() > 4) || (n.endsWith(".md") && n.size() > 3) ||
                                  rb_needs_text(n.toUtf8().constData()));
}

QString BooksTab::cardName(const QString &name)
{
    const int dot = int(name.lastIndexOf('.'));
    const QString end = name.mid(dot);
    QString stem = name.left(dot);
    for (QChar &c : stem) {
        if (c.unicode() < 32 || QStringLiteral("<>:\"/\\|?*").contains(c)) {
            c = '_';
        }
    }
    while (stem.startsWith('.') || stem.startsWith(' ')) {
        stem.remove(0, 1);
    }
    const int room = HAL_FS_NAME_MAX - 1 - int(end.toUtf8().size());
    while (stem.toUtf8().size() > room) {
        stem.chop(stem.size() > 1 && stem.back().isLowSurrogate() ? 2 : 1);
    }
    stem = stem.trimmed();
    return (stem.isEmpty() ? QStringLiteral("book") : stem) + end;
}

BooksTab::BooksTab(QWidget *parent) : Tab(parent)
{
    setAcceptDrops(true);
    banner_ = makeBanner(this);
    auto *hint = new QLabel(tr("Reader on the Almanac opens these. Drop books here to add them: text, "
                               "Markdown, EPUB without copy protection, and saved web pages."),
                            this);
    hint->setWordWrap(true);
    list_ = new QTreeWidget(this);
    list_->setObjectName("books");
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setHeaderLabels({tr("Title"), tr("Kind"), tr("Size"), tr("Read")});
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(Title, QHeaderView::Stretch);
    list_->setSortingEnabled(true);
    list_->sortByColumn(Title, Qt::AscendingOrder);
    add_ = new QPushButton(tr("&Add Books…"), this);
    copy_ = new QPushButton(tr("Save a &Copy…"), this);
    open_ = new QPushButton(tr("&Open"), this);
    open_->setToolTip(tr("In this computer's own program for such files."));
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(add_);
    buttons->addStretch();
    buttons->addWidget(copy_);
    buttons->addWidget(open_);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(banner_);
    lay->addWidget(hint);
    lay->addWidget(list_);
    lay->addLayout(buttons);

    const auto chosen = [this] {
        copy_->setEnabled(!selected().isEmpty());
        open_->setEnabled(!selected().isEmpty());
    };
    const auto open = [this] {
        if (!selected().isEmpty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(selected()));
        }
    };
    connect(list_, &QTreeWidget::itemSelectionChanged, this, chosen);
    connect(list_, &QTreeWidget::itemActivated, this, open);
    connect(open_, &QPushButton::clicked, this, open);
    connect(add_, &QPushButton::clicked, this, &BooksTab::choose);
    connect(copy_, &QPushButton::clicked, this, &BooksTab::saveCopy);
    chosen();
}

QString BooksTab::selected() const
{
    const auto items = list_->selectedItems();
    return items.isEmpty() ? QString() : booksDir() + "/" + items[0]->data(Title, Qt::UserRole).toString();
}

void BooksTab::activate(bool)
{
    const QString was = QFileInfo(selected()).fileName();
    list_->setSortingEnabled(false);
    list_->clear();
    int n = 0;
    if (Card::instance().use(Card::None, true) >= 0) {
        const int dh = hal_fs_dir_open(BOOKS); // the device's own view: names too long for it are left out
        hal_fs_entry_t e;
        while (dh >= 0 && hal_fs_dir_read(dh, &e) == 1) {
            const QString name = QString::fromUtf8(e.name);
            if (e.is_dir || !isBook(name)) {
                continue;
            }
            QString title;
            const int far = howFar(e, &title);
            auto *row = new Row(list_);
            row->setText(Title, title.isEmpty() ? QFileInfo(name).completeBaseName() : title);
            row->setToolTip(Title, name);
            row->setData(Title, Qt::UserRole, name);
            const QString end = QFileInfo(name).suffix().toLower();
            row->setText(Kind, end == "txt" ? tr("Text") : end == "md" ? tr("Markdown") : end == "epub" ? tr("EPUB") : tr("Web page"));
            row->setText(Size, QLocale().formattedDataSize(e.size));
            row->setData(Size, Qt::UserRole, qlonglong(e.size));
            row->setText(Read, far < 0 ? QString() : tr("%1 %").arg(far));
            row->setData(Read, Qt::UserRole, qlonglong(far));
            n++;
        }
        if (dh >= 0) {
            hal_fs_dir_close(dh);
        }
    }
    list_->setSortingEnabled(true);
    reveal(was);
    setBanner(banner_, n > kMost ? tr("The Almanac lists %1 books; some of these won't show there.").arg(kMost) : QString());
    emit status(counted(n, tr("1 book"), tr("%1 books")));
}

void BooksTab::reveal(const QString &name)
{
    for (int i = 0; i < list_->topLevelItemCount(); i++) {
        auto *row = list_->topLevelItem(i);
        if (row->data(Title, Qt::UserRole).toString() == name) {
            list_->setCurrentItem(row);
            return;
        }
    }
}

void BooksTab::choose()
{
    add(QFileDialog::getOpenFileNames(this, tr("Add Books"), {},
                                      tr("Books (*.txt *.md *.epub *.html *.htm *.xhtml)")));
}

void BooksTab::add(const QStringList &files)
{
    if (files.isEmpty() || !Card::instance().isOpen()) {
        return;
    }
    const QDir dir(booksDir());
    QStringList failed;
    QString last;
    int added = 0;
    for (const QString &file : files) {
        const QFileInfo from(file);
        if (!isBook(from.fileName()) || !from.isFile()) {
            failed << tr("%1: Reader can't open this kind of file.").arg(from.fileName());
            continue;
        }
        const QString name = cardName(from.fileName());
        const QFileInfo to(dir.filePath(name));
        if (to.exists()) {
            if (to.canonicalFilePath() == from.canonicalFilePath()) {
                continue; // it is the card's own
            }
            if (QMessageBox::question(this, tr("Add Books"), tr("\"%1\" is on the card already. Replace it?").arg(name)) !=
                QMessageBox::Yes) {
                continue;
            }
        }
        // written beside it first: a full card, or one pulled out, leaves the old book whole
        dir.mkpath(".");
        const QString why = copyOut(file, to.filePath());
        if (!why.isEmpty()) {
            failed << tr("%1: %2").arg(from.fileName(), why);
            continue;
        }
        last = name;
        added++;
    }
    activate(true);
    if (added) {
        reveal(last);
        emit status(counted(added, tr("1 book added"), tr("%1 books added")));
    }
    if (!failed.isEmpty()) {
        QMessageBox::warning(this, tr("Add Books"), tr("Not added:") + "\n\n" + failed.join('\n'));
    }
}

void BooksTab::saveCopy()
{
    const QString from = selected();
    if (from.isEmpty()) {
        return;
    }
    const QString to = QFileDialog::getSaveFileName(
        this, tr("Save a Copy"), QDir::home().filePath(QFileInfo(from).fileName()));
    if (!to.isEmpty()) {
        const QString why = copyOut(from, to);
        if (!why.isEmpty()) {
            QMessageBox::warning(this, tr("Save a Copy"), why);
        }
    }
}

void BooksTab::dragEnterEvent(QDragEnterEvent *e)
{
    for (const QUrl &u : e->mimeData()->urls()) {
        if (Card::instance().isOpen() && u.isLocalFile() && isBook(u.fileName())) {
            e->setDropAction(Qt::CopyAction);
            e->accept();
            return;
        }
    }
}

void BooksTab::dropEvent(QDropEvent *e)
{
    QStringList files;
    for (const QUrl &u : e->mimeData()->urls()) {
        if (u.isLocalFile()) {
            files << u.toLocalFile();
        }
    }
    e->setDropAction(Qt::CopyAction); // never a move: the program they came from would delete them
    e->accept();
    QMetaObject::invokeMethod(this, [this, files] { add(files); }, Qt::QueuedConnection);
}
