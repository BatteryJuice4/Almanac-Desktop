// theme.cpp — see theme.h. The palettes, the check boxes and the style sheet are Almanac
// Studio's (src/theme.cpp there): change them in both.
#include "theme.h"

#include <QApplication>
#include <QPainter>
#include <QPalette>
#include <QProxyStyle>
#include <QSettings>
#include <QStyleFactory>
#include <QStyleOption>

namespace
{
QString s_systemStyle;
QPalette s_systemPalette;
bool s_haveSystem = false;

QPalette darkPalette()
{
    QPalette p;
    const QColor window("#262c36"), base("#1c2128"), alt("#2c333e"), text("#dfe3ea"),
        dim("#8a94a3"), button("#2f3642"), hi("#3d7ec9");
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, alt);
    p.setColor(QPalette::ToolTipBase, "#323a47");
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, dim);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, button);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::BrightText, "#ff6b6b");
    p.setColor(QPalette::Highlight, hi);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, "#6fb0f0");
    p.setColor(QPalette::LinkVisited, "#a98ee8");
    p.setColor(QPalette::Light, "#3a4250");
    p.setColor(QPalette::Midlight, "#323946");
    p.setColor(QPalette::Mid, "#20252d");
    p.setColor(QPalette::Dark, "#171b21");
    p.setColor(QPalette::Shadow, "#0e1115");
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        p.setColor(QPalette::Disabled, role, "#6a7381");
    }
    p.setColor(QPalette::Disabled, QPalette::Highlight, "#3a4250");
    return p;
}

QPalette lightPalette()
{
    QPalette p;
    const QColor window("#eceef2"), base("#ffffff"), alt("#f3f5f8"), text("#1f2430"),
        dim("#7b8494"), button("#e4e7ec"), hi("#3d7ec9");
    p.setColor(QPalette::Window, window);
    p.setColor(QPalette::WindowText, text);
    p.setColor(QPalette::Base, base);
    p.setColor(QPalette::AlternateBase, alt);
    p.setColor(QPalette::ToolTipBase, "#ffffff");
    p.setColor(QPalette::ToolTipText, text);
    p.setColor(QPalette::PlaceholderText, dim);
    p.setColor(QPalette::Text, text);
    p.setColor(QPalette::Button, button);
    p.setColor(QPalette::ButtonText, text);
    p.setColor(QPalette::Highlight, hi);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, "#1a5fb4");
    p.setColor(QPalette::Light, "#ffffff");
    p.setColor(QPalette::Midlight, "#f4f5f7");
    p.setColor(QPalette::Mid, "#c5cad3");
    p.setColor(QPalette::Dark, "#a5acb8");
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) {
        p.setColor(QPalette::Disabled, role, "#a0a7b3");
    }
    return p;
}

