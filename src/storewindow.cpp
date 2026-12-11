#include "storewindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "apps.h"
#include "card.h"
#include "storeclient.h"

// Text from a catalog put into Markdown as plain text.
static QString md(const QString &t)
{
    QString o;
    for (QChar c : t) {
        if (QStringLiteral("\\`*_{}[]()#+-.!<>|~").contains(c)) {
            o += '\\';
        }
        o += c;
    }
    return o;
}

static QString sizeText(quint32 b)
{
    if (b < 1024) {
        return QObject::tr("%1 bytes").arg(b);
    }
    if (b < 1024 * 1024) {
        return QObject::tr("%1 KB").arg((b + 1023) / 1024);
    }
    return QObject::tr("%1 MB").arg(b / 1048576.0, 0, 'f', 1);
}

StoreWindow::StoreWindow(const QString &dataDir, const QString &cardRoot, QWidget *parent)
    : QDialog(parent), client_(new StoreClient(dataDir, this)), card_(cardRoot)
{
    setWindowTitle(tr("App Store"));
    auto *lay = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search apps"));
    search_->setClearButtonEnabled(true);
    updatesOnly_ = new QCheckBox(tr("&Updates only"), this);
    refresh_ = new QPushButton(tr("&Refresh"), this);
    auto *sources = new QPushButton(tr("&Sources…"), this);
    top->addWidget(search_, 1);
    top->addWidget(updatesOnly_);
    top->addWidget(refresh_);
    top->addWidget(sources);
    lay->addLayout(top);

    auto *split = new QSplitter(this);
    list_ = new QListWidget(split);
    list_->setIconSize(QSize(32, 32));
    list_->setWordWrap(true);
    auto *right = new QWidget(split);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    page_ = new QTextBrowser(right);
    page_->setOpenLinks(false);
    auto *buttons = new QHBoxLayout;
    install_ = new QPushButton(tr("&Install"), right);
    remove_ = new QPushButton(tr("Re&move from Card"), right);
    buttons->addWidget(install_);
    buttons->addWidget(remove_);
    buttons->addStretch(1);
    rl->addWidget(page_, 1);
    rl->addLayout(buttons);
    split->addWidget(list_);
    split->addWidget(right);
    split->setStretchFactor(0, 2);
    split->setStretchFactor(1, 3);
    lay->addWidget(split, 1);

    auto *bottom = new QHBoxLayout;
    cardLabel_ = new QLabel(this);
    auto *chooseCard = new QPushButton(tr("&Card…"), this);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, this);
    bottom->addWidget(cardLabel_);
    bottom->addWidget(chooseCard);
    bottom->addWidget(status_, 1);
    bottom->addWidget(close);
    lay->addLayout(bottom);

    connect(search_, &QLineEdit::textChanged, this, &StoreWindow::fill);
    connect(updatesOnly_, &QCheckBox::toggled, this, &StoreWindow::fill);
    connect(refresh_, &QPushButton::clicked, this, [this]() { start(true); });
    connect(sources, &QPushButton::clicked, this, &StoreWindow::manageSources);
    connect(chooseCard, &QPushButton::clicked, this, &StoreWindow::chooseCard);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(install_, &QPushButton::clicked, this, &StoreWindow::installSelected);
    connect(remove_, &QPushButton::clicked, this, &StoreWindow::removeSelected);
    connect(list_, &QListWidget::currentRowChanged, this, [this]() { showApp(selected()); });
    connect(page_, &QTextBrowser::anchorClicked, this, [](const QUrl &u) {
        if (u.scheme() == "https" || u.scheme() == "http" || u.scheme() == "mailto") {
            QDesktopServices::openUrl(u);
        }
    });
    connect(client_, &StoreClient::refreshed, this, [this](const QStringList &errors) {
        refresh_->setEnabled(true);
        desc_.clear();
        fill();
        status_->setText(errors.isEmpty() ? tr("Up to date.") : errors.join(' '));
    });
    connect(client_, &StoreClient::pageReady, this, [this](int i, const QString &d, const QString &error) {
        desc_[i] = error.isEmpty() ? d : "*" + md(error) + "*";
        if (selected() == i) {
            showApp(i);
        }
    });
    connect(client_, &StoreClient::iconReady, this, [this](int i, const QImage &img) {
        if (i >= client_->apps().size()) {
            return;
        }
        icons_[QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(client_->apps()[i].app.icon_sha256), 32).toHex())] = img;
        fill();
    });
    connect(client_, &StoreClient::installed, this, [this](int i, bool ok, const QString &why) {
        QApplication::restoreOverrideCursor();
        install_->setEnabled(true);
        readCard();
        fill();
        if (!ok) {
            QMessageBox::warning(this, tr("App Store"), why);
            return;
        }
        status_->setText(tr("Installed %1 %2. It appears in the device's launcher once the card "
                            "is back in it.")
                             .arg(QString::fromUtf8(client_->apps()[i].app.name),
                                  QString::fromUtf8(client_->apps()[i].app.version)));
    });
    readCard();
    resize(820, 560);
}

