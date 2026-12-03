#include "SignalScopeFourQImageAdapter.h"
#include "SignalScopeAutoScale.h"

#include <QColor>

#include <algorithm>
#include <cmath>
namespace signalscope {

namespace {

static void configureCommonImageOptions(ImageDisplayOptions &opt) {
    opt.timebaseMode = TimebaseMode::ContinuousSampleClock;
    opt.samplesPerColumn = 48;          // 1 ms/column at 48 kHz. Recompute in app if desired.
    // Bootstrap at the autoscale floor. The first non-trivial packet can then
    // expand immediately to its peak-derived range instead of spending several
    // packets releasing from an arbitrary larger startup scale.
    opt.amplitudeFullScale = 0.005;
    opt.wrapAtRightEdge = true;
    opt.drawZeroLine = true;
    opt.clearColumnBeforeDraw = true;
    opt.bottomTimeScaleHeightPx = 46;
    opt.bottomTimeScaleBottomPaddingPx = 10;
    opt.panelBorderRadiusPx = 6;
    opt.drawPanelBorder = true;
    opt.showTopDegreeScale = false;
    opt.topDegreeScaleHeightPx = 0;
}

static void applyThemeToImageOptions(ImageDisplayOptions &opt,
                                     const SignalScopeColorTheme &theme) {
    opt.backgroundColor = theme.backgroundColor;
    opt.panelBorderColor = theme.panelBorderColor;
    opt.zeroLineColor = theme.zeroLineColor;
    opt.timeScaleColor = theme.timeScaleColor;
    opt.degreeScaleColor = theme.degreeScaleColor;
    opt.timeGridColor = theme.gridColor;
    opt.timeGridMajorColor = theme.gridMajorColor;
    opt.axisLineColor = theme.axisLineColor;
    opt.triggerLineColor = theme.triggerLineColor;
}

static void applyThemeToRoute(DisplayRoute &route,
                              const SignalScopeColorTheme &theme) {
    switch (route.display) {
    case SignalDisplay::RawSignalScope:
        route.penColor = theme.rawPenColor;
        route.fillColor = QColor(theme.rawPenColor.red(),
                                 theme.rawPenColor.green(),
                                 theme.rawPenColor.blue(),
                                 0);
        break;
    case SignalDisplay::SmoothedSignalScope:
        route.penColor = theme.smoothedPenColor;
        route.fillColor = theme.smoothedFillColor;
        break;
    case SignalDisplay::EventEnhancedSignalScope:
        route.penColor = theme.eventEnhancedPenColor;
        route.fillColor = theme.eventEnhancedFillColor;
        break;
    case SignalDisplay::RectifiedEventEnhancedSignalScope:
        route.penColor = theme.rectifiedPenColor;
        route.fillColor = theme.rectifiedFillColor;
        route.verticalScaleMode = VerticalScaleMode::UnipolarFullHeight;
        break;
    default:
        break;
    }
}

} // namespace

SignalScopeFourQImageAdapter::SignalScopeFourQImageAdapter() {
    m_options.processorConfig.eventEnhancedAlgorithm =
        EventEnhancedAlgorithm::ExactExponential;
    m_options.processorConfig.eventEnhancedAUs = 1700.0f;
    m_options.processorConfig.smoothingWindowUs = 250.0f;
    m_options.processorConfig.enableDcBlock = true;

    configureCommonImageOptions(m_options.rawImageOptions);
    configureCommonImageOptions(m_options.smoothedImageOptions);
    configureCommonImageOptions(m_options.eventEnhancedImageOptions);
    configureCommonImageOptions(m_options.rectifiedEventEnhancedImageOptions);

    applyColorTheme();

    /*
        Rectified Event Enhanced Signal Scope is one-sided. Do not draw a
        center zero line in this widget; zero is the bottom of the plot when
        the rectified route uses UnipolarFullHeight.
    */
    m_options.rectifiedEventEnhancedImageOptions.drawZeroLine = false;

    /*
        Raw can have a different visual scale if desired. Keep defaults equal
        for predictable first integration.
    */
}

void SignalScopeFourQImageAdapter::setOptions(const Options &options) {
    m_options = options;
    applyColorTheme();
    applyWidgetConfiguration();
}

void SignalScopeFourQImageAdapter::setFixedVisibleTimeMs(double visibleTimeMs) {
    const double clamped = std::max(1.0, visibleTimeMs);

    auto apply = [&](ImageDisplayOptions &opt) {
        opt.fixedTimeScaleEnabled = true;
        opt.fixedVisibleTimeMs = clamped;
    };

    apply(m_options.rawImageOptions);
    apply(m_options.smoothedImageOptions);
    apply(m_options.eventEnhancedImageOptions);
    apply(m_options.rectifiedEventEnhancedImageOptions);

    applyWidgetConfiguration();
}

void SignalScopeFourQImageAdapter::setActiveDisplay(SignalDisplay display) {
    if (m_options.activeDisplay == display) {
        return;
    }

    m_options.activeDisplay = display;
}

void SignalScopeFourQImageAdapter::setVerticalZoomFactor(double zoomFactor) {
    /*
        Vertical zoom affects only amplitude mapping. It deliberately does not
        touch fixedVisibleTimeMs, packet assembly, samplesPerColumn, or any
        X-axis state.
    */
    m_options.verticalZoomFactor =
        std::clamp(zoomFactor, 0.5, 16.0);

    applyWidgetAmplitudeScales();
}

void SignalScopeFourQImageAdapter::setColorTheme(
    const SignalScopeColorTheme &theme) {
    m_options.colorTheme = theme;
    applyColorTheme();
    applyWidgetConfiguration();
}

void SignalScopeFourQImageAdapter::attachWidgets(
    SignalScopeQImageWidget *rawWidget,
    SignalScopeQImageWidget *smoothedWidget,
    SignalScopeQImageWidget *eventEnhancedWidget,
    SignalScopeQImageWidget *rectifiedEventEnhancedWidget) {
    m_rawWidget = rawWidget;
    m_smoothedWidget = smoothedWidget;
    m_eventEnhancedWidget = eventEnhancedWidget;
    m_rectifiedEventEnhancedWidget = rectifiedEventEnhancedWidget;
    applyWidgetConfiguration();
}

void SignalScopeFourQImageAdapter::attachRawWidget(SignalScopeQImageWidget *widget) {
    m_rawWidget = widget;
    applyWidgetConfiguration();
}

void SignalScopeFourQImageAdapter::attachSmoothedWidget(SignalScopeQImageWidget *widget) {
    m_smoothedWidget = widget;
    applyWidgetConfiguration();
}

void SignalScopeFourQImageAdapter::attachEventEnhancedWidget(SignalScopeQImageWidget *widget) {
    m_eventEnhancedWidget = widget;
    applyWidgetConfiguration();
}

void SignalScopeFourQImageAdapter::attachRectifiedEventEnhancedWidget(SignalScopeQImageWidget *widget) {
    m_rectifiedEventEnhancedWidget = widget;
    applyWidgetConfiguration();
}

void SignalScopeFourQImageAdapter::detachWidgets() {
    m_rawWidget = nullptr;
    m_smoothedWidget = nullptr;
    m_eventEnhancedWidget = nullptr;
    m_rectifiedEventEnhancedWidget = nullptr;
}

bool SignalScopeFourQImageAdapter::hasAnyAttachedWidget() const {
    return m_rawWidget ||
           m_smoothedWidget ||
           m_eventEnhancedWidget ||
           m_rectifiedEventEnhancedWidget;
}

void SignalScopeFourQImageAdapter::applyColorTheme() {
    applyThemeToImageOptions(m_options.rawImageOptions, m_options.colorTheme);
    applyThemeToImageOptions(m_options.smoothedImageOptions, m_options.colorTheme);
    applyThemeToImageOptions(m_options.eventEnhancedImageOptions,
                             m_options.colorTheme);
    applyThemeToImageOptions(m_options.rectifiedEventEnhancedImageOptions,
                             m_options.colorTheme);

    /* Rectified is one-sided; keep this non-color visual default. */
    m_options.rectifiedEventEnhancedImageOptions.drawZeroLine = false;

    for (DisplayRoute &route : m_options.routes) {
        applyThemeToRoute(route, m_options.colorTheme);
    }
}

void SignalScopeFourQImageAdapter::applyWidgetConfiguration() {
    QVector<DisplayRoute> routes = m_options.routes;
    if (routes.isEmpty()) {
        routes = defaultFourImageRoutes(m_options.colorTheme);
    }

    auto routesForDisplay = [&](SignalDisplay display) {
        QVector<DisplayRoute> out;
        for (const DisplayRoute &route : routes) {
            if (route.enabled && route.display == display) {
                out.push_back(route);
            }
        }
        return out;
    };

    if (m_rawWidget) {
        m_rawWidget->setOptions(m_options.rawImageOptions);
        m_rawWidget->setRoutes(routesForDisplay(SignalDisplay::RawSignalScope));
    }

    if (m_smoothedWidget) {
        m_smoothedWidget->setOptions(m_options.smoothedImageOptions);
        m_smoothedWidget->setRoutes(routesForDisplay(SignalDisplay::SmoothedSignalScope));
    }

    if (m_eventEnhancedWidget) {
        m_eventEnhancedWidget->setOptions(m_options.eventEnhancedImageOptions);
        m_eventEnhancedWidget->setRoutes(routesForDisplay(SignalDisplay::EventEnhancedSignalScope));
    }

    if (m_rectifiedEventEnhancedWidget) {
        m_rectifiedEventEnhancedWidget->setOptions(m_options.rectifiedEventEnhancedImageOptions);
        m_rectifiedEventEnhancedWidget->setRoutes(routesForDisplay(SignalDisplay::RectifiedEventEnhancedSignalScope));
    }

    applyWidgetAmplitudeScales();
}



bool SignalScopeFourQImageAdapter::updateSamplesPerColumnForTriggerWindow(
    double windowSeconds) {
    if (!m_options.autoSamplesPerColumnFromTriggerWindow ||
        windowSeconds <= 0.0 ||
        m_sampleRateHz <= 0.0) {
        return false;
    }

    auto computeForWidget = [&](SignalScopeQImageWidget *widget,
                                const ImageDisplayOptions &currentOptions) {
        int widthPixels = widget ? widget->width() : 0;
        if (widthPixels <= 0) {
            widthPixels = 320;
        }

        const double periodSamples =
            double(m_sampleRateHz) * windowSeconds *
            std::max(1.0, m_options.triggerWindowBeatCount) *
            std::max(1.0, m_options.triggerWindowHeadroom);

        const int samplesPerColumn =
            std::max(1, int(std::lround(periodSamples / double(widthPixels))));

        return samplesPerColumn > 0 ? samplesPerColumn
                                    : std::max(1, currentOptions.samplesPerColumn);
    };

    bool changed = false;

    auto updateOne = [&](ImageDisplayOptions &options,
                         SignalScopeQImageWidget *widget) {
        const int newSamplesPerColumn = computeForWidget(widget, options);
        if (options.samplesPerColumn != newSamplesPerColumn) {
            options.samplesPerColumn = newSamplesPerColumn;
            changed = true;
        }
    };

    updateOne(m_options.rawImageOptions, m_rawWidget);
    updateOne(m_options.smoothedImageOptions, m_smoothedWidget);
    updateOne(m_options.eventEnhancedImageOptions, m_eventEnhancedWidget);
    updateOne(m_options.rectifiedEventEnhancedImageOptions,
              m_rectifiedEventEnhancedWidget);

    return changed;
}

void SignalScopeFourQImageAdapter::updateSamplesPerColumnForSampleRate(
    double sampleRateHz) {
    if (!m_options.autoSamplesPerColumnFromSampleRate) {
        return;
    }

    const double msPerColumn = std::max(0.001, m_options.millisecondsPerColumn);
    const int samplesPerColumn =
        std::max(1, int(std::lround(double(sampleRateHz) * msPerColumn / 1000.0)));

    m_options.rawImageOptions.samplesPerColumn = samplesPerColumn;
    m_options.smoothedImageOptions.samplesPerColumn = samplesPerColumn;
    m_options.eventEnhancedImageOptions.samplesPerColumn = samplesPerColumn;
    m_options.rectifiedEventEnhancedImageOptions.samplesPerColumn = samplesPerColumn;
}

void SignalScopeFourQImageAdapter::applyWidgetAmplitudeScales() {
    const double zoom =
        std::clamp(m_options.verticalZoomFactor, 0.5, 16.0);

    auto applyOne = [&](SignalScopeQImageWidget *widget,
                        const ImageDisplayOptions &options) {
        if (!widget) {
            return;
        }

        /*
            Higher zoom = taller signal. The widget maps amplitude using
            amplitudeFullScale, so divide the base full-scale by zoom.
        */
        const double displayFullScale =
            std::max(1.0e-12, options.amplitudeFullScale / zoom);

        widget->setAmplitudeFullScale(displayFullScale);
    };

    applyOne(m_rawWidget, m_options.rawImageOptions);
    applyOne(m_smoothedWidget, m_options.smoothedImageOptions);
    applyOne(m_eventEnhancedWidget, m_options.eventEnhancedImageOptions);
    applyOne(m_rectifiedEventEnhancedWidget,
             m_options.rectifiedEventEnhancedImageOptions);
}

void SignalScopeFourQImageAdapter::updateAutoAmplitudeFullScale(
    const SignalScopeSample *samples,
    qsizetype sampleCount) {
    if (!m_options.autoAmplitudeFullScale || !samples || sampleCount <= 0) {
        return;
    }

    auto maxAbsForDisplay = [&](SignalDisplay display) {
        const int idx = static_cast<int>(display);
        double peak = 0.0;
        for (qsizetype i = 0; i < sampleCount; ++i) {
            const TracePair &tp = samples[i].display[idx];
            peak = std::max(peak, std::fabs(double(tp.lower)));
            peak = std::max(peak, std::fabs(double(tp.upper)));
        }
        return peak;
    };

    auto updateOne = [&](double observedPeak,
                         double &currentFullScale,
                         SignalScopeQImageWidget *widget) {
        currentFullScale = nextAutoAmplitudeFullScale(
            observedPeak,
            currentFullScale,
            m_options.autoAmplitudeHeadroom,
            m_options.autoAmplitudeMinFullScale,
            m_options.autoAmplitudeRelease,
            m_options.autoAmplitudeHysteresis);

        Q_UNUSED(widget);
    };

    updateOne(maxAbsForDisplay(SignalDisplay::RawSignalScope),
              m_options.rawImageOptions.amplitudeFullScale,
              m_rawWidget);
    updateOne(maxAbsForDisplay(SignalDisplay::SmoothedSignalScope),
              m_options.smoothedImageOptions.amplitudeFullScale,
              m_smoothedWidget);
    updateOne(maxAbsForDisplay(SignalDisplay::EventEnhancedSignalScope),
              m_options.eventEnhancedImageOptions.amplitudeFullScale,
              m_eventEnhancedWidget);
    updateOne(maxAbsForDisplay(SignalDisplay::RectifiedEventEnhancedSignalScope),
              m_options.rectifiedEventEnhancedImageOptions.amplitudeFullScale,
              m_rectifiedEventEnhancedWidget);

    applyWidgetAmplitudeScales();
}

bool SignalScopeFourQImageAdapter::reset(double sampleRateHz,
                                         QString *errorMessage) {
    if (!isSupportedSampleRate(sampleRateHz)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Unsupported sample rate for Signal Scope: %1")
                                .arg(sampleRateHz);
        }
        m_ready = false;
        return false;
    }

