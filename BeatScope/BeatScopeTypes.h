#pragma once

/**
 * @file BeatScopeTypes.h
 * @brief Public data model for the BeatScope beat-synchronized QImage display.
 *
 * BeatScope is a display/diagnostic visualization, not a detector. It consumes
 * a rectified/envelope signal plus A/C event pairs and builds three averaged
 * display panels:
 *
 *   1. tic zoom
 *   2. toc zoom
 *   3. full-period view
 *
 * Timebase convention:
 *   - All event sample indices supplied to BeatScopeBuilder are sample indices
 *     into the supplied rectifiedSignal array.
 *   - sampleRateHz converts samples to milliseconds for labels and grids.
 *   - A and C are event references, not raw waveform amplitudes.
 *
 * Event convention:
 *   - A = packet start / trigger reference.
 *   - C = strongest C peak by default.
 *   - C onset can be used by the TimeGrapher adapter only when explicitly
 *     configured, but the BeatScope data model itself simply receives one C
 *     sample index per event pair.
 */

#include <QVector>
#include <QColor>
#include <QtGlobal>
#include <cstdint>

/**
 * @brief One detected acoustic packet represented by A and C sample indices.
 *
 * Semantics:
 *   - aSampleIndex and cSampleIndex are measured on the same sample clock.
 *   - For BeatScopeBuilder::build(), they are local indices into rectifiedSignal.
 *   - For BeatScopeTimegrapherAdapter, they are initially absolute detector
 *     sample indices and are converted to local history indices before build.
 *
 * Required invariant:
 *   - cSampleIndex >= aSampleIndex for normal A-to-C packet displays.
 */
struct BeatScopeEventPair {
    uint64_t aSampleIndex = 0;   ///< A event: packet start / trigger reference.
    uint64_t cSampleIndex = 0;   ///< C event: C peak by default.
};

/**
 * @brief Selects the display alignment reference for zoom/period panels.
 */
enum class BeatScopeAlignmentMode {
    AlignAtA,   ///< 0 ms is A. Useful for packet-start debugging.
    AlignAtC    ///< 0 ms is C. Useful for Tg-like C-centered visual comparison.
};

/**
 * @brief Configuration for building BeatScopeDisplayData from signal/events.
 *
 * Units:
 *   - sampleRateHz: samples / second.
 *   - bphOverride: beats per hour. <= 0 means infer from A-to-A event spacing.
 *   - liftAngleDegrees: degrees. Used only for optional amplitude lookup grid.
 *   - all *Ms fields: milliseconds.
 *
 * Preconditions used by BeatScopeBuilder::build():
 *   - sampleRateHz > 0.
 *   - rectifiedSignal must be non-empty.
 *   - enough event pairs must exist to build tick and tock averages.
 *   - event sample indices must fit inside rectifiedSignal.
 *
 * Postconditions after successful build:
 *   - BeatScopeDisplayData::sampleRateHz == sampleRateHz.
 *   - BeatScopeDisplayData::bph is inferred or copied from bphOverride.
 *   - tickZoom, tockZoom, and fullPeriod contain non-empty sample arrays.
 */
struct BeatScopeBuildConfig {
    double sampleRateHz = 48000;

    /**
     * Optional known BPH. If <= 0, BeatScope infers BPH from median A-to-A
     * spacing. This affects metadata and degree-scale calculations only.
     */
    double bphOverride = 0.0;

    /**
     * Lift angle in degrees. Used only for the optional top amplitude lookup
     * scale. It does not rescale the waveform.
     */
    double liftAngleDegrees = 52.0;

    double zoomNegativeMs = 25.0;   ///< Zoom panel time before reference event.
    double zoomPositiveMs = 10.0;   ///< Zoom panel time after reference event.
    double periodNegativeMs = 25.0; ///< Full-period panel time before left ref.
    double periodPositiveMs = 8.0;  ///< Full-period panel time after beat span.

    BeatScopeAlignmentMode alignmentMode = BeatScopeAlignmentMode::AlignAtC;

    bool drawDegreeScale = false;   ///< Draw optional pulse-duration degree grid. Default false because it is only meaningful when comparing the A-to-C pulse marker against the lookup marks.
    QVector<int> degreeLabels = {150, 200, 250, 300}; ///< Degree labels for the optional amplitude lookup overlay.

    /**
     * Event parity convention. true means events[0], events[2], ... are tick
     * packets and events[1], events[3], ... are tock packets.
     */
    bool firstEventIsTic = true;

    double packetPreMs = 2.0;       ///< Blue packet highlight before A.
    double packetPostMs = 2.0;      ///< Blue packet highlight after C.
};

/**
 * @brief Averaged zoom panel data for tick or tock.
 *
 * samples are normalized for display later by BeatScopeQImageWidget. They retain
 * arbitrary rectified/envelope amplitude units until drawn.
 */
struct BeatScopePanelData {
    QVector<float> samples; ///< Averaged rectified/envelope window.
    int aMarkerIndex = -1;  ///< A marker index inside samples, or -1 if absent.
    int cMarkerIndex = -1;  ///< C marker index inside samples, or -1 if absent.

    /**
     * Amplitude derived from this panel's averaged A-to-C marker spacing.
     *
     * Units are watch amplitude degrees, computed with the same equation used
     * by MainWindow::Amplitude(). The value follows the active C semantics
     * supplied by the BeatScope adapter: C peak by default, or C onset when
     * UseConsetCheckBox is enabled and a valid onset exists.
     */
    bool amplitudeDegreesValid = false;
    double amplitudeDegrees = 0.0;
};

