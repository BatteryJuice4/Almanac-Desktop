// tab.h — one app's page in the main window.
#pragma once

#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QSaveFile>
#include <QSettings>
#include <QWidget>

// "1 memo", "12 memos": `many` holds %1.
inline QString counted(int n, const QString &one, const QString &many)
{
    return n == 1 ? one : many.arg(n);
}

// View ▸ Hide Private Records (user, 2026-12-12): lists and the search leave them out. No
// password: the files on the card are plain text, so this only keeps out a glance.
inline bool hidesPrivate()
{
    return QSettings().value("view/hidePrivate", false).toBool();
}
// A private record encrypted on the card (the OS's docs/private.md) whose
// key is not unlocked: shown by this name, read-only.
inline QString encryptedName()
{
    return QObject::tr("🔒 Encrypted");
}
inline QString encryptedNote()
{
    return QObject::tr("Encrypted on the card. File ▸ Unlock Private Records… shows it.");
}
inline QString withHidden(const QString &counted, int hidden)
{
    return hidden ? QObject::tr("%1, %2 private ones hidden").arg(counted).arg(hidden) : counted;
}

// Copies a file off the card to where the user said (who agreed to replace what is there).
// Empty, or why it could not.
inline QString copyOut(const QString &from, const QString &to)
{
    if (QFileInfo(to).exists() && QFileInfo(to).canonicalFilePath() == QFileInfo(from).canonicalFilePath()) {
        return {}; // onto itself
    }
    QFile in(from);
    QSaveFile out(to);
    if (!in.open(QIODevice::ReadOnly)) {
        return in.errorString();
    }
    if (!out.open(QIODevice::WriteOnly)) {
        return out.errorString();
    }
    while (!in.atEnd()) {
        const QByteArray part = in.read(1 << 20);
        if (part.isEmpty()) {
            return in.errorString();
        }
        if (out.write(part) != part.size()) {
            return out.errorString();
        }
    }
    return out.commit() ? QString() : out.errorString();
}

class Tab : public QWidget
{
    Q_OBJECT
  public:
    using QWidget::QWidget;
    // The tab is shown (or the card changed): load its data set and fill the view.
    virtual void activate(bool reload) = 0;
    // Another tab (or card) is about to take over: save what is being edited. False if
    // it could not be saved and the user chose to stay.
    virtual bool leave()
    {
        return true;
    }

    // Something is being edited that is not saved yet.
    virtual bool edited() const
    {
        return false;
    }
    // Shows the record with this ID (Found::id), after activate().
    virtual void reveal(const QString &id) = 0;

  signals:
    void status(const QString &text);
    void touched(); // edited() became true

  protected:
    // A warning line shown above the tab's contents (empty hides it).
    static QLabel *makeBanner(QWidget *parent)
    {
        auto *l = new QLabel(parent);
        l->setWordWrap(true);
        l->setStyleSheet("QLabel { background: #fff3c4; color: #000; padding: 6px; }");
        l->hide();
        return l;
    }
    static void setBanner(QLabel *l, const QString &text)
    {
        l->setText(text);
        l->setVisible(!text.isEmpty());
    }
};