// Fusion draws an empty check box in shades of the background: on the dark theme nobody can
// see it. A plain outline in the text's colour instead, and a filled box when ticked.
class BoxStyle : public QProxyStyle
{
  public:
    BoxStyle() : QProxyStyle("Fusion")
    {
    }
    void drawPrimitive(PrimitiveElement el, const QStyleOption *o, QPainter *p, const QWidget *w) const override
    {
        if (el != PE_IndicatorCheckBox && el != PE_IndicatorItemViewItemCheck) {
            QProxyStyle::drawPrimitive(el, o, p, w);
            return;
        }
        const qreal side = qMin(qMin(o->rect.width(), o->rect.height()), 14) - 1;
        QRectF box(0, 0, side, side);
        box.moveCenter(QRectF(o->rect).center());
        const bool on = o->state & State_On, some = o->state & State_NoChange;
        const bool works = o->state & State_Enabled;
        QColor ink = o->palette.color(works ? QPalette::Active : QPalette::Disabled, QPalette::Text);
        QColor edge = ink;
        edge.setAlphaF(works ? 0.6 : 0.4);
        const QColor fill = o->palette.color(works ? QPalette::Active : QPalette::Disabled, QPalette::Highlight);
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        if (o->state & State_HasFocus || (works && o->state & State_MouseOver)) {
            edge = o->palette.color(QPalette::Link);
        }
        p->setPen(QPen(on || some ? fill.lighter(130) : edge, 1));
        p->setBrush(on || some ? fill : o->palette.color(QPalette::Base));
        p->drawRoundedRect(box, 2, 2);
        if (on || some) {
            p->setPen(QPen(o->palette.color(QPalette::HighlightedText), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p->setBrush(Qt::NoBrush);
            const auto at = [&box](qreal x, qreal y) {
                return QPointF(box.left() + box.width() * x, box.top() + box.height() * y);
            };
            if (on) {
                p->drawPolyline(QPolygonF({at(0.22, 0.52), at(0.42, 0.74), at(0.79, 0.28)}));
            } else {
                p->drawLine(at(0.25, 0.5), at(0.75, 0.5));
            }
        }
        p->restore();
    }
};

// Tabs and toolbars a little flatter; colours come from the palette.
QString styleSheet(bool dark)
{
    QString line = dark ? "#171b21" : "#c5cad3", tab = dark ? "#1f242c" : "#e1e4ea",
            sel = dark ? "#2f3642" : "#ffffff", hover = dark ? "#353d4a" : "#d6dae2";
    return QString(R"(
QTabBar::tab { background: %2; padding: 5px 12px; border: 1px solid %1; border-bottom: none;
               margin-right: 1px; }
QTabBar::tab:selected { background: %3; }
QTabBar::tab:hover:!selected { background: %4; }
QTabWidget::pane { border: 1px solid %1; }
QToolBar { border: none; spacing: 2px; padding: 2px; }
QToolBar QToolButton { border: 1px solid transparent; border-radius: 3px; padding: 4px 8px; }
QToolBar QToolButton:hover { background: %4; border-color: %1; }
QToolButton#show-day, QToolButton#show-week { border: 1px solid %1; border-radius: 3px; padding: 3px 8px; min-width: 40px; }
QToolButton#show-day:checked, QToolButton#show-week:checked { background: palette(highlight); color: palette(highlighted-text); }
QStatusBar { border-top: 1px solid %1; }
QSplitter::handle { background: %1; }
)")
        .arg(line, tab, sel, hover);
}
} // namespace

Theme *Theme::instance()
{
    static Theme *t = new Theme;
    return t;
}

void Theme::applySaved()
{
    QString s = QSettings().value("ui/theme", "dark").toString();
    apply(s == "light" ? Light : s == "system" ? System : Dark);
}

void Theme::choose(Kind k)
{
    QSettings().setValue("ui/theme", k == Light ? "light" : k == System ? "system" : "dark");
    apply(k);
}

void Theme::apply(Kind k)
{
    if (!s_haveSystem) {
        s_systemStyle = QApplication::style()->name();
        s_systemPalette = QApplication::palette();
        s_haveSystem = true;
    }
    instance()->kind_ = k;
    if (k == System) {
        QApplication::setStyle(QStyleFactory::create(s_systemStyle));
        QApplication::setPalette(s_systemPalette);
        qApp->setStyleSheet(QString());
    } else {
        QApplication::setStyle(new BoxStyle);
        QApplication::setPalette(k == Dark ? darkPalette() : lightPalette());
        qApp->setStyleSheet(styleSheet(k == Dark));
    }
    emit instance()->changed();
}

Theme::Kind Theme::kind()
{
    return instance()->kind_;
}

bool Theme::isDark()
{
    return QApplication::palette().color(QPalette::Base).lightness() < 128;
}

QString Theme::name(Kind k)
{
    return k == Dark ? tr("Dark") : k == Light ? tr("Light") : tr("The System's");
}

QColor Theme::errorColor()
{
    return isDark() ? QColor("#ff7b72") : QColor("#c62828");
}

QColor Theme::dimColor()
{
    return QApplication::palette().color(QPalette::PlaceholderText);
}
