#pragma once

#include <QColor>
#include <QMainWindow>
#include <QString>

class QTabWidget;

namespace ChronoPulseTheme
{
    enum class Mode
    {
        Dark,
        Light
    };

    // Applies one of the built-in application themes and updates the shared
    // plot palette used by custom-painted ChronoPulse displays.
    bool applyTheme(Mode mode);
    Mode currentMode();
    bool isLight();
    QString databaseValue(Mode mode);
    Mode modeFromDatabaseValue(const QString& value);

    // Retained for callers that need to load a specific QSS resource.
    bool applyApplicationStyleSheet(const QString& qssResourcePath);

    // Applies small non-layout visual fixes after ui->setupUi(this):
    //   - subtle theme-aware shadow/glow effects on card frames
    //   - Raspberry Pi/Linux tab-scroller icon fix for overflowing tab bars
    void polishMainWindow(QMainWindow* window);

    // Applies the tab-scroller icon fix to one tab widget.
    void polishTabScrollerButtons(QTabWidget* tabWidget);

    // Frequently used render colors for non-QSS custom widgets.
    QColor plotBackground();
    QColor panelBackground();
    QColor textPrimary();
    QColor textSecondary();
    QColor gridMajor();
    QColor gridMinor();
    QColor axisLine();
    QColor accentCyan();
    QColor accentMagenta();
    QColor accentGreen();
    QColor accentAmber();
    QColor accentRed();
}