    updateSamplesPerColumnForSampleRate(sampleRateHz);

    SignalScopeConfig cfg = m_options.processorConfig;
    cfg.sampleRateHz = sampleRateHz;

    if (!m_processor.initialize(cfg)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope processor initialization failed.");
        }
        m_ready = false;
        return false;
    }

    m_sampleRateHz = sampleRateHz;
    m_nextSampleIndex = 0;

    m_output.clear();
    if (m_options.reserveSamples > 0) {
        m_output.reserve(static_cast<std::size_t>(m_options.reserveSamples));
    }

    applyWidgetConfiguration();
    resetDisplays();

    m_ready = true;
    return true;
}

bool SignalScopeFourQImageAdapter::setSampleRateHz(double sampleRateHz,
                                                   QString *errorMessage) {
    return reset(sampleRateHz, errorMessage);
}


bool SignalScopeFourQImageAdapter::setTriggeredWindowSeconds(double windowSeconds) {
    if (m_rawWidget) {
        m_rawWidget->setBeatPeriodSeconds(windowSeconds);
    }
    if (m_smoothedWidget) {
        m_smoothedWidget->setBeatPeriodSeconds(windowSeconds);
    }
    if (m_eventEnhancedWidget) {
        m_eventEnhancedWidget->setBeatPeriodSeconds(windowSeconds);
    }
    if (m_rectifiedEventEnhancedWidget) {
        m_rectifiedEventEnhancedWidget->setBeatPeriodSeconds(windowSeconds);
    }

    const bool changed = updateSamplesPerColumnForTriggerWindow(windowSeconds);

    if (changed) {
        /*
            samplesPerColumn changed, so the safest behavior is to clear the
            partial pending columns and redraw from the next released block.
        */
        applyWidgetConfiguration();
        resetDisplays();
    }

    return changed;
}

