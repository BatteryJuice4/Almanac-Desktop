#include "voicetab.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLocale>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QSplitter>
#include <QThread>
#include <QTimer>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QtEndian>

#include "card.h"
#include "transcribe.h"

extern "C" {
#include "apps/memo/memo_db.h"
#include "apps/voice/voice_link.h"
}

namespace
{
enum { Name, Recorded, Length, Text, Columns };
constexpr int kPath = Qt::UserRole, kSort = Qt::UserRole + 1;

QString voiceDir()
{
    return Card::instance().root() + "/PDA/voice";
}

// Seconds a WAV file plays, from its header alone (quick for a long list).
double wavSeconds(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return 0;
    }
    QByteArray d = f.read(4096);
    if (d.size() < 44 || !d.startsWith("RIFF")) {
        return 0;
    }
    int format = 0, channels = 1, align = 0, bits = 0;
    quint32 rate = 0;
    for (int at = 12; at + 8 <= d.size();) {
        QByteArray id = d.mid(at, 4);
        quint32 len = qFromLittleEndian<quint32>(d.constData() + at + 4);
        if (id == "fmt " && at + 24 <= d.size()) {
            format = qFromLittleEndian<quint16>(d.constData() + at + 8);
            channels = qMax(1, (int)qFromLittleEndian<quint16>(d.constData() + at + 10));
            rate = qFromLittleEndian<quint32>(d.constData() + at + 12);
            align = qFromLittleEndian<quint16>(d.constData() + at + 20);
            bits = qFromLittleEndian<quint16>(d.constData() + at + 22);
        } else if (id == "data") {
            qint64 bytes = qMin<qint64>(len, f.size() - (at + 8));
            if (!rate) {
                return 0;
            }
            if (format == 0x11 && align > 4) {
                return (double)(bytes / align) * ((align - 4) * 2 + 1) / rate;
            }
            return bits ? (double)bytes / (rate * channels * (bits / 8.0)) : 0;
        }
        at += 8 + (int)len + (len & 1);
    }
    return 0;
}

QString lengthText(double s)
{
    int t = (int)(s + 0.5);
    return t >= 3600 ? QString("%1:%2:%3").arg(t / 3600).arg(t / 60 % 60, 2, 10, QChar('0')).arg(t % 60, 2, 10, QChar('0'))
                     : QString("%1:%2").arg(t / 60).arg(t % 60, 2, 10, QChar('0'));
}

QString readText(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QString firstWords(const QString &text)
{
    QString s = text.simplified();
    return s.size() > 80 ? s.left(79) + "…" : s;
}

class Row : public QTreeWidgetItem
{
  public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem &o) const override
    {
        const int c = treeWidget()->sortColumn();
        if (c == Recorded || c == Length) {
            return data(c, kSort).toDouble() < o.data(c, kSort).toDouble();
        }
        return text(c).localeAwareCompare(o.text(c)) < 0;
    }
};
} // namespace

