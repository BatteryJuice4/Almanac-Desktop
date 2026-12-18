#include "memotab.h"

#include <QCheckBox>
#include <QHBoxLayout>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

#include "card.h"
#include "history.h"

MemoTab::MemoTab(QWidget *parent) : Tab(parent)
{
    banner_ = makeBanner(this);
    list_ = new QListWidget(this);
    edit_ = new QPlainTextEdit(this);
    edit_->setPlaceholderText(tr("The first line is the memo's title."));
    private_ = new QCheckBox(tr("&Private"), this);
    new_ = new QPushButton(tr("&New Memo"), this);
    save_ = new QPushButton(tr("&Save"), this);
    delete_ = new QPushButton(tr("&Delete"), this);

    auto *right = new QWidget(this);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    rl->addWidget(edit_);
    auto *buttons = new QHBoxLayout;
    buttons->addWidget(private_);
    buttons->addStretch();
    buttons->addWidget(new_);
    buttons->addWidget(delete_);
    buttons->addWidget(save_);
    rl->addLayout(buttons);
    auto *split = new QSplitter(this);
    split->addWidget(list_);
    split->addWidget(right);
    split->setStretchFactor(1, 3);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(banner_);
    lay->addWidget(split);

    connect(list_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (filling_ || row == cur_) {
            return;
        }
        if (!saveCurrent()) {
            filling_ = true;
            list_->setCurrentRow(cur_);
            filling_ = false;
            return;
        }
        show(list_->currentRow());
    });
    connect(edit_, &QPlainTextEdit::textChanged, this, [this] {
        if (!filling_) {
            dirty_ = true;
            emit touched();
        }
    });
    connect(private_, &QCheckBox::toggled, this, [this] {
        if (!filling_) {
            dirty_ = true;
            emit touched();
        }
    });
    connect(new_, &QPushButton::clicked, this, &MemoTab::newMemo);
    connect(save_, &QPushButton::clicked, this, [this] { saveCurrent(); });
    connect(delete_, &QPushButton::clicked, this, &MemoTab::deleteMemo);
}

void MemoTab::activate(bool reload)
{
    int n = Card::instance().use(Card::Memos, reload);
    setBanner(banner_, n < 0 ? tr("Cannot read the memos (%1).").arg(n) : QString());
    QString name = cur_ >= 0 && cur_ < memo_db_count() && !reload
                       ? QString::fromUtf8(memo_db_name(cur_))
                       : QString();
    fill(name);
}

void MemoTab::reveal(const QString &id)
{
    if (saveCurrent()) {
        fill(id);
    }
}

bool MemoTab::leave()
{
    return saveCurrent();
}

void MemoTab::fill(const QString &selectName)
{
    filling_ = true;
    list_->clear();
    bool ok = Card::instance().current() == Card::Memos;
    int n = ok ? memo_db_count() : 0;
    int sel = -1, first = -1, hidden = 0;
    const bool hide = hidesPrivate();
    for (int i = 0; i < n; i++) {
        QString title = memo_db_shut(i) ? encryptedName() : QString::fromUtf8(memo_db_title(i));
        auto *it = new QListWidgetItem(title.isEmpty() ? tr("(untitled)") : title, list_);
        it->setToolTip(QString::fromUtf8(memo_db_name(i)));
        if (hide && memo_db_private(i)) { // (rows are the memos' numbers: hidden, not left out)
            it->setHidden(true);
            hidden++;
            continue;
        }
        first = first < 0 ? i : first;
        if (selectName == QString::fromUtf8(memo_db_name(i))) {
            sel = i;
        }
    }
    sel = sel < 0 ? first : sel;
    if (n >= MEMO_MAX) {
        setBanner(banner_,
                  tr("Only the first %1 memos are shown (the device's limit).").arg(MEMO_MAX));
    }
    list_->setCurrentRow(sel);
    filling_ = false;
    show(sel);
    new_->setEnabled(ok);
    emit status(withHidden(counted(n - hidden, tr("1 memo"), tr("%1 memos")), hidden));
}

void MemoTab::show(int i)
{
    filling_ = true;
    cur_ = i;
    dirty_ = false;
    static char buf[MEMO_TEXT_MAX];
    bool editable = true;
    if (i >= 0 && Card::instance().current() == Card::Memos) {
        int n = memo_db_read(i, buf, sizeof(buf));
        if (n == HAL_FS_ENOSPC) {
            editable = false; // too big for the device's editor: shown, never rewritten
            buf[sizeof(buf) - 1] = '\0';
        } else if (n < 0) {
            buf[0] = '\0';
            editable = false;
        }
        if (memo_db_shut(i)) {
            snprintf(buf, sizeof(buf), "%s", encryptedNote().toUtf8().constData());
            editable = false;
        }
        edit_->setPlainText(QString::fromUtf8(buf));
        private_->setChecked(memo_db_private(i));
    } else {
        edit_->clear();
        private_->setChecked(false);
    }
    edit_->setReadOnly(!editable);
    private_->setEnabled(editable);
    save_->setEnabled(editable);
    delete_->setEnabled(i >= 0);
    if (!editable) {
        setBanner(banner_, tr("This memo is longer than the device can edit (%1 bytes). It "
                              "is shown read-only.")
                               .arg(MEMO_TEXT_MAX - 1));
    }
    filling_ = false;
}

bool MemoTab::saveCurrent()
{
    if (!dirty_ || edit_->isReadOnly() || Card::instance().use(Card::Memos) < 0) {
        return true;
    }
    QByteArray text = edit_->toPlainText().toUtf8();
    if (text.size() >= MEMO_TEXT_MAX) {
        QMessageBox::warning(
            this, tr("Memo Pad"),
            tr("The memo is too long for the device (%1 bytes at most).").arg(MEMO_TEXT_MAX - 1));
        return false;
    }
    if (text.trimmed().isEmpty() && cur_ < 0) {
        dirty_ = false;
        return true; // an empty new memo: nothing to keep
    }
    int r;
    {
        History::Change note(cur_ < 0 ? tr("New Memo") : tr("Change to a Memo"), {Card::Memos});
        r = memo_db_save_ex(cur_, text.constData(), private_->isChecked());
    }
    dirty_ = false;
    if (r < 0 && !text.trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("Memo Pad"), tr("Saving the memo failed (%1).").arg(r));
        return false;
    }
    QString name = r >= 0 ? QString::fromUtf8(memo_db_name(r)) : QString();
    fill(name); // titles and order may have changed (an emptied memo is deleted)
    return true;
}

void MemoTab::newMemo()
{
    if (!saveCurrent()) {
        return;
    }
    filling_ = true;
    list_->setCurrentRow(-1);
    filling_ = false;
    show(-1);
    edit_->setFocus();
}

void MemoTab::deleteMemo()
{
    if (cur_ < 0 || Card::instance().use(Card::Memos) < 0) {
        return;
    }
    if (QMessageBox::question(this, tr("Memo Pad"),
                              tr("Delete \"%1\"?").arg(QString::fromUtf8(memo_db_title(cur_)))) !=
        QMessageBox::Yes) {
        return;
    }
    int r;
    {
        History::Change note(tr("Delete Memo"), {Card::Memos});
        r = memo_db_delete(cur_);
    }
    if (r < 0) {
        QMessageBox::warning(this, tr("Memo Pad"), tr("Deleting the memo failed (%1).").arg(r));
    }
    dirty_ = false;
    fill();
}
