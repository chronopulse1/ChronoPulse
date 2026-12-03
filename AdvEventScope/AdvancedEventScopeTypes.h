#pragma once

/**
 * @file AdvancedEventScopeTypes.h
 * @brief Public data model and render options for Advanced Event Scope.
 *
 * Design rules:
 *   - processedPcm is already the rectified/envelope display signal.
 *   - The display never re-rectifies, re-filters, or re-detects A/C.
 *   - A and C markers come only from supplied detector events.
 *   - Amplitude is calculated from A-to-C time using the requested formula.
 */

#include <QColor>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QVector>
#include <cstdint>

namespace AdvancedEventScope {

enum class Mode {
    Scope1,
    Scope2
};

enum class TimeRange {
    Ms20,
    Ms200,
    Ms400
};

enum class BeatKind {
    Unknown,
    Tic,
    Toc
};

enum class HitKind {
    None,
    PlotUpper,
    PlotLower,
    Strip,
    Time20,
    Time200,
    Time400,
    ZoomMinus,
    ZoomPlus,
    AveragingToggle,
    PreviousStrip,
    NextStrip
};

struct HitTest {
    HitKind kind = HitKind::None;
    int index = -1;
};

inline double timeRangeMs(TimeRange range)
{
    switch (range) {
        case TimeRange::Ms20:  return 20.0;
        case TimeRange::Ms200: return 200.0;
        case TimeRange::Ms400: return 400.0;
    }
    return 20.0;
}

inline double preAMsForTimeRange(TimeRange range)
{
    switch (range) {
        case TimeRange::Ms20:  return 2.0;
        case TimeRange::Ms200: return 10.0;
        case TimeRange::Ms400: return 20.0;
    }
    return 2.0;
}

inline QString timeRangeText(TimeRange range)
{
    switch (range) {
        case TimeRange::Ms20:  return QStringLiteral("20 ms");
        case TimeRange::Ms200: return QStringLiteral("200 ms");
        case TimeRange::Ms400: return QStringLiteral("400 ms");
    }
    return QStringLiteral("20 ms");
}

inline QString beatKindText(BeatKind kind)
{
    switch (kind) {
        case BeatKind::Tic: return QStringLiteral("TIC");
        case BeatKind::Toc: return QStringLiteral("TOC");
        case BeatKind::Unknown: break;
    }
    return QStringLiteral("--");
}

struct EventPair {
    uint64_t aSampleIndex = 0;
    uint64_t cSampleIndex = 0;

    // Stable identity assigned by the streaming adapter.  Keeping the beat kind
    // with the pair prevents Tic/Toc from swapping when old history entries are
    // purged from the front of the rolling buffer.
    BeatKind beatKind = BeatKind::Unknown;
    uint64_t packetNumber = 0;
};

/**
 * @brief One beat-noise display packet.
 *
 * processedPcm is a window copied from the detector's processed_pcm history.
 * windowStartSample is the absolute sample index of processedPcm[0].
 */
struct BeatPacket {
    QVector<float> processedPcm;
    uint64_t windowStartSample = 0;

    uint64_t aSampleIndex = 0;
    uint64_t cSampleIndex = 0;
    int aLocalIndex = -1;
    int cLocalIndex = -1;

    double sampleRateHz = 48000;
    double bph = 0.0;
    double liftAngleDegrees = 52.0;

    double t1Seconds = 0.0;
    double amplitudeDegrees = 0.0;
    bool amplitudeValid = false;

    BeatKind beatKind = BeatKind::Unknown;
    uint64_t packetNumber = 0;
};

struct Scope2AxisData {
    BeatKind beatKind = BeatKind::Unknown;
    BeatPacket latestPacket;

    QVector<float> averagedProcessedPcm;
    int averageCount = 0;
    int averageTargetCount = 0;

    int averagedALocalIndex = -1;
    int averagedCLocalIndex = -1;

    double averageT1Seconds = 0.0;
    double averageAmplitudeDegrees = 0.0;
    bool averageAmplitudeValid = false;
};

/**
 * @brief One paired, unaveraged Tic/Toc sequence for Scope 2 history mode.
 */
struct Scope2SequenceData {
    Scope2AxisData ticAxis;
    Scope2AxisData tocAxis;
    uint64_t sequenceNumber = 0;

