// Almanac Desktop — the companion app for the Almanac handheld (CLAUDE.md, Phase 11).
#include <QApplication>
#include <QCommandLineParser>
#include <QIcon>
#include <QSettings>
#include <QTabWidget>
#include <QTimer>

#include "dialogs.h"
#include "link.h"
#include "mainwindow.h"
#include "theme.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setApplicationName("Almanac Desktop");
    QApplication::setOrganizationName("Almanac");
    QApplication::setApplicationVersion(ALMANAC_DESKTOP_VERSION);
    QApplication::setWindowIcon(QIcon(":/icon.png"));
    QGuiApplication::setDesktopFileName("almanac-desktop"); // Wayland finds the icon by it

    QCommandLineParser args;
    args.setApplicationDescription(
        QApplication::tr("View and edit an Almanac card's date book, contacts, to-dos and memos."));
    args.addHelpOption();
    args.addVersionOption();
    args.addPositionalArgument("folder", QApplication::tr("The card, or a folder holding PDA/"));
    // For checking the window without a screen (QT_QPA_PLATFORM=offscreen).
    QCommandLineOption shot("screenshot", QApplication::tr("Save the window as FILE and quit."),
                            "FILE");
    QCommandLineOption tab("tab", QApplication::tr("Show tab N (0-3) first."), "N");
    QCommandLineOption syncOpt("sync", QApplication::tr("Sync with the card CARD first."), "CARD");
    args.addOption(syncOpt);
    QCommandLineOption linkTcp("link-tcp",
                               QApplication::tr("Sync over PDA Link with the simulator listening "
                                                "on PORT (pda-sim's `phone socket PORT`)."),
                               "PORT");
    args.addOption(linkTcp);
    QCommandLineOption importOpt("import", QApplication::tr("Import FILE (may be repeated)."), "FILE");
    QCommandLineOption exportOpt("export", QApplication::tr("Export everything into DIR."), "DIR");
    args.addOption(importOpt);
    args.addOption(exportOpt);
    QCommandLineOption backupOpt("backup", QApplication::tr("Back up the card CARD first."), "CARD");
    QCommandLineOption restoreOpt("restore", QApplication::tr("Show the restore window for CARD."),
                                  "CARD");
    QCommandLineOption appsOpt("apps", QApplication::tr("Show the apps on the card CARD."), "CARD");
    QCommandLineOption installOpt("install-app", QApplication::tr("With --apps: install FOLDER."),
                                  "FOLDER");
    QCommandLineOption fwOpt("firmware", QApplication::tr("Start a firmware update with FILE."),
                             "FILE");
    QCommandLineOption storeOpt("store", QApplication::tr("Show the app store, installing on CARD."), "CARD");
    args.addOption(storeOpt);
    QCommandLineOption storeTabOpt("store-tab",
                                   QApplication::tr("With --store: open on a tab (apps, installed, updates) "
                                                    "and, with an app id after a colon, its page."),
                                   "TAB[:ID]");
    args.addOption(storeTabOpt);
    QCommandLineOption waitOpt("wait", QApplication::tr("With --screenshot: wait MS first."), "MS");
    args.addOption(waitOpt);
    args.addOption(appsOpt);
    args.addOption(installOpt);
    args.addOption(fwOpt);
    args.addOption(backupOpt);
    args.addOption(restoreOpt);
    QCommandLineOption themeOpt("theme", QApplication::tr("The look, this time: dark, light or system."), "LOOK");
    QCommandLineOption findOpt("find", QApplication::tr("Search for TEXT first."), "TEXT");
    args.addOption(themeOpt);
    args.addOption(findOpt);
    args.addOption(shot);
    args.addOption(tab);
    args.process(app);

    if (args.isSet(themeOpt)) {
        const QString t = args.value(themeOpt);
        Theme::apply(t == "light" ? Theme::Light : t == "system" ? Theme::System : Theme::Dark);
    } else {
        Theme::applySaved();
    }
    MainWindow w;
    w.show();
    QString folder = args.positionalArguments().value(0);
    if (folder.isEmpty()) {
        folder = QSettings().value("card/last").toString();
        if (!folder.isEmpty()) {
            w.openCard(folder, false); // quietly: the card may not be plugged in
        }
    } else {
        w.openCard(folder);
    }
    if (args.isSet(tab)) {
        if (auto *tabs = w.findChild<QTabWidget *>()) {
            tabs->setCurrentIndex(args.value(tab).toInt());
        }
    }
    if (args.isSet(syncOpt)) {
        QTimer::singleShot(0, &w, [&] { w.syncWithCard(args.value(syncOpt)); });
    }
    if (args.isSet(findOpt)) {
        w.findEverywhere(args.value(findOpt));
    }
    if (args.isSet(linkTcp)) {
        QTimer::singleShot(0, &w, [&] {
            quint16 port = (quint16)args.value(linkTcp).toUInt();
            w.syncOverLink(new TcpLinkTransport(port), "tcp:" + QString::number(port),
                           QApplication::tr("the simulator"));
        });
    }
    if (args.isSet(importOpt)) {
        QTimer::singleShot(0, &w, [&] { w.importFiles(args.values(importOpt)); });
    }
    if (args.isSet(exportOpt)) {
        QTimer::singleShot(0, &w, [&] { w.exportData(args.value(exportOpt)); });
    }
    if (args.isSet(backupOpt)) {
        w.backUpCard(args.value(backupOpt));
    }
    if (args.isSet(appsOpt)) {
        QTimer::singleShot(0, &w, [&] { w.manageApps(args.value(appsOpt), args.value(installOpt)); });
    }
    if (args.isSet(storeOpt)) {
        QTimer::singleShot(0, &w, [&] { w.openStore(args.value(storeOpt), args.value(storeTabOpt)); });
    }
    if (args.isSet(fwOpt)) {
        QTimer::singleShot(0, &w, [&] { runFirmwareUpdate(&w, args.value(fwOpt)); });
    }
    if (args.isSet(restoreOpt)) {
        QTimer::singleShot(0, &w, [&] { w.restoreBackup(args.value(restoreOpt)); });
    }
    if (args.isSet(shot)) {
        // (A sync with the simulator needs a moment: grab its result.)
        int wait = args.isSet(waitOpt) ? args.value(waitOpt).toInt() : args.isSet(linkTcp) ? 4000 : 300;
        QTimer::singleShot(wait, &w, [&] {
            QWidget *top = QApplication::activeModalWidget();
            (top ? top : &w)->grab().save(args.value(shot));
            app.quit();
        });
    }
    return app.exec();
}
