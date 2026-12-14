// bookstab.h — the card's books (PDA/books/, what Reader opens): which there are, how far
// each was read, adding some and saving copies. Nothing is changed or removed here.
#pragma once

#include "tab.h"

class QPushButton;
class QTreeWidget;

class BooksTab : public Tab
{
    Q_OBJECT
  public:
    explicit BooksTab(QWidget *parent = nullptr);
    void activate(bool reload) override;
    void reveal(const QString &name) override;

    // Copies books onto the card; asks before taking the place of one that is there.
    void add(const QStringList &files);

    // Does Reader open a file called this?
    static bool isBook(const QString &name);
    // The name as the card and the device take it: no characters a memory card refuses, and
    // short enough for the device.
    static QString cardName(const QString &name);

  protected:
    void dragEnterEvent(QDragEnterEvent *e) override;
    void dropEvent(QDropEvent *e) override;

  private:
    QString selected() const; // the chosen book's path, or empty
    void choose();
    void saveCopy();

    QLabel *banner_;
    QTreeWidget *list_;
    QPushButton *add_, *copy_, *open_;
};