void SignalScopeFourQImageAdapter::resetDisplays() {
    if (m_rawWidget) {
        m_rawWidget->clearImage();
    }
    if (m_smoothedWidget) {
        m_smoothedWidget->clearImage();
    }
    if (m_eventEnhancedWidget) {
        m_eventEnhancedWidget->clearImage();
    }
    if (m_rectifiedEventEnhancedWidget) {
        m_rectifiedEventEnhancedWidget->clearImage();
    }
}

bool SignalScopeFourQImageAdapter::processPcmBlockAutoIndex(const float *pcm,
                                                            qsizetype sampleCount,
                                                            QString *errorMessage) {
    const std::uint64_t first = m_nextSampleIndex;

    if (!processPcmBlock(pcm, sampleCount, first, nullptr, 0, errorMessage)) {
        return false;
    }

    m_nextSampleIndex += static_cast<std::uint64_t>(sampleCount);
    return true;
}

bool SignalScopeFourQImageAdapter::processPcmBlock(const float *pcm,
                                                   qsizetype sampleCount,
                                                   std::uint64_t firstSampleIndex,
                                                   QString *errorMessage) {
    return processPcmBlock(pcm,
                           sampleCount,
                           firstSampleIndex,
                           nullptr,
                           0,
                           errorMessage);
}

