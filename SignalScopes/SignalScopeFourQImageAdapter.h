#pragma once

/*
    SignalScopeFourQImageAdapter.h

    QImage-only adapter for the recommended four-scope layout:

        Raw Signal Scope                         -> Raw QImage
        Smoothed Signal Scope                    -> Smoothed QImage
        Event Enhanced Signal Scope              -> Event Enhanced QImage
        Rectified Event Enhanced Signal Scope    -> Rectified Event Enhanced QImage

    This adapter is intended for TimeGrapher v11.7-style integration using the
    raw PCM block already available in MainWindow::ProcessSamples().

    Data flow:

        processed PCM
            -> SignalScopeFourQImageAdapter
            -> StreamingSignalScopeProcessor
            -> four SignalScopeQImageWidget instances

    It does not require removed legacy plot.
*/

#include "SignalScopeQImageWidget.h"
#include "StreamingSignalScopeProcessor.h"

#include <QString>
#include <QVector>

#include <cstdint>
#include <vector>

namespace signalscope {

class SignalScopeFourQImageAdapter {
public:
    struct Options {
        SignalScopeConfig processorConfig;

        /*
            All standard display colors come from this one theme config.
            Use setColorTheme(...) or set options.colorTheme before setOptions(...).
        */
        SignalScopeColorTheme colorTheme = SignalScopeColorTheme::chronoPulseDark();

        /*
            Each scope can have its own display scaling, timing, and column rate.
            Defaults are installed by the adapter constructor.
        */
        ImageDisplayOptions rawImageOptions;
        ImageDisplayOptions smoothedImageOptions;
        ImageDisplayOptions eventEnhancedImageOptions;
        ImageDisplayOptions rectifiedEventEnhancedImageOptions;

        /*
            Keep all four QImages locked to the same time scale when the sample
            rate changes.

            When true, reset(sampleRateHz) and setSampleRateHz(sampleRateHz)
            automatically compute samplesPerColumn for all four image options:

                samplesPerColumn =
                    round(sampleRateHz * millisecondsPerColumn / 1000)

            Default 1.0 ms/column keeps the horizontal scroll speed consistent
            across 44.1 kHz, 48 kHz, 96 kHz, 192 kHz, and 384 kHz capture.
        */
        bool autoSamplesPerColumnFromSampleRate = true;
        double millisecondsPerColumn = 1.0;

        /*
            Triggered-by-A fitting.

            In TimebaseMode::TriggeredByA, a normal 1 ms/column scale can make
            the beat packet occupy only a small part of a wide image. When this
            is enabled and the TimeGrapher adapter knows the beat period, the
            adapter automatically recalculates samplesPerColumn so a multi-beat
            display window fills the QImage width.

            Effective calculation per image:

                samplesPerColumn =
                    round(sampleRateHz * beatPeriodSeconds *
                          triggerWindowBeatCount * triggerWindowHeadroom /
                          imageWidthPixels)

            Default triggerWindowBeatCount = 2.0 so the display can show a tic
            and a toc (two beats) on one screen when the released PCM window
            contains enough data.

            The TimeGrapher adapter updates the beat period from
            tg_result_t.measured_period_s, or from detected_bph when needed.
        */
        bool autoSamplesPerColumnFromTriggerWindow = true;
        double triggerWindowBeatCount = 2.0;
        double triggerWindowHeadroom = 1.05;

        /*
            Vertical display zoom.

            This affects Y scale only. It must never change the X time scale.
            1x means normal amplitude. 2x makes the signal twice as tall by
            displaying with half the current full-scale value.
        */
        double verticalZoomFactor = 1.0;

        /*
            Automatic vertical scaling for each QImage scope.

            The scale follows the peak of the current processed packet, like
            Advanced Event Scope. Expansion is immediate; downward movement
            uses hysteresis plus a gentle release to prevent visible Y-axis
            pumping. There is intentionally no fixed maximum full scale.
        */
        bool autoAmplitudeFullScale = true;
        double autoAmplitudeHeadroom = 1.12;
        double autoAmplitudeMinFullScale = 0.005;
        double autoAmplitudeRelease = 0.10;
        double autoAmplitudeHysteresis = 0.05;

        /* Optional custom per-display routes. Leave empty for defaults. */
        QVector<DisplayRoute> routes;

        /*
            Performance control.

            The selectable UI shows one graph at a time. Rendering all four
            QImages for every packet wastes CPU and can become sluggish after
            repeated mode/range/zoom changes. Keep this true for normal UI use.
        */
        bool renderOnlyActiveDisplay = true;
        SignalDisplay activeDisplay = SignalDisplay::RawSignalScope;

        qsizetype reserveSamples = 4096;
    };

    SignalScopeFourQImageAdapter();

    void setOptions(const Options &options);
    const Options &options() const { return m_options; }

    void setColorTheme(const SignalScopeColorTheme &theme);
    const SignalScopeColorTheme &colorTheme() const { return m_options.colorTheme; }

    /*
        Set the fixed horizontal window on all four QImage scopes.

        This is used by the bottom-frame time-range and zoom controls.
        Example:
            range = 400 ms, zoom = 2x -> visibleTime = 200 ms
    */
    void setFixedVisibleTimeMs(double visibleTimeMs);
    double fixedVisibleTimeMs() const {
        return m_options.rawImageOptions.fixedVisibleTimeMs;
    }

    /*
        Set vertical/Y zoom only. This does not change the X-axis time scale.
        Supported UI values are .5x, 1x, 2x, 4x, 8x, and 16x.
    */
    void setVerticalZoomFactor(double zoomFactor);
    double verticalZoomFactor() const { return m_options.verticalZoomFactor; }