VoiceTab::VoiceTab(QWidget *parent) : Tab(parent)
{
    banner_ = makeBanner(this);
    auto *hint = new QLabel(tr("Voice Memo's recordings. Their text is worked out on this computer, never "
                               "sent anywhere, and kept beside each recording, where the Almanac finds it."),
                            this);
    hint->setWordWrap(true);
    list_ = new QTreeWidget(this);
    list_->setObjectName("voiceList");
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    list_->setHeaderLabels({tr("Recording"), tr("Recorded"), tr("Length"), tr("Text")});
    list_->header()->setStretchLastSection(true);
    list_->setSortingEnabled(true);
    list_->sortByColumn(Recorded, Qt::DescendingOrder);
    text_ = new QPlainTextEdit(this);
    text_->setObjectName("voiceText");
    text_->setPlaceholderText(tr("No text yet: Transcribe works it out."));
    auto *split = new QSplitter(Qt::Vertical, this);
    split->addWidget(list_);
    split->addWidget(text_);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);

    model_ = new QLabel(this);
    modelBtn_ = new QPushButton(tr("Speech &Model…"), this);
    bar_ = new QProgressBar(this);
    bar_->setRange(0, 100);
    bar_->hide();
    one_ = new QPushButton(tr("&Transcribe"), this);
    one_->setToolTip(tr("Work out the text of the chosen recordings (it takes the place of any there)"));
    all_ = new QPushButton(tr("Transcribe &All New"), this);
    all_->setToolTip(tr("Every recording that has no text yet"));
    stop_ = new QPushButton(tr("&Stop"), this);
    stop_->hide();
    save_ = new QPushButton(tr("Sa&ve Text"), this);
    copy_ = new QPushButton(tr("&Copy Text"), this);
    memo_ = new QPushButton(tr("New &Memo"), this);
    memo_->setToolTip(tr("A memo holding a link to the recording and its text"));
    open_ = new QPushButton(tr("&Play"), this);
    open_->setToolTip(tr("In this computer's own program for sound files."));

    auto *top = new QHBoxLayout;
    top->addWidget(model_, 1);
    top->addWidget(modelBtn_);
    auto *work = new QHBoxLayout;
    work->addWidget(one_);
    work->addWidget(all_);
    work->addWidget(bar_, 1);
    work->addWidget(stop_);
    work->addStretch();
    work->addWidget(open_);
    work->addWidget(save_);
    work->addWidget(copy_);
    work->addWidget(memo_);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(banner_);
    lay->addWidget(hint);
    lay->addLayout(top);
    lay->addWidget(split, 1);
    lay->addLayout(work);

    connect(list_, &QTreeWidget::itemSelectionChanged, this, [this] {
        if (shown_ != selected()) {
            saveText();
            showCurrent();
        }
    });
    connect(text_, &QPlainTextEdit::modificationChanged, this, [this](bool m) {
        save_->setEnabled(m);
        if (m) {
            emit touched();
        }
    });
    connect(modelBtn_, &QPushButton::clicked, this, &VoiceTab::chooseModel);
    connect(one_, &QPushButton::clicked, this, [this] {
        QStringList paths;
        for (QTreeWidgetItem *it : list_->selectedItems()) {
            paths << it->data(Name, kPath).toString();
        }
        transcribe(paths);
    });
    connect(all_, &QPushButton::clicked, this, [this] {
        QStringList paths;
        for (int i = 0; i < list_->topLevelItemCount(); i++) {
            QString p = list_->topLevelItem(i)->data(Name, kPath).toString();
            if (!QFileInfo::exists(Transcribe::textFile(p))) {
                paths << p;
            }
        }
        transcribe(paths);
    });
    connect(stop_, &QPushButton::clicked, this, [this] {
        queue_.clear();
        cancel_ = true;
    });
    connect(save_, &QPushButton::clicked, this, &VoiceTab::saveText);
    connect(copy_, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(text_->toPlainText()); });
    connect(open_, &QPushButton::clicked, this, [this] {
        if (!selected().isEmpty()) {
            QDesktopServices::openUrl(QUrl::fromLocalFile(selected()));
        }
    });
    connect(memo_, &QPushButton::clicked, this, [this] {
        saveText();
        QString name = makeMemo(selected());
        if (!name.isEmpty()) {
            emit memoMade(name);
        }
    });
    auto *tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, [this] { bar_->setValue(percent_); });
    tick->start(250);
}

VoiceTab::~VoiceTab()
{
    queue_.clear();
    cancel_ = true;
    if (worker_) {
        worker_->wait();
    }
}

bool VoiceTab::busy() const
{
    return worker_ != nullptr;
}

QString VoiceTab::selected() const
{
    QList<QTreeWidgetItem *> s = list_->selectedItems();
    QTreeWidgetItem *it = s.size() == 1 ? s[0] : list_->currentItem();
    return it && it->isSelected() ? it->data(Name, kPath).toString() : QString();
}

void VoiceTab::activate(bool reload)
{
    Q_UNUSED(reload);
    fill(selected());
}

void VoiceTab::reveal(const QString &name)
{
    fill(voiceDir() + "/" + name);
}

bool VoiceTab::edited() const
{
    return text_->document()->isModified();
}

bool VoiceTab::leave()
{
    return saveText();
}