void StoreWindow::start(bool refresh)
{
    fill();
    if (client_->sources().isEmpty()) {
        page_->setMarkdown(tr("## No sources yet\n\nAn app store source is a website or a GitHub "
                              "repository that lists apps, signed with its own key. Add one with "
                              "**Sources… ▸ Add…**: its key's fingerprint is shown, to compare "
                              "with the one its owner gives."));
        return;
    }
    if (refresh) {
        refresh_->setEnabled(false);
        status_->setText(tr("Getting the lists…"));
        client_->refresh();
    }
}

void StoreWindow::readCard()
{
    installed_.clear();
    from_.clear();
    if (!card_.isEmpty()) {
        for (const AppPackage &a : Apps::installed(card_)) {
            installed_[a.id] = a.version;
            from_[a.id] = Apps::origin(card_, a.id);
        }
    }
    cardLabel_->setText(card_.isEmpty() ? tr("No card chosen.") : tr("Card: %1").arg(card_));
}

void StoreWindow::chooseCard()
{
    QString dir = QFileDialog::getExistingDirectory(
        this, tr("Install on which card? (the card, or the folder that holds its PDA folder)"),
        card_.isEmpty() ? QSettings().value("card/last").toString() : card_);
    if (dir.isEmpty()) {
        return;
    }
    QString root = Card::findRoot(dir);
    if (root.isEmpty()) {
        QMessageBox::warning(this, tr("App Store"), tr("%1 has no PDA folder: it isn't an Almanac card.").arg(dir));
        return;
    }
    card_ = root;
    readCard();
    fill();
}

int StoreWindow::selected() const
{
    QListWidgetItem *it = list_->currentItem();
    return it ? it->data(Qt::UserRole).toInt() : -1;
}

void StoreWindow::fill()
{
    int keep = selected();
    QString needle = search_->text().trimmed();
    list_->blockSignals(true);
    list_->clear();
    const QList<StoreEntry> &apps = client_->apps();
    for (int i = 0; i < apps.size(); i++) {
        const store_app_t &a = apps[i].app;
        QString id = QString::fromUtf8(a.id), name = QString::fromUtf8(a.name);
        QString have = installed_.value(id);
        bool update = client_->isUpdate(i, have, from_.value(id));
        if (updatesOnly_->isChecked() && !update) {
            continue;
        }
        if (!needle.isEmpty() &&
            !(name.contains(needle, Qt::CaseInsensitive) || id.contains(needle, Qt::CaseInsensitive) ||
              QString::fromUtf8(a.summary).contains(needle, Qt::CaseInsensitive) ||
              QString::fromUtf8(a.author).contains(needle, Qt::CaseInsensitive))) {
            continue;
        }
        QString state = a.too_new ? tr("needs a newer system")
                        : update  ? tr("update %1").arg(QString::fromUtf8(a.version))
                        : !have.isEmpty() ? tr("installed")
                                          : QString::fromUtf8(a.version);
        QPixmap pm(32, 32);
        pm.fill(Qt::white);
        QPainter p(&pm);
        QString sum = QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(a.icon_sha256), 32).toHex());
        if (a.has_icon && icons_.contains(sum)) {
            const QImage &img = icons_[sum];
            p.drawImage((32 - img.width()) / 2, (32 - img.height()) / 2, img);
        } else {
            p.drawRoundedRect(4, 4, 23, 23, 3, 3);
            if (a.has_icon && !icons_.contains(sum)) {
                icons_[sum] = QImage(); // asked for once
                client_->fetchIcon(i);
            }
        }
        p.end();
        auto *item = new QListWidgetItem(QIcon(pm), QString("%1  (%2)\n%3").arg(name, state, QString::fromUtf8(a.summary)), list_);
        item->setData(Qt::UserRole, i);
        item->setToolTip(tr("From %1").arg(client_->sources()[apps[i].source].name));
        if (i == keep) {
            list_->setCurrentItem(item);
        }
    }
    list_->blockSignals(false);
    if (!list_->currentItem() && list_->count() > 0) {
        list_->setCurrentRow(0);
    } else {
        showApp(selected());
    }
    if (list_->count() == 0 && !client_->sources().isEmpty()) {
        page_->setMarkdown(updatesOnly_->isChecked() ? tr("No updates for the apps on this card.")
                                                     : tr("No apps to show."));
    }
}