    void attachWidgets(SignalScopeQImageWidget *rawWidget,
                       SignalScopeQImageWidget *smoothedWidget,
                       SignalScopeQImageWidget *eventEnhancedWidget,
                       SignalScopeQImageWidget *rectifiedEventEnhancedWidget);

    void attachRawWidget(SignalScopeQImageWidget *widget);
    void attachSmoothedWidget(SignalScopeQImageWidget *widget);
    void attachEventEnhancedWidget(SignalScopeQImageWidget *widget);
    void attachRectifiedEventEnhancedWidget(SignalScopeQImageWidget *widget);

    void detachWidgets();

    /*
        Initialize/reinitialize for a sample rate.

        This clears processor history, resets the adapter sample index, and
        clears all attached images.
    */
    bool reset(double sampleRateHz, QString *errorMessage = nullptr);

    /*
        Sample-rate setter requested for v11.7 integration.

        This preserves all non-sample-rate options and calls reset(sampleRateHz).
        Changing sample rate must reset filter history because time constants
        and moving-average lengths depend on sample rate.
    */
    bool setSampleRateHz(double sampleRateHz,
                         QString *errorMessage = nullptr);

    void resetDisplays();

    /*
        Set the expected A-to-A display window.

        This is normally called by SignalScopeTimegrapherFourQImageAdapter from
        tg_result_t.measured_period_s. It updates samplesPerColumn so one beat
        window fills each attached QImage width.
    */
    bool setTriggeredWindowSeconds(double windowSeconds);

    void setActiveDisplay(SignalDisplay display);
    SignalDisplay activeDisplay() const { return m_options.activeDisplay; }

    bool isReady() const { return m_ready; }
    double sampleRateHz() const { return m_sampleRateHz; }
    std::uint64_t nextSampleIndex() const { return m_nextSampleIndex; }

    /*
        Easiest v11.7 path: pass mInputBlock and slice directly.
    */
    bool processPcmBlockAutoIndex(const float *pcm,
                                  qsizetype sampleCount,
                                  QString *errorMessage = nullptr);

    /*
        Explicit absolute sample-index path if the caller already tracks it.
    */
    bool processPcmBlock(const float *pcm,
                         qsizetype sampleCount,
                         std::uint64_t firstSampleIndex,
                         QString *errorMessage = nullptr);

    bool processPcmBlock(const float *pcm,
                         qsizetype sampleCount,
                         std::uint64_t firstSampleIndex,
                         const DisplayEvent *events,
                         qsizetype eventCount,
                         QString *errorMessage = nullptr);

    /*
        Convenience alias for detector-released PCM windows.

        For TimeGrapher v11.7, pass:
            pcm              = result.processed_pcm_raw
            sampleCount      = result.processed_pcm_raw_len
            firstSampleIndex = result.processed_pcm_start_sample

        This keeps the display aligned to the detector release window instead
        of the immediate input block.
    */
    bool processReleasedRawPcmBlock(const float *pcm,
                                    qsizetype sampleCount,
                                    std::uint64_t firstSampleIndex,
                                    QString *errorMessage = nullptr);

    bool processReleasedRawPcmBlock(const float *pcm,
                                    qsizetype sampleCount,
                                    std::uint64_t firstSampleIndex,
                                    const DisplayEvent *events,
                                    qsizetype eventCount,
                                    QString *errorMessage = nullptr);

    /*
        Render one complete released packet across the full QImage width.
        This is the preferred TimeGrapher path because the whole screen stays
        filled and the raw scope uses the actual packet waveform.
    */
    bool processReleasedRawPcmPacket(const float *pcm,
                                     qsizetype sampleCount,
                                     std::uint64_t firstSampleIndex,
                                     const DisplayEvent *events,
                                     qsizetype eventCount,
                                     QString *errorMessage = nullptr);

    /*
        Visual-only vertical scale setters.

        Lower fullScale values make the waveform taller. These setters do not
        change processor math and do not reset filter history; they only update
        the QImage mapping.

        Suggested starting point for TimeGrapher processed_pcm_raw:
            0.05
    */
    void setAmplitudeFullScale(double fullScale);
    void setAmplitudeFullScale(double rawFullScale,
                               double smoothedFullScale,
                               double eventEnhancedFullScale,
                               double rectifiedEventEnhancedFullScale);

    bool setEventEnhancedAUs(float aUs, QString *errorMessage = nullptr);
    bool setEventEnhancedAlgorithm(EventEnhancedAlgorithm algorithm,
                                   QString *errorMessage = nullptr);
    static QVector<DisplayRoute> defaultFourImageRoutes(const SignalScopeColorTheme &theme);

private:
    void applyColorTheme();
    void applyWidgetConfiguration();
    void updateSamplesPerColumnForSampleRate(double sampleRateHz);
    bool updateSamplesPerColumnForTriggerWindow(double windowSeconds);
    void applyWidgetAmplitudeScales();
    void updateAutoAmplitudeFullScale(const SignalScopeSample *samples,
                                      qsizetype sampleCount);
    bool hasAnyAttachedWidget() const;

    Options m_options;

    StreamingSignalScopeProcessor m_processor;
    SignalScopeQImageWidget *m_rawWidget = nullptr;
    SignalScopeQImageWidget *m_smoothedWidget = nullptr;
    SignalScopeQImageWidget *m_eventEnhancedWidget = nullptr;
    SignalScopeQImageWidget *m_rectifiedEventEnhancedWidget = nullptr;

    std::vector<SignalScopeSample> m_output;

    double m_sampleRateHz = 0;
    std::uint64_t m_nextSampleIndex = 0;

    bool m_ready = false;
};

} // namespace signalscope

/* Convenience alias for non-namespaced use in MainWindow.h if desired. */
using SignalScopeFourQImageAdapter = signalscope::SignalScopeFourQImageAdapter;
