#include "AdvancedEventScopeQImageWidget.h"

#include <QFileDialog>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QPushButton>
#include <QResizeEvent>
#include <algorithm>
#include <cmath>

namespace AdvancedEventScope {
namespace {

static bool scope2SlotAvailable(const DisplayData& data, int index)
{
    if (index < 0 || index >= 8) {
        return false;
    }

    if (data.scope2AveragingEnabled) {
        return index < static_cast<int>(data.scope2AveragePresets.size()) &&
               data.scope2AveragePresets[index].enabled;
    }

    return index < static_cast<int>(data.scope2RawSequences.size()) &&
           data.scope2RawSequences[index].isComplete();
}

static int lastScope2AvailableSlot(const DisplayData& data)
{
    for (int i = 7; i >= 0; --i) {
        if (scope2SlotAvailable(data, i)) {
            return i;
        }
    }
    return -1;
}

} // namespace

QImageWidget::QImageWidget(QWidget* parent)
    : QWidget(parent)
{
    setMinimumSize(820, 520);
    setMouseTracking(true);
    setAutoFillBackground(false);

    // Keep the export action as a real Qt button so it follows the same global
    // theme and interaction behavior as the Dial Trace and Total Trace buttons.
    m_exportButton = new QPushButton(QStringLiteral("Export Image"), this);
    m_exportButton->setObjectName(QStringLiteral("AdvancedEventScopeExportImageButton"));
    m_exportButton->setToolTip(QStringLiteral("Export the Advanced Event Scope display as a PNG image."));
    connect(m_exportButton, &QPushButton::clicked, this, &QImageWidget::exportImage);
    positionExportButton();
}


void QImageWidget::reset()
{
    m_data = DisplayData{};
    m_interaction = InteractionState{};
    m_verticalZoom = 1.0;
    rebuildImage();
    update();
}

void QImageWidget::setDisplayData(const DisplayData& data)
{
    const Mode keepMode = m_data.mode;
    const TimeRange keepRange = m_data.scope1TimeRange;
    const bool keepAvg = m_data.scope2AveragingEnabled;
    const int keepSelected = m_data.selectedStripIndex;

    m_data = data;

    // Preserve the user's UI selections across incoming detector updates.  The
    // two dedicated widgets each keep their own mode/selection state, so Scope 2
    // changes cannot alter Scope 1 behavior.
    m_data.mode = keepMode;
    m_data.scope1TimeRange = keepRange;
    m_data.scope2AveragingEnabled = keepAvg;

    if (m_data.mode == Mode::Scope1) {
        const int packetCount = static_cast<int>(m_data.lastEightPackets.size());
        if (packetCount > 0) {
            // Preserve the original Scope 1 selection behavior exactly.
            m_data.selectedStripIndex = std::clamp(keepSelected, 0, packetCount - 1);
        } else {
            m_data.selectedStripIndex = -1;
        }
    } else if (m_data.scope2AveragingEnabled) {
        m_data.selectedStripIndex = scope2SlotAvailable(m_data, keepSelected)
            ? keepSelected
            : (scope2SlotAvailable(m_data, 0) ? 0 : -1);
    } else {
        // Raw Scope 2 history is a rolling eight-slot display.  Preserve the
        // user's selected SLOT, just as Scope 1 does, rather than following the
        // selected sequence number while it shifts left through the rolling
        // history.  Following the sequence identity made the highlight walk
        // through slots 7, 6, 5, ... and finally jump back to slot 8 when that
        // sequence aged out, which made only slot 8 appear selectable.
        m_data.selectedStripIndex = scope2SlotAvailable(m_data, keepSelected)
            ? keepSelected
            : lastScope2AvailableSlot(m_data);
    }

    rebuildImage();
    update();
}

void QImageWidget::setRenderConfig(const RenderConfig& config)
{
    m_renderConfig = config;
    rebuildImage();
    update();
}

void QImageWidget::setRenderOptions(const RenderOptions& options)
{
    m_renderConfig = options;
    rebuildImage();
    update();
}

void QImageWidget::setMode(Mode mode)
{
    if (m_data.mode == mode) {
        return;
    }
    m_data.mode = mode;
    rebuildImage();
    update();
    emit modeChanged(mode);
}

void QImageWidget::setTimeRange(TimeRange range)
{
    if (m_data.scope1TimeRange == range) {
        return;
    }
    m_data.scope1TimeRange = range;
    rebuildImage();
    update();
    emit timeRangeChanged(range);
}

void QImageWidget::setAveragingEnabled(bool enabled)
{
    if (m_data.scope2AveragingEnabled == enabled) {
        return;
    }

    m_data.scope2AveragingEnabled = enabled;
    if (enabled) {
        if (!scope2SlotAvailable(m_data, m_data.selectedStripIndex)) {
            m_data.selectedStripIndex = scope2SlotAvailable(m_data, 0) ? 0 : -1;
        }
    } else {
        if (!scope2SlotAvailable(m_data, m_data.selectedStripIndex)) {
            m_data.selectedStripIndex = lastScope2AvailableSlot(m_data);
        }
    }

    rebuildImage();
    update();
    emit averagingChanged(enabled);
}

void QImageWidget::setVerticalZoom(double zoom)
{
    const double z = std::clamp(zoom, 0.25, 16.0);
    if (std::abs(m_verticalZoom - z) < 1.0e-9) {
        return;
    }
    m_verticalZoom = z;
    rebuildImage();
    update();
    emit verticalZoomChanged(m_verticalZoom);
}

void QImageWidget::paintEvent(QPaintEvent*)
{
    ensureImage();
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.drawImage(rect(), m_image);
}

void QImageWidget::resizeEvent(QResizeEvent*)
{
    positionExportButton();
    rebuildImage();
}



void QImageWidget::positionExportButton()
{
    if (!m_exportButton) {
        return;
    }

    const int footerTop = height()
        - FooterControlLayout::FooterHeight
        - FooterControlLayout::OuterMargin;
    const int x = width()
        - FooterControlLayout::ExportRightMargin
        - FooterControlLayout::ExportButtonWidth;
    const int y = footerTop + FooterControlLayout::ExportTopOffset;

    m_exportButton->setGeometry(
        x,
        y,
        FooterControlLayout::ExportButtonWidth,
        FooterControlLayout::ExportButtonHeight);
    m_exportButton->raise();
}

void QImageWidget::exportImage()
{
    ensureImage();

    const QString defaultName = m_data.mode == Mode::Scope1
        ? QStringLiteral("Advanced_Event_Scope_1.png")
        : QStringLiteral("Advanced_Event_Scope_2.png");

    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Advanced Event Scope Image"),
        defaultName,
        QStringLiteral("PNG Images (*.png)"));

