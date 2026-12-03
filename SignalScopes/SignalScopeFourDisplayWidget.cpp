#include "SignalScopeFourDisplayWidget.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QPainter>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

namespace signalscope {

namespace {

namespace ControlLayout {
inline constexpr int MinimumDisplayWidth = 1162;
inline constexpr int HorizontalMargin = 6;
inline constexpr int ItemSpacing = 4;
inline constexpr int StatusWidth = 104;
inline constexpr int StatusInnerLeftMargin = 2;
inline constexpr int StatusSpacing = 6;
inline constexpr int StatusAfterSpacing = 2;
inline constexpr int SectionSpacing = 6;
inline constexpr int DisplayLabelWidth = 50;
inline constexpr int TimeRangeLabelWidth = 76;
inline constexpr int ZoomLabelWidth = 42;
inline constexpr int ZoomValueWidth = 56;
inline constexpr int RawButtonWidth = 58;
inline constexpr int SmoothedButtonWidth = 82;
inline constexpr int EnhancedButtonWidth = 106;
inline constexpr int RectifiedButtonWidth = 86;
inline constexpr int TimeButtonWidth = 64;
inline constexpr int ZoomButtonWidth = 34;
inline constexpr int ExportButtonWidth = 112;
inline constexpr int FooterItemCount = 19;

inline constexpr int RequiredFooterWidth =
    2 * HorizontalMargin
    + (FooterItemCount - 1) * ItemSpacing
    + StatusWidth
    + StatusAfterSpacing
    + DisplayLabelWidth
    + TimeRangeLabelWidth
    + ZoomLabelWidth
    + RawButtonWidth
    + SmoothedButtonWidth
    + EnhancedButtonWidth
    + RectifiedButtonWidth
    + 2 * SectionSpacing
    + 3 * TimeButtonWidth
    + 2 * ZoomButtonWidth
    + ZoomValueWidth
    + ExportButtonWidth;

static_assert(RequiredFooterWidth <= MinimumDisplayWidth,
              "Signal Scope footer must fit at the minimum window width");
}

/*
    Painted circular Ready/Waiting indicator.

    A stylesheet border-radius on QLabel can appear square on some Qt styles or
    DPI combinations. Painting the dot directly guarantees the same round
    indicator used by Advanced Event Scope.
*/
class ReadyStatusDot final : public QWidget {
public:
    explicit ReadyStatusDot(QWidget *parent = nullptr)
        : QWidget(parent) {
        setFixedSize(10, 10);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }

    void setReady(bool ready) {
        if (m_ready == ready) {
            return;
        }
        m_ready = ready;
        update();
    }