void VoiceTab::fill(const QString &select)
{
    QString model = Transcribe::currentModelPath();
    model_->setText(!Transcribe::available()
                        ? tr("This copy was built without speech recognition.")
                        : model.isEmpty() ? tr("No speech model yet: choose one to download (once).")
                                          : tr("Speech model: %1").arg(QFileInfo(model).fileName()));
    list_->setSortingEnabled(false);
    list_->clear();
    QTreeWidgetItem *pick = nullptr;
    const QFileInfoList files = QDir(voiceDir()).entryInfoList({"*.wav", "*.WAV"}, QDir::Files, QDir::Name);
    for (const QFileInfo &fi : files) {
        auto *it = new Row(list_);
        double secs = wavSeconds(fi.absoluteFilePath());
        it->setText(Name, fi.completeBaseName());
        it->setData(Name, kPath, fi.absoluteFilePath());
        it->setText(Recorded, QLocale().toString(fi.lastModified(), QLocale::ShortFormat));
        it->setData(Recorded, kSort, (double)fi.lastModified().toSecsSinceEpoch());
        it->setText(Length, lengthText(secs));
        it->setData(Length, kSort, secs);
        QString t = readText(Transcribe::textFile(fi.absoluteFilePath()));
        it->setText(Text, t.isEmpty() ? QString("—") : firstWords(t));
        if (fi.absoluteFilePath() == select) {
            pick = it;
        }
    }
    list_->setSortingEnabled(true);
    list_->resizeColumnToContents(Name);
    list_->resizeColumnToContents(Recorded);
    list_->resizeColumnToContents(Length);
    setBanner(banner_, Card::instance().isOpen() && files.isEmpty()
                           ? tr("No recordings on this card yet (Voice Memo keeps them in PDA/voice).")
                           : QString());
    if (!pick && list_->topLevelItemCount()) {
        pick = list_->topLevelItem(0);
    }
    if (pick) {
        list_->setCurrentItem(pick);
    }
    showCurrent();
}

void VoiceTab::showCurrent()
{
    shown_ = selected();
    text_->setPlainText(shown_.isEmpty() ? QString() : readText(Transcribe::textFile(shown_)));
    text_->setEnabled(!shown_.isEmpty());
    text_->document()->setModified(false);
    save_->setEnabled(false);
    const bool one = !shown_.isEmpty();
    copy_->setEnabled(one);
    memo_->setEnabled(one);
    open_->setEnabled(one);
    one_->setEnabled(!busy() && !list_->selectedItems().isEmpty() && Transcribe::available());
    all_->setEnabled(!busy() && list_->topLevelItemCount() && Transcribe::available());
}

bool VoiceTab::saveText()
{
    if (shown_.isEmpty() || !text_->document()->isModified()) {
        return true;
    }
    QString t = text_->toPlainText().trimmed();
    QString file = Transcribe::textFile(shown_);
    bool ok;
    if (t.isEmpty()) {
        ok = !QFileInfo::exists(file) || QFile::remove(file);
    } else {
        QSaveFile f(file);
        ok = f.open(QIODevice::WriteOnly) && f.write((t + "\n").toUtf8()) >= 0 && f.commit();
    }
    if (!ok) {
        return QMessageBox::warning(this, tr("Voice"), tr("The text could not be saved to the card."),
                                    QMessageBox::Discard | QMessageBox::Cancel) == QMessageBox::Discard;
    }
    text_->document()->setModified(false);
    for (int i = 0; i < list_->topLevelItemCount(); i++) {
        QTreeWidgetItem *it = list_->topLevelItem(i);
        if (it->data(Name, kPath).toString() == shown_) {
            it->setText(Text, t.isEmpty() ? QString("—") : firstWords(t));
        }
    }
    emit status(tr("Text saved."));
    return true;
}

void VoiceTab::transcribe(const QStringList &paths)
{
    if (paths.isEmpty() || busy()) {
        return;
    }
    if (Transcribe::currentModelPath().isEmpty()) {
        chooseModel();
        if (Transcribe::currentModelPath().isEmpty()) {
            return;
        }
    }
    saveText();
    queue_ = paths;
    one_->setEnabled(false);
    all_->setEnabled(false);
    bar_->setValue(0);
    bar_->show();
    stop_->show();
    next();
}

