// dialogs.h — the Apps on Card window and the firmware update steps.
#pragma once

#include <QDialog>

class QLabel;
class QListWidget;
class QPushButton;

// Lists the apps installed on a card; installs and deletes them.
class AppsDialog : public QDialog
{
  public:
    AppsDialog(const QString &cardRoot, QWidget *parent = nullptr);
    // Installs the package in `folder` (asking before replacing an installed copy).
    void installFrom(const QString &folder); // a package folder or a .pda file
    void installFile(const QString &file);

  private:
    void refresh();
    void chooseAndInstall();       // a .pda file
    void chooseFolderAndInstall(); // a package folder
    void deleteSelected();

    QString card_;
    QLabel *head_;
    QListWidget *list_;
    QPushButton *delete_;
};

// Checks a firmware file (asking for one if `file` is empty), waits for the device in
// update mode and copies the file to it.
void runFirmwareUpdate(QWidget *parent, const QString &file = {});
