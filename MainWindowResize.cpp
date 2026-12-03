#include "MainWindow.h"
#include "./ui_MainWindow.h"

#include <QResizeEvent>
#include <QSize>
#include <QWidget>

namespace
{
// MainWindow.ui at 1280 x 750 is the immutable geometry contract. Runtime
// resizing adds only the window's positive width/height growth to these values,
// so the startup layout is identical on every Qt style and platform.
struct ResizeMetrics final
{
    static constexpr int BaselineWindowWidth = 1280;
    static constexpr int BaselineWindowHeight = 750;

    static constexpr int HeaderLeft = 8;
    static constexpr int HeaderTop = 8;
    static constexpr int HeaderWidth = 1264;
    static constexpr int HeaderHeight = 82;

    static constexpr int WorkspaceLeft = 8;
    static constexpr int WorkspaceTop = 98;
    static constexpr int WorkspaceWidth = 1188;
    static constexpr int WorkspaceHeight = 612;
    static constexpr int WorkspaceRailGap = 8;
    static constexpr int WindowRightMargin = 8;

    static constexpr int CommandRailLeft = 1204;
    static constexpr int CommandRailTop = 98;
    static constexpr int CommandRailWidth = 68;
    static constexpr int CommandRailHeight = 612;

    static constexpr int PositionFrameLeft = 6;
    static constexpr int PositionFrameTop = 108;
    static constexpr int PositionFrameWidth = 56;
    static constexpr int PositionFrameHeight = 502;

    static constexpr int ScopeLeft = 10;
    static constexpr int ScopeTop = 10;
    static constexpr int ScopeWidth = 1162;
    static constexpr int ScopeHeight = 550;

    static constexpr int RatePlotHeight = 516;
    static constexpr int RateExportButtonWidth = 132;
    static constexpr int RateExportButtonHeight = 28;
    static constexpr int RateExportButtonBottom = 560;

    // Event Scope uses the same six-pixel plot-to-control gap as Rate Scope.
    // The controls are siblings of EventScopePlot in a dedicated row below it;
    // move the row by the same vertical growth so that gap remains constant.
    static constexpr int EventPlotHeight = 516;
    static constexpr int EventControlsTop = 532;

    static constexpr int SetupLeft = 12;
    static constexpr int SetupTop = 42;
    static constexpr int SetupWidth = 1118;
    static constexpr int SetupHeight = 520;

    static constexpr int SoundLeft = 10;
    static constexpr int SoundTop = 10;
    static constexpr int SoundWidth = 1162;
    static constexpr int SoundHeight = 516;
    static constexpr int SoundCheckBoxTop = 536;
    static constexpr int MarkACheckBoxLeft = 18;
    static constexpr int MarkCCheckBoxLeft = 166;

    static constexpr int GraphicsPageWidth = 1182;
};

static_assert(ResizeMetrics::HeaderLeft
                  + ResizeMetrics::HeaderWidth
                  + ResizeMetrics::HeaderLeft
                  == ResizeMetrics::BaselineWindowWidth,
              "Header geometry must span the 1280-pixel designer baseline");
static_assert(ResizeMetrics::WorkspaceLeft
                  + ResizeMetrics::WorkspaceWidth
                  + ResizeMetrics::WorkspaceRailGap
                  + ResizeMetrics::CommandRailWidth
                  + ResizeMetrics::WindowRightMargin
                  == ResizeMetrics::BaselineWindowWidth,
              "Workspace and command rail must match MainWindow.ui");
static_assert(ResizeMetrics::ScopeLeft
                  + ResizeMetrics::ScopeWidth
                  + ResizeMetrics::ScopeLeft
                  == ResizeMetrics::GraphicsPageWidth,
              "Full-page scope geometry must match MainWindow.ui");
int nonNegative(int value)
{
    return qMax(0, value);
}
} // namespace

void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    if (mResizeHandlingEnabled)
        ApplyResizableGeometry();
}

QSize MainWindow::ResizeGrowth(void) const
{
    return QSize(
        nonNegative(width() - ResizeMetrics::BaselineWindowWidth),
        nonNegative(height() - ResizeMetrics::BaselineWindowHeight));
}

