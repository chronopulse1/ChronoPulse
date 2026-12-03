#pragma once

/*
    SignalScopeFourDisplayWidget

    A single-display, four-source Signal Scope view with a bottom control
    frame styled to match the ChronoPulse / Advanced Event Scope controls.

    Layout:
        - one large QImage display area
        - bottom control frame:
            Ready indicator
            Display: Raw | Smoothed | Enhanced | Rectified
            Time Range: 20 ms | 200 ms | 400 ms
            Zoom: [-] [current zoom] [+] | Export Image

    The widget owns four internal SignalScopeQImageWidget instances in a
    QStackedWidget. The adapter still renders all four displays, but the user
    sees one selected display at a time. This keeps integration simple and
    preserves the existing four-QImage adapter path.
*/

#include "SignalScopeFourQImageAdapter.h"
#include "SignalScopeQImageWidget.h"

#include <QButtonGroup>
#include <QFrame>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QWidget>

#include <array>
#include <functional>

namespace signalscope {

class SignalScopeFourDisplayWidget : public QWidget {
public:
    enum class DisplaySelection {
        Raw = 0,
        Smoothed,
        EventEnhanced,
        Rectified
    };

    explicit SignalScopeFourDisplayWidget(QWidget *parent = nullptr);

    SignalScopeQImageWidget *rawWidget() { return m_rawWidget; }
    SignalScopeQImageWidget *smoothedWidget() { return m_smoothedWidget; }
    SignalScopeQImageWidget *eventEnhancedWidget() { return m_eventEnhancedWidget; }
    SignalScopeQImageWidget *rectifiedWidget() { return m_rectifiedWidget; }

    const SignalScopeQImageWidget *rawWidget() const { return m_rawWidget; }
    const SignalScopeQImageWidget *smoothedWidget() const { return m_smoothedWidget; }
    const SignalScopeQImageWidget *eventEnhancedWidget() const { return m_eventEnhancedWidget; }
    const SignalScopeQImageWidget *rectifiedWidget() const { return m_rectifiedWidget; }

    /*
        Attach the internal four QImage widgets to the existing adapter.
        Call this once after constructing both the widget and adapter.
    */
    void attachTo(SignalScopeFourQImageAdapter &adapter);

    /*
        Optional callback used by applications that need to update packet
        assembly too, such as SignalScopeTimegrapherFourQImageAdapter.

        The callback receives the selected X-axis visible time in milliseconds:
            20.0, 200.0, or 400.0

        Zoom is vertical/Y only and is intentionally not part of this callback.
    */
    void setVisibleTimeChangedCallback(std::function<void(double)> callback);
    void setExportImageCallback(std::function<void()> callback);

    void setReady(bool ready);
    bool isReady() const { return m_ready; }

    // Updates the composite control strip to match the application theme.
    void setLightTheme(bool light);

    void setDisplaySelection(DisplaySelection selection);
    DisplaySelection displaySelection() const { return m_displaySelection; }

    void setTimeRangeMs(double rangeMs);
    double timeRangeMs() const { return m_timeRangeMs; }

    void setZoomFactor(double zoom);
    double zoomFactor() const { return m_zoomFactors[std::size_t(m_zoomIndex)]; }

    /*
        X-axis visible time in milliseconds. This is controlled only by the
        Time Range buttons. Zoom does not change this value.
    */
    double effectiveVisibleTimeMs() const;

    void zoomIn();
    void zoomOut();

private:
    void buildUi();
    void applyStyle();
    QPushButton *makeButton(const QString &text, bool checkable = true);
    QLabel *makeSectionLabel(const QString &text);
    void updateZoomLabel();
    void updateButtonChecks();
    void notifyVisibleTimeChanged();
    void notifyVerticalZoomChanged();

    SignalScopeQImageWidget *m_rawWidget = nullptr;
    SignalScopeQImageWidget *m_smoothedWidget = nullptr;
    SignalScopeQImageWidget *m_eventEnhancedWidget = nullptr;
    SignalScopeQImageWidget *m_rectifiedWidget = nullptr;

    QStackedWidget *m_stack = nullptr;
    QFrame *m_bottomFrame = nullptr;
    QFrame *m_statusFrame = nullptr;
    QWidget *m_readyDot = nullptr;
    QLabel *m_readyText = nullptr;

    QPushButton *m_rawButton = nullptr;
    QPushButton *m_smoothedButton = nullptr;
    QPushButton *m_eventEnhancedButton = nullptr;
    QPushButton *m_rectifiedButton = nullptr;

    QPushButton *m_20msButton = nullptr;
    QPushButton *m_200msButton = nullptr;
    QPushButton *m_400msButton = nullptr;

    QPushButton *m_zoomOutButton = nullptr;
    QLabel *m_zoomLabel = nullptr;
    QPushButton *m_zoomInButton = nullptr;
    QPushButton *m_exportImageButton = nullptr;

    SignalScopeFourQImageAdapter *m_boundAdapter = nullptr;
    std::function<void(double)> m_visibleTimeChangedCallback;
    std::function<void()> m_exportImageCallback;

    DisplaySelection m_displaySelection = DisplaySelection::Raw;
    double m_timeRangeMs = 400.0;
    int m_zoomIndex = 1; /* 1x */
    bool m_ready = false;
    bool m_lightTheme = false;

    /*
        Time-range changes can arrive while live data is feeding the adapter.
        Queue the X-axis update through the UI event loop so button clicks do
        not synchronously reconfigure packet rendering.
    */
    bool m_visibleTimeUpdatePending = false;
    double m_pendingVisibleTimeMs = 400.0;

    bool m_zoomUpdatePending = false;
    double m_pendingZoomFactor = 1.0;

    static constexpr std::array<double, 6> m_zoomFactors =
        {0.5, 1.0, 2.0, 4.0, 8.0, 16.0};
};

} // namespace signalscope

/*
    Qt Designer promotion helper.

    Promote a QWidget using:
        Promoted class: SignalScopeFourDisplayWidget
        Header file:    SignalScopeFourDisplayWidget.h

    This alias lets uic generate:
        SignalScopeFourDisplayWidget *SignalScopes;
    instead of requiring the namespaced class name in Designer.
*/
using SignalScopeFourDisplayWidget =
    signalscope::SignalScopeFourDisplayWidget;