bool SignalScopeFourQImageAdapter::processPcmBlock(const float *pcm,
                                                   qsizetype sampleCount,
                                                   std::uint64_t firstSampleIndex,
                                                   const DisplayEvent *events,
                                                   qsizetype eventCount,
                                                   QString *errorMessage) {
    if (!m_ready) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope adapter is not ready. Call reset(sampleRateHz) first.");
        }
        return false;
    }

    if (!hasAnyAttachedWidget()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope adapter has no attached QImage widgets.");
        }
        return false;
    }

    if (!pcm || sampleCount <= 0) {
        return true;
    }

    m_output.resize(static_cast<std::size_t>(sampleCount));

    if (!m_processor.processBlock(pcm,
                                  static_cast<std::size_t>(sampleCount),
                                  m_output.data())) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope processor failed to process PCM block.");
        }
        return false;
    }

    updateAutoAmplitudeFullScale(m_output.data(), sampleCount);

    FilteredBlockView block;
    block.firstSampleIndex = firstSampleIndex;
    block.sampleRateHz = m_sampleRateHz;
    block.samples = m_output.data();
    block.sampleCount = sampleCount;
    block.events = events;
    block.eventCount = eventCount;

    auto appendOne = [&](SignalDisplay display,
                         SignalScopeQImageWidget *widget) {
        if (!widget) {
            return;
        }

        if (m_options.renderOnlyActiveDisplay &&
            display != m_options.activeDisplay) {
            return;
        }

        widget->appendBlock(block);
    };

    appendOne(SignalDisplay::RawSignalScope, m_rawWidget);
    appendOne(SignalDisplay::SmoothedSignalScope, m_smoothedWidget);
    appendOne(SignalDisplay::EventEnhancedSignalScope, m_eventEnhancedWidget);
    appendOne(SignalDisplay::RectifiedEventEnhancedSignalScope,
              m_rectifiedEventEnhancedWidget);

    return true;
}

