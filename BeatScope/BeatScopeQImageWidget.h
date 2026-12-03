#pragma once

/**
 * @file BeatScopeQImageWidget.h
 * @brief QWidget that renders BeatScopeDisplayData into a cached QImage.
 *
 * Drawing semantics:
 *   - Horizontal units are milliseconds relative to the selected reference.
 *   - Vertical units are normalized rectified/envelope display magnitude.
 *   - The default vertical scale is shared across all three panels.
 *   - Blue vertical markers are A events.
 *   - Red vertical markers are C events. Red is not used for the time grid.
 *   - Optional top degree labels are amplitude lookup markers, not waveform
 *     peak labels.
 *
 * Threading:
 *   - This is a QWidget. Call public methods only on the GUI thread.
 */

#include "BeatScopeTypes.h"
#include <QImage>
#include <QWidget>

class BeatScopeQImageWidget : public QWidget {
public:
    explicit BeatScopeQImageWidget(QWidget* parent = nullptr);

    /**
     * @brief Clear the cached data and image.
     *
     * Preconditions:
     *   - Must be called from the GUI thread.
     *
     * Postconditions:
     *   - Display data is reset to default empty state.
     *   - Cached QImage is cleared and repaint is requested.
     */
    void reset();

    /**
     * @brief Replace the display payload and redraw the cached image.
     *
     * Preconditions:
     *   - data was produced by BeatScopeBuilder::build().
     *   - Must be called from the GUI thread.
     *
     * Postconditions:
     *   - The widget owns an internal copy of data.
     *   - image() returns the updated cached image after rebuild.
     */
    void setDisplayData(const BeatScopeDisplayData& data);

    /**
     * @brief Set a footer/status message drawn below the panels.
     */
    void setStatusMessage(const QString& text);

    /**
     * @brief Replace rendering-only options and redraw.
     *
     * Preconditions:
     *   - Must be called from the GUI thread.
     *
     * Postconditions:
     *   - The display payload is unchanged.
     *   - The cached QImage is rebuilt with the new colors/scale behavior.
     */
    void setRenderOptions(const BeatScopeRenderOptions& options);

    /**
     * @brief Return current rendering-only options.
     */
    const BeatScopeRenderOptions& renderOptions() const { return m_renderOptions; }

    /**
     * @brief Return the cached rendered image.
     *
     * The returned reference remains valid until the next non-const widget call
     * that can rebuild or resize the image.
     */
    const QImage& image() const { return m_image; }

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;

private:
    void rebuildImage();
    void ensureImage();
    void drawPanel(QPainter& p, const QRect& r, const BeatScopePanelData& panel, bool degree, const QString& title);
    void drawPeriodPanel(QPainter& p, const QRect& r, const BeatScopePeriodData& panel, const QString& title);
    void drawGrid(QPainter& p, const QRect& r, int zeroIndex, int totalSamples, bool degree, int degreeAnchorIndex = -1);
    void drawWaveform(QPainter& p, const QRect& r, const QVector<float>& s, QColor fill, float displayPeak); ///< Draws deterministic per-pixel vertical envelope spans; avoids polygon self-intersection artifacts.
    int sampleToX(const QRect& r, int sampleIndex, int sampleCount) const;
    int msToX(const QRect& r, double ms, int zeroIndex, int sampleCount) const;
    double xToMs(int x, const QRect& r, int zeroIndex, double sr, int sampleCount) const;
    int valueToHalfHeight(const QRect& r, float value, float maxValue) const;
    float peakForPanel(const QVector<float>& samples) const;
    float computeSharedPeak() const;
    float displayPeakForPanel(const QVector<float>& samples) const;

    BeatScopeDisplayData m_data;
    BeatScopeRenderOptions m_renderOptions;
    float m_sharedDisplayPeak = 1.0f;
    QImage m_image;
    QString m_statusText;
};
