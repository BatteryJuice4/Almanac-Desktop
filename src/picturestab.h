// picturestab.h — the card's pictures: Sketch Pad's sketches (PDA/sketches/) and the
// Camera's photos and pictures of the screen (PDA/photos/). Looking and copying only.
#pragma once

#include <QPixmap>

#include "tab.h"

class QComboBox;
class QListWidget;
class QPushButton;
class QTimer;

// A picture, as big as it fits. Small ones (sketches) grow in whole steps, so their pixels
// stay sharp.
class PictureView : public QWidget
{
    Q_OBJECT
  public:
    explicit PictureView(QWidget *parent = nullptr);
    void show(const QImage &img, const QString &words); // words: instead of a picture
    QImage image() const
    {
        return img_;
    }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QImage img_;
    QString words_;
};

class PicturesTab : public Tab
{
    Q_OBJECT
  public:
    explicit PicturesTab(QWidget *parent = nullptr);
    void activate(bool reload) override;
    void reveal(const QString &path) override;

  private:
    void fill();
    void showCurrent();
    void nextThumbnails();
    QString selected() const;
    void saveCopies();

    QListWidget *list_;
    QComboBox *which_;
    PictureView *view_;
    QLabel *about_;
    QPushButton *clip_, *copy_, *open_;
    QTimer *thumbs_;
    int next_ = 0; // the first whose small picture isn't made yet
};
