// cleanup.h — Edit ▸ Clean Up Contacts…: likely doubles side by side, one pair at a time, to join
// or to keep (doubles.h).
#pragma once

#include <QDialog>
#include <functional>

#include "doubles.h"

class QCheckBox;
class QLabel;
class QPushButton;
class QTableWidget;

class CleanupDialog : public QDialog
{
    Q_OBJECT
  public:
    // `backUp` is run before the first change if its box is ticked; false stops the change.
    CleanupDialog(std::function<bool()> backUp, QWidget *parent = nullptr);
    int joined() const
    {
        return joined_;
    }

  private:
    void look(); // for doubles, from the start
    void show(int at);
    void join();
    void keepBoth();
    QStringList result() const;

    std::function<bool()> backUp_;
    QList<Double> pairs_;
    int at_ = 0, joined_ = 0;
    bool backedUp_ = false, filling_ = false;
    QLabel *title_, *why_, *hint_;
    QTableWidget *table_;
    QCheckBox *backupBox_;
    QPushButton *join_, *keep_, *back_, *next_;
};