void VoiceTab::next()
{
    if (queue_.isEmpty()) {
        bar_->hide();
        stop_->hide();
        showCurrent();
        emit status(tr("Transcribing finished."));
        return;
    }
    const QString path = queue_.takeFirst();
    const QString model = Transcribe::currentModelPath(), lang = Transcribe::language();
    cancel_ = false;
    percent_ = 0;
    emit status(tr("Transcribing %1…").arg(QFileInfo(path).completeBaseName()));
    worker_ = QThread::create([this, path, model, lang] {
        QString why;
        QVector<float> samples = Transcribe::readWav(path, &why);
        QString text;
        if (!samples.isEmpty()) {
            text = Transcribe::run(samples, model, lang, &why, [this](int p) { percent_ = p; }, &cancel_);
        }
        QMetaObject::invokeMethod(this, [this, path, text, why] {
            worker_->wait();
            worker_->deleteLater();
            worker_ = nullptr;
            if (!text.isEmpty()) {
                QSaveFile f(Transcribe::textFile(path));
                if (!(f.open(QIODevice::WriteOnly) && f.write(text.toUtf8()) >= 0 && f.commit())) {
                    queue_.clear();
                    QMessageBox::warning(this, tr("Transcribe"), tr("The text could not be saved to the card."));
                }
                for (int i = 0; i < list_->topLevelItemCount(); i++) {
                    QTreeWidgetItem *it = list_->topLevelItem(i);
                    if (it->data(Name, kPath).toString() == path) {
                        it->setText(Text, firstWords(text));
                    }
                }
                if (path == shown_ && !text_->document()->isModified()) {
                    text_->setPlainText(text);
                    text_->document()->setModified(false);
                }
            } else if (!cancel_) {
                emit status(tr("%1: %2").arg(QFileInfo(path).completeBaseName(), why));
                if (queue_.isEmpty()) {
                    QMessageBox::information(this, tr("Transcribe"),
                                             tr("%1: %2").arg(QFileInfo(path).completeBaseName(), why));
                }
            }
            next();
        });
    });
    worker_->start(QThread::LowPriority);
}

QString VoiceTab::makeMemo(const QString &path)
{
    if (path.isEmpty()) {
        return {};
    }
    QFileInfo fi(path);
    char link[400];
    QByteArray file = fi.fileName().toUtf8();
    if (voice_link_make(file.constData(), (uint32_t)(wavSeconds(path) * 1000), link, sizeof(link)) < 0) {
        QMessageBox::warning(this, tr("New Memo"), tr("The recording's name is too long for a link."));
        return {};
    }
    QString text = tr("Voice memo %1").arg(fi.completeBaseName()) + "\n\n" + QString::fromUtf8(link) + "\n";
    QString words = readText(Transcribe::textFile(path)).trimmed();
    if (!words.isEmpty()) {
        text += "\n" + words + "\n";
    }
    QByteArray utf = text.toUtf8();
    if (Card::instance().use(Card::Memos, true) < 0) {
        QMessageBox::warning(this, tr("New Memo"), tr("The memos could not be read."));
        return {};
    }
    int i = memo_db_save(-1, utf.constData()); // the new memo's place in the list
    if (i < 0) {
        QMessageBox::warning(this, tr("New Memo"), tr("The memo could not be saved (too long?)."));
        return {};
    }
    emit status(tr("A new memo holds the recording's text."));
    return QString::fromUtf8(memo_db_name(i));
}

void VoiceTab::chooseModel()
{
    SpeechModelDialog d(this);
    d.exec();
    fill(selected());
}

// ---- Speech Model… ------------------------------------------------------------------------