    bool isComplete() const
    {
        return !ticAxis.averagedProcessedPcm.isEmpty() &&
               !tocAxis.averagedProcessedPcm.isEmpty();
    }
};

/**
 * @brief One selectable Scope 2 averaging preset.
 *
 * targetCount == 0 is the raw/latest complete Tic/Toc sequence.
 * targetCount > 0 is the requested number of intervals per axis.
 * enabled == false is a deliberately blank strip slot.
 */
struct Scope2AveragePresetData {
    int targetCount = 0;
    bool enabled = false;
    Scope2AxisData ticAxis;
    Scope2AxisData tocAxis;
};

inline int scope2AverageTargetForSlot(int slotIndex)
{
    switch (slotIndex) {
        case 0: return 0;   // raw
        case 1: return 5;
        case 2: return 10;
        case 3: return 15;
        case 4: return 25;
        case 5: return 30;
        case 6:
        case 7:
        default: return -1; // intentionally blank/disabled
    }
}

struct DisplayData {
    Mode mode = Mode::Scope1;
    TimeRange scope1TimeRange = TimeRange::Ms20;
    bool scope2AveragingEnabled = true;

    QVector<BeatPacket> lastEightPackets;
    int selectedStripIndex = -1;

    // Legacy current-axis fields are retained for source compatibility.  The
    // Scope 2 renderer now selects from the preset/sequence collections below.
    Scope2AxisData upperAxis;
    Scope2AxisData lowerAxis;
    QVector<BeatPacket> scope2SnapshotStrips;

    QVector<Scope2AveragePresetData> scope2AveragePresets;
    QVector<Scope2SequenceData> scope2RawSequences;

    double sampleRateHz = 48000;
    double bph = 0.0;
    double liftAngleDegrees = 52.0;
    bool ready = false;
};

/**
 * @brief Complete renderer configuration for all QImage-drawn colors and display flags.
 *
 * The Advanced Event Scope is drawn into a cached QImage.  Qt stylesheets can
 * style the QWidget frame around the image, but they cannot change pixels that
 * have already been painted inside the QImage.  For that reason every color used
 * by the scope renderer is stored here and passed to Renderer::render().
 *
 * Rules for maintainers:
 *   - Do not introduce literal QColor(...) values in AdvancedEventScopeRenderer.
 *   - Add new colors here first, with documented defaults.
 *   - Keep this struct copyable so callers can load/edit/save a theme easily.
 */
struct RenderConfig {
    // ---------------------------------------------------------------------
    // Main ChronoPulse surface colors
    // ---------------------------------------------------------------------
    QColor outerBackgroundColor = QColor(7, 17, 29);
    QColor panelBackgroundColor = QColor(12, 32, 52);
    QColor plotBackgroundColor = QColor(10, 24, 40);
    QColor footerFillTop = QColor(10, 25, 42);
    QColor footerFillBottom = QColor(7, 17, 29);

    // ---------------------------------------------------------------------
    // Text, axes, grid, and borders
    // ---------------------------------------------------------------------
    QColor borderColor = QColor(94, 145, 180);
    QColor textColor = QColor(241, 247, 255);
    QColor secondaryTextColor = QColor(169, 190, 210);
    QColor disabledTextColor = QColor(101, 125, 145);
    QColor gridMinorColor = QColor(74, 105, 132, 52);
    QColor gridMajorColor = QColor(74, 105, 132, 112);
    QColor axisLineColor = QColor(94, 145, 180, 160);

    // ---------------------------------------------------------------------
    // Rectified processed PCM waveform
    // ---------------------------------------------------------------------
    QColor waveformFillColor = QColor(238, 193, 36, 118);
    QColor waveformLineColor = QColor(255, 219, 77);

    // ---------------------------------------------------------------------
    // A/C event overlays and A-to-C duration bracket
    // ---------------------------------------------------------------------
    QColor aMarkerColor = QColor(46, 208, 255);
    QColor cMarkerColor = QColor(255, 92, 186);
    QColor markerLabelTextColor = QColor(255, 255, 255);
    QColor acBracketColor = QColor(255, 181, 71);
    QColor cursorLineColor = QColor(111, 229, 255, 170);

