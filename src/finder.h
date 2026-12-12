// finder.h — search in everything: events, contacts, to-dos and memos at once.
#pragma once

#include <QList>
#include <QWidget>

#include "card.h"

class QLabel;
class QListWidget;

struct Found {
    Card::Data kind;
    QString id;     // UID, to-do id, or memo file name: Tab::reveal()
    QString title;
    QString detail; // a date, or the line that matched
};

class Finder
{
  public:
    // Reads every record of the open card (unloads what is loaded).
    void load();
    // Records holding every word of `text`, case and accents ignored, as Find on the
    // device; at most `max` of each kind.
    QList<Found> find(const QString &text, int max = 200) const;

  private:
    struct Record {
        Found found;
        QString text; // title and everything else in it, one field a line
    };
    QList<Record> all_;
};

// The list of matches, shown in place of the tabs while there is something to find.
class FinderPage : public QWidget
{
    Q_OBJECT
  public:
    explicit FinderPage(QWidget *parent = nullptr);
    void show(const QString &text, const QList<Found> &found);
    void openFirst(); // Enter in the search field
    void focusList();

  signals:
    void chosen(int kind, const QString &id);

  private:
    QLabel *head_;
    QListWidget *list_;
};