void StoreWindow::showApp(int i)
{
    const QList<StoreEntry> &apps = client_->apps();
    if (i < 0 || i >= apps.size()) {
        install_->setEnabled(false);
        remove_->setEnabled(false);
        return;
    }
    const store_app_t &a = apps[i].app;
    QString id = QString::fromUtf8(a.id), have = installed_.value(id);
    bool update = client_->isUpdate(i, have, from_.value(id));
    QString text = "## " + md(QString::fromUtf8(a.name)) + "\n\n";
    if (a.summary[0]) {
        text += "**" + md(QString::fromUtf8(a.summary)) + "**\n\n";
    }
    QString ver = tr("Version %1").arg(md(QString::fromUtf8(a.version)));
    if (!have.isEmpty()) {
        ver += have == QString::fromUtf8(a.version) ? tr(", installed") : tr(" (on the card: %1)").arg(md(have));
    }
    text += ver + ", " + sizeText(a.size) + "  \n";
    if (a.author[0]) {
        text += tr("By %1").arg(md(QString::fromUtf8(a.author))) + "  \n";
    }
    text += tr("From %1").arg(md(client_->sources()[apps[i].source].name));
    if (a.updated[0]) {
        text += ", " + md(QString::fromUtf8(a.updated));
    }
    text += "\n\n";
    QStringList needs;
    if (a.needs & STORE_NEEDS_NET) {
        needs << tr("the network");
    }
    if (a.needs & STORE_NEEDS_RECORDS) {
        needs << tr("your records");
    }
    if (a.needs & STORE_NEEDS_TRACKS) {
        needs << tr("your GPS tracks");
    }
    if (!needs.isEmpty()) {
        text += tr("It asks to use: %1. The device asks you first.").arg(needs.join(", ")) + "\n\n";
    }
    if (a.too_new) {
        text += tr("*It needs a newer Almanac system than this version of Almanac Desktop knows.*") + "\n\n";
    }
    text += "---\n\n";
    if (desc_.contains(i)) {
        text += desc_[i];
    } else if (a.has_page) {
        text += tr("*Getting its description…*");
        desc_[i] = tr("*Getting its description…*");
        client_->fetchPage(i);
    }
    page_->document()->setMarkdown(text, QTextDocument::MarkdownFeatures(
                                             QTextDocument::MarkdownDialectGitHub | QTextDocument::MarkdownNoHTML));
    bool other = !have.isEmpty() && from_.value(id) != client_->sources()[apps[i].source].url;
    install_->setText(update ? tr("&Update") : have.isEmpty() ? tr("&Install") : tr("Re&place"));
    install_->setEnabled(!a.too_new && !card_.isEmpty() && !client_->busy() &&
                         (have.isEmpty() || update || other));
    install_->setToolTip(card_.isEmpty() ? tr("Choose a card first (Card…).") : QString());
    remove_->setEnabled(!have.isEmpty());
}

void StoreWindow::installSelected()
{
    int i = selected();
    if (i < 0 || card_.isEmpty()) {
        return;
    }
    const StoreEntry &e = client_->apps()[i];
    QString id = QString::fromUtf8(e.app.id), have = installed_.value(id);
    QString src = client_->sources()[e.source].name;
    QString q;
    if (have.isEmpty()) {
        q = tr("Install %1 %2 from %3 (%4) on %5?")
                .arg(QString::fromUtf8(e.app.name), QString::fromUtf8(e.app.version), src, sizeText(e.app.size), card_);
    } else {
        q = tr("%1 %2 with %3 from %4 (%5)? Its data is kept.")
                .arg(client_->isUpdate(i, have, from_.value(id)) ? tr("Update") : tr("Replace"), have,
                     QString::fromUtf8(e.app.version), src, sizeText(e.app.size));
        if (from_.value(id) != client_->sources()[e.source].url) {
            q += " " + tr("It came from somewhere else.");
        }
    }
    if (QMessageBox::question(this, tr("App Store"), q) != QMessageBox::Yes) {
        return;
    }
    install_->setEnabled(false);
    status_->setText(tr("Downloading %1…").arg(QString::fromUtf8(e.app.name)));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    client_->install(i, card_);
}