SpeechModelDialog::SpeechModelDialog(QWidget *parent) : QDialog(parent)
{
    setWindowTitle(tr("Speech Model"));
    auto *about = new QLabel(tr("Recordings are turned into text on this computer by a Whisper model. It "
                                "is downloaded once from its makers' page (Hugging Face) and kept here; "
                                "nothing you recorded leaves this computer. A bigger model is slower and "
                                "makes fewer mistakes."),
                             this);
    about->setWordWrap(true);
    model_ = new QComboBox(this);
    model_->setObjectName("speechModel");
    QSettings s;
    for (const Transcribe::Model &m : Transcribe::models()) {
        model_->addItem(tr("%1 (%2 MB)").arg(m.title).arg(m.megabytes), m.id);
    }
    model_->addItem(tr("A model file of my own…"), QString());
    QString own = s.value("speech/file").toString();
    model_->setCurrentIndex(own.isEmpty() ? qMax(0, model_->findData(s.value("speech/model", "base.en"))) : model_->count() - 1);
    lang_ = new QComboBox(this);
    const QList<QPair<QString, QString>> langs = {
        {"auto", tr("Find it")}, {"en", "English"}, {"es", "Español"}, {"fr", "Français"}, {"de", "Deutsch"},
        {"it", "Italiano"}, {"pt", "Português"}, {"nl", "Nederlands"}, {"pl", "Polski"}, {"uk", "Українська"},
        {"ru", "Русский"}, {"el", "Ελληνικά"}, {"sv", "Svenska"}, {"ja", "日本語"}, {"zh", "中文"}, {"ko", "한국어"}};
    for (const auto &l : langs) {
        lang_->addItem(l.second, l.first);
    }
    lang_->setCurrentIndex(qMax(0, lang_->findData(Transcribe::language())));
    lang_->setToolTip(tr("English-only models always take English."));
    state_ = new QLabel(this);
    state_->setWordWrap(true);
    get_ = new QPushButton(tr("&Download"), this);
    auto *form = new QFormLayout;
    form->addRow(tr("Model:"), model_);
    form->addRow(tr("Spoken in:"), lang_);
    auto *row = new QHBoxLayout;
    row->addWidget(state_, 1);
    row->addWidget(get_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto *lay = new QVBoxLayout(this);
    lay->addWidget(about);
    lay->addLayout(form);
    lay->addLayout(row);
    lay->addWidget(buttons);
    resize(520, 0);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(lang_, &QComboBox::currentIndexChanged, this,
            [this] { QSettings().setValue("speech/language", lang_->currentData()); });
    connect(model_, &QComboBox::activated, this, [this] {
        QSettings s;
        QString id = model_->currentData().toString();
        if (id.isEmpty()) {
            QString f = QFileDialog::getOpenFileName(this, tr("A whisper.cpp model file"), {},
                                                     tr("Models (*.bin);;All files (*)"));
            if (!f.isEmpty() && Transcribe::isModelFile(f)) {
                s.setValue("speech/file", f);
            } else if (!f.isEmpty()) {
                QMessageBox::warning(this, tr("Speech Model"), tr("That is not a whisper.cpp model file."));
            }
        } else {
            s.remove("speech/file");
            s.setValue("speech/model", id);
        }
        refresh();
    });
    connect(get_, &QPushButton::clicked, this, &SpeechModelDialog::download);
    refresh();
}

void SpeechModelDialog::refresh()
{
    QString id = model_->currentData().toString();
    QString own = QSettings().value("speech/file").toString();
    if (id.isEmpty()) {
        state_->setText(own.isEmpty() ? tr("No file chosen.") : tr("Using %1.").arg(own));
        get_->hide();
        return;
    }
    bool there = QFileInfo::exists(Transcribe::modelFile(id));
    state_->setText(there ? tr("Downloaded; ready.") : tr("Not downloaded yet."));
    get_->setVisible(!there);
}

void SpeechModelDialog::download()
{
    const QString id = model_->currentData().toString();
    if (id.isEmpty()) {
        return;
    }
    QDir().mkpath(Transcribe::modelsFolder());
    const QString dest = Transcribe::modelFile(id), part = dest + ".part";
    QFile out(part);
    if (!out.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, tr("Speech Model"), tr("Cannot write %1.").arg(part));
        return;
    }
    QNetworkAccessManager net;
    QNetworkRequest req{QUrl(Transcribe::modelUrl(id))};
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setHeader(QNetworkRequest::UserAgentHeader, "AlmanacDesktop");
    QNetworkReply *r = net.get(req);
    QProgressDialog prog(tr("Downloading the speech model…"), tr("Cancel"), 0, 1000, this);
    prog.setWindowModality(Qt::WindowModal);
    prog.setMinimumDuration(0);
    bool failedWrite = false;
    connect(r, &QNetworkReply::readyRead, this, [&] {
        if (out.write(r->readAll()) < 0) {
            failedWrite = true;
            r->abort();
        }
    });
    connect(r, &QNetworkReply::downloadProgress, this, [&](qint64 got, qint64 total) {
        if (total > 0) {
            prog.setValue((int)(got * 1000 / total));
        }
    });
    connect(&prog, &QProgressDialog::canceled, r, &QNetworkReply::abort);
    QEventLoop wait;
    connect(r, &QNetworkReply::finished, &wait, &QEventLoop::quit);
    wait.exec();
    out.write(r->readAll());
    out.close();
    prog.reset();
    const bool ok = r->error() == QNetworkReply::NoError && !failedWrite && Transcribe::isModelFile(part);
    QString err = r->errorString();
    r->deleteLater();
    if (!ok) {
        QFile::remove(part);
        if (!prog.wasCanceled()) {
            QMessageBox::warning(this, tr("Speech Model"),
                                 tr("The model was not downloaded.\n\n%1").arg(failedWrite ? tr("Is the disk full?") : err));
        }
        refresh();
        return;
    }
    QFile::remove(dest);
    QFile::rename(part, dest);
    refresh();
}