    if (fileName.isEmpty()) {
        return;
    }

    QString outputName = fileName;
    if (!outputName.endsWith(QStringLiteral(".png"), Qt::CaseInsensitive)) {
        outputName += QStringLiteral(".png");
    }

    m_image.save(outputName, "PNG");
}

void QImageWidget::mouseMoveEvent(QMouseEvent* e)
{
    updateHover(e->pos());
}

void QImageWidget::mousePressEvent(QMouseEvent* e)
{
    if (e->button() != Qt::LeftButton) {
        return;
    }

    const HitTest h = hitTest(e->pos());
    switch (h.kind) {
        case HitKind::Strip:
            selectStrip(h.index);
            break;
        case HitKind::PreviousStrip:
            selectPreviousStrip();
            break;
        case HitKind::NextStrip:
            selectNextStrip();
            break;
        case HitKind::Time20:
            if (m_data.mode == Mode::Scope1) setTimeRange(TimeRange::Ms20);
            break;
        case HitKind::Time200:
            if (m_data.mode == Mode::Scope1) setTimeRange(TimeRange::Ms200);
            break;
        case HitKind::Time400:
            if (m_data.mode == Mode::Scope1) setTimeRange(TimeRange::Ms400);
            break;
        case HitKind::ZoomMinus:
            applyZoomStep(-1);
            break;
        case HitKind::ZoomPlus:
            applyZoomStep(+1);
            break;
        case HitKind::AveragingToggle:
            if (m_data.mode == Mode::Scope2) setAveragingEnabled(!m_data.scope2AveragingEnabled);
            break;
        default:
            break;
    }
}

void QImageWidget::leaveEvent(QEvent*)
{
    m_interaction.mouseInside = false;
    m_interaction.hoverKind = HitKind::None;
    m_interaction.hoverStripIndex = -1;
    rebuildImage();
    update();
}

void QImageWidget::ensureImage()
{
    const QSize s = size().expandedTo(QSize(1, 1));
    if (m_image.size() == s && m_image.format() == QImage::Format_ARGB32_Premultiplied) {
        return;
    }
    m_image = QImage(s, QImage::Format_ARGB32_Premultiplied);
    m_image.fill(m_renderConfig.outerBackgroundColor);
}

void QImageWidget::rebuildImage()
{
    ensureImage();
    m_renderer.render(&m_image, m_data, m_renderConfig, m_interaction, m_verticalZoom);
}

HitTest QImageWidget::hitTest(const QPoint& pos) const
{
    return Renderer::hitTest(Renderer::layoutForSize(size(), m_data.mode), pos, m_data.mode);
}

