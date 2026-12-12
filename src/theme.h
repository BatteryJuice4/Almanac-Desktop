// theme.h — the window's look, the same as Almanac Studio's: dark, light, or the system's.
#pragma once

#include <QColor>
#include <QObject>
#include <QString>

class Theme : public QObject
{
    Q_OBJECT
  public:
    enum Kind { Dark, Light, System };
    static Theme *instance();
    // Applies the saved choice (QSettings "ui/theme", Dark by default).
    static void applySaved();
    static void choose(Kind k); // applies and saves it
    static void apply(Kind k);
    static Kind kind();
    static bool isDark();
    static QString name(Kind k);
    static QColor errorColor();
    static QColor dimColor(); // notes under fields
  signals:
    void changed();

  private:
    Kind kind_ = Dark;
};
