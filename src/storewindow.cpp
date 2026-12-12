#include "storewindow.h"

#include <QApplication>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QEventLoop>
#include <QFileDialog>
#include <QFormLayout>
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
#include <QTabBar>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "apps.h"
#include "card.h"

extern "C" {
#include "os/part.h"
#include "os/store_idx.h"
}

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

static int vcmp(const QString &a, const QString &b)
{
    return store_version_cmp(a.toUtf8().constData(), b.toUtf8().constData());
}

StoreWindow::StoreWindow(const QString &dataDir, const QString &cardRoot, QWidget *parent)
    : QDialog(parent), client_(new StoreClient(dataDir, this)), card_(cardRoot)
{
    setWindowTitle(tr("App Store"));
    auto *lay = new QVBoxLayout(this);
    auto *top = new QHBoxLayout;
    tabs_ = new QTabBar(this);
    tabs_->addTab(tr("Apps"));
    tabs_->addTab(tr("Installed"));
    tabs_->addTab(tr("Updates"));
    tabs_->setExpanding(false);
    search_ = new QLineEdit(this);
    search_->setPlaceholderText(tr("Search apps"));
    search_->setClearButtonEnabled(true);
    QSizePolicy sp = search_->sizePolicy();
    sp.setRetainSizeWhenHidden(true); // the buttons keep their place on the other tabs
    search_->setSizePolicy(sp);
    refresh_ = new QPushButton(tr("&Refresh"), this);
    auto *sources = new QPushButton(tr("&Sources…"), this);
    top->addWidget(tabs_);
    top->addWidget(search_, 1);
    top->addWidget(refresh_);
    top->addWidget(sources);
    lay->addLayout(top);

    auto *split = new QSplitter(this);
    auto *left = new QWidget(split);
    auto *ll = new QVBoxLayout(left);
    ll->setContentsMargins(0, 0, 0, 0);
    list_ = new QListWidget(left);
    list_->setIconSize(QSize(32, 32));
    updateAll_ = new QPushButton(tr("Update &All"), left);
    ll->addWidget(list_, 1);
    ll->addWidget(updateAll_);

    auto *right = new QWidget(split);
    auto *rl = new QVBoxLayout(right);
    rl->setContentsMargins(0, 0, 0, 0);
    auto *headRow = new QHBoxLayout;
    head_ = new QLabel(right);
    head_->setTextFormat(Qt::RichText);
    install_ = new QPushButton(tr("&Install"), right);
    install_->setDefault(true);
    remove_ = new QPushButton(tr("Re&move"), right);
    headRow->addWidget(head_, 1);
    headRow->addWidget(install_);
    headRow->addWidget(remove_);
    rl->addLayout(headRow);
    auto *choose = new QFormLayout;
    version_ = new QComboBox(right);
    source_ = new QComboBox(right);
    sourceLabel_ = new QLabel(right);
    auto *srcRow = new QHBoxLayout;
    srcRow->addWidget(source_);
    srcRow->addWidget(sourceLabel_);
    srcRow->addStretch(1);
    auto *verRow = new QHBoxLayout;
    verRow->addWidget(version_);
    verRow->addStretch(1);
    version_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    source_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    auto *vl = new QLabel(tr("&Version:"), right);
    vl->setBuddy(version_);
    auto *sl = new QLabel(tr("S&ource:"), right);
    sl->setBuddy(source_);
    choose->addRow(vl, verRow);
    choose->addRow(sl, srcRow);
    rl->addLayout(choose);
    page_ = new QTextBrowser(right);
    page_->setOpenLinks(false);
    rl->addWidget(page_, 1);
    split->addWidget(left);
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

    connect(tabs_, &QTabBar::currentChanged, this, [this]() { fill(); });
    connect(search_, &QLineEdit::textChanged, this, &StoreWindow::fill);
    connect(refresh_, &QPushButton::clicked, this, [this]() { start(true); });
    connect(sources, &QPushButton::clicked, this, &StoreWindow::manageSources);
    connect(chooseCard, &QPushButton::clicked, this, &StoreWindow::chooseCard);
    connect(close, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(install_, &QPushButton::clicked, this, &StoreWindow::installChosen);
    connect(remove_, &QPushButton::clicked, this, &StoreWindow::removeShown);
    connect(updateAll_, &QPushButton::clicked, this, [this]() { updateEntries(updates(), true); });
    connect(list_, &QListWidget::currentRowChanged, this, [this]() {
        int i = selected();
        if (i >= 0) {
            showApp(i);
        } else if (list_->currentItem()) {
            shown_ = -1;
            QString id = list_->currentItem()->data(Qt::UserRole + 1).toString();
            head_->setText("<b>" + names_.value(id).toHtmlEscaped() + "</b>");
            page_->setMarkdown(tr("%1 %2 isn't in any of your sources, so the App Store can't update it.")
                                   .arg(md(names_.value(id)), md(installed_.value(id))));
            install_->setEnabled(false);
            remove_->setEnabled(true);
            version_->setEnabled(false);
            source_->hide();
            sourceLabel_->clear();
        }
    });
    connect(version_, &QComboBox::currentIndexChanged, this, [this]() { drawPage(); });
    connect(source_, &QComboBox::activated, this, [this](int k) {
        int i = source_->itemData(k).toInt();
        if (i != shown_) {
            showApp(i);
        }
    });
    connect(page_, &QTextBrowser::anchorClicked, this, [this](const QUrl &u) {
        if (u.scheme() == "almanac" && u.path() == "new") {
            showNew_ = !showNew_;
            drawPage();
        } else if (u.scheme() == "https" || u.scheme() == "http" || u.scheme() == "mailto") {
            QDesktopServices::openUrl(u);
        }
    });
    connect(client_, &StoreClient::refreshed, this, [this](const QStringList &errors) {
        refresh_->setEnabled(true);
        pages_.clear();
        pageErr_.clear();
        fill();
        status_->setText(errors.isEmpty() ? tr("Up to date.") : errors.join(' '));
    });
    connect(client_, &StoreClient::pageReady, this, [this](int i, const StorePage &p, const QString &error) {
        pages_[i] = p;
        pageErr_[i] = error;
        if (shown_ == i) {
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
        const store_app_t &a = client_->apps()[i].app;
        if (!queue_.isEmpty()) {
            if (ok) {
                queueDone_++;
            } else {
                queueFailed_ << QString::fromUtf8(a.name) + ": " + why;
            }
            queue_.removeFirst();
            nextInQueue();
            return;
        }
        QApplication::restoreOverrideCursor();
        readCard();
        fill();
        if (!ok) {
            QMessageBox::warning(this, tr("App Store"), why);
            return;
        }
        status_->setText(tr("Installed %1. It appears in the device's launcher once the card is "
                            "back in it.")
                             .arg(QString::fromUtf8(a.name)));
    });
    readCard();
    resize(900, 600);
}

void StoreWindow::start(bool refresh)
{
    fill();
    if (client_->sources().isEmpty()) {
        head_->clear();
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

void StoreWindow::setTab(Tab t)
{
    tabs_->setCurrentIndex(int(t));
}

void StoreWindow::readCard()
{
    installed_.clear();
    names_.clear();
    from_.clear();
    if (!card_.isEmpty()) {
        for (const AppPackage &a : Apps::installed(card_)) {
            installed_[a.id] = a.version;
            names_[a.id] = a.name.isEmpty() ? a.id : a.name;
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

bool StoreWindow::isUpdate(int i) const
{
    QString id = QString::fromUtf8(client_->apps()[i].app.id);
    return client_->isUpdate(i, installed_.value(id), from_.value(id));
}

QList<int> StoreWindow::updates() const
{
    QList<int> out;
    for (int i = 0; i < client_->apps().size(); i++) {
        if (isUpdate(i)) {
            out << i;
        }
    }
    return out;
}

// As the device does: the source it came from, else the newest version this system runs.
int StoreWindow::pick(const QString &id) const
{
    const QList<StoreEntry> &apps = client_->apps();
    int best = -1;
    for (int i = 0; i < apps.size(); i++) {
        const store_app_t &a = apps[i].app;
        if (QString::fromUtf8(a.id) != id) {
            continue;
        }
        if (installed_.contains(id) && from_.value(id) == client_->sources()[apps[i].source].url) {
            return i;
        }
        const store_app_t *b = best >= 0 ? &apps[best].app : nullptr;
        if (!b || (b->too_new && !a.too_new) ||
            (a.too_new == b->too_new && store_version_cmp(a.version, b->version) > 0)) {
            best = i;
        }
    }
    return best;
}

QPixmap StoreWindow::iconFor(int i)
{
    QPixmap pm(32, 32);
    pm.fill(Qt::white);
    QPainter p(&pm);
    const store_app_t *a = i >= 0 ? &client_->apps()[i].app : nullptr;
    QString sum = a ? QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(a->icon_sha256), 32).toHex()) : QString();
    if (a && a->has_icon && icons_.contains(sum) && !icons_[sum].isNull()) {
        const QImage &img = icons_[sum];
        p.drawImage((32 - img.width()) / 2, (32 - img.height()) / 2, img);
    } else {
        p.drawRoundedRect(4, 4, 23, 23, 3, 3);
        if (a && a->has_icon && !icons_.contains(sum)) {
            icons_[sum] = QImage(); // asked for once
            client_->fetchIcon(i);
        }
    }
    return pm;
}

int StoreWindow::selected() const
{
    QListWidgetItem *it = list_->currentItem();
    return it ? it->data(Qt::UserRole).toInt() : -1;
}

void StoreWindow::fill()
{
    const int tab = tabs_->currentIndex();
    const QList<StoreEntry> &apps = client_->apps();
    const QList<int> ups = updates();
    tabs_->setTabText(TabUpdates, ups.isEmpty() ? tr("Updates") : tr("Updates (%1)").arg(ups.size()));
    search_->setVisible(tab == TabApps);
    updateAll_->setVisible(tab == TabUpdates);
    updateAll_->setEnabled(!ups.isEmpty() && !card_.isEmpty() && queue_.isEmpty());
    int keep = shown_;
    QString needle = search_->text().trimmed();
    list_->blockSignals(true);
    list_->clear();
    auto add = [this, keep](int i, const QString &text, const QString &id) {
        auto *item = new QListWidgetItem(QIcon(iconFor(i)), text, list_);
        item->setData(Qt::UserRole, i);
        item->setData(Qt::UserRole + 1, id);
        if (i >= 0) {
            item->setToolTip(tr("From %1").arg(client_->sources()[client_->apps()[i].source].name));
            if (i == keep) {
                list_->setCurrentItem(item);
            }
        }
        return item;
    };
    if (tab == TabApps) {
        QStringList seen;
        for (int k = 0; k < apps.size(); k++) {
            QString id = QString::fromUtf8(apps[k].app.id);
            if (seen.contains(id)) {
                continue;
            }
            seen << id;
            int i = pick(id);
            const store_app_t &a = apps[i].app;
            QString name = QString::fromUtf8(a.name);
            if (!needle.isEmpty() &&
                !(name.contains(needle, Qt::CaseInsensitive) || id.contains(needle, Qt::CaseInsensitive) ||
                  QString::fromUtf8(a.summary).contains(needle, Qt::CaseInsensitive) ||
                  QString::fromUtf8(a.author).contains(needle, Qt::CaseInsensitive))) {
                continue;
            }
            QString have = installed_.value(id);
            QString state = a.too_new && have.isEmpty() ? tr("needs a newer system")
                            : isUpdate(i)               ? tr("update to %1").arg(QString::fromUtf8(a.version))
                            : !have.isEmpty()           ? tr("installed")
                                                        : QString::fromUtf8(a.version);
            add(i, QString("%1  (%2)\n%3").arg(name, state, QString::fromUtf8(a.summary)), id);
        }
    } else if (tab == TabInstalled) {
        QStringList ids = installed_.keys();
        std::sort(ids.begin(), ids.end(), [this](const QString &a, const QString &b) {
            return names_.value(a).compare(names_.value(b), Qt::CaseInsensitive) < 0;
        });
        for (const QString &id : ids) {
            int i = pick(id);
            QString where;
            if (i < 0) {
                where = tr("Not from a source");
            } else if (from_.value(id) == client_->sources()[apps[i].source].url) {
                where = tr("From %1").arg(client_->sources()[apps[i].source].name);
            } else {
                where = tr("In %1").arg(client_->sources()[apps[i].source].name);
            }
            QListWidgetItem *it = add(i, QString("%1  %2\n%3").arg(names_.value(id), installed_.value(id), where), id);
            if (i < 0) {
                it->setData(Qt::UserRole, -1);
            }
        }
    } else {
        for (int i : ups) {
            const store_app_t &a = apps[i].app;
            QString id = QString::fromUtf8(a.id);
            QListWidgetItem *it = add(i, {}, id);
            // a row with its own Update button
            auto *w = new QWidget(list_);
            auto *h = new QHBoxLayout(w);
            h->setContentsMargins(4, 2, 4, 2);
            auto *ic = new QLabel(w);
            ic->setPixmap(iconFor(i));
            auto *t = new QLabel(QString("<b>%1</b><br>%2 to %3")
                                     .arg(QString::fromUtf8(a.name).toHtmlEscaped(), installed_.value(id).toHtmlEscaped(),
                                          QString::fromUtf8(a.version).toHtmlEscaped()),
                                 w);
            auto *b = new QPushButton(tr("Update"), w);
            b->setEnabled(!card_.isEmpty());
            h->addWidget(ic);
            h->addWidget(t, 1);
            h->addWidget(b);
            connect(b, &QPushButton::clicked, this, [this, i]() { updateEntries({i}, false); });
            it->setSizeHint(w->sizeHint());
            it->setIcon(QIcon());
            list_->setItemWidget(it, w);
        }
    }
    list_->blockSignals(false);
    if (!list_->currentItem() && list_->count() > 0) {
        list_->setCurrentRow(0);
    } else if (list_->currentItem()) {
        emit list_->currentRowChanged(list_->currentRow());
    }
    if (list_->count() == 0 && !client_->sources().isEmpty()) {
        shown_ = -1;
        head_->clear();
        install_->setEnabled(false);
        remove_->setEnabled(false);
        page_->setMarkdown(tab == TabUpdates     ? tr("Every app on this card is up to date.")
                           : tab == TabInstalled ? (card_.isEmpty() ? tr("Choose a card (Card…).")
                                                                    : tr("No apps on this card."))
                                                 : tr("No apps to show."));
    }
}

void StoreWindow::openEntry(int i)
{
    for (int r = 0; r < list_->count(); r++) {
        if (list_->item(r)->data(Qt::UserRole).toInt() == i) {
            list_->setCurrentRow(r);
            return;
        }
    }
    showApp(i);
}

void StoreWindow::showApp(int i)
{
    const QList<StoreEntry> &apps = client_->apps();
    if (i < 0 || i >= apps.size()) {
        return;
    }
    if (shown_ != i) {
        showNew_ = false;
    }
    shown_ = i;
    const store_app_t &a = apps[i].app;
    QString id = QString::fromUtf8(a.id);
    if (!pages_.contains(i)) {
        StorePage p;
        p.versions << client_->newest(i);
        pages_[i] = p;
        if (a.has_page) {
            pageErr_[i] = tr("Getting its page…");
            client_->fetchPage(i);
        }
    }
    // the versions to choose from
    const StorePage &p = pages_[i];
    QString have = from_.value(id) == client_->sources()[apps[i].source].url ? installed_.value(id) : QString();
    version_->blockSignals(true);
    version_->clear();
    int sel = -1;
    for (int k = 0; k < p.versions.size(); k++) {
        const StoreVersion &v = p.versions[k];
        QString label = v.version;
        if (v.tooNew) {
            label += tr(" (needs a newer system)");
        } else if (!have.isEmpty() && have == v.version) {
            label += tr(" (installed)");
        } else if (k == 0) {
            label += tr(" (newest)");
        }
        version_->addItem(label, k);
        if (sel < 0 && !v.tooNew) {
            sel = k;
        }
    }
    version_->setCurrentIndex(sel < 0 ? 0 : sel);
    version_->setEnabled(p.versions.size() > 1);
    version_->blockSignals(false);
    // the sources that have it
    source_->clear();
    for (int k = 0; k < apps.size(); k++) {
        if (QString::fromUtf8(apps[k].app.id) == id) {
            source_->addItem(client_->sources()[apps[k].source].name, k);
            if (k == i) {
                source_->setCurrentIndex(source_->count() - 1);
            }
        }
    }
    source_->setVisible(source_->count() > 1);
    sourceLabel_->setText(source_->count() > 1 ? QString() : client_->sources()[apps[i].source].name);
    drawPage();
}

void StoreWindow::drawPage()
{
    int i = shown_;
    if (i < 0 || i >= client_->apps().size() || !pages_.contains(i)) {
        return;
    }
    const StoreEntry &e = client_->apps()[i];
    const store_app_t &a = e.app;
    const StorePage &p = pages_[i];
    int k = qBound(0, version_->currentData().toInt(), int(p.versions.size()) - 1);
    const StoreVersion v = p.versions.value(k);
    QString id = QString::fromUtf8(a.id), have = installed_.value(id);
    const QString src = client_->sources()[e.source].url;
    bool fromHere = !have.isEmpty() && from_.value(id) == src;

    head_->setText(QString("<span style='font-size:large'><b>%1</b></span><br>%2")
                       .arg(QString::fromUtf8(a.name).toHtmlEscaped(),
                            tr("by %1").arg(QString::fromUtf8(a.author[0] ? a.author : a.id).toHtmlEscaped())));
    QString text;
    if (a.summary[0]) {
        text += "**" + md(QString::fromUtf8(a.summary)) + "**\n\n";
    }
    text += tr("Size: %1").arg(sizeText(v.size)) + "  \n";
    if (!v.date.isEmpty()) {
        text += tr("Released: %1").arg(md(v.date)) + "  \n";
    }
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
    QStringList parts, optional;
    for (int f = 1; f < PDA_FEAT_COUNT; f++) {
        if (a.parts & HAL_FEAT(f)) {
            const char *hint = part_module_hint(f);
            parts << (hint ? tr("%1 (built in, or %2)").arg(part_title(f), hint) : QString(part_title(f)));
        } else if (a.parts_opt & HAL_FEAT(f)) {
            optional << part_title(f);
        }
    }
    if (!parts.isEmpty()) {
        text += tr("Needs: %1").arg(parts.join(", ")) + "  \n";
    }
    if (!optional.isEmpty()) {
        text += tr("Can use: %1").arg(optional.join(", ")) + "  \n";
    }
    text += tr("Permissions: %1").arg(needs.isEmpty() ? tr("none") : needs.join(", ") + tr(" (the device asks you first)")) + "  \n";
    if (!have.isEmpty()) {
        QString origin = from_.value(id), name;
        for (const StoreSource &s : client_->sources()) {
            if (s.url == origin) {
                name = s.name;
            }
        }
        text += (name.isEmpty() ? tr("Installed: %1").arg(md(have))
                                : tr("Installed: %1, from %2").arg(md(have), md(name))) + "  \n";
    }
    text += "\n";
    if (v.tooNew) {
        text += tr("*This version needs a newer Almanac system than this version of Almanac Desktop knows.*") + "\n\n";
    }
    if (!v.changes.isEmpty()) {
        text += QString("[%1](almanac:new)\n\n")
                    .arg(showNew_ ? tr("Hide what's new in %1").arg(md(v.version))
                                  : tr("Show what's new in %1").arg(md(v.version)));
        if (showNew_) {
            text += v.changes + "\n\n";
        }
    }
    text += "---\n\n";
    if (!pageErr_.value(i).isEmpty()) {
        text += "*" + md(pageErr_.value(i)) + "*\n\n";
    }
    text += p.description;
    page_->document()->setMarkdown(text, QTextDocument::MarkdownFeatures(
                                             QTextDocument::MarkdownDialectGitHub | QTextDocument::MarkdownNoHTML));

    int c = have.isEmpty() ? 1 : vcmp(v.version, have);
    QString label = have.isEmpty() ? tr("&Install")
                    : c > 0        ? tr("&Update")
                    : c < 0        ? tr("&Install Older")
                    : fromHere     ? tr("Installed")
                                   : tr("Re&place");
    install_->setText(label);
    install_->setEnabled(!v.tooNew && !card_.isEmpty() && queue_.isEmpty() && (c != 0 || !fromHere));
    install_->setToolTip(card_.isEmpty() ? tr("Choose a card first (Card…).") : QString());
    remove_->setEnabled(!have.isEmpty());
}

void StoreWindow::installChosen()
{
    int i = shown_;
    if (i < 0 || card_.isEmpty() || !pages_.contains(i)) {
        return;
    }
    const StoreEntry &e = client_->apps()[i];
    const StoreVersion v = pages_[i].versions.value(version_->currentData().toInt());
    QString id = QString::fromUtf8(e.app.id), have = installed_.value(id), name = QString::fromUtf8(e.app.name);
    QString src = client_->sources()[e.source].name;
    QString q;
    int c = have.isEmpty() ? 1 : vcmp(v.version, have);
    if (have.isEmpty()) {
        q = tr("Install %1 %2 from %3 (%4) on %5?").arg(name, v.version, src, sizeText(v.size), card_);
    } else if (c > 0) {
        q = tr("Update %1 from %2 to %3 (%4)? Its data is kept.").arg(name, have, v.version, sizeText(v.size));
    } else if (c < 0) {
        q = tr("Go back from %1 %2 to the older %3 (%4)? Its data is kept, but an older version might "
               "not read it.")
                .arg(name, have, v.version, sizeText(v.size));
    } else {
        q = tr("Replace %1 %2 with the same version from %3 (%4)? Its data is kept.").arg(name, have, src, sizeText(v.size));
    }
    if (!have.isEmpty() && from_.value(id) != client_->sources()[e.source].url) {
        q += " " + tr("It came from somewhere else; its updates will come from %1.").arg(src);
    }
    if (QMessageBox::question(this, tr("App Store"), q) != QMessageBox::Yes) {
        return;
    }
    install_->setEnabled(false);
    status_->setText(tr("Downloading %1…").arg(name));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    client_->install(i, card_, v);
}

void StoreWindow::updateEntries(const QList<int> &entries, bool ask)
{
    if (entries.isEmpty() || card_.isEmpty() || !queue_.isEmpty()) {
        return;
    }
    if (ask) {
        quint32 bytes = 0;
        for (int i : entries) {
            bytes += client_->apps()[i].app.size;
        }
        if (QMessageBox::question(this, tr("App Store"),
                                  (entries.size() == 1 ? tr("Update 1 app (%1)? Its data is kept.")
                                                       : tr("Update %1 apps (%2)? Their data is kept.").arg(entries.size()))
                                      .arg(sizeText(bytes))) != QMessageBox::Yes) {
            return;
        }
    }
    queue_ = entries;
    queueDone_ = 0;
    queueFailed_.clear();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    updateAll_->setEnabled(false);
    nextInQueue();
}

void StoreWindow::nextInQueue()
{
    if (queue_.isEmpty()) {
        QApplication::restoreOverrideCursor();
        readCard();
        fill();
        status_->setText(queueDone_ == 1 ? tr("1 app updated.") : tr("%1 apps updated.").arg(queueDone_));
        if (!queueFailed_.isEmpty()) {
            QMessageBox::warning(this, tr("App Store"),
                                 tr("Some apps weren't updated:") + "\n\n" + queueFailed_.join("\n"));
        }
        return;
    }
    int i = queue_.first();
    status_->setText(tr("Updating %1…").arg(QString::fromUtf8(client_->apps()[i].app.name)));
    client_->install(i, card_);
}

void StoreWindow::removeShown()
{
    QListWidgetItem *it = list_->currentItem();
    if (!it || card_.isEmpty()) {
        return;
    }
    QString id = it->data(Qt::UserRole + 1).toString();
    QString name = names_.value(id, id);
    if (QMessageBox::warning(this, tr("App Store"), tr("Delete %1 and its data from the card?").arg(name),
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
    pages_.clear();
    pageErr_.clear();
    shown_ = -1;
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