void MainWindow::ApplyResizableGeometry(void)
{
    if (!ui)
        return;

    const QSize growth = ResizeGrowth();
    ResizeOuterShell(growth);
    ResizeFullPageScopes(growth);
    ResizeRateScopePage(growth);
    ResizeEventScopePage(growth);
    ResizeEventScopeControls(growth);
    ResizeSetupPage(growth);
    ResizeSoundScopePage(growth);
}

void MainWindow::ResizeOuterShell(const QSize& growth)
{
    ui->MeasurementFrame->setGeometry(
        ResizeMetrics::HeaderLeft,
        ResizeMetrics::HeaderTop,
        ResizeMetrics::HeaderWidth + growth.width(),
        ResizeMetrics::HeaderHeight);

    ui->GraphicsTabWidget->setGeometry(
        ResizeMetrics::WorkspaceLeft,
        ResizeMetrics::WorkspaceTop,
        ResizeMetrics::WorkspaceWidth + growth.width(),
        ResizeMetrics::WorkspaceHeight + growth.height());

    ui->CommandRailFrame->setGeometry(
        ResizeMetrics::CommandRailLeft + growth.width(),
        ResizeMetrics::CommandRailTop,
        ResizeMetrics::CommandRailWidth,
        ResizeMetrics::CommandRailHeight + growth.height());

    // PositionButtonsFrame owns a layout, so only its outer height changes.
    // Button spacing and platform-specific icon sizing remain untouched.
    ui->PositionButtonsFrame->setGeometry(
        ResizeMetrics::PositionFrameLeft,
        ResizeMetrics::PositionFrameTop,
        ResizeMetrics::PositionFrameWidth,
        ResizeMetrics::PositionFrameHeight + growth.height());
}

void MainWindow::ResizeFullPageScopes(const QSize& growth)
{
    QWidget* const fullPageDisplays[] =
    {
        ui->AdvancedEventScope1,
        ui->AdvancedEventScope2,
        ui->SignalScopes
    };

    for (QWidget* display : fullPageDisplays)
    {
        if (!display)
            continue;

        display->setGeometry(
            ResizeMetrics::ScopeLeft,
            ResizeMetrics::ScopeTop,
            ResizeMetrics::ScopeWidth + growth.width(),
            ResizeMetrics::ScopeHeight + growth.height());
    }
}

void MainWindow::ResizeRateScopePage(const QSize& growth)
{
    if (ui->RatePlot)
    {
        ui->RatePlot->setGeometry(
            ResizeMetrics::ScopeLeft,
            ResizeMetrics::ScopeTop,
            ResizeMetrics::ScopeWidth + growth.width(),
            ResizeMetrics::RatePlotHeight + growth.height());
    }

    if (ui->RateScopeExportImageButton)
    {
        const int buttonLeft = ResizeMetrics::ScopeLeft
            + ResizeMetrics::ScopeWidth
            + growth.width()
            - ResizeMetrics::RateExportButtonWidth;
        const int buttonTop = ResizeMetrics::RateExportButtonBottom
            + growth.height()
            - ResizeMetrics::RateExportButtonHeight;

        ui->RateScopeExportImageButton->setGeometry(
            buttonLeft,
            buttonTop,
            ResizeMetrics::RateExportButtonWidth,
            ResizeMetrics::RateExportButtonHeight);
    }
}

void MainWindow::ResizeEventScopePage(const QSize& growth)
{
    if (ui->EventScopePlot)
    {
        ui->EventScopePlot->setGeometry(
            ResizeMetrics::ScopeLeft,
            ResizeMetrics::ScopeTop,
            ResizeMetrics::ScopeWidth + growth.width(),
            ResizeMetrics::EventPlotHeight + growth.height());
    }

    if (ui->EventScopeExportImageButton)
    {
        const int buttonLeft = ResizeMetrics::ScopeLeft
            + ResizeMetrics::ScopeWidth
            + growth.width()
            - ResizeMetrics::RateExportButtonWidth;
        // Keep the export button on the same baseline as the Event Scope
        // check boxes embedded at the bottom of EventScopePlot.
        const int buttonTop = ResizeMetrics::EventControlsTop + growth.height();

        ui->EventScopeExportImageButton->setGeometry(
            buttonLeft,
            buttonTop,
            ResizeMetrics::RateExportButtonWidth,
            ResizeMetrics::RateExportButtonHeight);
    }
}

