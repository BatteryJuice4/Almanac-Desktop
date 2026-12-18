// voicetab.h — the card's voice memos (PDA/voice/, Voice Memo's recordings) and their text:
// transcribed here on this computer (transcribe.h), read and corrected, copied, or made into a memo.
#pragma once

#include <QDialog>
#include <atomic>

#include "tab.h"

class QComboBox;
class QPlainTextEdit;
class QPushButton;
class QTreeWidget;
class QProgressBar;
class QThread;

class VoiceTab : public Tab
{
    Q_OBJECT
  public:
    explicit VoiceTab(QWidget *parent = nullptr);
    ~VoiceTab() override;
    void activate(bool reload) override;
    void reveal(const QString &name) override;
    bool leave() override;
    bool edited() const override;

    // Transcribes these recordings (paths) one after another in the background; `done` when all are.
    void transcribe(const QStringList &paths);
    bool busy() const;
    // The text of a recording made into a new memo with a link to it; the memo's file name.
    QString makeMemo(const QString &path);

  signals:
    void memoMade(const QString &name);

  private:
    void fill(const QString &select = {});
    void showCurrent();
    QString selected() const;
    bool saveText();
    void next();
    void chooseModel();

    QLabel *banner_, *model_;
    QTreeWidget *list_;
    QPlainTextEdit *text_;
    QProgressBar *bar_;
    QPushButton *one_, *all_, *stop_, *save_, *copy_, *memo_, *open_, *modelBtn_;
    QString shown_; // the recording whose text is in the editor
    QStringList queue_;
    QThread *worker_ = nullptr;
    std::atomic<bool> cancel_{false};
    std::atomic<int> percent_{0};
};

// Voice ▸ Speech Model…: which Whisper model, downloading it, the language spoken.
class SpeechModelDialog : public QDialog
{
    Q_OBJECT
  public:
    explicit SpeechModelDialog(QWidget *parent = nullptr);

  private:
    void refresh();
    void download();
    QComboBox *model_, *lang_;
    QLabel *state_;
    QPushButton *get_;
};