void StoreWindow::removeSelected()
{
    int i = selected();
    if (i < 0 || card_.isEmpty()) {
        return;
    }
    QString id = QString::fromUtf8(client_->apps()[i].app.id), name = QString::fromUtf8(client_->apps()[i].app.name);
    if (QMessageBox::warning(this, tr("App Store"),
                             tr("Delete %1 and its data from the card?").arg(name),
                             QMessageBox::Yes | QMessageBox::Cancel) != QMessageBox::Yes) {
        return;
    }
    QString why;
    if (!Apps::remove(id, card_, &why)) {
        QMessageBox::warning(this, tr("App Store"), why);
        return;
    }
    readCard();
    fill();
}

void StoreWindow::manageSources()
{
    QDialog d(this);
    d.setWindowTitle(tr("Store Sources"));
    auto *lay = new QVBoxLayout(&d);
    auto *list = new QListWidget(&d);
    auto refill = [this, list]() {
        list->clear();
        for (const StoreSource &s : client_->sources()) {
            auto *it = new QListWidgetItem(tr("%1\n%2\nKey: %3").arg(s.name, s.url, StoreClient::fingerprint(s.key)), list);
            it->setData(Qt::UserRole, s.url);
        }
    };
    refill();
    lay->addWidget(list);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Close, &d);
    QPushButton *add = bb->addButton(tr("&Add…"), QDialogButtonBox::ActionRole);
    QPushButton *rm = bb->addButton(tr("&Remove"), QDialogButtonBox::ActionRole);
    lay->addWidget(bb);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    connect(add, &QPushButton::clicked, &d, [this, refill]() {
        addSource();
        refill();
    });
    connect(rm, &QPushButton::clicked, &d, [this, list, refill, &d]() {
        QListWidgetItem *it = list->currentItem();
        if (it && QMessageBox::question(&d, tr("Store Sources"),
                                        tr("Remove %1? Apps from it stay on the card.").arg(it->data(Qt::UserRole).toString())) ==
                      QMessageBox::Yes) {
            client_->removeSource(it->data(Qt::UserRole).toString());
            refill();
        }
    });
    d.resize(520, 320);
    d.exec();
    desc_.clear();
    fill();
}

void StoreWindow::addSource()
{
    bool ok = false;
    QString typed = QInputDialog::getText(this, tr("Add a Source"),
                                          tr("The source's address (a website, or github.com/OWNER/REPO):"),
                                          QLineEdit::Normal, {}, &ok);
    if (!ok || typed.trimmed().isEmpty()) {
        return;
    }
    QString url = StoreClient::sourceUrl(typed);
    if (url.isEmpty()) {
        QMessageBox::warning(this, tr("Add a Source"), tr("That isn't a web address."));
        return;
    }
    QEventLoop loop;
    QByteArray key;
    QString error;
    auto c = connect(client_, &StoreClient::keyFetched, &loop,
                     [&](const QString &u, const QByteArray &k, const QString &e) {
                         if (u == url) {
                             key = k;
                             error = e;
                             loop.quit();
                         }
                     });
    QApplication::setOverrideCursor(Qt::WaitCursor);
    client_->fetchKey(url);
    loop.exec();
    QApplication::restoreOverrideCursor();
    disconnect(c);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Add a Source"), error);
        return;
    }
    QMessageBox trust(QMessageBox::Question, tr("Trust This Source?"),
                      tr("%1\n\nIts key's fingerprint is:\n\n%2\n\nTrust it only if the source's owner "
                         "gives the same one.")
                          .arg(url, StoreClient::fingerprint(key)),
                      QMessageBox::NoButton, this);
    trust.addButton(tr("Trust"), QMessageBox::AcceptRole);
    trust.addButton(QMessageBox::Cancel);
    trust.exec();
    if (trust.buttonRole(trust.clickedButton()) != QMessageBox::AcceptRole) {
        return;
    }
    QString name = QInputDialog::getText(this, tr("Add a Source"), tr("A name for it:"), QLineEdit::Normal,
                                         QUrl(url).host(), &ok);
    if (!ok) {
        return;
    }
    client_->addSource(name.trimmed().isEmpty() ? QUrl(url).host() : name.trimmed(), url, key);
    start(true);
}
