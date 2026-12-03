#pragma once

/*
    SignalScopeDisplayTypes.h

    Qt-side display configuration for the final QImage-only Signal Scope path.

    v1.4.0 cleanup:
        - removed legacy plot support removed
        - legacy single-QImage adapter removed
        - display-router abstraction removed
        - only the four internal QImage displays used by
          SignalScopeFourDisplayWidget remain
*/

#include "SignalScopeTypes.h"

#include <QColor>
#include <QString>
#include <QtGlobal>

#include <cstdint>

namespace signalscope {

enum class DrawMode {
    FilledLowerUpper,
    UpperLine,
    LowerLine,
    UpperAndLowerLines,

    /*
        Correct raw waveform rendering.

        If one screen pixel covers more than one PCM sample, the renderer uses
        peak-preserving min/max decimation. If there is enough horizontal
        resolution, it draws a normal signed waveform polyline.

        This avoids the two bad cases from earlier versions:
            - one-sample-per-pixel aliasing
            - connected upper/lower envelope outlines
    */
    RawWaveform,

    /*
        Backward-compatible alias for v1.0.16/v1.1.x projects.
        New code should use RawWaveform.
    */
    RawSampleLine = RawWaveform
};

enum class VerticalScaleMode {
    /*
        Signed displays: zero is centered vertically and +/- fullScale use the
        upper/lower parts of the plot area.
    */
    BipolarZeroCentered,

    /*
        One-sided displays: zero is at the bottom and +fullScale reaches the
        top. This is correct for the Rectified Event Enhanced Signal Scope.
    */
    UnipolarFullHeight
};

enum class TimebaseMode {
    /*
        Normal scrolling display. X comes from absolute sample index.
        No A event is required.
    */
    ContinuousSampleClock,

    /*
        Optional triggered mode. X resets or becomes relative to A events.
        This is included for signal-scope packet inspection, but continuous
        mode is the normal live scope mode.
    */
    TriggeredByA
};

enum class DegreeScaleZeroReference {
    A = 0,
    C
};

enum class WatchEventType {
    A,
    B,
    C
};

struct DisplayEvent {
    std::uint64_t sampleIndex = 0;
    WatchEventType type = WatchEventType::A;
};

struct SignalScopeColorTheme {
    /* Panel / image chrome */
    QColor backgroundColor = QColor(12, 32, 52);          /* #0C2034 */
    QColor panelBorderColor = QColor(94, 145, 180);       /* #5E91B4 */
    QColor zeroLineColor = QColor(74, 105, 132, 96);
    QColor timeScaleColor = QColor(206, 222, 238);
    QColor degreeScaleColor = QColor(206, 222, 238);
    QColor gridColor = QColor(74, 105, 132, 52);       /* minor grid */
    QColor gridMajorColor = QColor(74, 105, 132, 112); /* major grid */
    QColor axisLineColor = QColor(94, 145, 180, 160);  /* axis/tick line */
    QColor triggerLineColor = QColor(255, 92, 186, 150);

    /* Signal routes */
    QColor rawPenColor = QColor(46, 208, 255);            /* cyan */

    QColor smoothedPenColor = QColor(46, 208, 255);
    QColor smoothedFillColor = QColor(46, 208, 255, 170);

    QColor eventEnhancedPenColor = QColor(255, 92, 186);  /* magenta */
    QColor eventEnhancedFillColor = QColor(255, 92, 186, 165);

    QColor rectifiedPenColor = QColor(255, 214, 96);      /* amber */
    QColor rectifiedFillColor = QColor(255, 214, 96, 190);

    static SignalScopeColorTheme chronoPulseDark() {
        return SignalScopeColorTheme();
    }

    static SignalScopeColorTheme chronoPulseLight() {
        SignalScopeColorTheme theme;
        theme.backgroundColor = QColor(255, 255, 255);
        theme.panelBorderColor = QColor(119, 149, 170);
        theme.zeroLineColor = QColor(95, 127, 150, 130);
        theme.timeScaleColor = QColor(23, 40, 56);
        theme.degreeScaleColor = QColor(23, 40, 56);
        theme.gridColor = QColor(157, 178, 194, 85);
        theme.gridMajorColor = QColor(95, 127, 150, 135);
        theme.axisLineColor = QColor(95, 127, 150, 185);
        theme.triggerLineColor = QColor(181, 29, 115, 165);
        theme.rawPenColor = QColor(0, 127, 168);
        theme.smoothedPenColor = QColor(0, 127, 168);
        theme.smoothedFillColor = QColor(0, 127, 168, 120);
        theme.eventEnhancedPenColor = QColor(181, 29, 115);
        theme.eventEnhancedFillColor = QColor(181, 29, 115, 115);
        theme.rectifiedPenColor = QColor(154, 101, 0);
        theme.rectifiedFillColor = QColor(154, 101, 0, 125);
        return theme;
    }
};

struct FilteredBlockView {
    std::uint64_t firstSampleIndex = 0;
    double sampleRateHz = 48000;

