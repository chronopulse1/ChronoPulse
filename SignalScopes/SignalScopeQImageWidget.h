#pragma once

/*
    SignalScopeQImageWidget.h

    QImage-backed live signal-scope widget.

    Strengths:
        - fastest and most deterministic for live acoustic strips
        - exact control over pixels/columns
        - easy wrapping behavior
        - multiple signal displays can be combined in one image
*/

#include "SignalScopeDisplayTypes.h"

#include <QHash>
#include <QImage>
#include <QVector>
#include <QWidget>

#include <vector>

namespace signalscope {

class SignalScopeQImageWidget : public QWidget {
public:
    explicit SignalScopeQImageWidget(QWidget *parent = nullptr);

    void setOptions(const ImageDisplayOptions &options);
    const ImageDisplayOptions &options() const { return m_options; }

    /*
        Update only the visual vertical full-scale without clearing the
        image or resetting trigger state. Lower values make the trace
        taller. This is used by automatic amplitude scaling.
    */
    void setAmplitudeFullScale(double amplitudeFullScale);
    double amplitudeFullScale() const { return m_options.amplitudeFullScale; }

    /* Update beat period used by the top degree scale. */
    void setBeatPeriodSeconds(double beatPeriodSeconds);
    double beatPeriodSeconds() const { return m_beatPeriodSeconds; }

    void setRoutes(QVector<DisplayRoute> routes);
    void clearImage();

    void appendBlock(const FilteredBlockView &block);

    /*
        Render one complete assembled packet so the full image width is used.
        This is the preferred path for TimeGrapher packet visualization.
    */
    void renderPacket(const FilteredBlockView &block);

    const QImage &image() const { return m_image; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void ensureImage();
    int plotTopY() const;
    int plotHeight() const;
    int plotBottomY() const;
    double msPerColumn() const;
    double packetMsPerColumn() const;
    double visibleTimeMs() const;
    qsizetype fixedVisibleSampleCount() const;
    bool sampleRangeForPacketColumn(int x,
                                    qsizetype sampleCount,
                                    qsizetype *s0,
                                    qsizetype *s1) const;
    bool samplePositionForPacketX(int x,
                                  qsizetype sampleCount,
                                  double *sourceIndex) const;
    int degreeZeroX() const;
    int timeZeroX() const;
    int packetXForSampleIndex(std::uint64_t sampleIndex) const;
    double pickNiceTickStepMs(double visibleMs) const;
    double pickNiceTickStepDeg(double visibleDeg) const;
    void drawHorizontalGridOverlay(QPainter &painter);
    void drawTimeScaleOverlay(QPainter &painter);
    void drawDegreeScaleOverlay(QPainter &painter);
    void drawPanelBorderOverlay(QPainter &painter);
    void updateACEstimate(const DisplayEvent *events, qsizetype eventCount);

    void drawOneColumn(QPainter &painter,
                       std::uint64_t columnFirstSampleIndex,
                       const SignalScopeSample *samples,
                       qsizetype sampleCount,
                       const DisplayEvent *events,
                       qsizetype eventCount);

    void drawRouteColumn(QPainter &painter,
                         int x,
                         const DisplayRoute &route,
                         const SignalScopeSample *samples,
                         qsizetype sampleCount);

    void renderPacketRoute(QPainter &painter,
                           const DisplayRoute &route,
                           const SignalScopeSample *samples,
                           qsizetype sampleCount);

    void renderRawPacketWaveform(QPainter &painter,
                                 const DisplayRoute &route,
                                 const SignalScopeSample *samples,
                                 qsizetype sampleCount);

    int valueToY(double value, const DisplayRoute &route) const;
    int xFromSampleIndex(std::uint64_t sampleIndex) const;
    double sampleValueAtNormalizedPosition(const SignalScopeSample *samples,
                                           qsizetype sampleCount,
                                           int displayIndex,
                                           double position) const;
    QString routeKey(const DisplayRoute &route) const;

    bool hasTriggerInRange(std::uint64_t s0,
                           std::uint64_t s1,
                           const DisplayEvent *events,
                           qsizetype eventCount) const;

    void handleTrigger(QPainter &painter);
    void advanceTriggeredX();

    ImageDisplayOptions m_options;
    QVector<DisplayRoute> m_routes;

    QVector<SignalScopeSample> m_pending;
    std::uint64_t m_pendingFirstSampleIndex = 0;
    bool m_havePending = false;

    QImage m_image;
    int m_triggeredX = 0;
    int m_triggerAnchorX = 0;
    std::uint64_t m_lastTriggerSampleIndex = 0;
    bool m_haveLastTriggerSampleIndex = false;
    std::uint64_t m_lastAtoCSamples = 0;
    bool m_haveAtoCSamples = false;
    std::uint64_t m_pendingAEventSampleIndex = 0;
    bool m_havePendingAEventSampleIndex = false;
    double m_sampleRateHz = 48000;
    double m_beatPeriodSeconds = 0.0;
    bool m_havePacketScaleOverride = false;
    double m_packetMsPerColumnOverride = 0.0;

    std::uint64_t m_packetFirstSampleIndex = 0;
    qsizetype m_packetSampleCount = 0;
    bool m_havePacketGeometry = false;
    std::vector<std::uint64_t> m_packetAEvents;

    QHash<QString, int> m_previousUpperY;
    QHash<QString, int> m_previousLowerY;
};

} // namespace signalscope

/* Convenience alias for Qt Designer promoted widgets. */
using SignalScopeQImageWidget = signalscope::SignalScopeQImageWidget;