    void setLightTheme(bool light) {
        if (m_lightTheme == light)
            return;
        m_lightTheme = light;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        p.setBrush(m_ready
                       ? (m_lightTheme ? QColor(0, 127, 168) : QColor(46, 208, 255))
                       : (m_lightTheme ? QColor(96, 120, 138) : QColor(116, 131, 148)));
        p.drawEllipse(rect());
    }

private:
    bool m_ready = false;
    bool m_lightTheme = false;
};

} // namespace

SignalScopeFourDisplayWidget::SignalScopeFourDisplayWidget(QWidget *parent)
    : QWidget(parent) {
    buildUi();
    applyStyle();
    updateButtonChecks();
    updateZoomLabel();
    setReady(false);
}

void SignalScopeFourDisplayWidget::attachTo(SignalScopeFourQImageAdapter &adapter) {
    m_boundAdapter = &adapter;
    adapter.attachWidgets(m_rawWidget,
                          m_smoothedWidget,
                          m_eventEnhancedWidget,
                          m_rectifiedWidget);
    setDisplaySelection(m_displaySelection);
    adapter.setFixedVisibleTimeMs(effectiveVisibleTimeMs());
}

void SignalScopeFourDisplayWidget::setVisibleTimeChangedCallback(
    std::function<void(double)> callback) {
    m_visibleTimeChangedCallback = std::move(callback);
}

void SignalScopeFourDisplayWidget::setExportImageCallback(
    std::function<void()> callback) {
    m_exportImageCallback = std::move(callback);
}

void SignalScopeFourDisplayWidget::setReady(bool ready) {
    m_ready = ready;

    const QString statusText = ready ? QStringLiteral("Ready")
                                     : QStringLiteral("Waiting");
    m_readyText->setText(statusText);

    /*
        m_readyDot is always constructed as ReadyStatusDot in buildUi().
        Use static_cast instead of qobject_cast so this small helper class does
        not need Q_OBJECT/moc support.
    */
    static_cast<ReadyStatusDot *>(m_readyDot)->setReady(ready);

    /*
        Keep the centered group stable when switching between "Ready" and
        "Waiting". The layout centers the dot+text pair inside m_statusFrame.
    */
    m_statusFrame->updateGeometry();
}

void SignalScopeFourDisplayWidget::setLightTheme(bool light) {
    if (m_lightTheme == light)
        return;
    m_lightTheme = light;
    static_cast<ReadyStatusDot *>(m_readyDot)->setLightTheme(light);
    applyStyle();
}

void SignalScopeFourDisplayWidget::setDisplaySelection(DisplaySelection selection) {
    if (m_displaySelection == selection &&
        m_stack->currentIndex() == static_cast<int>(selection)) {
        return;
    }

    m_displaySelection = selection;
    m_stack->setCurrentIndex(static_cast<int>(selection));

    if (m_boundAdapter) {
        switch (selection) {
        case DisplaySelection::Raw:
            m_boundAdapter->setActiveDisplay(SignalDisplay::RawSignalScope);
            break;
        case DisplaySelection::Smoothed:
            m_boundAdapter->setActiveDisplay(SignalDisplay::SmoothedSignalScope);
            break;
        case DisplaySelection::EventEnhanced:
            m_boundAdapter->setActiveDisplay(SignalDisplay::EventEnhancedSignalScope);
            break;
        case DisplaySelection::Rectified:
            m_boundAdapter->setActiveDisplay(SignalDisplay::RectifiedEventEnhancedSignalScope);
            break;
        }
    }

    updateButtonChecks();
}

void SignalScopeFourDisplayWidget::setTimeRangeMs(double rangeMs) {
    if (rangeMs <= 0.0 || std::abs(m_timeRangeMs - rangeMs) < 0.001) {
        return;
    }

    m_timeRangeMs = rangeMs;
    updateButtonChecks();
    notifyVisibleTimeChanged();
}

void SignalScopeFourDisplayWidget::setZoomFactor(double zoom) {
    if (zoom <= 0.0) {
        return;
    }

    int bestIndex = 0;
    double bestError = std::abs(m_zoomFactors[0] - zoom);

    for (int i = 1; i < int(m_zoomFactors.size()); ++i) {
        const double err = std::abs(m_zoomFactors[std::size_t(i)] - zoom);
        if (err < bestError) {
            bestError = err;
            bestIndex = i;
        }
    }

    m_zoomIndex = bestIndex;
    updateZoomLabel();
    notifyVerticalZoomChanged();
}

double SignalScopeFourDisplayWidget::effectiveVisibleTimeMs() const {
    /*
        X scale is controlled only by the Time Range buttons.

        Zoom is vertical/Y zoom only and must not change the X-axis scale.
    */
    return m_timeRangeMs;
}

void SignalScopeFourDisplayWidget::zoomIn() {
    if (m_zoomIndex < int(m_zoomFactors.size()) - 1) {
        ++m_zoomIndex;
        updateZoomLabel();
        notifyVerticalZoomChanged();
    }
}

void SignalScopeFourDisplayWidget::zoomOut() {
    if (m_zoomIndex > 0) {
        --m_zoomIndex;
        updateZoomLabel();
        notifyVerticalZoomChanged();
    }
}

void SignalScopeFourDisplayWidget::buildUi() {
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(8);

    m_stack = new QStackedWidget(this);
    m_stack->setObjectName(QStringLiteral("SignalScopeDisplayStack"));
    m_stack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    m_rawWidget = new SignalScopeQImageWidget(m_stack);
    m_smoothedWidget = new SignalScopeQImageWidget(m_stack);
    m_eventEnhancedWidget = new SignalScopeQImageWidget(m_stack);
    m_rectifiedWidget = new SignalScopeQImageWidget(m_stack);

    m_stack->addWidget(m_rawWidget);
    m_stack->addWidget(m_smoothedWidget);
    m_stack->addWidget(m_eventEnhancedWidget);
    m_stack->addWidget(m_rectifiedWidget);

    root->addWidget(m_stack, 1);

    /*
        Single-row bottom frame.

        This matches the Advanced Event Scope style: everything remains on one
        horizontal control strip. Controls use compact fixed widths and reduced
        spacing so they do not overlap in normal ChronoPulse layouts.
    */
    m_bottomFrame = new QFrame(this);
    m_bottomFrame->setObjectName(QStringLiteral("SignalScopeBottomFrame"));
    m_bottomFrame->setFrameShape(QFrame::NoFrame);
    m_bottomFrame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_bottomFrame->setMinimumHeight(54);

    auto *controls = new QHBoxLayout(m_bottomFrame);
    // The minimum ChronoPulse window leaves 1162 logical pixels for this
    // footer. Keep the entire group left-aligned and compact from the status
    // indicator onward so no text-bearing button is squeezed or elided.
    controls->setContentsMargins(ControlLayout::HorizontalMargin, 8,
                                 ControlLayout::HorizontalMargin, 8);
    controls->setSpacing(ControlLayout::ItemSpacing);

    /*
        Advanced Event Scope style Ready/Waiting group.

        The dot and text are centered together inside a fixed left-side region
        instead of being placed as independent controls. This keeps the dot
        visually connected to the word and avoids the square QLabel indicator
        problem seen on some Qt styles.
    */
    m_statusFrame = new QFrame(m_bottomFrame);
    m_statusFrame->setObjectName(QStringLiteral("SignalScopeStatusFrame"));
    m_statusFrame->setFrameShape(QFrame::NoFrame);
    // 104 px comfortably contains the 10 px dot plus "Waiting", while
    // removing the unused centered padding that pushed every later control
    // to the right at minimum window size.
    m_statusFrame->setFixedWidth(ControlLayout::StatusWidth);
    m_statusFrame->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    auto *statusLayout = new QHBoxLayout(m_statusFrame);
    statusLayout->setContentsMargins(ControlLayout::StatusInnerLeftMargin, 0, 0, 0);
    statusLayout->setSpacing(ControlLayout::StatusSpacing);
    statusLayout->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    m_readyDot = new ReadyStatusDot(m_statusFrame);
    m_readyDot->setObjectName(QStringLiteral("SignalScopeReadyDot"));

    m_readyText = new QLabel(QStringLiteral("Waiting"), m_statusFrame);
    m_readyText->setObjectName(QStringLiteral("SignalScopeReadyText"));
    m_readyText->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    statusLayout->addWidget(m_readyDot);
    statusLayout->addWidget(m_readyText);

    controls->addWidget(m_statusFrame);
    controls->addSpacing(ControlLayout::StatusAfterSpacing);

    controls->addWidget(makeSectionLabel(QStringLiteral("Display")));

    m_rawButton = makeButton(QStringLiteral("Raw"));
    m_smoothedButton = makeButton(QStringLiteral("Smoothed"));
    m_eventEnhancedButton = makeButton(QStringLiteral("Enhanced"));
    m_rectifiedButton = makeButton(QStringLiteral("Rectified"));

    controls->addWidget(m_rawButton);
    controls->addWidget(m_smoothedButton);
    controls->addWidget(m_eventEnhancedButton);
    controls->addWidget(m_rectifiedButton);
    controls->addSpacing(ControlLayout::SectionSpacing);

    controls->addWidget(makeSectionLabel(QStringLiteral("Time Range")));

    m_20msButton = makeButton(QStringLiteral("20 ms"));
    m_200msButton = makeButton(QStringLiteral("200 ms"));
    m_400msButton = makeButton(QStringLiteral("400 ms"));

    controls->addWidget(m_20msButton);
    controls->addWidget(m_200msButton);
    controls->addWidget(m_400msButton);
    controls->addSpacing(ControlLayout::SectionSpacing);

    controls->addWidget(makeSectionLabel(QStringLiteral("Zoom")));

    m_zoomOutButton = makeButton(QStringLiteral("−"), false);
    m_zoomLabel = new QLabel(QStringLiteral("1x"), m_bottomFrame);
    m_zoomLabel->setObjectName(QStringLiteral("SignalScopeZoomLabel"));
    m_zoomLabel->setAlignment(Qt::AlignCenter);
    m_zoomLabel->setFixedWidth(ControlLayout::ZoomValueWidth);
    m_zoomLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_zoomInButton = makeButton(QStringLiteral("+"), false);

    controls->addWidget(m_zoomOutButton);
    controls->addWidget(m_zoomLabel);
    controls->addWidget(m_zoomInButton);

    // Keep image export immediately to the right of the + zoom button.
    m_exportImageButton = makeButton(QStringLiteral("Export Image"), false);
    m_exportImageButton->setToolTip(
        QStringLiteral("Export the currently displayed Signal Scope as a PNG image."));
    controls->addWidget(m_exportImageButton);
    controls->addStretch(1);

    root->addWidget(m_bottomFrame, 0);

    QObject::connect(m_rawButton, &QPushButton::clicked, this, [this]() {
        setDisplaySelection(DisplaySelection::Raw);
    });
    QObject::connect(m_smoothedButton, &QPushButton::clicked, this, [this]() {
        setDisplaySelection(DisplaySelection::Smoothed);
    });
    QObject::connect(m_eventEnhancedButton, &QPushButton::clicked, this, [this]() {
        setDisplaySelection(DisplaySelection::EventEnhanced);
    });
    QObject::connect(m_rectifiedButton, &QPushButton::clicked, this, [this]() {
        setDisplaySelection(DisplaySelection::Rectified);
    });

    QObject::connect(m_20msButton, &QPushButton::clicked, this, [this]() {
        setTimeRangeMs(20.0);
    });
    QObject::connect(m_200msButton, &QPushButton::clicked, this, [this]() {
        setTimeRangeMs(200.0);
    });
    QObject::connect(m_400msButton, &QPushButton::clicked, this, [this]() {
        setTimeRangeMs(400.0);
    });

    QObject::connect(m_zoomOutButton, &QPushButton::clicked, this, [this]() {
        zoomOut();
    });
    QObject::connect(m_zoomInButton, &QPushButton::clicked, this, [this]() {
        zoomIn();
    });
    QObject::connect(m_exportImageButton, &QPushButton::clicked, this, [this]() {
        if (m_exportImageCallback)
            m_exportImageCallback();
    });
}

void SignalScopeFourDisplayWidget::applyStyle() {
    const QString sheet = m_lightTheme
        ? QStringLiteral(R"(
        QFrame#SignalScopeBottomFrame { background: #FFFFFF; border: 1px solid #7795AA; border-radius: 7px; }
        QFrame#SignalScopeStatusFrame { background: transparent; border: none; }
        QLabel#SignalScopeReadyText { color: #172838; font-weight: bold; font-size: 10pt; background: transparent; }
        QLabel#SignalScopeSectionLabel { color: #29465A; background: transparent; font-weight: normal; padding-left: 0px; padding-right: 0px; }
        QLabel#SignalScopeZoomLabel { color: #172838; background-color: #FFFFFF; border: 1px solid #007FA8; border-radius: 5px; font-weight: bold; min-height: 28px; padding-left: 10px; padding-right: 10px; }
        QPushButton#SignalScopeControlButton { color: #007FA8; background-color: #FFFFFF; border: 1px solid #007FA8; border-radius: 5px; min-width: 48px; max-width: 106px; min-height: 28px; padding: 2px 6px; font-weight: bold; }
        QPushButton#SignalScopeControlButton:hover { color: #172838; border: 1px solid #009CCB; background-color: #DCEEF5; }
        QPushButton#SignalScopeControlButton:checked { color: #FFFFFF; border: 1px solid #B51D73; background-color: #007FA8; }
    )")
        : QStringLiteral(R"(
        QFrame#SignalScopeBottomFrame { background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #07111D, stop:0.55 #0A1828, stop:1 #151326); border: 1px solid #5E91B4; border-radius: 7px; }
        QFrame#SignalScopeStatusFrame { background: transparent; border: none; }
        QLabel#SignalScopeReadyText { color: #F1F7FF; font-weight: bold; font-size: 10pt; background: transparent; }
        QLabel#SignalScopeSectionLabel { color: #D9E8F8; background: transparent; font-weight: normal; padding-left: 0px; padding-right: 0px; }
        QLabel#SignalScopeZoomLabel { color: #F1F7FF; background-color: #071320; border: 1px solid #2ED0FF; border-radius: 5px; font-weight: bold; min-height: 28px; padding-left: 10px; padding-right: 10px; }
        QPushButton#SignalScopeControlButton { color: #2ED0FF; background-color: #071320; border: 1px solid #2ED0FF; border-radius: 5px; min-width: 48px; max-width: 106px; min-height: 28px; padding: 2px 6px; font-weight: bold; }
        QPushButton#SignalScopeControlButton:hover { color: #FFFFFF; border: 1px solid #6FE5FF; background-color: #0C2337; }
        QPushButton#SignalScopeControlButton:checked { color: #FFFFFF; border: 1px solid #FF5CBA; background-color: #151326; }
    )");
    setStyleSheet(sheet);
}

QPushButton *SignalScopeFourDisplayWidget::makeButton(const QString &text,
                                                      bool checkable) {
    auto *button = new QPushButton(text, m_bottomFrame);
    button->setObjectName(QStringLiteral("SignalScopeControlButton"));
    button->setCheckable(checkable);

    /*
        Text-bearing controls keep fixed widths large enough for their labels.
        The surrounding status region, margins, and spacing are compacted in
        buildUi(), so the row fits the 1162-pixel minimum display width without
        asking Qt to compress or clip these buttons.
    */
    int width = ControlLayout::RawButtonWidth;
    if (text == QStringLiteral("Smoothed")) {
        width = ControlLayout::SmoothedButtonWidth;
    } else if (text == QStringLiteral("Enhanced")) {
        width = ControlLayout::EnhancedButtonWidth;
    } else if (text == QStringLiteral("Rectified")) {
        width = ControlLayout::RectifiedButtonWidth;
    } else if (text.endsWith(QStringLiteral("ms"))) {
        width = ControlLayout::TimeButtonWidth;
    } else if (text == QStringLiteral("−") || text == QStringLiteral("+")) {
        width = ControlLayout::ZoomButtonWidth;
    } else if (text == QStringLiteral("Export Image")) {
        width = ControlLayout::ExportButtonWidth;
    }

    button->setMinimumWidth(width);
    button->setMaximumWidth(width);
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    return button;
}

QLabel *SignalScopeFourDisplayWidget::makeSectionLabel(const QString &text) {
    auto *label = new QLabel(text, m_bottomFrame);
    label->setObjectName(QStringLiteral("SignalScopeSectionLabel"));
    label->setAlignment(Qt::AlignCenter);

    int width = ControlLayout::DisplayLabelWidth;
    if (text == QStringLiteral("Time Range")) {
        width = ControlLayout::TimeRangeLabelWidth;
    } else if (text == QStringLiteral("Zoom")) {
        width = ControlLayout::ZoomLabelWidth;
    }

    label->setFixedWidth(width);
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    return label;
}

void SignalScopeFourDisplayWidget::updateZoomLabel() {
    const double z = zoomFactor();

    if (std::abs(z - 0.5) < 0.001) {
        m_zoomLabel->setText(QStringLiteral(".5x"));
    } else {
        m_zoomLabel->setText(QStringLiteral("%1x").arg(int(std::lround(z))));
    }

    m_zoomOutButton->setEnabled(m_zoomIndex > 0);
    m_zoomInButton->setEnabled(m_zoomIndex < int(m_zoomFactors.size()) - 1);
}

void SignalScopeFourDisplayWidget::updateButtonChecks() {
    /*
        Block signals while synchronizing check states. This prevents any
        platform/style from re-entering the click handlers while a time-range
        change is already being processed.
    */
    const QSignalBlocker b0(m_rawButton);
    const QSignalBlocker b1(m_smoothedButton);
    const QSignalBlocker b2(m_eventEnhancedButton);
    const QSignalBlocker b3(m_rectifiedButton);
    const QSignalBlocker b4(m_20msButton);
    const QSignalBlocker b5(m_200msButton);
    const QSignalBlocker b6(m_400msButton);

    m_rawButton->setChecked(m_displaySelection == DisplaySelection::Raw);
    m_smoothedButton->setChecked(m_displaySelection == DisplaySelection::Smoothed);
    m_eventEnhancedButton->setChecked(m_displaySelection == DisplaySelection::EventEnhanced);
    m_rectifiedButton->setChecked(m_displaySelection == DisplaySelection::Rectified);

    m_20msButton->setChecked(std::abs(m_timeRangeMs - 20.0) < 0.001);
    m_200msButton->setChecked(std::abs(m_timeRangeMs - 200.0) < 0.001);
    m_400msButton->setChecked(std::abs(m_timeRangeMs - 400.0) < 0.001);
}

void SignalScopeFourDisplayWidget::notifyVisibleTimeChanged() {
    m_pendingVisibleTimeMs = effectiveVisibleTimeMs();

    if (m_visibleTimeUpdatePending) {
        return;
    }

    m_visibleTimeUpdatePending = true;

    /*
        Queue the actual X-scale update. Only time-range buttons should call
        this function. Zoom is handled separately as a vertical scale change.
    */
    QTimer::singleShot(0, this, [this]() {
        m_visibleTimeUpdatePending = false;
        const double visibleMs = m_pendingVisibleTimeMs;

        if (m_visibleTimeChangedCallback) {
            m_visibleTimeChangedCallback(visibleMs);
        } else if (m_boundAdapter) {
            m_boundAdapter->setFixedVisibleTimeMs(visibleMs);
        }
    });
}

void SignalScopeFourDisplayWidget::notifyVerticalZoomChanged() {
    m_pendingZoomFactor = zoomFactor();

    if (m_zoomUpdatePending) {
        return;
    }

    m_zoomUpdatePending = true;

    /*
        Queue vertical zoom so rapid +/- clicks do not re-enter rendering.
        This changes only the Y/amplitude scale. It never changes the X-axis
        time range or fixedVisibleTimeMs.
    */
    QTimer::singleShot(0, this, [this]() {
        m_zoomUpdatePending = false;

        if (m_boundAdapter) {
            m_boundAdapter->setVerticalZoomFactor(m_pendingZoomFactor);
        }
    });
}

} // namespace signalscope