#pragma once

/**
 * @file AdvancedEventScopeQImageWidget.h
 * @brief QWidget wrapper around the Advanced Event Scope QImage renderer.
 *
 * The widget owns a cached QImage and handles the mouse interactions required by
 * the scope display:
 *   - move over graph: cursor/tooltip
 *   - move over strip: hover highlight
 *   - click strip: select beat/snapshot
 *   - click time buttons: Scope 1 time range, Scope 2 fixed 20 ms
 *   - click zoom buttons: vertical display zoom only
 *   - click Sigma: toggle Scope 2 averaging
 *
 * The base QImageWidget can still render either mode, but the TimeGrapher
 * integration should use the two fixed display widgets below:
 *   - Scope1QImageWidget for the Scope 1 display
 *   - Scope2QImageWidget for the Scope 2 display
 */

#include "AdvancedEventScopeRenderer.h"
#include <QImage>
#include <QWidget>

class QPushButton;

namespace AdvancedEventScope {

class QImageWidget : public QWidget {
    Q_OBJECT
public:
    explicit QImageWidget(QWidget* parent = nullptr);

    void reset();
    void setDisplayData(const DisplayData& data);
    const DisplayData& displayData() const { return m_data; }

    /**
     * @brief Set the full renderer configuration/palette.
     *
     * Every color used by the QImage renderer is supplied by this config.
     * This is the preferred V1.9 API.
     */
    void setRenderConfig(const RenderConfig& config);
    const RenderConfig& renderConfig() const { return m_renderConfig; }

    /**
     * @brief Backward-compatible V1.8 API.
     *
     * RenderOptions is an alias for RenderConfig, so existing code still works.
     */
    void setRenderOptions(const RenderOptions& options);
    const RenderOptions& renderOptions() const { return m_renderConfig; }

    void setMode(Mode mode);
    Mode mode() const { return m_data.mode; }

    void setTimeRange(TimeRange range);
    TimeRange timeRange() const { return m_data.scope1TimeRange; }

    void setAveragingEnabled(bool enabled);
    bool averagingEnabled() const { return m_data.scope2AveragingEnabled; }

    void setVerticalZoom(double zoom);
    double verticalZoom() const { return m_verticalZoom; }

    const QImage& image() const { return m_image; }

signals:
    void modeChanged(AdvancedEventScope::Mode mode);
    void timeRangeChanged(AdvancedEventScope::TimeRange range);
    void averagingChanged(bool enabled);
    void verticalZoomChanged(double zoom);
    void selectedStripChanged(int index);

protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void leaveEvent(QEvent*) override;

private:
    void ensureImage();
    void rebuildImage();
    void updateHover(const QPoint& pos);
    HitTest hitTest(const QPoint& pos) const;
    void selectStrip(int index);
    void selectPreviousStrip();
    void selectNextStrip();
    void applyZoomStep(int direction);
    void positionExportButton();
    void exportImage();

    DisplayData m_data;
    RenderConfig m_renderConfig;
    InteractionState m_interaction;
    Renderer m_renderer;
    QImage m_image;
    double m_verticalZoom = 1.0;
    QPushButton* m_exportButton = nullptr;
};


/**
 * @brief Dedicated Scope 1 display widget.
 *
 * This is a separate display, not a mode button inside one display.  It always
 * renders Mode::Scope1 and preserves Scope 1 mouse behavior: selectable strips,
 * 20/200/400 ms time range, zoom, hover cursor, and selected-beat amplitude.
 */
class Scope1QImageWidget : public QImageWidget {
    Q_OBJECT
public:
    explicit Scope1QImageWidget(QWidget* parent = nullptr);

    void reset();
    void setDisplayData(const DisplayData& data);

private:
    // Scope 1 is fixed for this widget.  Use Scope2QImageWidget for Scope 2.
    using QImageWidget::setMode;
};

/**
 * @brief Dedicated Scope 2 display widget.
 *
 * This is a separate display, not a mode button inside one display.  It always
 * renders Mode::Scope2 and preserves Scope 2 mouse behavior: two horizontal
 * axes, fixed 20 ms time range, averaging toggle, zoom, hover cursor, and
 * averaged amplitude.
 */
class Scope2QImageWidget : public QImageWidget {
    Q_OBJECT
public:
    explicit Scope2QImageWidget(QWidget* parent = nullptr);

    void reset();
    void setDisplayData(const DisplayData& data);

private:
    // Scope 2 is fixed for this widget.  Use Scope1QImageWidget for Scope 1.
    using QImageWidget::setMode;
    using QImageWidget::setTimeRange; // Scope 2 is fixed at 20 ms by design.
};

} // namespace AdvancedEventScope