void MainWindow::ResizeEventScopeControls(const QSize& growth)
{
    const int controlTop = ResizeMetrics::EventControlsTop + growth.height();

    // These controls are siblings of EventScopePlot in the Event Scope tab.
    // Move the complete row by the same vertical growth as the plot so the
    // six-pixel gap remains identical to Rate Scope.
    QWidget* const controls[] =
    {
        ui->ScopeScaleLabel,
        ui->ScopeScaleSpinBox,
        ui->EventShowAtoATimeCheckBox,
        ui->EventShowAtoCTimeCheckBox
    };

    for (QWidget* control : controls)
    {
        if (control)
            control->move(control->x(), controlTop);
    }
}

void MainWindow::ResizeSetupPage(const QSize& growth)
{
    if (!ui->SetupTabWidget)
        return;

    // Preserve the fixed Settings title row; only the nested tab area grows.
    ui->SetupTabWidget->setGeometry(
        ResizeMetrics::SetupLeft,
        ResizeMetrics::SetupTop,
        ResizeMetrics::SetupWidth + growth.width(),
        ResizeMetrics::SetupHeight + growth.height());
}

void MainWindow::ResizeSoundScopePage(const QSize& growth)
{
    // Beat Scope and Sound Scope use the same bottom control row. Their image
    // widgets grow with the page while the export buttons remain anchored to
    // the lower-right corner.
    if (ui->BeatScope)
    {
        ui->BeatScope->setGeometry(
            ResizeMetrics::SoundLeft,
            ResizeMetrics::SoundTop,
            ResizeMetrics::SoundWidth + growth.width(),
            ResizeMetrics::SoundHeight + growth.height());
    }

    if (ui->SoundScope)
    {
        ui->SoundScope->setGeometry(
            ResizeMetrics::SoundLeft,
            ResizeMetrics::SoundTop,
            ResizeMetrics::SoundWidth + growth.width(),
            ResizeMetrics::SoundHeight + growth.height());
    }

    const int controlTop = ResizeMetrics::SoundCheckBoxTop + growth.height();
    if (ui->MarkAEventsCheckBox)
        ui->MarkAEventsCheckBox->move(ResizeMetrics::MarkACheckBoxLeft, controlTop);
    if (ui->MarkCEventsCheckBox)
        ui->MarkCEventsCheckBox->move(ResizeMetrics::MarkCCheckBoxLeft, controlTop);

    const int buttonLeft = ResizeMetrics::SoundLeft
        + ResizeMetrics::SoundWidth
        + growth.width()
        - ResizeMetrics::RateExportButtonWidth;
    const int buttonTop = ResizeMetrics::RateExportButtonBottom
        + growth.height()
        - ResizeMetrics::RateExportButtonHeight;

    if (ui->BeatScopeExportImageButton)
    {
        ui->BeatScopeExportImageButton->setGeometry(
            buttonLeft,
            buttonTop,
            ResizeMetrics::RateExportButtonWidth,
            ResizeMetrics::RateExportButtonHeight);
    }

    if (ui->SoundScopeExportImageButton)
    {
        ui->SoundScopeExportImageButton->setGeometry(
            buttonLeft,
            buttonTop,
            ResizeMetrics::RateExportButtonWidth,
            ResizeMetrics::RateExportButtonHeight);
    }
}

// DeviationTab is intentionally absent from this file. InitializeDeviationDisplay()
// installs a QVBoxLayout on that page, and that layout is the sole owner of the
// control panel, status line, and both plot geometries. Mixing setGeometry() with
// the layout caused the rate plot to overlap the active-watch controls on resize.