bool SignalScopeFourQImageAdapter::processReleasedRawPcmBlock(
    const float *pcm,
    qsizetype sampleCount,
    std::uint64_t firstSampleIndex,
    QString *errorMessage) {
    return processPcmBlock(pcm, sampleCount, firstSampleIndex, nullptr, 0, errorMessage);
}

bool SignalScopeFourQImageAdapter::processReleasedRawPcmBlock(
    const float *pcm,
    qsizetype sampleCount,
    std::uint64_t firstSampleIndex,
    const DisplayEvent *events,
    qsizetype eventCount,
    QString *errorMessage) {
    return processPcmBlock(pcm,
                           sampleCount,
                           firstSampleIndex,
                           events,
                           eventCount,
                           errorMessage);
}


bool SignalScopeFourQImageAdapter::processReleasedRawPcmPacket(
    const float *pcm,
    qsizetype sampleCount,
    std::uint64_t firstSampleIndex,
    const DisplayEvent *events,
    qsizetype eventCount,
    QString *errorMessage) {
    if (!m_ready) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope adapter is not ready. Call reset(sampleRateHz) first.");
        }
        return false;
    }

    if (!hasAnyAttachedWidget()) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope adapter has no attached QImage widgets.");
        }
        return false;
    }

    if (!pcm || sampleCount <= 0) {
        return true;
    }

    m_output.resize(static_cast<std::size_t>(sampleCount));

    if (!m_processor.processBlock(pcm,
                                  static_cast<std::size_t>(sampleCount),
                                  m_output.data())) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope processor failed to process PCM block.");
        }
        return false;
    }

    updateAutoAmplitudeFullScale(m_output.data(), sampleCount);

    FilteredBlockView block;
    block.firstSampleIndex = firstSampleIndex;
    block.sampleRateHz = m_sampleRateHz;
    block.samples = m_output.data();
    block.sampleCount = sampleCount;
    block.events = events;
    block.eventCount = eventCount;

    auto renderOne = [&](SignalDisplay display,
                         SignalScopeQImageWidget *widget) {
        if (!widget) {
            return;
        }

        if (m_options.renderOnlyActiveDisplay &&
            display != m_options.activeDisplay) {
            return;
        }

        widget->renderPacket(block);
    };

    renderOne(SignalDisplay::RawSignalScope, m_rawWidget);
    renderOne(SignalDisplay::SmoothedSignalScope, m_smoothedWidget);
    renderOne(SignalDisplay::EventEnhancedSignalScope, m_eventEnhancedWidget);
    renderOne(SignalDisplay::RectifiedEventEnhancedSignalScope,
              m_rectifiedEventEnhancedWidget);

    return true;
}