    // ---------------------------------------------------------------------
    // Numeric amplitude cards
    // ---------------------------------------------------------------------
    QColor amplitudeBoxFill = QColor(16, 34, 53);
    QColor amplitudeBoxBorder = QColor(46, 208, 255);
    QColor amplitudeBoxText = QColor(46, 208, 255);

    // ---------------------------------------------------------------------
    // Toolbar state and in-image controls
    // ---------------------------------------------------------------------
    QColor readyIndicatorColor = QColor(46, 208, 255);
    QColor controlFillTop = QColor(18, 50, 76);
    QColor controlFillBottom = QColor(7, 22, 36);
    QColor controlSelectedTop = QColor(21, 48, 73);
    QColor controlSelectedBottom = QColor(9, 22, 36);
    QColor controlBorder = QColor(46, 208, 255);
    QColor controlSelectedBorder = QColor(255, 92, 186);
    QColor controlTextColor = QColor(46, 208, 255);
    QColor controlSelectedTextColor = QColor(255, 255, 255);
    QColor controlGlyphColor = QColor(46, 208, 255);

    // ---------------------------------------------------------------------
    // Mouse hover tooltip
    // ---------------------------------------------------------------------
    QColor tooltipFillColor = QColor(11, 25, 40);
    QColor tooltipBorderColor = QColor(111, 229, 255);
    QColor tooltipTextColor = QColor(241, 247, 255);

    // ---------------------------------------------------------------------
    // Strip thumbnails and hover/selection state
    // ---------------------------------------------------------------------
    QColor stripBackgroundColor = QColor(8, 20, 34);
    QColor stripBorderColor = QColor(94, 145, 180);
    QColor stripTextColor = QColor(241, 247, 255);
    QColor stripSelectedBorderColor = QColor(255, 92, 186);
    QColor stripSelectedTextColor = QColor(255, 92, 186);
    QColor stripHoverBorderColor = QColor(111, 229, 255);

    // ---------------------------------------------------------------------
    // Non-color drawing toggles
    // ---------------------------------------------------------------------
    bool drawMouseTooltip = true;
    bool drawALabel = true;
    bool drawCLabel = true;
    bool drawACBracket = true;
};

// Backward-compatible alias.  V1.9 uses RenderConfig as the canonical name,
// but existing integrations that call setRenderOptions(RenderOptions) continue
// to compile because RenderOptions is the same type.
using RenderOptions = RenderConfig;

struct InteractionState {
    QPoint mousePosition;
    bool mouseInside = false;
    HitKind hoverKind = HitKind::None;
    int hoverStripIndex = -1;
};

/**
 * @brief Shared geometry for the Advanced Event Scope footer controls.
 *
 * The Export Image button is a real child widget while the zoom and
 * navigation buttons are painted into the cached QImage. Keeping the metrics
 * here ensures both implementations reserve exactly the same space.
 */
namespace FooterControlLayout {
inline constexpr int OuterMargin = 8;
inline constexpr int FooterHeight = 66;
inline constexpr int ControlRowTopOffset = 20;
inline constexpr int ControlRowHeight = 32;
inline constexpr int ExportButtonWidth = 132;
inline constexpr int ExportButtonHeight = 28;
inline constexpr int ExportRightMargin = 24;
inline constexpr int ExportTopOffset = 22;
inline constexpr int ExportGap = 10;
inline constexpr int NavigationButtonWidth = 60;
inline constexpr int NavigationGap = 10;
inline constexpr int ZoomGroupGap = 12;
inline constexpr int ZoomButtonWidth = 36;
inline constexpr int ZoomGroupSpan = 132;
}

struct LayoutRects {
    QRect root;
    QRect scope1Panel;
    QRect scope2UpperPanel;
    QRect scope2LowerPanel;
    QRect stripsPanel;
    QRect footer;

    QRect scope1Plot;
    QRect scope2UpperPlot;
    QRect scope2LowerPlot;

    QRect time20Button;
    QRect time200Button;
    QRect time400Button;
    QRect zoomMinusButton;
    QRect zoomPlusButton;
    QRect averagingButton;
    QRect previousButton;
    QRect nextButton;

    QVector<QRect> stripRects;
};

} // namespace AdvancedEventScope