    const SignalScopeSample *samples = nullptr;
    qsizetype sampleCount = 0;

    const DisplayEvent *events = nullptr;
    qsizetype eventCount = 0;
};

struct DisplayRoute {
    bool enabled = true;

    SignalDisplay display = SignalDisplay::EventEnhancedSignalScope;

    /* Unique route name for QImage line drawing history. */
    QString routeId;

    DrawMode drawMode = DrawMode::FilledLowerUpper;

    QColor penColor = QColor(255, 230, 60);
    QColor fillColor = QColor(255, 220, 40, 120);

    double penWidth = 1.25;
    double gain = 1.0;

    /*
        Controls how numeric values map to vertical pixels.
        Rectified displays should use UnipolarFullHeight so they do not waste
        half the screen on negative space.
    */
    VerticalScaleMode verticalScaleMode =
        VerticalScaleMode::BipolarZeroCentered;

    int zOrder = 0;
};

struct ImageDisplayOptions {
    TimebaseMode timebaseMode = TimebaseMode::ContinuousSampleClock;

    /*
        At 48 kHz:
            48 samples/column = 1 ms per column.
    */
    int samplesPerColumn = 48;

    double amplitudeFullScale = 0.30;

    QColor backgroundColor = QColor(12, 32, 52);
    QColor zeroLineColor = QColor(74, 105, 132, 96);
    QColor triggerLineColor = QColor(255, 92, 186, 150);

    bool drawZeroLine = true;
    bool clearColumnBeforeDraw = true;
    bool wrapAtRightEdge = true;

    /*
        Overlay scales. Drawn in the widget paint pass, not burned into the
        signal image.

        The bottom scale is time in milliseconds.

        The top degree scale is BeatScope-style: it is based on actual A-to-A
        beat intervals in the assembled packet. It repeats 0-360 degrees for
        each beat and labels alternating tic/toc sections.
    */
    bool showBottomTimeScale = true;
    bool showTopDegreeScale = false;
    bool showVerticalTimeGrid = true;
    bool showHorizontalGrid = true;

    /*
        Fixed horizontal time scale for all four scopes.

        When enabled, the visible X axis is always 0..fixedVisibleTimeMs.
        The TimeGrapher adapter assembles packets using the same window, and
        the QImage renderer maps samples by real time instead of stretching the
        packet to the widget width.

        Default requested scale:
            0..400 ms total
            major labels every 50 ms, starting at 50 ms
            minor tick marks every 10 ms
    */
    bool fixedTimeScaleEnabled = true;
    double fixedVisibleTimeMs = 400.0;
    double fixedMajorTickMs = 50.0;
    double fixedMinorTickMs = 10.0;
    double fixedFirstLabelMs = 50.0;
    int bottomTimeScaleHeightPx = 46;

    /*
        Empty space reserved under the bottom time-scale text. This prevents
        labels such as "ms" from being clipped by the widget edge or the
        rounded display border.
    */
    int bottomTimeScaleBottomPaddingPx = 10;

    int topDegreeScaleHeightPx = 0;
    QColor timeScaleColor = QColor(206, 222, 238);
    QColor degreeScaleColor = QColor(206, 222, 238);
    QColor timeGridColor = QColor(74, 105, 132, 52);
    QColor timeGridMajorColor = QColor(74, 105, 132, 112);
    QColor axisLineColor = QColor(94, 145, 180, 160);

    /*
        ChronoPulse-themed display chrome. The QImage widget paints its own
        backing image, so the application QSS border cannot reliably show
        through. This optional overlay keeps promoted QImage scopes in harmony
        with the ChronoPulse tab/display panels.
    */
    bool drawPanelBorder = true;
    QColor panelBorderColor = QColor(94, 145, 180);
    int panelBorderRadiusPx = 6;

    /*
        Choose where degree 0 appears on the top scale. Defaulting to C makes
        the top scale resemble the TG-style view more closely.
    */
    DegreeScaleZeroReference degreeScaleZeroReference =
        DegreeScaleZeroReference::C;

    /*
        Bottom millisecond scale zero reference. Use A by default because A is
        the stable timing anchor for this packet display.
    */
    DegreeScaleZeroReference timeScaleZeroReference =
        
        DegreeScaleZeroReference::A;

    /*
        TriggeredByA only.
    */
    bool resetXOnTrigger = true;
    bool clearImageOnTrigger = false;
    bool drawTriggerLine = false;
};

struct PlotDisplayOptions {
    TimebaseMode timebaseMode = TimebaseMode::ContinuousSampleClock;

    int samplesPerPoint = 16;
    double rollingWindowSeconds = 0.250;

    /*
        TriggeredByA only.
    */
    bool clearOnTrigger = true;

    int replotIntervalMs = 33;
    bool xAxisInSeconds = true;
    double sampleRateHz = 48000.0;

    bool showLegend = true;
    bool showGrid = true;
};

} // namespace signalscope