void SignalScopeFourQImageAdapter::setAmplitudeFullScale(double fullScale) {
    setAmplitudeFullScale(fullScale, fullScale, fullScale, fullScale);
}

void SignalScopeFourQImageAdapter::setAmplitudeFullScale(
    double rawFullScale,
    double smoothedFullScale,
    double eventEnhancedFullScale,
    double rectifiedEventEnhancedFullScale) {
    m_options.rawImageOptions.amplitudeFullScale = rawFullScale;
    m_options.smoothedImageOptions.amplitudeFullScale = smoothedFullScale;
    m_options.eventEnhancedImageOptions.amplitudeFullScale = eventEnhancedFullScale;
    m_options.rectifiedEventEnhancedImageOptions.amplitudeFullScale =
        rectifiedEventEnhancedFullScale;

    /*
        Reapply widget options so the new visual full-scale takes effect. This
        clears the image columns, but it does not reset the processor/filter
        history. The next appended block starts drawing at the new scale.
    */
    applyWidgetConfiguration();
    resetDisplays();
}

bool SignalScopeFourQImageAdapter::setEventEnhancedAUs(float aUs,
                                                       QString *errorMessage) {
    if (!m_ready) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope adapter is not ready.");
        }
        return false;
    }

    if (!m_processor.setEventEnhancedAUs(aUs)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to set Event Enhanced A value.");
        }
        return false;
    }

    m_options.processorConfig.eventEnhancedAUs = m_processor.config().eventEnhancedAUs;
    return true;
}

