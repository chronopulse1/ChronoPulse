#ifndef CHRONOPULSETHEMECOLORS_H
#define CHRONOPULSETHEMECOLORS_H

#include <QColor>

// Shared mutable palette used by QPainter/QCustomPlot code that cannot be
// styled through QSS. C++17 inline variables keep one application-wide copy.
namespace ChronoPulsePlotColors
{
inline QColor WindowBg    = QColor(0x07111D);
inline QColor PlotBg      = QColor(0x0A1828);
inline QColor GridMajor   = QColor(0x24485E);
inline QColor GridMinor   = QColor(0x173246);
inline QColor AxisLine    = QColor(0x5A8EB4);
inline QColor TextPrimary = QColor(0xEAF2FF);
inline QColor TextTitle   = QColor(0xF4FBFF);
inline QColor TextTick    = QColor(0xA9BED2);
inline QColor TextMuted   = QColor(0x7F94AA);
inline QColor Cyan        = QColor(0x2ED0FF);
inline QColor Magenta     = QColor(0xFF5CBA);
inline QColor Green       = QColor(0x4DFFB8);
inline QColor Amber       = QColor(0xFFD166);
inline QColor Red         = QColor(0xFF5D6C);
inline QColor Violet      = QColor(0xB884FF);
inline QColor SteelBlue   = QColor(0x5A8EB4);
inline QColor White       = QColor(0xFFFFFF);

inline void setDarkPalette()
{
    WindowBg    = QColor(0x07111D);
    PlotBg      = QColor(0x0A1828);
    GridMajor   = QColor(0x24485E);
    GridMinor   = QColor(0x173246);
    AxisLine    = QColor(0x5A8EB4);
    TextPrimary = QColor(0xEAF2FF);
    TextTitle   = QColor(0xF4FBFF);
    TextTick    = QColor(0xA9BED2);
    TextMuted   = QColor(0x7F94AA);
    Cyan        = QColor(0x2ED0FF);
    Magenta     = QColor(0xFF5CBA);
    Green       = QColor(0x4DFFB8);
    Amber       = QColor(0xFFD166);
    Red         = QColor(0xFF5D6C);
    Violet      = QColor(0xB884FF);
    SteelBlue   = QColor(0x5A8EB4);
    White       = QColor(0xFFFFFF);
}

inline void setLightPalette()
{
    WindowBg    = QColor(0xF2F6FA);
    PlotBg      = QColor(0xFFFFFF);
    GridMajor   = QColor(0x9DB2C2);
    GridMinor   = QColor(0xD7E1E9);
    AxisLine    = QColor(0x5F7F96);
    TextPrimary = QColor(0x172838);
    TextTitle   = QColor(0x0B1A27);
    TextTick    = QColor(0x405A6E);
    TextMuted   = QColor(0x60788A);
    Cyan        = QColor(0x007FA8);
    Magenta     = QColor(0xB51D73);
    Green       = QColor(0x087A4E);
    Amber       = QColor(0x9A6500);
    Red         = QColor(0xB4233A);
    Violet      = QColor(0x6E3DB7);
    SteelBlue   = QColor(0x5F7F96);
    White       = QColor(0xFFFFFF);
}
}

#endif // CHRONOPULSETHEMECOLORS_H
