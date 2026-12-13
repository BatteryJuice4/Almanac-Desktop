// tab.h — one app's page in the main window.
#pragma once

#include <QLabel>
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
inline QString withHidden(const QString &counted, int hidden)
{
    return hidden ? QObject::tr("%1, %2 private ones hidden").arg(counted).arg(hidden) : counted;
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
