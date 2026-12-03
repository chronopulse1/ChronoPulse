#include "ChronoPulseTheme.h"
#include "ChronoPulseThemeColors.h"

#include <QApplication>
#include <QFile>
#include <QGraphicsDropShadowEffect>
#include <QIcon>
#include <QSize>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

namespace
{
    ChronoPulseTheme::Mode gMode = ChronoPulseTheme::Mode::Dark;

    void applyTabScrollerIcons(QTabWidget* tabWidget)
    {
        if (!tabWidget || !tabWidget->tabBar())
            return;

        const auto buttons = tabWidget->tabBar()->findChildren<QToolButton*>();
        for (QToolButton* button : buttons)
        {
            if (!button)
                continue;

            const QString objectName = button->objectName().toLower();
            const Qt::ArrowType arrow = button->arrowType();
            const bool isLeft = (arrow == Qt::LeftArrow) || objectName.contains("left");
            const bool isRight = (arrow == Qt::RightArrow) || objectName.contains("right");

            if (!isLeft && !isRight)
                continue;

            button->setArrowType(Qt::NoArrow);
            button->setText(QString());
            button->setIcon(QIcon(isLeft
                                  ? QStringLiteral(":/themes/tab_arrow_left_cyan.png")
                                  : QStringLiteral(":/themes/tab_arrow_right_cyan.png")));
            button->setIconSize(QSize(12, 12));
            button->setAutoRaise(false);
        }
    }

    void addPanelGlow(QWidget* panel)
    {
        if (!panel)
            return;

        auto* shadow = qobject_cast<QGraphicsDropShadowEffect*>(panel->graphicsEffect());
        if (!shadow)
        {
            shadow = new QGraphicsDropShadowEffect(panel);
            panel->setGraphicsEffect(shadow);
        }

        shadow->setBlurRadius(ChronoPulseTheme::isLight() ? 12.0 : 14.0);
        shadow->setOffset(0.0, ChronoPulseTheme::isLight() ? 2.0 : 0.0);
        shadow->setColor(ChronoPulseTheme::isLight()
                             ? QColor(31, 63, 86, 48)
                             : QColor(46, 208, 255, 45));
    }

    void polishTabWidgetNowAndLater(QMainWindow* window, const char* objectName)
    {
        auto polish = [window, objectName]()
        {
            if (!window)
                return;
            ChronoPulseTheme::polishTabScrollerButtons(
                window->findChild<QTabWidget*>(QString::fromLatin1(objectName)));
        };

        polish();
        QTimer::singleShot(0, window, polish);
    }
}

namespace ChronoPulseTheme
{
    bool applyTheme(Mode mode)
    {
        gMode = mode;
        if (mode == Mode::Light)
            ChronoPulsePlotColors::setLightPalette();
        else
            ChronoPulsePlotColors::setDarkPalette();

        return applyApplicationStyleSheet(
            mode == Mode::Light
                ? QStringLiteral(":/themes/ChronoPulseLightTheme.qss")
                : QStringLiteral(":/themes/ChronoPulseTheme.qss"));
    }

    Mode currentMode()
    {
        return gMode;
    }

    bool isLight()
    {
        return gMode == Mode::Light;
    }

    QString databaseValue(Mode mode)
    {
        return mode == Mode::Light ? QStringLiteral("light")
                                   : QStringLiteral("dark");
    }

    Mode modeFromDatabaseValue(const QString& value)
    {
        return value.trimmed().compare(QStringLiteral("light"), Qt::CaseInsensitive) == 0
            ? Mode::Light
            : Mode::Dark;
    }

    bool applyApplicationStyleSheet(const QString& qssResourcePath)
    {
        QFile file(qssResourcePath);
        if (!file.open(QFile::ReadOnly | QFile::Text))
            return false;

        qApp->setStyleSheet(QString::fromUtf8(file.readAll()));
        return true;
    }

    void polishMainWindow(QMainWindow* window)
    {
        if (!window)
            return;

        const char* glowFrames[] = {
            "MeasurementFrame", "RateDisplayFrame", "BeatErrorDisplayFrame",
            "AmplitudeDisplayFrame", "BPHDisplayFrame", "LiftAngleDisplayFrame",
            "RunFrame", "WatchFrame", "InputSetupFrame", "SimFrame",
            "AnalysisFrame", "MiscFrame", "PositionSetupFrame", "CommandRailFrame",
            "AudioClockCalibrationSetupFrame",
            "AudioClockCalibrationResultsFrame", "PlaybackCalibrationFrame"
        };

        for (const char* name : glowFrames)
            addPanelGlow(window->findChild<QWidget*>(QString::fromLatin1(name)));

        polishTabWidgetNowAndLater(window, "GraphicsTabWidget");
        polishTabWidgetNowAndLater(window, "SetupTabWidget");
        polishTabWidgetNowAndLater(window, "LiveControlSubTabWidget");
        polishTabWidgetNowAndLater(window, "InputDeviceSubTabWidget");
    }

    void polishTabScrollerButtons(QTabWidget* tabWidget)
    {
        applyTabScrollerIcons(tabWidget);
    }

    QColor plotBackground() { return ChronoPulsePlotColors::PlotBg; }
    QColor panelBackground() { return isLight() ? QColor(0xF7FAFC) : QColor(13, 27, 45); }
    QColor textPrimary() { return ChronoPulsePlotColors::TextPrimary; }
    QColor textSecondary() { return ChronoPulsePlotColors::TextTick; }
    QColor gridMajor() { return ChronoPulsePlotColors::GridMajor; }
    QColor gridMinor() { return ChronoPulsePlotColors::GridMinor; }
    QColor axisLine() { return ChronoPulsePlotColors::AxisLine; }
    QColor accentCyan() { return ChronoPulsePlotColors::Cyan; }
    QColor accentMagenta() { return ChronoPulsePlotColors::Magenta; }
    QColor accentGreen() { return ChronoPulsePlotColors::Green; }
    QColor accentAmber() { return ChronoPulsePlotColors::Amber; }
    QColor accentRed() { return ChronoPulsePlotColors::Red; }
}