void QImageWidget::updateHover(const QPoint& pos)
{
    const HitTest h = hitTest(pos);
    const bool changed = !m_interaction.mouseInside ||
                         m_interaction.mousePosition != pos ||
                         m_interaction.hoverKind != h.kind ||
                         m_interaction.hoverStripIndex != h.index;
    if (!changed) {
        return;
    }

    m_interaction.mouseInside = true;
    m_interaction.mousePosition = pos;
    m_interaction.hoverKind = h.kind;
    m_interaction.hoverStripIndex = h.kind == HitKind::Strip ? h.index : -1;
    rebuildImage();
    update();
}

void QImageWidget::selectStrip(int index)
{
    bool available = false;
    if (m_data.mode == Mode::Scope1) {
        available = index >= 0 && index < static_cast<int>(m_data.lastEightPackets.size());
    } else {
        available = scope2SlotAvailable(m_data, index);
    }

    if (!available || m_data.selectedStripIndex == index) {
        return;
    }

    m_data.selectedStripIndex = index;
    rebuildImage();
    update();
    emit selectedStripChanged(index);
}

void QImageWidget::selectPreviousStrip()
{
    if (m_data.mode == Mode::Scope1) {
        const int count = static_cast<int>(m_data.lastEightPackets.size());
        if (count <= 0) {
            return;
        }
        const int current = std::clamp(m_data.selectedStripIndex, 0, count - 1);
        selectStrip(std::max(0, current - 1));
        return;
    }

    for (int i = std::min(7, m_data.selectedStripIndex - 1); i >= 0; --i) {
        if (scope2SlotAvailable(m_data, i)) {
            selectStrip(i);
            return;
        }
    }
}

void QImageWidget::selectNextStrip()
{
    if (m_data.mode == Mode::Scope1) {
        const int count = static_cast<int>(m_data.lastEightPackets.size());
        if (count <= 0) {
            return;
        }
        const int current = std::clamp(m_data.selectedStripIndex, 0, count - 1);
        selectStrip(std::min(count - 1, current + 1));
        return;
    }

    for (int i = std::max(0, m_data.selectedStripIndex + 1); i < 8; ++i) {
        if (scope2SlotAvailable(m_data, i)) {
            selectStrip(i);
            return;
        }
    }
}

void QImageWidget::applyZoomStep(int direction)
{
    static constexpr double zooms[] = {0.5, 1.0, 2.0, 4.0, 8.0, 16.0};
    int best = 1;
    double bestDist = std::abs(m_verticalZoom - zooms[1]);
    for (int i = 0; i < int(sizeof(zooms) / sizeof(zooms[0])); ++i) {
        const double dist = std::abs(m_verticalZoom - zooms[i]);
        if (dist < bestDist) {
            bestDist = dist;
            best = i;
        }
    }
    const int next = std::clamp(best + direction, 0, int(sizeof(zooms) / sizeof(zooms[0])) - 1);
    setVerticalZoom(zooms[next]);
}


Scope1QImageWidget::Scope1QImageWidget(QWidget* parent)
    : QImageWidget(parent)
{
    QImageWidget::setMode(Mode::Scope1);
}

void Scope1QImageWidget::reset()
{
    QImageWidget::reset();
    QImageWidget::setMode(Mode::Scope1);
    QImageWidget::setTimeRange(TimeRange::Ms20);
}

void Scope1QImageWidget::setDisplayData(const DisplayData& data)
{
    DisplayData d = data;
    d.mode = Mode::Scope1;
    QImageWidget::setDisplayData(d);
    QImageWidget::setMode(Mode::Scope1);
}

Scope2QImageWidget::Scope2QImageWidget(QWidget* parent)
    : QImageWidget(parent)
{
    QImageWidget::setMode(Mode::Scope2);
    QImageWidget::setTimeRange(TimeRange::Ms20);
}

void Scope2QImageWidget::reset()
{
    QImageWidget::reset();
    QImageWidget::setMode(Mode::Scope2);
    QImageWidget::setTimeRange(TimeRange::Ms20);
    QImageWidget::setAveragingEnabled(true);
}

void Scope2QImageWidget::setDisplayData(const DisplayData& data)
{
    DisplayData d = data;
    d.mode = Mode::Scope2;
    d.scope1TimeRange = TimeRange::Ms20; // ignored by Scope 2 renderer, kept deterministic.
    QImageWidget::setDisplayData(d);
    QImageWidget::setMode(Mode::Scope2);
    QImageWidget::setTimeRange(TimeRange::Ms20);
}

} // namespace AdvancedEventScope