/**
 * @brief Averaged full-period panel with two packet regions.
 */
struct BeatScopePeriodData {
    QVector<float> samples;
    int leftAMarkerIndex = -1;
    int leftCMarkerIndex = -1;
    int rightAMarkerIndex = -1;
    int rightCMarkerIndex = -1;
    int leftPacketStartIndex = -1;
    int leftPacketEndIndex = -1;
    int rightPacketStartIndex = -1;
    int rightPacketEndIndex = -1;
    int beatIntervalSamples = 0; ///< Median A-to-A spacing used for the panel.
};


/**
 * @brief How BeatScopeQImageWidget converts envelope magnitude to vertical pixels.
 *
 * PerPanelAutoScale:
 *   Each panel uses its own peak. This makes every panel fill the available
 *   vertical space, but tic/toc/full-period amplitudes are not visually
 *   comparable and the display can appear to vary with waveform shape.
 *
 * SharedAutoScale:
 *   All panels use one peak computed across tick, tock, and full-period data.
 *   This is the default because it produces a more stable, comparable display.
 *
 * FixedFullScale:
 *   The widget uses BeatScopeRenderOptions::fixedFullScale. Use this when you
 *   want display height to remain stable across rebuilds/files.
 */
enum class BeatScopeAmplitudeScaleMode {
    PerPanelAutoScale,
    SharedAutoScale,
    FixedFullScale
};

/**
 * @brief Rendering-only options for BeatScopeQImageWidget.
 *
 * These options do not change the built signal data, A/C semantics, BPH,
 * sample rate, or lift-angle calculations. They only affect how the QImage is
 * painted.
 */
struct BeatScopeRenderOptions {
    BeatScopeAmplitudeScaleMode amplitudeScaleMode = BeatScopeAmplitudeScaleMode::SharedAutoScale;

    /**
     * Used only when amplitudeScaleMode == FixedFullScale.
     * Units are the same arbitrary rectified/envelope units as the input signal.
     */
    float fixedFullScale = 1.0f;

    /** Draw millisecond grid labels. Labels use collision avoidance. */
    bool drawTimeLabels = true;

    /** Draw a text legend in each panel. */
    bool drawPanelLegend = true;

    /** Background outside panels. Default matches ChronoPulse dark theme. */
    QColor outerBackgroundColor = QColor(10, 24, 40);

    /** Panel background. Default matches ChronoPulse dark theme. */
    QColor panelBackgroundColor = QColor(13, 27, 45);

    /** Minor 1 ms grid. Not red, to avoid conflict with C markers. */
    QColor minorGridColor = QColor(74, 105, 132, 36);

    /** Major 5 ms grid. Not red, to avoid conflict with C markers. */
    QColor majorGridColor = QColor(74, 105, 132, 72);

    QColor zeroLineColor = QColor(206, 222, 238);
    QColor waveformColor = QColor(230, 246, 255);

    /** A marker = blue. */
    QColor aMarkerColor = QColor(46, 208, 255);

    /** C marker = red. This is the only red vertical semantic marker. */
    QColor cMarkerColor = QColor(255, 92, 186);

    /** Optional degree lookup scale = orange/amber, not red. */
    QColor degreeScaleColor = QColor(255, 184, 77);
    QColor degreeTextColor = QColor(255, 222, 170);

    /** Packet window background, behind the waveform. */
    QColor packetWindowColor = QColor(46, 208, 255, 46);
};

/**
 * @brief Complete immutable display payload consumed by BeatScopeQImageWidget.
 *
 * Ownership:
 *   - This struct owns all QVector storage.
 *   - BeatScopeQImageWidget::setDisplayData() copies this payload.
 */
struct BeatScopeDisplayData {
    BeatScopePanelData tickZoom;
    BeatScopePanelData tockZoom;
    BeatScopePeriodData fullPeriod;

    double sampleRateHz = 48000;
    double bph = 0.0;
    double liftAngleDegrees = 52.0;

    /**
     * Alignment used when this payload was built.
     * The panel may be A-aligned or C-aligned for time-grid purposes.
     * Amplitude lookup marks are still placed relative to A, because they show
     * hypothetical C positions for a target amplitude.
     */
    BeatScopeAlignmentMode alignmentMode = BeatScopeAlignmentMode::AlignAtC;

    int zoomReferenceIndex = 0;   ///< Legacy/global 0 ms reference index for zoom panels. Prefer each panel's A/C marker for drawing.
    int periodReferenceIndex = 0; ///< 0 ms reference index for full-period panel.

    /**
     * Optional degree-scale pulse durations in samples.
     *
     * These are NOT absolute x positions and they are NOT waveform peak
     * positions. Each value is a pulse-duration lookup in samples.
     *
     * Rendering rule:
     *
     *     x = A marker + pulseSamples
     *
     * This means each orange degree mark shows where C would be if that
     * A-to-C pulse duration represented the labeled amplitude. It does not
     * depend on whether the panel time-zero is A or C.
     */
    QVector<int> degreeScalePulseSamples;
    QVector<int> degreeScaleLabels;

    /**
     * Backward-compatible alias kept for code that still looks at the old
     * member name. In v3.7 these values are pulse durations, not x offsets.
     */
    QVector<int> degreeScaleSampleOffsets;
};