bool SignalScopeFourQImageAdapter::setEventEnhancedAlgorithm(
    EventEnhancedAlgorithm algorithm,
    QString *errorMessage) {
    if (!m_ready) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Signal Scope adapter is not ready.");
        }
        return false;
    }

    if (!m_processor.setEventEnhancedAlgorithm(algorithm)) {
        if (errorMessage) {
            *errorMessage = QStringLiteral("Failed to set Event Enhanced algorithm.");
        }
        return false;
    }

    m_options.processorConfig.eventEnhancedAlgorithm =
        m_processor.config().eventEnhancedAlgorithm;
    return true;
}

QVector<DisplayRoute> SignalScopeFourQImageAdapter::defaultFourImageRoutes(
    const SignalScopeColorTheme &theme) {
    QVector<DisplayRoute> routes;

    auto addRoute = [&](SignalDisplay display,
                        const QString &routeId,
                        DrawMode drawMode,
                        int zOrder) {
        DisplayRoute r;
        r.enabled = true;
        r.display = display;
        r.routeId = routeId;
        r.drawMode = drawMode;
        if (display == SignalDisplay::RectifiedEventEnhancedSignalScope) {
            r.verticalScaleMode = VerticalScaleMode::UnipolarFullHeight;
        }
        r.zOrder = zOrder;
        applyThemeToRoute(r, theme);
        routes.push_back(r);
    };

    addRoute(SignalDisplay::RawSignalScope,
             QStringLiteral("raw_signal_scope"),
             DrawMode::RawWaveform,
             0);

    addRoute(SignalDisplay::SmoothedSignalScope,
             QStringLiteral("smoothed_signal_scope"),
             DrawMode::FilledLowerUpper,
             0);

    addRoute(SignalDisplay::EventEnhancedSignalScope,
             QStringLiteral("event_enhanced_signal_scope"),
             DrawMode::FilledLowerUpper,
             0);

    addRoute(SignalDisplay::RectifiedEventEnhancedSignalScope,
             QStringLiteral("rectified_event_enhanced_signal_scope"),
             DrawMode::FilledLowerUpper,
             0);

    return routes;
}

} // namespace signalscope
