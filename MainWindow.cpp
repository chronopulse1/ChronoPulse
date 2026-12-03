#include <algorithm>
#include "MainWindow.h"
#include "WatchAnalysis/MeasurementAdmission.h"
#include "./ui_MainWindow.h"
#include "WaveHeader.h"
#include "ChronoPulseTheme.h"
#include "ChronoPulsePlotStyle.h"
#include "ChronoPulseThemeColors.h"
#include "ChronoPulseBeatScopeTheme.h"
#include "WatchRecordsWidget.h"
#include "RadarDisplayWidget.h"
#include "RegPinsWidget.h"
#include "DialPositionTraceWidget.h"
#include "TotalTraceWidget.h"
#include "TourbillonPolarWidget.h"
#include "TourbillonPolarPositions.h"
#include "TourbillonRunHistoryDialog.h"
#include "IsochronismWidget.h"
#include "PowerReserve/PowerReserveWidget.h"
#include "WatchAnalysisCommon.h"
#include "PositionSetDefinition.h"
#include "PositionPresentation.h"
#include "PlaybackCalibrationWidget.h"
#include "AudioCalibrationWidget.h"
#include "AudioCalibrationController.h"
#include "AudioCalibrationUnits.h"
#include "DeviationDisplayModel.h"
#include "VisibleTabsSettingsWidget.h"


#include "MicrophoneControl.h"

#include <QFileDialog>
#include <QFile>
#include <QDataStream>
#include <QtEndian>
#include <QDebug>
#include <QTextStream>
#include <QtMath>
#include <QRandomGenerator>
#include <QMessageBox>
#include <QMutexLocker>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QSlider>
#include <QList>
#include <QFrame>
#include <QVariant>
#include <QColor>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QButtonGroup>
#include <QAbstractButton>
#include <QSignalBlocker>
#include <QLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QIcon>
#include <QPixmap>
#include <QPainter>
#include <QStackedWidget>
#include <QSize>
#include <QSizePolicy>
#include <QTimer>
#include <QTabWidget>
#include <QSplitter>
#include <QStandardPaths>
#include <QDesktopServices>
#include <QFileInfo>
#include <QFontDatabase>
#include <QUrl>
#include <QStatusBar>
#include <QStyle>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QStringList>
#include <QMediaDevices>
#include <QEvent>
#include <QMouseEvent>
#include <QGuiApplication>
#include <QScreen>
#include <QShortcut>
#include <QKeySequence>
#if defined(Q_OS_APPLE)
#include <QPermissions>
#endif
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <new>

#if defined(Q_OS_WIN)
#define PROCESS_DATA_RATE 25 // Approx 4 times a second incomming data at 100 FPS (WINDOWS)
#elif defined(Q_OS_LINUX)
#define PROCESS_DATA_RATE 12 // Approx 4 times a second incomming data at 50 FPS (LINUX)
#elif defined(Q_OS_APPLE)
#define PROCESS_DATA_RATE 25 // Approx 4 times a second incomming data at 100 FPS (Apple)
#elif defined(Q_OS_ANDROID)
#define PROCESS_DATA_RATE 12 // Approx 4 times a second incomming data at 50 FPS (ANDROID)
#endif

#define  LIVE     0
#define  PLAYBACK 1
#define  SIM      2

#define  GRAPH_HISTORY_IN_SECONDS           25
#define  DETECTOR_NUMBER_OF_SAMPLES      4096u
#define  ERROR_RATE_Y_SCALE                 10
#define  ERROR_RATE_X_DATA_POINTS          250
static const double RATE_PLOT_OFFSCREEN = 1.0e9;  // unfilled sweep slot; clipped off-screen
#define  RLS_WINDOW_INIT                   100
#define  SND_PIXEL_SIZE                      3
#define  INWARD_MARKER_LENGTH             (1000*(EffectiveSampleRate()/48000.0))

// Worker shutdown is deliberately bounded.  The first interval allows the
// worker to stop normally; the second is a final cooperative interruption.
// If an operating-system audio backend remains stuck after both intervals,
// the session is isolated rather than blocking the GUI or application exit.
static constexpr unsigned long WORKER_GRACEFUL_STOP_TIMEOUT_MS = 2000;
static constexpr unsigned long WORKER_FINAL_STOP_TIMEOUT_MS = 1000;

// Samples are staged to SQLite in small batches.  Memory use therefore stays
// bounded even when a position test runs for many hours.
static constexpr int POSITION_CAPTURE_BATCH_SIZE = 64;

#define PREF_NAME_WEISHI                "WEISHI USB"
#define PREF_NAME_CHINESE_GENERIC       "Chinese Generic USB"

// ChronoPulse input-gain defaults use Qt's normalized 0.0-to-1.0 scale.
// Stream gain is software-side QAudioSource gain; microphone gain is the
// selected operating-system capture endpoint's hardware gain when available.
static constexpr float DEFAULT_STREAM_GAIN = 0.10f;
static constexpr float MICROPHONE_GAIN_READBACK_TOLERANCE = 0.01f;

// Windows 11 presents its master audio-effects state as a selector rather
// than a checkbox. The item data, not translated display text, is the value
// sent to the operating-system microphone-control layer.
static constexpr int MICROPHONE_EFFECTS_OFF_INDEX = 0;
static constexpr int MICROPHONE_EFFECTS_WINDOWS_INDEX = 1;

// Header-logo cycling and its tooltip use the same explicit transition table.
// Avoiding enum arithmetic keeps the UI behavior independent of enum values
// and of the order in which the Monitor combo-box items are presented.
static AudioOutputMode NextAudioOutputMode(AudioOutputMode current) noexcept
{
    switch (current)
    {
    case AudioOutputMode::None: return AudioOutputMode::Monitor;
    case AudioOutputMode::Monitor: return AudioOutputMode::BeatTone;
    case AudioOutputMode::BeatTone: return AudioOutputMode::None;
    }

    return AudioOutputMode::None;
}

static QString AudioOutputModeDisplayName(AudioOutputMode mode)
{
    switch (mode)
    {
    case AudioOutputMode::Monitor: return QStringLiteral("Monitor");
    case AudioOutputMode::BeatTone: return QStringLiteral("Beat Tone");
    case AudioOutputMode::None: return QStringLiteral("None");
    }

    return QStringLiteral("None");
}
// Use the same factory/reset microphone-gain default on every platform.
// Stored per-user preferences still override this value during DeferredInit().
static constexpr float DEFAULT_MICROPHONE_GAIN = 0.50f;

static QString RenameAudioDevices[][2] =
{
  {"USB PnP Sound Device",        PREF_NAME_WEISHI},
  {"C-Media USB Headphone Set",   PREF_NAME_CHINESE_GENERIC},
  {"CM108 Audio Controller Mono", PREF_NAME_WEISHI},
  {"Audio Adapter Mono",          PREF_NAME_CHINESE_GENERIC}
};

static QString PreferredAudioDevices[] =
{
 PREF_NAME_WEISHI,
 PREF_NAME_CHINESE_GENERIC,
 "Cubilux HA-3",
 "CUBILUX CA7"
};

// Return the same user-facing input-device name everywhere in ChronoPulse.
// Some operating systems expose generic USB endpoint descriptions that the
// Input Setup combo deliberately replaces with clearer product names.  The
// calibration status/results and recording sidecars must use that same name
// rather than QAudioDevice::description(), otherwise one physical device can
// appear under two different names in the interface.
static QString InputDeviceDisplayName(const QAudioDevice& device)
{
    QString description = device.description();
    const int renameCount =
        static_cast<int>(std::size(RenameAudioDevices));
    for (int i = 0; i < renameCount; ++i) {
        if (description.contains(RenameAudioDevices[i][0],
                                 Qt::CaseSensitive)) {
            description = RenameAudioDevices[i][1];
            break;
        }
    }
    return description;
}

static QString ModeStrings[] =
{
        "Live",
        "Playback",
        "Simulator",
};

static int ManualAutoBPH[]={0, //Auto
                    3600,  6000,  7200,  7380,  7440,  7800,  9000,  9100, 10800, 11880,
                    12000, 12342, 12480, 12600, 13320, 13440, 13500, 14000, 14040, 14160,
                    14200, 14280, 14400, 14520, 14580, 14760, 14850, 15000, 15360, 15600,
                    16200, 16320, 16800, 17196, 17258, 17280, 17786, 17897, 18000, 18049,
                    18514, 19332, 19440, 19800, 20160, 20222, 20944, 21000, 21031, 21306,
                    21600, 25200, 28800, 32400, 36000, 43200};

static int SimBPH[]={3600,  6000,  7200,  7380,  7440,  7800,  9000,  9100, 10800, 11880,
                     12000, 12342, 12480, 12600, 13320, 13440, 13500, 14000, 14040, 14160,
                     14200, 14280, 14400, 14520, 14580, 14760, 14850, 15000, 15360, 15600,
                     16200, 16320, 16800, 17196, 17258, 17280, 17786, 17897, 18000, 18049,
                     18514, 19332, 19440, 19800, 20160, 20222, 20944, 21000, 21031, 21306,
                     21600, 25200, 28800, 32400, 36000, 43200};

/* Movement-archetype catalogue. Each entry is a display label (shown in
 * the SimArchetypeComboBox) and a pointer to the Tgw_synth config helper
 * that primes the simulator for that movement family. The GUI populates
 * the combo box from this table at startup; SimStart() reads the
 * currently-selected entry and calls its helper before applying the
 * other per-run overrides (BPH, sample rate, beat error, etc.).
 *
 * The order here drives the combo-box order. "Realistic" stays first so
 * it remains the default. The five movement archetypes follow in
 * roughly the order they were calibrated: Japanese auto, modern Rolex,
 * ETA-style, vintage wristwatch, ST3600 stress test. Clean is last
 * because it disables most variation and is mainly a debugging mode. */
struct SimArchetypeEntry {
    const char *label;
    void      (*apply)(tgw_synth_config_t *cfg);
};
static const SimArchetypeEntry kSimArchetypes[] = {
    { "Realistic (generic)",     tgw_synth_realistic_config            },
    { "NH35 / NH39A (Japanese)", tgw_synth_archetype_nh35_config       },
    { "Rolex 3135 / 3235",       tgw_synth_archetype_rolex_config      },
    { "ETA 8215",                tgw_synth_archetype_eta8215_config    },
    { "Watham (vintage 18000)",  tgw_synth_archetype_watham_config     },
    { "ST3600 (merged unlock)",  tgw_synth_archetype_st3600_merged_config },
    { "Clean (debug)",           tgw_synth_clean_config                },
};
static constexpr int kSimArchetypeCount =
    (int)(sizeof(kSimArchetypes) / sizeof(kSimArchetypes[0]));

// No-data watchdog (ms): trip NO DATA after this much event silence; poll rate.
// No-data watchdog. Timeouts are RELATIVE to the beat period (a fixed ms
// timeout false-trips at slow rates: 3600 bph = 1 Hz, one beat per second).
// 'no-data' = NO_DATA_BEATS missed beats (state only; display deferred).
// 'reset'   = NO_DATA_RESET_BEATS missed beats -> discard engine history.
static const int    NO_DATA_BEATS       = 4;      // beats of silence -> no-data state
static const int    NO_DATA_RESET_BEATS = 12;     // beats of silence -> engine reset
static const double NO_DATA_MIN_MS      = 750.0;  // floor so fast rates aren't twitchy
static const double NO_DATA_RESET_MIN_MS= 3000.0; // floor for the reset threshold
static const int    NO_DATA_CHECK_MS    = 250;    // watchdog poll interval
// Analysis integration-time selections.  The visible labels always include
// units, while the code consumes the explicit mode/value stored here rather
// than reparsing display text.
struct IntegrationTimeOption
{
    const char* label;
    chrono::IntegMode mode;
    double value;
};

static const IntegrationTimeOption IntegrationTimeOptions[] =
{
    {"Auto",  chrono::IntegMode::Auto,       0.0},
    {"4 A",   chrono::IntegMode::Vibrations, 4.0},
    {"2 s",   chrono::IntegMode::Seconds,    2.0},
    {"4 s",   chrono::IntegMode::Seconds,    4.0},
    {"8 s",   chrono::IntegMode::Seconds,    8.0},
    {"10 s",  chrono::IntegMode::Seconds,   10.0},
    {"12 s",  chrono::IntegMode::Seconds,   12.0},
    {"20 s",  chrono::IntegMode::Seconds,   20.0},
    {"30 s",  chrono::IntegMode::Seconds,   30.0},
    {"40 s",  chrono::IntegMode::Seconds,   40.0},
    {"50 s",  chrono::IntegMode::Seconds,   50.0},
    {"1 min", chrono::IntegMode::Seconds,   60.0},
    {"2 min", chrono::IntegMode::Seconds,  120.0},
    {"4 min", chrono::IntegMode::Seconds,  240.0}
};

struct DurationOption
{
    const char* label;
    qint64 milliseconds;
};

static const DurationOption StabilizationTimeOptions[] =
{
    {"0 s", 0}, {"2 s", 2000}, {"4 s", 4000}, {"6 s", 6000},
    {"8 s", 8000}, {"10 s", 10000}, {"20 s", 20000},
    {"30 s", 30000}, {"45 s", 45000}, {"1 min", 60000},
    {"2 min", 120000}, {"3 min", 180000}, {"4 min", 240000}
};

static const DurationOption OverallMeasurementTimeOptions[] =
{
    {"10 s", 10000}, {"20 s", 20000}, {"45 s", 45000},
    {"1 min", 60000}, {"2 min", 120000}, {"3 min", 180000},
    {"5 min", 300000}, {"10 min", 600000}, {"20 min", 1200000},
    {"30 min", 1800000}, {"1 h", 3600000}, {"3 h", 10800000},
    {"6 h", 21600000}, {"12 h", 43200000}, {"1 d", 86400000},
    {"2 d", 172800000}, {"4 d", 345600000}
};

static QString FormatRunTimer(qint64 milliseconds, bool countdown)
{
    qint64 totalSeconds = countdown
        ? qMax<qint64>(0, (milliseconds + 999) / 1000)
        : qMax<qint64>(0, milliseconds / 1000);

    // Keep the fixed header readout compact. Durations of one day or more are
    // displayed as total hours (for example, 96:00:00 for four days).
    const qint64 hours = totalSeconds / 3600;
    totalSeconds %= 3600;
    const qint64 minutes = totalSeconds / 60;
    const qint64 seconds = totalSeconds % 60;

    if (hours > 0)
        return QStringLiteral("%1:%2:%3")
            .arg(hours, 2, 10, QLatin1Char('0'))
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(seconds, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2")
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(seconds, 2, 10, QLatin1Char('0'));
}
static const double RATE_SIGMA_TARGET_SD = 1.0;   // Auto aims for this rate confidence (s/day)
static const double AUTO_MIN_WINDOW_S    = 15.0;  // Auto never integrates shorter than this (calmer rate; set from bench testing)
static constexpr int  DEV_RECORD_INTERVAL_MS = 250;  // Evaluate at most 4 readings/sec.
static constexpr long DEV_INITIAL_DISPLAY_SAMPLES = 12; // Visual-only first-draw threshold.
static constexpr int  DEV_AXIS_SHRINK_DELAY_MS = 2500;  // Delay contraction; expansion remains immediate.

// Semantic colors for Event Scope annotations.  The dark theme intentionally
// uses luminous colors, while the light theme uses darker saturated variants
// that retain contrast against a white plot background.
static QColor EventScopeAnnotationColor(const QString& role)
{
    const bool light = ChronoPulseTheme::isLight();

    if (role == QStringLiteral("AOuter"))
        return light ? QColor(0x087A4E) : QColor(0x0DFFB8);
    if (role == QStringLiteral("AInner"))
        return light ? QColor(0x045C3A) : QColor(0xC9FFE9);
    if (role == QStringLiteral("ALine"))
        return light ? QColor(0x087A4E) : QColor(0x4DFFB8);
    if (role == QStringLiteral("AText"))
        return light ? QColor(0x045C3A) : QColor(0xC9FFE9);
    if (role == QStringLiteral("COuter"))
        return ChronoPulsePlotColors::Magenta;
    if (role == QStringLiteral("CInner"))
        return light ? QColor(0x7A164C) : QColor(0xFFD1EF);
    if (role == QStringLiteral("CLine"))
        return ChronoPulsePlotColors::Magenta;
    if (role == QStringLiteral("CText"))
        return light ? QColor(0x7A164C) : QColor(0xFFD1EF);

    return ChronoPulsePlotColors::TextPrimary;
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    QDir temp;
    qRegisterMetaType<AudioOutputMode>("AudioOutputMode");
    connect(&mDevices, &QMediaDevices::audioInputsChanged, this, &MainWindow::InputDevicesChanged);
    connect(&mDevices, &QMediaDevices::audioOutputsChanged, this, &MainWindow::LoadAudioDevices);
    mCurrentDir = QDir::current();
    temp=mCurrentDir;
    temp.cd("../../TimeGrapherTestFilesWeishiMic");
    if (temp.exists()) mCurrentDir=temp;
    mCurrentSamplesPerSecond=48000;
    mLiftAngle=52;
    mLocalGraphTicks=0;
    mEventScopeHaveSyncData=false;
    mLocal_A_Event_Count=0;

    mBackgroundLastFPS=0.0;
    mBackgroundLastSPF=0.0;
    mBackgroundLastSPS=0.0;

    ui->setupUi(this);

    connect(ui->RestoreAnalysisDefaultsPushButton, &QPushButton::clicked,
            this, &MainWindow::RestoreAnalysisParameterDefaults);
    connect(ui->RestoreSimulationDefaultsPushButton, &QPushButton::clicked,
            this, &MainWindow::RestoreSimulationParameterDefaults);
    connect(ui->RestoreMiscDefaultsPushButton, &QPushButton::clicked,
            this, &MainWindow::RestoreMiscParameterDefaults);

    ui->MicrophoneEnhancementsModeComboBox->setItemData(
        MICROPHONE_EFFECTS_OFF_INDEX, false);
    ui->MicrophoneEnhancementsModeComboBox->setItemData(
        MICROPHONE_EFFECTS_WINDOWS_INDEX, true);

    // Both widgets remain in the shared .ui so non-Windows builds retain the
    // established checkbox. BindSelectedMicrophoneControls() reveals only the
    // control for the current platform after it maps a real input endpoint.
    ui->MicrophoneEnhancementsCheckBox->setVisible(false);
    ui->MicrophoneEnhancementsModeLabel->setVisible(false);
    ui->MicrophoneEnhancementsModeComboBox->setVisible(false);

    // The unchecked Designer value is the first-run/default state. DeferredInit
    // may later restore an explicit database-backed preference; until then the
    // runtime filter mirrors the safe Off default.
    mElectricalNoiseFilter.setEnabled(
        ui->ElectricalNoiseFilterCheckBox->isChecked());
    connect(ui->ElectricalNoiseFilterCheckBox, &QCheckBox::toggled, this,
            [this](bool enabled)
            {
                mElectricalNoiseFilter.setEnabled(enabled);
                statusBar()->showMessage(
                    enabled
                        ? QStringLiteral(
                              "Electrical noise filtering will be applied to analysis audio")
                        : QStringLiteral("Electrical noise filtering disabled"),
                    3500);
            });
    InitializeCombinedScope();
    InitializeLiveControlSubTabs();
    InitializeInputDeviceSubTabs();

    // Store the enum values as item data so worker behavior does not depend on
    // translated labels or the visual ordering of the three choices.
    ui->MonitorModeComboBox->setItemData(
        0, static_cast<int>(AudioOutputMode::None));
    ui->MonitorModeComboBox->setItemData(
        1, static_cast<int>(AudioOutputMode::Monitor));
    ui->MonitorModeComboBox->setItemData(
        2, static_cast<int>(AudioOutputMode::BeatTone));

    // The small lower-left header LED is event-driven. A-events are queued by
    // their source sample time and displayed after a deliberate 300 ms delay,
    // so audio buffering changes latency but not the visible beat rhythm.
    mBeatLedClock.start();
    mBeatLedSchedulerTimer.setInterval(5);
    mBeatLedSchedulerTimer.setTimerType(Qt::PreciseTimer);
    connect(&mBeatLedSchedulerTimer, &QTimer::timeout,
            this, &MainWindow::ProcessBeatIndicatorQueue);
    mBeatLedSchedulerTimer.start();
    mBeatLedOffTimer.setSingleShot(true);
    mBeatLedOffTimer.setTimerType(Qt::PreciseTimer);
    connect(&mBeatLedOffTimer, &QTimer::timeout, this, [this]()
    {
        SetBeatLedBright(false);
    });
    ResetBeatIndicator();

    // Keep the About tab version synchronized with ChronoPulseVersion through
    // the same compile-time value used by the splash screen and installers.
    ui->AboutVersionLabel->setText(
        tr("Version %1").arg(QLatin1String(CHRONOPULSE_SPLASH_VERSION)));

    // The compact header slider is a second view of the Input Device
    // microphone-gain control.  It never owns a separate value: either slider
    // updates the other immediately, and the existing Input Device handler
    // remains the single path that applies and persists microphone gain.
    ui->QuickMicrophoneGainSlider->setRange(
        ui->MicrophoneGainHorizontalSlider->minimum(),
        ui->MicrophoneGainHorizontalSlider->maximum());
    ui->QuickMicrophoneGainSlider->setSingleStep(
        ui->MicrophoneGainHorizontalSlider->singleStep());
    ui->QuickMicrophoneGainSlider->setPageStep(
        ui->MicrophoneGainHorizontalSlider->pageStep());
    ui->BrandNameLabel->installEventFilter(this);
    ui->BrandNameLabel->setCursor(Qt::PointingHandCursor);
    ui->BrandNameLabel->setToolTip(QStringLiteral(
        "Click to adjust microphone gain."));

    // The BPH and lift-angle values in the main measurement dashboard are
    // direct shortcuts to their existing Watch Settings controls.  The popup
    // never owns a second setting: selecting a value changes the combo/spin
    // box, which keeps persistence and all analysis configuration on the
    // established code paths.
    ui->BPHValueLabel->installEventFilter(this);
    ui->BPHValueLabel->setCursor(Qt::PointingHandCursor);
    ui->BPHValueLabel->setToolTip(QStringLiteral(
        "Auto shows the last automatically detected BPH. Manual always "
        "shows the configured BPH. Click to change the mode or value."));
    ui->LiftAngleValueLabel->installEventFilter(this);
    ui->LiftAngleValueLabel->setCursor(Qt::PointingHandCursor);
    ui->LiftAngleValueLabel->setToolTip(QStringLiteral(
        "Click to select the lift angle."));

    // Make the trust help discoverable before the first detector result arrives.
    // UpdateLiveMeasurementDisplay() replaces these neutral explanations with
    // state-specific details as soon as measurement confidence is available.
    const chrono::Result initialTrustResult{};
    ApplyTrustHintToMeasurement(QStringLiteral("RateValueLabel"),
                                QStringLiteral("RateTrustBadge"),
                                RateTrustHint(TrustState::None, initialTrustResult));
    ApplyTrustHintToMeasurement(QStringLiteral("BeatErrorValueLabel"),
                                QStringLiteral("BeatErrorTrustBadge"),
                                BeatErrorTrustHint(TrustState::None, initialTrustResult));
    ApplyTrustHintToMeasurement(QStringLiteral("AmplitudeValueLabel"),
                                QStringLiteral("AmplitudeTrustBadge"),
                                AmplitudeTrustHint(TrustState::None, initialTrustResult));

    // The balance-wheel logo cycles the same exclusive audio-output selector
    // used by the Monitor tab: None -> Monitor -> Beat Tone -> None. Keeping
    // both controls on one path prevents the header shortcut and workers from
    // ever drifting out of synchronization.
    ui->BrandLogoLabel->installEventFilter(this);
    ui->BrandLogoLabel->setCursor(Qt::PointingHandCursor);
    UpdateMonitorLogoToolTip();

    // The three compact mode indicators are direct selectors, not a separate
    // mode control.  Their clicks are routed to ModeComboBox so the existing
    // availability checks, mode-change signal, and indicator styling remain
    // the single source of truth.
    const auto configureHeaderModeLabel = [this](QLabel* label,
                                                  const QString& modeName)
    {
        if (!label)
            return;
        label->installEventFilter(this);
        label->setCursor(Qt::PointingHandCursor);
        label->setToolTip(
            tr("Click to select %1 mode while paused.").arg(modeName));
    };
    configureHeaderModeLabel(ui->ModeLiveStatusLabel, QStringLiteral("Live"));
    configureHeaderModeLabel(ui->ModePlaybackStatusLabel,
                             QStringLiteral("Playback"));
    configureHeaderModeLabel(ui->ModeSimulationStatusLabel,
                             QStringLiteral("Simulator"));

    connect(ui->QuickMicrophoneGainSlider,
            &QSlider::valueChanged,
            this,
            [this](int position)
            {
                if (ui->MicrophoneGainHorizontalSlider->value() != position)
                    ui->MicrophoneGainHorizontalSlider->setValue(position);
            });
    connect(ui->MicrophoneGainHorizontalSlider,
            &QSlider::valueChanged,
            this,
            [this](int)
            {
                SynchronizeQuickMicrophoneGainSlider();
            });
    connect(ui->QuickMicrophoneGainSlider,
            &QSlider::sliderReleased,
            this,
            [this]()
            {
                SetQuickMicrophoneGainVisible(false);
            });
    ui->RateScopeExportImageButton->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    connect(ui->RateScopeExportImageButton,
            &QPushButton::clicked,
            this,
            &MainWindow::ExportRateScopeImage);
    ui->EventScopeExportImageButton->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    connect(ui->EventScopeExportImageButton,
            &QPushButton::clicked,
            this,
            &MainWindow::ExportEventScopeImage);
    ui->BeatScopeExportImageButton->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    connect(ui->BeatScopeExportImageButton,
            &QPushButton::clicked,
            this,
            &MainWindow::ExportBeatScopeImage);
    ui->SoundScopeExportImageButton->setObjectName(QStringLiteral("WatchAnalysisPrimaryButton"));
    connect(ui->SoundScopeExportImageButton,
            &QPushButton::clicked,
            this,
            &MainWindow::ExportSoundScopeImage);

    // Establish platform defaults before database-backed preferences are
    // restored in DeferredInit().  Stored gains replace these values.
    ui->StreamGainHorizontalSlider->setValue(qRound(
        DEFAULT_STREAM_GAIN * ui->StreamGainHorizontalSlider->maximum()));
    ui->MicrophoneGainHorizontalSlider->setValue(qRound(
        DEFAULT_MICROPHONE_GAIN * ui->MicrophoneGainHorizontalSlider->maximum()));
    ui->MonitorModeComboBox->setCurrentIndex(0);
    ui->OutputGainHorizontalSlider->setValue(200);
    UpdateGainLevelLabels();
    InitializeThemeSelector();
    RestoreMiscParameterDefaults();

    // MainWindow.ui is the single source of truth for the 1280 x 750 minimum
    // size and unrestricted maximum size. Resize handling remains disabled
    // until DeferredInit(), which Main.cpp invokes after the window is shown.
    if (statusBar())
        statusBar()->setSizeGripEnabled(true);

    ConfigureBrandHeaderAndMeasurementIcons();

    // Startup default for the right-rail watch-position set.  Position-set
    // membership is defined centrally in PositionSetDefinition.h.
    mStartupPositionMode = 6;
    InitializeRightRailAndPositionControls();

    ChronoPulseTheme::applyTheme(ChronoPulseTheme::Mode::Dark);
    ChronoPulseTheme::polishMainWindow(this);
    InitializeDeviationDisplay();
    InitializeWatchRecords();
    InitializeVisibleTabsSettings();

    // Re-apply the compact position layout after the stylesheet is active.
    UpdatePositionSetVisibility();

    // Optional QCustomPlot styling. Safe if these widgets exist in your .ui.
    ChronoPulseTheme::styleCustomPlot(ui->RatePlot);
    ChronoPulseTheme::styleCustomPlot(ui->EventScopePlot);
    if (mCombinedRatePlot) ChronoPulseTheme::styleCustomPlot(mCombinedRatePlot);
    if (mCombinedEventScopePlot) ChronoPulseTheme::styleCustomPlot(mCombinedEventScopePlot);
    if (ui->DeviationRatePlot) ChronoPulseTheme::styleCustomPlot(ui->DeviationRatePlot);
    if (ui->DeviationAmpPlot)  ChronoPulseTheme::styleCustomPlot(ui->DeviationAmpPlot);
    this->setWindowTitle("ChronoPulse");
#if 0
     SetWatchPosition("CD"); //<<<<<---Set current watch position here if needed
#endif
    ui->LiftAngleSpinBox->setFocusPolicy(Qt::NoFocus);

    ui->LiftAngleSpinBox->setValue(mLiftAngle);

    // See DeferredInit for continuation of initialization
    // split up so splash video runs smooth

}

void MainWindow::InitializeCombinedScope(void)
{
    if (!ui || !ui->GraphicsTabWidget || mCombinedScopeTab)
        return;

    mCombinedScopeTab = new QWidget(ui->GraphicsTabWidget);
    mCombinedScopeTab->setObjectName(QStringLiteral("CombinedScopeTab"));

    auto* rootLayout = new QVBoxLayout(mCombinedScopeTab);
    rootLayout->setContentsMargins(10, 10, 10, 8);
    rootLayout->setSpacing(6);

    auto* splitter = new QSplitter(Qt::Vertical, mCombinedScopeTab);
    splitter->setObjectName(QStringLiteral("CombinedScopeSplitter"));
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(6);

    mCombinedRatePlot = new QCustomPlot(splitter);
    mCombinedRatePlot->setObjectName(QStringLiteral("CombinedRatePlot"));
    mCombinedRatePlot->setMinimumHeight(180);
    mCombinedRatePlot->setSizePolicy(QSizePolicy::Expanding,
                                     QSizePolicy::Expanding);

    mCombinedEventScopePlot = new QCustomPlot(splitter);
    mCombinedEventScopePlot->setObjectName(
        QStringLiteral("CombinedEventScopePlot"));
    mCombinedEventScopePlot->setMinimumHeight(180);
    mCombinedEventScopePlot->setSizePolicy(QSizePolicy::Expanding,
                                           QSizePolicy::Expanding);

    splitter->addWidget(mCombinedRatePlot);
    splitter->addWidget(mCombinedEventScopePlot);
    splitter->setStretchFactor(0, 1);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes(QList<int>{260, 260});
    rootLayout->addWidget(splitter, 1);

    auto* controlsLayout = new QHBoxLayout;
    controlsLayout->setContentsMargins(0, 0, 0, 0);
    controlsLayout->setSpacing(10);

    auto* beatsLabel = new QLabel(
        QStringLiteral("# of Beats (once synced):"), mCombinedScopeTab);
    QFont controlFont = beatsLabel->font();
    controlFont.setBold(true);
    beatsLabel->setFont(controlFont);
    controlsLayout->addWidget(beatsLabel);

    mCombinedScopeScaleSpinBox = new QSpinBox(mCombinedScopeTab);
    mCombinedScopeScaleSpinBox->setObjectName(
        QStringLiteral("CombinedScopeScaleSpinBox"));
    mCombinedScopeScaleSpinBox->setRange(
        ui->ScopeScaleSpinBox->minimum(),
        ui->ScopeScaleSpinBox->maximum());
    mCombinedScopeScaleSpinBox->setValue(ui->ScopeScaleSpinBox->value());
    mCombinedScopeScaleSpinBox->setFixedWidth(100);
    controlsLayout->addWidget(mCombinedScopeScaleSpinBox);

    mCombinedEventShowAtoATimeCheckBox = new QCheckBox(
        QStringLiteral("Show A to A Times"), mCombinedScopeTab);
    mCombinedEventShowAtoATimeCheckBox->setObjectName(
        QStringLiteral("CombinedEventShowAtoATimeCheckBox"));
    mCombinedEventShowAtoATimeCheckBox->setFont(controlFont);
    mCombinedEventShowAtoATimeCheckBox->setChecked(
        ui->EventShowAtoATimeCheckBox->isChecked());
    controlsLayout->addWidget(mCombinedEventShowAtoATimeCheckBox);

    mCombinedEventShowAtoCTimeCheckBox = new QCheckBox(
        QStringLiteral("Show A to C Times"), mCombinedScopeTab);
    mCombinedEventShowAtoCTimeCheckBox->setObjectName(
        QStringLiteral("CombinedEventShowAtoCTimeCheckBox"));
    mCombinedEventShowAtoCTimeCheckBox->setFont(controlFont);
    mCombinedEventShowAtoCTimeCheckBox->setChecked(
        ui->EventShowAtoCTimeCheckBox->isChecked());
    controlsLayout->addWidget(mCombinedEventShowAtoCTimeCheckBox);

    controlsLayout->addStretch(1);

    mCombinedScopeExportImageButton = new QPushButton(
        QStringLiteral("Export Image"), mCombinedScopeTab);
    mCombinedScopeExportImageButton->setObjectName(
        QStringLiteral("WatchAnalysisPrimaryButton"));
    mCombinedScopeExportImageButton->setFixedSize(132, 28);
    controlsLayout->addWidget(mCombinedScopeExportImageButton);
    rootLayout->addLayout(controlsLayout);

    const int eventScopeIndex =
        ui->GraphicsTabWidget->indexOf(ui->EventScopeTab);
    const int combinedIndex = eventScopeIndex >= 0
        ? ui->GraphicsTabWidget->insertTab(
              eventScopeIndex + 1, mCombinedScopeTab,
              QStringLiteral("Rate/Event"))
        : ui->GraphicsTabWidget->addTab(
              mCombinedScopeTab, QStringLiteral("Rate/Event"));
    ui->GraphicsTabWidget->setTabToolTip(
        combinedIndex,
        QStringLiteral("View Rate Scope and Event Scope at the same time."));

    // Both control rows are views of the same settings. Changes on either tab
    // immediately update the original Event Scope controls, which remain the
    // single source used by processing and preference persistence.
    const auto connectSpinBoxes = [](QSpinBox* source, QSpinBox* target)
    {
        QObject::connect(source, qOverload<int>(&QSpinBox::valueChanged),
                         target, [target](int value)
        {
            target->setValue(value);
        });
    };
    connectSpinBoxes(ui->ScopeScaleSpinBox, mCombinedScopeScaleSpinBox);
    connectSpinBoxes(mCombinedScopeScaleSpinBox, ui->ScopeScaleSpinBox);

    const auto connectCheckBoxes = [](QCheckBox* source, QCheckBox* target)
    {
        QObject::connect(source, &QCheckBox::toggled,
                         target, [target](bool checked)
        {
            target->setChecked(checked);
        });
    };
    connectCheckBoxes(ui->EventShowAtoATimeCheckBox,
                      mCombinedEventShowAtoATimeCheckBox);
    connectCheckBoxes(mCombinedEventShowAtoATimeCheckBox,
                      ui->EventShowAtoATimeCheckBox);
    connectCheckBoxes(ui->EventShowAtoCTimeCheckBox,
                      mCombinedEventShowAtoCTimeCheckBox);
    connectCheckBoxes(mCombinedEventShowAtoCTimeCheckBox,
                      ui->EventShowAtoCTimeCheckBox);

    connect(mCombinedScopeExportImageButton, &QPushButton::clicked,
            this, &MainWindow::ExportCombinedScopeImage);
    connect(ui->GraphicsTabWidget, &QTabWidget::currentChanged,
            this, [this](int index)
    {
        if (!mCombinedScopeTab
            || ui->GraphicsTabWidget->widget(index) != mCombinedScopeTab.data())
        {
            return;
        }

        // Hidden plots intentionally skip queued replots during acquisition.
        // Refresh their paint buffers immediately when Combined is selected,
        // including when the measurement is paused.
        if (mCombinedRatePlot)
            mCombinedRatePlot->replot(QCustomPlot::rpQueuedReplot);
        if (mCombinedEventScopePlot)
            mCombinedEventScopePlot->replot(QCustomPlot::rpQueuedReplot);
    });
}

QList<QCustomPlot*> MainWindow::RateScopePlots(void) const
{
    QList<QCustomPlot*> plots;
    if (ui && ui->RatePlot)
        plots.append(ui->RatePlot);
    if (mCombinedRatePlot)
        plots.append(mCombinedRatePlot.data());
    return plots;
}

QList<QCustomPlot*> MainWindow::EventScopePlots(void) const
{
    QList<QCustomPlot*> plots;
    if (ui && ui->EventScopePlot)
        plots.append(ui->EventScopePlot);
    if (mCombinedEventScopePlot)
        plots.append(mCombinedEventScopePlot.data());
    return plots;
}

void MainWindow::InitializeLiveControlSubTabs(void)
{
    if (!ui || !ui->LiveControlSubTabWidget || mLiveControlSubTabWidget)
        return;

    // The nested Live Setup / Playback Calibration interface is authored in
    // MainWindow.ui. MainWindow only retains integration pointers and controls
    // playback-tab visibility.
    mLiveControlSubTabWidget = ui->LiveControlSubTabWidget;
    mPlaybackCalibrationWidget = ui->PlaybackCalibrationPage;
    mPlaybackCalibrationTabIndex = mLiveControlSubTabWidget->indexOf(
        mPlaybackCalibrationWidget);

    UpdatePlaybackCalibrationUi();
}

void MainWindow::LoadPlaybackCalibrationForRecording(
    const QString& recordingPath)
{
    mPlaybackRecordingPath = recordingPath;
    mPlaybackCalibration = RecordingCalibrationSidecar::load(
        recordingPath, mCurrentSamplesPerSecond);
    UpdatePlaybackCalibrationUi();

    switch (mPlaybackCalibration.status)
    {
    case RecordingCalibrationLoadStatus::ValidCalibrated:
        statusBar()->showMessage(
            QStringLiteral("Recording calibration loaded from %1")
                .arg(QFileInfo(mPlaybackCalibration.sidecarPath).fileName()),
            4500);
        break;
    case RecordingCalibrationLoadStatus::ValidNominal:
        statusBar()->showMessage(
            QStringLiteral("The recording sidecar confirms nominal-rate playback."),
            4500);
        break;
    case RecordingCalibrationLoadStatus::Missing:
    case RecordingCalibrationLoadStatus::Invalid:
        statusBar()->showMessage(mPlaybackCalibration.error, 8000);
        break;
    case RecordingCalibrationLoadStatus::NotChecked:
        break;
    }
}

void MainWindow::UpdatePlaybackCalibrationUi(void)
{
    if (!mLiveControlSubTabWidget
        || mPlaybackCalibrationTabIndex < 0
        || !mPlaybackCalibrationWidget)
        return;

    const bool playbackMode = ui && ui->ModeComboBox
        && ui->ModeComboBox->currentText() == ModeStrings[PLAYBACK];
    if (!playbackMode
        && mLiveControlSubTabWidget->currentIndex()
            == mPlaybackCalibrationTabIndex)
    {
        mLiveControlSubTabWidget->setCurrentIndex(0);
    }
    mLiveControlSubTabWidget->setTabVisible(
        mPlaybackCalibrationTabIndex, playbackMode);
    mLiveControlSubTabWidget->setTabEnabled(
        mPlaybackCalibrationTabIndex, playbackMode);

    mPlaybackCalibrationWidget->setResult(
        mPlaybackRecordingPath,
        mPlaybackCalibration,
        mCurrentSamplesPerSecond);
}

void MainWindow::CreateLiveRecordingCalibrationSidecar(
    const QString& recordingPath)
{
    mActiveRecordingPath.clear();
    mActiveRecordingCalibration = RecordingCalibrationData{};
    mActiveRecordingHasSidecar = false;

    if (!ui || ui->ModeComboBox->currentText() != ModeStrings[LIVE])
        return;

    mActiveRecordingPath = recordingPath;
    mActiveRecordingHasSidecar = true;

    RecordingCalibrationData data;
    data.nominalSampleRateHz = mCurrentSamplesPerSecond;
    data.channels = 1;
    data.sampleFormat = QStringLiteral("Float32");
    data.recordingStartedUtc =
        QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);

    const QAudioDevice device = ui->InputDeviceComboBox
        ->currentData().value<QAudioDevice>();
    data.audioDeviceDescription =
        ui->InputDeviceComboBox->currentText().trimmed();
    if (data.audioDeviceDescription.isEmpty())
        data.audioDeviceDescription = InputDeviceDisplayName(device);
    data.audioDeviceId = device.id();

    const AudioCalibrationRecord calibration = mAudioCalibrationController
        ? mAudioCalibrationController->selectedCalibration()
        : AudioCalibrationRecord{};
    data.calibrationApplied = calibration.valid
        && calibration.enabled
        && std::isfinite(calibration.measuredSampleRate)
        && calibration.measuredSampleRate > 0.0;
    data.measuredSampleRateHz = data.calibrationApplied
        ? calibration.measuredSampleRate
        : static_cast<double>(mCurrentSamplesPerSecond);
    data.clockErrorPpm = data.calibrationApplied
        ? AudioCalibrationUnits::sampleRateErrorPpm(
              data.measuredSampleRateHz,
              static_cast<double>(data.nominalSampleRateHz))
        : 0.0;
    data.hasStatistical95Interval = data.calibrationApplied
        && calibration.hasStatistical95Interval;
    data.statistical95Ppm = data.hasStatistical95Interval
        ? calibration.statistical95Ppm : 0.0;
    data.statisticalDegreesOfFreedom = data.hasStatistical95Interval
        ? calibration.statisticalDegreesOfFreedom : 0;
    data.hasNetworkAllowance = data.calibrationApplied
        && (calibration.qualifiedNetworkEndpointCount > 0
            || (calibration.legacyWithoutStabilityAnalysis
                && calibration.networkUncertaintyFloorPpm > 0.0));
    data.networkAllowancePpm = data.hasNetworkAllowance
        ? calibration.networkUncertaintyFloorPpm : 0.0;
    data.hasTemporalStability = data.calibrationApplied
        && calibration.hasTemporalStability;
    data.temporalStabilityPpm = data.hasTemporalStability
        ? calibration.temporalStabilityPpm : 0.0;
    data.temporalStabilityResolutionPpm = data.hasTemporalStability
        ? calibration.temporalStabilityResolutionPpm : 0.0;
    data.hasProviderAgreement = data.calibrationApplied
        && calibration.hasEndpointAgreement;
    data.providerAgreementPpm = data.hasProviderAgreement
        ? calibration.endpointAgreementPpm : 0.0;
    data.providerAgreementResolutionPpm = data.hasProviderAgreement
        ? calibration.endpointAgreementResolutionPpm : 0.0;
    data.qualifiedIndependentProviders = data.calibrationApplied
        ? calibration.qualifiedIndependentProviders : 0;
    data.observedIndependentProviders = data.calibrationApplied
        ? calibration.observedIndependentProviders : 0;
    data.endpointReplacementCount = data.calibrationApplied
        ? calibration.endpointReplacementCount : 0;
    data.legacyWithoutStabilityAnalysis = data.calibrationApplied
        && calibration.legacyWithoutStabilityAnalysis;
    data.calibrationId = data.calibrationApplied
        ? calibration.calibrationId : QString();
    data.calibrationApplicationVersion = data.calibrationApplied
        ? calibration.applicationVersion : QString();
    data.uncertaintyPpm = data.calibrationApplied
        ? calibration.uncertaintyPpm : 0.0;
    data.qualityGrade = data.calibrationApplied
        ? calibration.qualityGrade : AudioCalibrationGrade::Unavailable;
    data.qualityScore = data.calibrationApplied
        ? calibration.qualityScore : -1;
    data.calibrationMethod = data.calibrationApplied
        ? calibration.method : QString();
    data.calibrationDateUtc = data.calibrationApplied
        ? calibration.calibratedUtc : QString();
    data.calibrationDurationSeconds = data.calibrationApplied
        ? calibration.durationSeconds : 0;
    if (!data.calibrationApplied) {
        data.noCalibrationReason = QStringLiteral(
            "No matching enabled sound-card calibration was active when the Live recording started.");
    }

    mActiveRecordingCalibration = data;

    QString error;
    if (!RecordingCalibrationSidecar::write(
            mActiveRecordingPath, mActiveRecordingCalibration, &error))
    {
        qWarning() << "Unable to write recording calibration sidecar:" << error;
        statusBar()->showMessage(
            QStringLiteral("WAV recording started, but its .cal sidecar could not be written: %1")
                .arg(error),
            8000);
    }
}

void MainWindow::FinalizeLiveRecordingCalibrationSidecar(void)
{
    if (!mActiveRecordingHasSidecar || mActiveRecordingPath.isEmpty())
        return;

    mActiveRecordingCalibration.recordingSizeBytes =
        QFileInfo(mActiveRecordingPath).size();

    QString error;
    if (!RecordingCalibrationSidecar::write(
            mActiveRecordingPath, mActiveRecordingCalibration, &error))
    {
        qWarning() << "Unable to finalize recording calibration sidecar:" << error;
        if (statusBar()) {
            statusBar()->showMessage(
                QStringLiteral("The WAV was saved, but its .cal sidecar could not be finalized: %1")
                    .arg(error),
                8000);
        }
    }

    mActiveRecordingPath.clear();
    mActiveRecordingCalibration = RecordingCalibrationData{};
    mActiveRecordingHasSidecar = false;
}

void MainWindow::InitializeInputDeviceSubTabs(void)
{
    if (!ui || !ui->InputDeviceSubTabWidget || mInputDeviceSubTabWidget)
        return;

    // The Input Setup / Calibration tab hierarchy and both page layouts are
    // defined in MainWindow.ui. The controller owns behavior and persistence.
    mInputDeviceSubTabWidget = ui->InputDeviceSubTabWidget;
    mAudioCalibrationWidget = ui->AudioClockCalibrationPage;

    // MainWindow owns the controller through unique_ptr. Do not also parent it
    // as a QObject child; using one ownership model keeps destruction explicit.
    mAudioCalibrationController = std::make_unique<AudioCalibrationController>(
        mAudioCalibrationWidget, &mWatchDatabase, nullptr);
    connect(mAudioCalibrationController.get(),
            &AudioCalibrationController::runningChanged,
            this, [this](bool running) {
                // MainWindow only arbitrates the shared physical input device
                // and normal measurement controls.
                ui->InputSetupFrame->setEnabled(!running);
                if (running) {
                    ui->StartPushButton->setEnabled(false);
                    ui->ModeComboBox->setEnabled(false);
                } else {
                    UpdateAudioCalibrationHostState();
                }
            });
    connect(mAudioCalibrationController.get(),
            &AudioCalibrationController::requestReloadAudioDevices,
            this, &MainWindow::LoadAudioDevices);
    UpdateAudioCalibrationHostState();
}

void MainWindow::RefreshAudioCalibrationSelection(void)
{
    if (!mAudioCalibrationController || !ui)
        return;

    const QAudioDevice device = ui->InputDeviceComboBox
        ? ui->InputDeviceComboBox->currentData().value<QAudioDevice>()
        : QAudioDevice();
    bool rateOk = false;
    const int nominalRate = ui->SampleRatesComboBox
        ? ui->SampleRatesComboBox->currentData().toInt(&rateOk) : 0;
    QString displayName = ui->InputDeviceComboBox
        ? ui->InputDeviceComboBox->currentText().trimmed() : QString();
    if (displayName.isEmpty() && !device.isNull())
        displayName = InputDeviceDisplayName(device);

    mAudioCalibrationController->setSelection(
        device, displayName, rateOk ? nominalRate : 0);
    UpdateAudioCalibrationHostState();
}

void MainWindow::UpdateAudioCalibrationHostState(void)
{
    if (!mAudioCalibrationController || !ui)
        return;

    const bool measurementIdle =
        mWorkerSessionState == WorkerSessionState::Idle
        && mMeasurementTimingPhase == MeasurementTimingPhase::Idle
        && !mUiRunMode;
    mAudioCalibrationController->setHostIdle(measurementIdle);

    if (!mAudioCalibrationController->isRunning()) {
        ui->InputSetupFrame->setEnabled(true);
        if (measurementIdle) {
            ui->StartPushButton->setEnabled(!mWorkerShutdownFailed);
            ui->ModeComboBox->setEnabled(true);
        }
    }
}

double MainWindow::EffectiveSampleRate(void) const
{
    if (!ui || mCurrentSamplesPerSecond <= 0)
        return 48000.0;

    const QString mode = ui->ModeComboBox
        ? ui->ModeComboBox->currentText() : QString();

    if (mode == ModeStrings[LIVE] && mAudioCalibrationController) {
        const AudioCalibrationRecord& calibration =
            mAudioCalibrationController->selectedCalibration();
        if (calibration.valid
            && calibration.enabled
            && std::isfinite(calibration.measuredSampleRate)
            && calibration.measuredSampleRate > 0.0)
        {
            return calibration.measuredSampleRate;
        }
    }

    // Playback calibration belongs to the file that created the samples, not
    // to the input device currently attached to this computer. Only a valid,
    // calibrated recording sidecar can replace the WAV header's nominal rate.
    if (mode == ModeStrings[PLAYBACK]
        && mPlaybackCalibration.status
            == RecordingCalibrationLoadStatus::ValidCalibrated
        && mPlaybackCalibration.data.calibrationApplied
        && std::isfinite(mPlaybackCalibration.data.measuredSampleRateHz)
        && mPlaybackCalibration.data.measuredSampleRateHz > 0.0)
    {
        return mPlaybackCalibration.data.measuredSampleRateHz;
    }

    return static_cast<double>(mCurrentSamplesPerSecond);
}


void MainWindow::DeferredInit(void)
{
    // Main.cpp invokes this on the first event-loop turn after show(). Apply the
    // exact designer baseline plus any window growth before image buffers and
    // graphs read their startup dimensions.
    mResizeHandlingEnabled = true;
    ApplyResizableGeometry();
    ui->SoundScope->CreateImage();

    LoadIntegrationTimes();
    LoadMeasurementTimingOptions();
    RestoreAnalysisParameterDefaults();
    LoadBPH();
    PopulateSimSampleRates(ui->SimSampleRatesComboBox);
    LoadSimBPH();
    LoadSimArchetype();
    RestoreSimulationParameterDefaults();

    // Restore database-backed UI preferences only after their combo boxes have
    // been populated.  Connecting the save handlers afterwards prevents the
    // population/default-selection signals from overwriting stored values.
    LoadPersistentUiSettings();
    ConnectPersistentUiSettings();
    if (mAudioCalibrationController)
        mAudioCalibrationController->loadPreferences();
    RefreshAudioCalibrationSelection();

    SetMeasurementTimerVisible(false);

    CreateEvents();

    // No-data watchdog: a wall-clock timer that declares NO DATA when no A or
    // C events have arrived for NO_DATA_TIMEOUT_MS. The engine stays pure (no
    // timer); this lives in the Qt layer and keys off RAW event arrivals, so
    // it trips on true silence regardless of engine state.
    mEventClock.start();
    mLastEventMs = mEventClock.elapsed();
    mNoDataTimer.setInterval(NO_DATA_CHECK_MS);
    connect(&mNoDataTimer, &QTimer::timeout, this, &MainWindow::CheckForNoData);

    mRunSleepStatusLabel = new QLabel(statusBar());
    statusBar()->addPermanentWidget(mRunSleepStatusLabel);
    mRunSleepStatusLabel->hide();
    // Explicit quit cleanup also covers exit paths that leave the MainWindow
    // alive until after the event loop stops. The RAII member is the backstop.
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() {
        if (mPowerReserveWidget) mPowerReserveWidget->shutdown();
        mRunSleepInhibitor.release();
    });

    mMeasurementTimingTimer.setInterval(100);
    mMeasurementTimingTimer.setTimerType(Qt::PreciseTimer);
    connect(&mMeasurementTimingTimer, &QTimer::timeout,
            this, &MainWindow::UpdateMeasurementTiming);

    // Install the cross-platform microphone callbacks before selecting the
    // startup device. LoadAudioDevices() explicitly configures the selected
    // endpoint, so the gain/AGC/enhancements widgets and hardware are in sync
    // before the first Live run begins.
    MicrophoneControlInit();
    LoadAudioDevices();

    CreateGraphs();
    UpdateLiveMeasurementDisplay();
}
MainWindow::~MainWindow()
{
    // Prevent every remaining asynchronous source from scheduling more UI work
    // before any state it could reference is released.
    mShuttingDown = true;
    if (mPowerReserveWidget) mPowerReserveWidget->shutdown();
    mMeasurementTimingTimer.stop();
    QObject::disconnect(&mMeasurementTimingTimer, nullptr, this, nullptr);
    mNoDataTimer.stop();
    QObject::disconnect(&mNoDataTimer, nullptr, this, nullptr);
    if (mAudioCalibrationController)
        mAudioCalibrationController->shutdownAndWait(5000);
    QObject::disconnect(&mDevices, nullptr, this, nullptr);
    SetMicrophoneCallbackContext(nullptr);
    ReleaseMicrophone();

    // Stop is bounded: it requests cooperative termination and joins the
    // active thread within fixed deadlines.  A pathologically stuck operating-
    // system backend is isolated with its buffer retained, so shutdown cannot
    // wait forever or release memory the worker may still access.
    StopWorkerSession(false);

    // Settling has no worker, so worker shutdown alone cannot release its lock.
    mRunSleepInhibitor.release();

    // A normally stopped worker can no longer reach these resources.  A stuck
    // worker has already been detached with its own retained circular buffer.
    // close() patches the final WAV sizes before releasing the writer.
    AudioCloseCheck();
    DeleteDectectors();
    mRawAudio.reset(); // also covers a partially constructed session

    Q_ASSERT(mWorkerSessionState == WorkerSessionState::Idle);
    Q_ASSERT(mWorkerSessionKind == WorkerSessionKind::None);
    Q_ASSERT(mWorkerThread.isNull());
    Q_ASSERT(mAudioWorker.isNull());
    Q_ASSERT(mPlaybackWorker.isNull());
    Q_ASSERT(mSimWorker.isNull());
    Q_ASSERT(!mRawAudio);
    Q_ASSERT(!mWavWriter);
    Q_ASSERT(!mInputBlock);
    Q_ASSERT(!mCtx);

    delete ui;
    ui = nullptr;
}



void MainWindow::InputDevicesChanged(void)
{
    if (mAudioCalibrationController
        && mAudioCalibrationController->isRunning())
    {
        // Any endpoint-list change can mean the calibrated device disappeared,
        // re-enumerated, or changed format. Cancel instead of silently carrying
        // the old device/rate snapshot through an overnight run.
        mAudioCalibrationController->cancelBecause(QStringLiteral(
            "Audio devices changed; calibration was canceled."));
        return;
    }

    bool preserveIdleInputSelection = false;

    // Windows can emit audioInputsChanged when endpoint properties change,
    // even though no microphone was added or removed. Exact identity equality
    // means there is nothing to rebuild. If only opaque endpoint IDs changed
    // while the same logical device multiset remains, preserve the
    // current input through that Windows re-enumeration. A real addition or
    // removal must instead rerun the established preferred-device order.
    if (!mInputDeviceSelectionLocked) {
        const auto identity = [](const QAudioDevice& device) {
            if (!device.id().isEmpty())
                return QByteArrayLiteral("id:") + device.id();
            return QByteArrayLiteral("description:")
                + device.description().toUtf8();
        };

        QList<QByteArray> displayedInputs;
        displayedInputs.reserve(ui->InputDeviceComboBox->count());
        for (int i = 0; i < ui->InputDeviceComboBox->count(); ++i) {
            const QAudioDevice device =
                ui->InputDeviceComboBox->itemData(i).value<QAudioDevice>();
            if (!device.isNull())
                displayedInputs.append(identity(device));
        }

        QList<QByteArray> availableInputs;
        const QList<QAudioDevice> inputs = QMediaDevices::audioInputs();
        availableInputs.reserve(inputs.size());
        for (const QAudioDevice& device : inputs)
            availableInputs.append(identity(device));

        std::sort(displayedInputs.begin(), displayedInputs.end());
        std::sort(availableInputs.begin(), availableInputs.end());

        if (displayedInputs == availableInputs)
            return;

        const auto logicalIdentity = [](const QAudioDevice& device) {
            return device.description().trimmed().toCaseFolded();
        };

        QStringList displayedLogicalInputs;
        displayedLogicalInputs.reserve(ui->InputDeviceComboBox->count());
        for (int i = 0; i < ui->InputDeviceComboBox->count(); ++i) {
            const QAudioDevice device =
                ui->InputDeviceComboBox->itemData(i).value<QAudioDevice>();
            if (!device.isNull())
                displayedLogicalInputs.append(logicalIdentity(device));
        }

        QStringList availableLogicalInputs;
        availableLogicalInputs.reserve(inputs.size());
        for (const QAudioDevice& device : inputs)
            availableLogicalInputs.append(logicalIdentity(device));

        std::sort(displayedLogicalInputs.begin(),
                  displayedLogicalInputs.end());
        std::sort(availableLogicalInputs.begin(),
                  availableLogicalInputs.end());

        preserveIdleInputSelection =
            displayedLogicalInputs == availableLogicalInputs;
    }

    // Capture the pre-refresh state so a microphone hot-plug can restore the
    // mode that was unavailable while the machine had no audio inputs.  This
    // is deliberately limited to an idle/paused Playback selection: adding a
    // device must never start a run or change an active Playback/Simulator run.
    const bool hadNoInputDevices =
        ui->InputDeviceComboBox->count() < 1;
    const bool wasPausedInPlayback =
        mWorkerSessionState == WorkerSessionState::Idle
        && mMeasurementTimingPhase == MeasurementTimingPhase::Idle
        && !mUiRunMode
        && ui->ModeComboBox->currentData().toInt() == PLAYBACK;

    // Do not route hot-plug discovery through QPushButton::click(): a disabled
    // button ignores click(), which previously meant that devices connected
    // during a run were never added to the list. RefreshAudioDevices()
    // preserves the locked run device while rebuilding the available-device
    // entries. While idle it preserves selection only for a same-logical-set
    // Windows re-enumeration; a real hot-plug reapplies device priority.
    RefreshAudioDevices(preserveIdleInputSelection);
    UpdateBeatIndicatorState();

    // When Live was previously unavailable because there were no microphones,
    // select it as soon as the first input appears.  Only the mode changes; the
    // application remains paused until the user presses Start.
    if (hadNoInputDevices
        && wasPausedInPlayback
        && ui->InputDeviceComboBox->count() > 0)
    {
        const int liveIndex = ui->ModeComboBox->findData(LIVE);
        if (liveIndex >= 0)
            ui->ModeComboBox->setCurrentIndex(liveIndex);
    }
}
void MainWindow::CreateGraphs(void)
{
    QFont legendFont = font();
    legendFont.setPointSize(10);
    mEventScopeRateSet = false;

    mEventScopeTicker = QSharedPointer<EventScopeTicker>(new EventScopeTicker());
    mEventScopeTicker->SetTickGoal(8.0);

    const auto configureEventPlot = [this, &legendFont](QCustomPlot* plot)
    {
        if (!plot)
            return;

        plot->setInteractions(QCP::iRangeDrag | QCP::iRangeZoom);
        plot->legend->setVisible(true);
        plot->legend->setFont(legendFont);
        plot->legend->setSelectedFont(legendFont);
        plot->legend->setSelectableParts(QCPLegend::spItems);
        plot->yAxis->setLabel(QStringLiteral("Amplitude"));
        plot->xAxis->setLabel(QStringLiteral("Time"));
        plot->yAxis->setRange(0, 0.1);
        plot->clearGraphs();
        plot->addGraph();
        plot->setPlottingHint(QCP::phFastPolylines, true);

        QPen rectifiedPen(ChronoPulsePlotColors::Cyan);
        rectifiedPen.setWidth(1);
        plot->graph(0)->setPen(rectifiedPen);
        plot->graph(0)->setName(QStringLiteral("Rectified"));

        plot->addGraph();
        QPen triggerPen(ChronoPulsePlotColors::Amber,
                        ChronoPulseTheme::isLight() ? 2.0 : 1.5,
                        Qt::DashLine);
        plot->graph(1)->setPen(triggerPen);
        plot->graph(1)->setName(QStringLiteral("Trigger"));

        plot->xAxis->setTicker(mEventScopeTicker);
        plot->xAxis->ticker()->setTickCount(10);
        plot->xAxis->setSubTicks(false);

        // Controls live below each plot, so QCustomPlot owns only its normal
        // axis margins and uses all available splitter/page height.
        plot->axisRect()->setMargins(QMargins());
        plot->axisRect()->setAutoMargins(QCP::msAll);
    };

    configureEventPlot(ui->EventScopePlot);
    configureEventPlot(mCombinedEventScopePlot);

    // The Event Scope history can exceed a million samples per graph. Share
    // those containers between the standalone and Combined views so the new
    // tab adds no second waveform history and PurgeHistory remains O(1).
    if (mCombinedEventScopePlot
        && ui->EventScopePlot->graphCount() >= 2
        && mCombinedEventScopePlot->graphCount() >= 2)
    {
        mCombinedEventScopePlot->graph(0)->setData(
            ui->EventScopePlot->graph(0)->data());
        mCombinedEventScopePlot->graph(1)->setData(
            ui->EventScopePlot->graph(1)->data());
    }

    const auto configureRatePlot = [&legendFont](QCustomPlot* plot)
    {
        if (!plot)
            return;

        plot->legend->setVisible(true);
        plot->legend->setFont(legendFont);
        plot->legend->setSelectedFont(legendFont);
        plot->legend->setSelectableParts(QCPLegend::spItems);
        plot->yAxis->setLabel(QStringLiteral("Rate Error (milliseconds)"));
        plot->yAxis->setTickLabels(true);
        plot->xAxis->setLabel(QStringLiteral("Time"));
        plot->yAxis->setRange(-ERROR_RATE_Y_SCALE, ERROR_RATE_Y_SCALE);
        plot->xAxis->setRange(0, ERROR_RATE_X_DATA_POINTS);
        plot->xAxis->setTickLabels(false);
        plot->clearGraphs();

        plot->addGraph();
        plot->graph(0)->setName(QStringLiteral("Tic Rate"));
        plot->graph(0)->setLineStyle(QCPGraph::lsNone);
        plot->graph(0)->setAntialiasedScatters(true);

        plot->addGraph();
        plot->graph(1)->setName(QStringLiteral("Toc Rate"));
        plot->graph(1)->setLineStyle(QCPGraph::lsNone);
        plot->graph(1)->setAntialiasedScatters(true);
    };

    configureRatePlot(ui->RatePlot);
    configureRatePlot(mCombinedRatePlot);
    if (mCombinedRatePlot
        && ui->RatePlot->graphCount() >= 2
        && mCombinedRatePlot->graphCount() >= 2)
    {
        mCombinedRatePlot->graph(0)->setData(
            ui->RatePlot->graph(0)->data());
        mCombinedRatePlot->graph(1)->setData(
            ui->RatePlot->graph(1)->data());
    }
    ConfigureRateScopeSeriesStyles();
}


void MainWindow::UpdateGainLevelLabels(void)
{
    if (!ui)
        return;

    const auto percentageText = [](const QSlider* slider) {
        if (!slider || slider->maximum() <= slider->minimum())
            return QStringLiteral("0.0%");

        const double normalized =
            static_cast<double>(slider->value() - slider->minimum())
            / static_cast<double>(slider->maximum() - slider->minimum());
        return QStringLiteral("%1%").arg(normalized * 100.0, 0, 'f', 1);
    };

    ui->StreamGainValueLabel->setText(
        percentageText(ui->StreamGainHorizontalSlider));

    ui->MicrophoneGainValueLabel->setText(
        ui->MicrophoneGainHorizontalSlider->isEnabled()
            ? percentageText(ui->MicrophoneGainHorizontalSlider)
            : QStringLiteral("N/A"));

    ui->OutputGainValueLabel->setText(
        percentageText(ui->OutputGainHorizontalSlider));

    SynchronizeQuickMicrophoneGainSlider();
}

bool MainWindow::MicrophoneEnhancementsUiRequestsEffects(void) const
{
#if defined(Q_OS_WIN)
    return ui->MicrophoneEnhancementsModeComboBox->isVisible()
        && ui->MicrophoneEnhancementsModeComboBox->isEnabled()
        && ui->MicrophoneEnhancementsModeComboBox->currentData().toBool();
#else
    return ui->MicrophoneEnhancementsCheckBox->isVisible()
        && ui->MicrophoneEnhancementsCheckBox->isEnabled()
        && ui->MicrophoneEnhancementsCheckBox->isChecked();
#endif
}

void MainWindow::SetMicrophoneEnhancementsUiAvailable(
    bool available,
    const QString& toolTip)
{
#if defined(Q_OS_WIN)
    // Windows 11 owns the individual effect choice (for example Voice
    // Clarity). ChronoPulse exposes only the master Off/device-effects state
    // that it can set consistently across Windows audio drivers.
    ui->MicrophoneEnhancementsCheckBox->setVisible(false);
    ui->MicrophoneEnhancementsCheckBox->setEnabled(false);
    ui->MicrophoneEnhancementsModeLabel->setVisible(available);
    ui->MicrophoneEnhancementsModeComboBox->setVisible(available);
    ui->MicrophoneEnhancementsModeComboBox->setEnabled(available);
    ui->MicrophoneEnhancementsModeLabel->setToolTip(toolTip);
    ui->MicrophoneEnhancementsModeComboBox->setToolTip(toolTip);
#else
    // Preserve the established checkbox UI and platform implementation on
    // Linux and Apple builds. The Windows selector is never shown there.
    ui->MicrophoneEnhancementsModeLabel->setVisible(false);
    ui->MicrophoneEnhancementsModeComboBox->setVisible(false);
    ui->MicrophoneEnhancementsModeComboBox->setEnabled(false);
    ui->MicrophoneEnhancementsCheckBox->setVisible(available);
    ui->MicrophoneEnhancementsCheckBox->setEnabled(available);
    ui->MicrophoneEnhancementsCheckBox->setToolTip(toolTip);
#endif
}

void MainWindow::SetMicrophoneEnhancementsUiState(bool enabled)
{
#if defined(Q_OS_WIN)
    const QSignalBlocker blocker(
        ui->MicrophoneEnhancementsModeComboBox);
    ui->MicrophoneEnhancementsModeComboBox->setCurrentIndex(
        enabled
            ? MICROPHONE_EFFECTS_WINDOWS_INDEX
            : MICROPHONE_EFFECTS_OFF_INDEX);
#else
    const QSignalBlocker blocker(ui->MicrophoneEnhancementsCheckBox);
    ui->MicrophoneEnhancementsCheckBox->setChecked(enabled);
#endif
}

/* Log-facing name for a processing-write outcome. */
static const char* MicrophoneProcessingWriteName(MicrophoneProcessingWrite write)
{
    switch (write) {
    case MicrophoneProcessingWrite::Applied:       return "applied";
    case MicrophoneProcessingWrite::Failed:        return "failed";
    case MicrophoneProcessingWrite::NotApplicable: return "not applicable";
    }

    return "unknown";
}

QString MainWindow::MicrophoneEnhancementsToolTip(bool hasEnhancements) const
{
    if (!hasEnhancements) {
        return QStringLiteral(
            "The selected input device does not expose an enhancements control.");
    }

#if defined(Q_OS_WIN)
    return QStringLiteral(
        "Controls the Windows 11 Audio enhancements master state. Off "
        "also clears the legacy Enable audio enhancements checkbox and "
        "removes the named effects shown beneath it, such as Voice "
        "Clarity and Voice Focus. Use Windows device effects delegates "
        "the specific effect choice to Windows.");
#else
    return QString();
#endif
}

void MainWindow::LogMicrophoneEnhancementsDiagnostics(const QString& context)
{
    // Diagnostic instrumentation only.  Chronometric analysis depends on an
    // unprocessed capture path, but a failed or undetected enhancements
    // control previously left no trace in the log, so a measurement could not
    // be attributed to a known operating-system processing state.  This
    // records the raw property-store evidence at each point where the
    // processing state is observed or changed.  It performs no write.
    qInfo().noquote()
        << "Microphone enhancements diagnostics ["
        << context
        << "]:"
        << MicrophoneEnhancementsDiagnostics();
}

void MainWindow::BindSelectedMicrophoneControls(void)
{
#if defined(Q_OS_APPLE)
    AppleCheckMicrophoneAccess();
#endif

    const QAudioDevice inputDevice =
        ui->InputDeviceComboBox->currentData().value<QAudioDevice>();
    const QString description = inputDevice.description();

    // Keep the user's preferred gain in the disabled slider.  A device that
    // exposes no hardware gain must not erase the value that will be applied
    // when a controllable device is selected later.
    auto setUnavailable = [this](const QString& reason) {
        const QSignalBlocker gainBlocker(ui->MicrophoneGainHorizontalSlider);
        const QSignalBlocker agcBlocker(ui->MicrophoneAgcCheckBox);

        ui->MicrophoneGainHorizontalSlider->setEnabled(false);
        ui->MicrophoneAgcCheckBox->setEnabled(false);
        ui->MicrophoneAgcCheckBox->setChecked(false);
        ui->MicrophoneAgcCheckBox->setVisible(false);
        SetMicrophoneEnhancementsUiState(false);
        SetMicrophoneEnhancementsUiAvailable(false, reason);

        ui->MicrophoneGainHorizontalSlider->setToolTip(reason);
        ui->MicrophoneAgcCheckBox->setToolTip(reason);
        UpdateGainLevelLabels();
    };

    if (inputDevice.isNull() || description.isEmpty()) {
        ReleaseMicrophone();
        setUnavailable(QStringLiteral("No input device is selected."));
        qWarning() << "No microphone is selected for hardware control.";
        return;
    }

    if (!ControlMicrophone(description, inputDevice.id())) {
        setUnavailable(QStringLiteral(
            "ChronoPulse could not map this Qt input to operating-system "
            "microphone controls."));
        qWarning() << "Unable to control the selected microphone:"
                   << description;
        return;
    }

    const bool hasGain = MicrophoneHasGain();
    const bool hasAgc = MicrophoneHasAGC();
    const bool hasEnhancements = MicrophoneHasEnhancements();

    ui->MicrophoneGainHorizontalSlider->setEnabled(hasGain);

    // Capability and state are different: an available control remains visible
    // when its current value is Off. If the selected endpoint exposes no AGC
    // or enhancements master control, omit the corresponding widget entirely.
    ui->MicrophoneAgcCheckBox->setVisible(hasAgc);
    ui->MicrophoneAgcCheckBox->setEnabled(hasAgc);

    ui->MicrophoneGainHorizontalSlider->setToolTip(
        hasGain ? QString() : QStringLiteral(
            "The selected input device does not expose a microphone-gain control."));
    ui->MicrophoneAgcCheckBox->setToolTip(
        hasAgc ? QString() : QStringLiteral(
            "The selected input device does not expose an AGC control."));
    SetMicrophoneEnhancementsUiAvailable(
        hasEnhancements, MicrophoneEnhancementsToolTip(hasEnhancements));

    if (hasGain) {
        const int maximum = ui->MicrophoneGainHorizontalSlider->maximum();
        const float requestedGain = maximum > 0
            ? std::clamp(
                  static_cast<float>(ui->MicrophoneGainHorizontalSlider->value())
                      / static_cast<float>(maximum),
                  0.0f,
                  1.0f)
            : DEFAULT_MICROPHONE_GAIN;

        if (!SetGain(requestedGain)) {
            qWarning() << "The selected microphone exposes gain control, but"
                          " the saved gain could not be applied.";

            // Only fall back to the hardware value when the requested write
            // fails. A successful CoreAudio write may read back at the nearest
            // hardware step (for example, 75.0% as 74.2%), but the UI should
            // continue to show the user's requested value.
            const float actualGain = GetGain();
            if (actualGain >= 0.0f) {
                const QSignalBlocker blocker(
                    ui->MicrophoneGainHorizontalSlider);
                ui->MicrophoneGainHorizontalSlider->setSliderPosition(
                    qRound(std::clamp(actualGain, 0.0f, 1.0f) * maximum));
            } else {
                ui->MicrophoneGainHorizontalSlider->setEnabled(false);
                ui->MicrophoneGainHorizontalSlider->setToolTip(QStringLiteral(
                    "The selected microphone gain could not be read back."));
            }
        }
    }

    // Binding is normally observational for operating-system processing. The
    // macOS CM108 (0D8C:013C) is the deliberate exception: its device-side
    // UAC1 AGC can boost the signal before capture, so AppleAudio disables and
    // verifies that AGC immediately when this exact device is selected. Other
    // AGC/effects writes remain owned by explicit controls or the Live policy.
    const bool agcEnabled = hasAgc && GetMicrophoneAGC();
    {
        const QSignalBlocker blocker(ui->MicrophoneAgcCheckBox);
        ui->MicrophoneAgcCheckBox->setChecked(agcEnabled);
    }

    const bool enhancementsEnabled =
        hasEnhancements && GetMicrophoneEnhancements();
    SetMicrophoneEnhancementsUiState(enhancementsEnabled);

    UpdateGainLevelLabels();

    qInfo() << "Bound microphone controls" << description
            << "gain=" << hasGain
            << "AGC=" << hasAgc
            << "enhancements=" << hasEnhancements;

    LogMicrophoneEnhancementsDiagnostics(
        QStringLiteral("endpoint bind"));
}

void MainWindow::RestoreMicrophoneEnhancementsAfterAutomaticRebind(
    bool enabled)
{
    // Windows may re-enumerate the same physical endpoint while committing an
    // effects-property change. This path is used only after RefreshAudioDevices
    // has proved that the previous physical input was preserved; manual device
    // selections never call it.
    if (!MicrophoneHasEnhancements())
        return;

    const bool currentEnabled = GetMicrophoneEnhancements();
    if (currentEnabled == enabled) {
        SetMicrophoneEnhancementsUiState(enabled);
        return;
    }

    if (!SetMicrophoneEnhancements(enabled)) {
        qWarning() << "Microphone enhancements could not be restored after"
                      " an automatic same-device rebind.";
        SetMicrophoneEnhancementsUiState(GetMicrophoneEnhancements());
        return;
    }

    SetMicrophoneEnhancementsUiState(enabled);
    qInfo() << "Restored microphone enhancements after automatic same-device rebind:"
            << enabled;
}

void MainWindow::EnforceLiveMicrophoneProcessingPolicy(void)
{
    // Chronometric analysis requires an unprocessed endpoint. Live Start owns
    // the general processing-state policy and reasserts AGC/effects Off. The
    // macOS CM108 is intentionally preconditioned earlier at bind time because
    // its device-side UAC1 AGC can raise the signal before capture.
    LogMicrophoneEnhancementsDiagnostics(
        QStringLiteral("live policy: before"));

    const bool hasAgc = MicrophoneHasAGC();
    bool agcEnabled = hasAgc && GetMicrophoneAGC();
    if (agcEnabled) {
        if (SetMicrophoneAGC(false)) {
            agcEnabled = GetMicrophoneAGC();
        } else {
            qWarning() << "Microphone AGC could not be disabled at Live start.";
        }
    }

    if (hasAgc) {
        const QSignalBlocker blocker(ui->MicrophoneAgcCheckBox);
        ui->MicrophoneAgcCheckBox->setChecked(agcEnabled);
    }

    // Enhancements are written unconditionally. See ForceMicrophoneEnhancementsOff()
    // for why capability must not gate this write: on Windows the master
    // property does not exist until it is written, so a capability test would
    // skip the write on precisely the endpoints running Windows effects, and
    // would leave the property absent so the next test failed the same way.
    const MicrophoneProcessingWrite enhancementsWrite =
        ForceMicrophoneEnhancementsOff();

    switch (enhancementsWrite) {
    case MicrophoneProcessingWrite::Applied:
        // The write is authoritative for this endpoint binding. It also
        // materializes the master property, so an endpoint whose control was
        // previously undetectable becomes detectable from here on. Re-evaluate
        // availability so the selector appears without waiting for a rebind.
        SetMicrophoneEnhancementsUiState(false);
        SetMicrophoneEnhancementsUiAvailable(
            MicrophoneHasEnhancements(),
            MicrophoneEnhancementsToolTip(MicrophoneHasEnhancements()));
        break;

    case MicrophoneProcessingWrite::Failed:
        qWarning() << "Microphone enhancements could not be disabled at Live"
                      " start. The capture path may be processed.";
        SetMicrophoneEnhancementsUiState(GetMicrophoneEnhancements());
        break;

    case MicrophoneProcessingWrite::NotApplicable:
        qInfo() << "No operating-system enhancements control is available to"
                   " write for this endpoint.";
        break;
    }

    // Read back rather than trusting the write. A store can accept a value the
    // driver does not honor, so the measurement is attributed to an observed
    // state and not to an assumed one.
    const bool enhancementsStillOn =
        MicrophoneHasEnhancements() && GetMicrophoneEnhancements();
    if (enhancementsStillOn) {
        qWarning() << "Microphone enhancements still read as enabled after the"
                      " Live processing policy was applied.";
    }

    qInfo() << "Applied Live microphone processing policy:"
            << "AGC=" << agcEnabled
            << "enhancements write="
            << MicrophoneProcessingWriteName(enhancementsWrite)
            << "enhancements read back="
            << (enhancementsStillOn ? "enabled" : "disabled");

    LogMicrophoneEnhancementsDiagnostics(
        QStringLiteral("live policy: after"));
}

QString MainWindow::CurrentWatchPosition(void) const
{
    return mCurrentWatchPosition;
}

int MainWindow::CurrentPositionMode(void) const
{
    return mCurrentPositionMode;
}

bool MainWindow::PositionControlsLocked(void) const
{
    // A position identifies the database bucket receiving measurements for the
    // entire worker session.  Keep it immutable from worker startup through
    // final shutdown so one run cannot be split across accidental positions.
    return mUiRunMode || mWorkerSessionState != WorkerSessionState::Idle;
}

void MainWindow::UpdatePositionControlsEnabled(void)
{
    const bool locked = PositionControlsLocked();
    const bool polarSetup = !locked
        && IsTourbillonMovement()
        && IsTourbillonPolarTabActive();
    const bool polarRun = locked
        && mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar;
    const bool polarPositionContext = polarSetup || polarRun;
    const bool isoSetup = !locked && IsIsochronismTabActive();
    const bool isoRun = locked
        && mActiveMeasurementRunType == MeasurementRunType::Isochronism;
    const bool isoPositionContext = isoSetup || isoRun;
    const bool fixedPositionContext = polarPositionContext || isoPositionContext;

    if (QComboBox* combo =
            findChild<QComboBox*>(QStringLiteral("PositionSetComboBox")))
    {
        // Polar and ISO have fixed position contracts. Their setup tabs show
        // those contracts without changing the stored normal Position Set.
        combo->setEnabled(!locked && !fixedPositionContext);
    }
    if (QComboBox* combo =
            findChild<QComboBox*>(QStringLiteral("PositionNomenclatureComboBox")))
    {
        combo->setEnabled(!locked);
    }

    if (!mPositionButtonGroup)
        return;

    const QStringList normalPositions =
        WatchAnalysis::positionSetDefinition(mCurrentPositionMode).positions;
    const QStringList isoPositions =
        WatchAnalysis::positionSetDefinition(6).positions;

    for (QAbstractButton* button : mPositionButtonGroup->buttons())
    {
        if (!button)
            continue;

        const QString position =
            button->property("watchPosition").toString().trimmed().toUpper();
        const bool visible = polarPositionContext
            ? TourbillonPolar::isVerticalCardinalPosition(position)
            : (isoPositionContext
                   ? isoPositions.contains(position)
                   : normalPositions.contains(position));

        // The active Position Set controls the normal rail. Polar and ISO must
        // not inherit hidden buttons from an ordinary 3/5/6/10-position setup.
        button->setVisible(visible);
        const bool enabled = !locked && visible;
        button->setEnabled(enabled);
    }

    // Fixed-mode setup may legitimately select a position outside the user's
    // normal set. Never carry that hidden selection into an ordinary run.
    if (!locked
        && !fixedPositionContext
        && !mCurrentWatchPosition.isEmpty()
        && !normalPositions.contains(mCurrentWatchPosition.trimmed().toUpper()))
    {
        ClearWatchPosition();
    }
}
bool MainWindow::SetWatchPosition(const QString& position)
{
    if (PositionControlsLocked())
        return false;

    const QString normalizedPosition = position.trimmed().toUpper();
    if (normalizedPosition.isEmpty())
    {
        ClearWatchPosition();
        return true;
    }

    struct PositionMap
    {
        const char* position;
        const char* buttonName;
    };

    static const PositionMap positions[] =
    {
        { "DU",  "PositionDUPushButton"  },
        { "DD",  "PositionDDPushButton"  },
        { "CL",  "PositionCLPushButton"  },
        { "CD-", "PositionCDmPushButton" },
        { "CD",  "PositionCDPushButton"  },
        { "CD+", "PositionCDpPushButton" },
        { "CR",  "PositionCRPushButton"  },
        { "CU+", "PositionCUpPushButton" },
        { "CU",  "PositionCUPushButton"  },
        { "CU-", "PositionCUmPushButton" }
    };

    const bool polarSetup = IsTourbillonMovement()
        && IsTourbillonPolarTabActive();
    const QStringList allowedPositions =
        WatchAnalysis::positionSetDefinition(mCurrentPositionMode).positions;
    if (!(polarSetup && TourbillonPolar::isVerticalCardinalPosition(normalizedPosition))
        && !allowedPositions.contains(normalizedPosition))
        return false;

    for (const PositionMap& item : positions)
    {
        if (normalizedPosition != QString::fromLatin1(item.position))
            continue;

        QPushButton* button =
            findChild<QPushButton*>(QString::fromLatin1(item.buttonName));
        if (!button || !button->isVisible())
            return false;

        if (!button->isChecked())
        {
            const QSignalBlocker blocker(button);
            button->setChecked(true);
        }
        HandlePositionButtonSelected(button);
        return mCurrentWatchPosition == normalizedPosition;
    }

    return false;
}

void MainWindow::ClearWatchPosition(void)
{
    if (PositionControlsLocked())
        return;

    if (mPositionCaptureActive)
        FinalizePositionCapture();

    if (mPositionButtonGroup)
    {
        for (QAbstractButton* button : mPositionButtonGroup->buttons())
        {
            const QSignalBlocker blocker(button);
            button->setChecked(false);
        }
    }

    if (!mCurrentWatchPosition.isEmpty())
    {
        mCurrentWatchPosition.clear();
        emit WatchPositionChanged(QString(), mCurrentPositionMode);
    }
}

void   MainWindow::CreateEvents(void)
{
    mRateErrorEvents.BPH_Valid=false;
    mRateErrorEvents.MaxTicTocDataPoints=ERROR_RATE_X_DATA_POINTS;
    mRateErrorEvents.HaveStartTime=false;
    mRateErrorEvents.HaveZeroOffset=false;
    mRateErrorEvents.ZeroOffsetValue=0.0;
    RatePlotClear();
    mAnalytics.setSampleRate(EffectiveSampleRate());
    mAnalytics.setLiftAngle(mLiftAngle);
    // Engine config + integration are STATE on the engine, set here (the single
    // place to change amplitude mode / gate when those become user-selectable).
    // The display just calls result(); it carries no window/sigma/mode logic.
    chrono::Config cfg; cfg.amp_mode = chrono::AmpMode::Paired;
    mAnalytics.setConfig(cfg);
    mAnalytics.setIntegration(CurrentIntegration());
    mAnalytics.reset();
    ResetDeviationCollectionGate();
}

void MainWindow::EventsReset(void)
{

    mRateErrorEvents.BPH_Valid=false;
    mRateErrorEvents.StartTime=0;
    mRateErrorEvents.HaveStartTime=false;
    mRateErrorEvents.HaveZeroOffset=false;
    mRateErrorEvents.ZeroOffsetValue=0.0;
    RatePlotClear();
    mAnalytics.setSampleRate(EffectiveSampleRate());
    mAnalytics.setLiftAngle(mLiftAngle);
    // Engine config + integration are STATE on the engine, set here (the single
    // place to change amplitude mode / gate when those become user-selectable).
    // The display just calls result(); it carries no window/sigma/mode logic.
    chrono::Config cfg; cfg.amp_mode = chrono::AmpMode::Paired;
    mAnalytics.setConfig(cfg);
    mAnalytics.setIntegration(CurrentIntegration());
    mAnalytics.reset();
    ResetDeviationCollectionGate();

    // Both Rate Scope views share the same graph data containers. Clear the
    // history once, then reset each plot's independent axes and items.
    for (int i = 0; i < ui->RatePlot->graphCount(); ++i)
        ui->RatePlot->graph(i)->data()->clear();
    for (QCustomPlot* plot : RateScopePlots())
    {
        if (!plot)
            continue;
        plot->yAxis->setRange(-ERROR_RATE_Y_SCALE, ERROR_RATE_Y_SCALE);
        plot->xAxis->setRange(0, mRateErrorEvents.MaxTicTocDataPoints);
        plot->clearItems();
        plot->replot();
    }
    UpdateLiveMeasurementDisplay();
}

void MainWindow::LoadAudioDevices(void)
{
    // Startup, manual Rescan, and output-device refreshes use the established
    // input priority order while idle. InputDevicesChanged() calls the policy
    // overload directly when Windows only re-enumerates the same logical set.
    RefreshAudioDevices(false);
}

void MainWindow::RefreshAudioDevices(bool preserveIdleInputSelection)
{
    const QList<QAudioDevice> inputDevices = QMediaDevices::audioInputs();
    const QList<QAudioDevice> outputDevices = QMediaDevices::audioOutputs();

    // Keep the idle selection and its requested enhancements state across a
    // property-driven Windows endpoint refresh. These values are captured
    // before rebuilding the combo because rebinding refreshes the widgets from
    // the endpoint.
    const QAudioDevice previousInputDevice =
        ui->InputDeviceComboBox->currentData().value<QAudioDevice>();
    const bool previousEnhancementsRequested =
        MicrophoneEnhancementsUiRequestsEffects();

    const QByteArray previousOutputId =
        ui->OutputDeviceComboBox->currentData().value<QAudioDevice>().id();
    {
        const QSignalBlocker blocker(ui->OutputDeviceComboBox);
        ui->OutputDeviceComboBox->clear();
        for (const QAudioDevice &device : outputDevices)
            ui->OutputDeviceComboBox->addItem(device.description(), QVariant::fromValue(device));

        int outputIndex = -1;

        // During a rescan, keep the currently selected physical endpoint when
        // it still exists. If it disappeared, deliberately fall back to the
        // current system default rather than unexpectedly switching to a
        // previously saved device that has just reappeared.
        if (!previousOutputId.isEmpty()) {
            for (int i = 0; i < ui->OutputDeviceComboBox->count(); ++i) {
                if (ui->OutputDeviceComboBox->itemData(i).value<QAudioDevice>().id()
                    == previousOutputId) {
                    outputIndex = i;
                    break;
                }
            }
        }

        // On the initial device load only, restore the portable Qt device
        // description. Prefer an exact case-insensitive match, then a relaxed
        // contains match for harmless OS suffix changes such as "(2)".
        if (outputIndex < 0 && !mAudioOutputSelectionInitialized
            && !mPreferredAudioOutputName.trimmed().isEmpty()) {
            for (int i = 0; i < ui->OutputDeviceComboBox->count(); ++i) {
                if (ui->OutputDeviceComboBox->itemText(i).compare(
                        mPreferredAudioOutputName, Qt::CaseInsensitive) == 0) {
                    outputIndex = i;
                    break;
                }
            }
            if (outputIndex < 0) {
                for (int i = 0; i < ui->OutputDeviceComboBox->count(); ++i) {
                    const QString currentName = ui->OutputDeviceComboBox->itemText(i);
                    if (currentName.contains(mPreferredAudioOutputName,
                                             Qt::CaseInsensitive)
                        || mPreferredAudioOutputName.contains(currentName,
                                                               Qt::CaseInsensitive)) {
                        outputIndex = i;
                        break;
                    }
                }
            }
        }

        // If the saved/current endpoint is unavailable, use Qt's current
        // default output. With no outputs the combo remains empty and all
        // audible output is disabled below.
        if (outputIndex < 0 && !outputDevices.isEmpty()) {
            const QByteArray defaultId = QMediaDevices::defaultAudioOutput().id();
            for (int i = 0; i < ui->OutputDeviceComboBox->count(); ++i) {
                if (ui->OutputDeviceComboBox->itemData(i).value<QAudioDevice>().id()
                    == defaultId) {
                    outputIndex = i;
                    break;
                }
            }
        }
        if (outputIndex < 0 && ui->OutputDeviceComboBox->count() > 0)
            outputIndex = 0;

        ui->OutputDeviceComboBox->setCurrentIndex(outputIndex);
        mAudioOutputSelectionInitialized = true;
    }
    const bool outputAvailable = !outputDevices.isEmpty();
    ui->MonitorModeComboBox->setEnabled(outputAvailable);
    ui->OutputDeviceComboBox->setEnabled(outputAvailable);
    ui->OutputGainHorizontalSlider->setEnabled(outputAvailable);
    if (!outputAvailable && CurrentAudioOutputMode() != AudioOutputMode::None)
    {
        const QSignalBlocker blocker(ui->MonitorModeComboBox);
        ui->MonitorModeComboBox->setCurrentIndex(0);
        emit LocalSetAudioOutputMode(AudioOutputMode::None);
    }
    else if (outputAvailable && ui->OutputDeviceComboBox->currentIndex() >= 0)
    {
        // The combo was rebuilt with signals blocked. Explicitly forward the
        // selected physical device so a running output follows a fallback
        // device without overwriting the user's saved preferred name.
        emit LocalSetAudioOutputDevice(
            ui->OutputDeviceComboBox->currentData().value<QAudioDevice>());
    }
    UpdateMonitorLogoToolTip();

    // A running QAudioSource remains bound to the device captured at startup.
    // While idle, preserve the current selection only for a same-logical-set
    // Windows re-enumeration. Startup, manual rescans, and genuine hot-plugs
    // deliberately reapply PreferredAudioDevices.
    const QAudioDevice deviceToPreserve = mInputDeviceSelectionLocked
        ? mLockedInputDevice
        : (preserveIdleInputSelection
               ? previousInputDevice
               : QAudioDevice());
    auto sameDevice = [](const QAudioDevice& left,
                         const QAudioDevice& right) {
        if (left.isNull() || right.isNull())
            return left.isNull() && right.isNull();
        if (!left.id().isEmpty() && !right.id().isEmpty())
            return left.id() == right.id();
        return left.description() == right.description();
    };

    auto findDevice = [this, &sameDevice](const QAudioDevice& target) {
        if (target.isNull())
            return -1;

        // IDs are authoritative when Qt preserves the Windows endpoint ID.
        for (int i = 0; i < ui->InputDeviceComboBox->count(); ++i) {
            const QAudioDevice device =
                ui->InputDeviceComboBox->itemData(i).value<QAudioDevice>();
            if (sameDevice(device, target))
                return i;
        }

        // Some Qt backends regenerate an opaque ID when the endpoint restarts.
        // Fall back only when the raw description identifies one unique input.
        int descriptionMatch = -1;
        for (int i = 0; i < ui->InputDeviceComboBox->count(); ++i) {
            const QAudioDevice device =
                ui->InputDeviceComboBox->itemData(i).value<QAudioDevice>();
            if (device.description().compare(
                    target.description(), Qt::CaseInsensitive) != 0) {
                continue;
            }
            if (descriptionMatch >= 0)
                return -1;
            descriptionMatch = i;
        }
        return descriptionMatch;
    };

    int selectedIndex = -1;
    mLockedInputDeviceMissing = false;
    {
        const QSignalBlocker blocker(ui->InputDeviceComboBox);
        ui->InputDeviceComboBox->clear();

        for (const QAudioDevice& device : inputDevices) {
            const QString description = InputDeviceDisplayName(device);
            ui->InputDeviceComboBox->addItem(
                description, QVariant::fromValue(device));
            qInfo() << "Device Name -" << description;
        }

        selectedIndex = findDevice(deviceToPreserve);

        // A running QAudioSource owns a copy of the device selected at startup.
        // If that endpoint disappears from QMediaDevices, retain a visible
        // placeholder so the combo still truthfully shows the device associated
        // with this run instead of silently selecting a different microphone.
        if (mInputDeviceSelectionLocked
            && !deviceToPreserve.isNull()
            && selectedIndex < 0) {
            ui->InputDeviceComboBox->addItem(
                InputDeviceDisplayName(deviceToPreserve)
                    + QStringLiteral(" (current run)"),
                QVariant::fromValue(deviceToPreserve));
            selectedIndex = ui->InputDeviceComboBox->count() - 1;
            mLockedInputDeviceMissing = true;
        }

        if (selectedIndex < 0 && !mInputDeviceSelectionLocked) {
            for (const QString& preferred : PreferredAudioDevices) {
                selectedIndex = ui->InputDeviceComboBox->findText(
                    preferred, Qt::MatchContains);
                if (selectedIndex >= 0)
                    break;
            }
        }

        if (selectedIndex < 0 && ui->InputDeviceComboBox->count() > 0)
            selectedIndex = 0;

        ui->InputDeviceComboBox->setCurrentIndex(selectedIndex);
    }

    // Keep mode availability current, but LoadMode() now preserves the user's
    // current mode instead of resetting it to Live on every device refresh.
    LoadMode();

    if (!mInputDeviceSelectionLocked) {
        // Signals were intentionally blocked during the rebuild. Bind and
        // observe the final device once. A property-driven rebind of the same
        // physical endpoint then restores the prior effects selection; a
        // genuinely different endpoint is never modified merely by selection.
        const bool preservedPreviousInput =
            preserveIdleInputSelection
            && !previousInputDevice.isNull()
            && selectedIndex >= 0
            && selectedIndex == findDevice(previousInputDevice);
        ApplyInputDeviceSelection(selectedIndex);
        if (preservedPreviousInput) {
            RestoreMicrophoneEnhancementsAfterAutomaticRebind(
                previousEnhancementsRequested);
        }
    }
}

void MainWindow::LoadIntegrationTimes(void)
{
    ui->IntegrationTimeComboBox->clear();
    for (size_t i = 0; i < std::size(IntegrationTimeOptions); ++i)
    {
        ui->IntegrationTimeComboBox->addItem(
            QString::fromLatin1(IntegrationTimeOptions[i].label),
            static_cast<int>(i));
    }
}

void MainWindow::LoadMeasurementTimingOptions(void)
{
    auto populate = [](QComboBox* combo,
                       const DurationOption* options,
                       size_t count)
    {
        combo->clear();
        for (size_t i = 0; i < count; ++i)
        {
            combo->addItem(QString::fromLatin1(options[i].label),
                           QVariant::fromValue<qlonglong>(options[i].milliseconds));
        }
    };

    populate(ui->HorizontalStabilizationTimeComboBox,
             StabilizationTimeOptions,
             std::size(StabilizationTimeOptions));
    populate(ui->VerticalStabilizationTimeComboBox,
             StabilizationTimeOptions,
             std::size(StabilizationTimeOptions));
    populate(ui->OverallMeasurementTimeComboBox,
             OverallMeasurementTimeOptions,
             std::size(OverallMeasurementTimeOptions));

    ui->HorizontalStabilizationTimeComboBox->setToolTip(
        QStringLiteral("Live measurements only; used for DU and DD positions"));
    ui->VerticalStabilizationTimeComboBox->setToolTip(
        QStringLiteral("Live measurements only; used for crown positions"));
    ui->OverallMeasurementTimeComboBox->setToolTip(
        QStringLiteral("Applies to Live, Playback, and Simulation measurements"));

    UpdateMeasurementTimingControlsEnabled();
}

void MainWindow::RestoreAnalysisParameterDefaults(void)
{
    // Disabling the button is the UI safeguard. This guard also protects
    // against queued/programmatic requests during acquisition or shutdown.
    if (mWorkerSessionState != WorkerSessionState::Idle || mUiRunMode)
        return;

    // Match the integration mode/value, then its stored option identity.
    // Neither translated labels nor a hard-coded list position define 20 s.
    for (size_t i = 0; i < std::size(IntegrationTimeOptions); ++i)
    {
        const auto& option = IntegrationTimeOptions[i];
        if (option.mode == chrono::IntegMode::Seconds && option.value == 20.0)
        {
            ui->IntegrationTimeComboBox->setCurrentIndex(
                ui->IntegrationTimeComboBox->findData(static_cast<int>(i)));
            break;
        }
    }

    ui->HorizontalStabilizationTimeComboBox->setCurrentIndex(
        ui->HorizontalStabilizationTimeComboBox->findData(
            QVariant::fromValue<qlonglong>(4000)));
    ui->VerticalStabilizationTimeComboBox->setCurrentIndex(
        ui->VerticalStabilizationTimeComboBox->findData(
            QVariant::fromValue<qlonglong>(4000)));
    ui->OverallMeasurementTimeComboBox->setCurrentIndex(
        ui->OverallMeasurementTimeComboBox->findData(
            QVariant::fromValue<qlonglong>(600000)));
}

void MainWindow::RestoreSimulationParameterDefaults(void)
{
    if (mWorkerSessionState != WorkerSessionState::Idle || mUiRunMode)
        return;

    // Select rates/BPH and the archetype's catalog identity through item data,
    // rather than display text. Watch Settings (e.g. lift angle) are separate.
    ui->SimSampleRatesComboBox->setCurrentIndex(
        ui->SimSampleRatesComboBox->findData(48000));
    ui->SimBPHComboBox->setCurrentIndex(ui->SimBPHComboBox->findData(28800));
    ui->SimErrorRateSpinBox->setValue(3);
    ui->SimAmplitudeSpinBox->setValue(270);
    ui->SimBeatErrorSpinBox->setValue(0.5);
    ui->SimArchetypeComboBox->setCurrentIndex(
        ui->SimArchetypeComboBox->findData(0)); // Realistic (generic).
}

void MainWindow::RestoreMiscParameterDefaults(void)
{
    if (mWorkerSessionState != WorkerSessionState::Idle || mUiRunMode)
        return;

    // Keep signals enabled: filtering, scope packet caches, theme application
    // and database-backed preferences must follow the usual user-edit paths.
    ui->HighLineEdit->setText(QStringLiteral("200"));
    ui->ElectricalNoiseFilterCheckBox->setChecked(false);
    ui->UseConsetCheckBox->setChecked(true);
    ui->ThemeComboBox->setCurrentIndex(
        ui->ThemeComboBox->findData(QStringLiteral("dark")));
}

void MainWindow::LoadBPH(void)
{
  ui->BPHComboBox->clear();
  auto length = std::size(ManualAutoBPH);
  QString Name;
  for (int i=0;i<length;i++)
  {
      if (ManualAutoBPH[i]!=0) Name.setNum(ManualAutoBPH[i]);
      else  Name="Auto BPH";
      ui->BPHComboBox->addItem(Name,ManualAutoBPH[i]);
  }
  ui->BPHComboBox->setCurrentIndex(0); //Auto
}

void MainWindow::LoadSimBPH(void)
{
    ui->SimBPHComboBox->clear();
    auto length = std::size(SimBPH);
    QString Name;
    for (int i=0;i<length;i++)
    {
        Name.setNum(SimBPH[i]);
        ui->SimBPHComboBox->addItem(Name,SimBPH[i]);
    }
}

void MainWindow::LoadSimArchetype(void)
{
    /* Populate the archetype selector from kSimArchetypes. Each item's
     * userData carries the index into kSimArchetypes so SimStart() can
     * look up the config helper without parsing the label string. */
    ui->SimArchetypeComboBox->clear();
    for (int i = 0; i < kSimArchetypeCount; ++i)
        ui->SimArchetypeComboBox->addItem(
            QString::fromLatin1(kSimArchetypes[i].label), i);
}
void MainWindow::LoadMode(void)
{
    bool previousModeOk = false;
    const int previousMode =
        ui->ModeComboBox->currentData().toInt(&previousModeOk);

    int start = 0;
    const int len = static_cast<int>(std::size(ModeStrings));
    {
        const QSignalBlocker blocker(ui->ModeComboBox);
        ui->ModeComboBox->clear();

        if (ui->InputDeviceComboBox->count() < 1)
            ++start; // Skip Live if no audio devices are available.

        for (int i = start; i < len; ++i)
            ui->ModeComboBox->addItem(ModeStrings[i], i);

        int selectedModeIndex = previousModeOk
            ? ui->ModeComboBox->findData(previousMode)
            : -1;
        if (selectedModeIndex < 0 && ui->ModeComboBox->count() > 0)
            selectedModeIndex = 0;
        ui->ModeComboBox->setCurrentIndex(selectedModeIndex);
    }

    UpdateModeIndicators();
    UpdateMeasurementTimingControlsEnabled();
    UpdatePlaybackCalibrationUi();
}

double MainWindow::WrapInToRange(double number, double lower_bound, double upper_bound) {
    double range_size = upper_bound - lower_bound;
    double shifted = number - lower_bound;
    double wrapped = fmod(shifted, range_size);
    if (wrapped < 0) {
        wrapped += range_size;
    }
    return wrapped + lower_bound;
}
#define TIC 0
#define TOC 1
void  MainWindow::SweepWrite(QVector<double>& yActive,QVector<double>& yOther,int slot,double y)
{
    // Fixed-window sweep write. Set the active trace's slot to y, and BLANK the
    // OTHER trace's same slot to off-screen. Each slot then shows at most one
    // current dot, so a stale point from a previous sweep can never be stranded
    // in a slot the active parity skips over. Both arrays are pre-sized to N by
    // RatePlotClear; O(1), no growth.
    if (slot < 0) return;
    if (slot < yActive.size()) yActive[slot] = y;
    if (slot < yOther.size())  yOther[slot]  = RATE_PLOT_OFFSCREEN;
}


void MainWindow::ExportRateScopeImage(void)
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Rate Scope"),
        QStringLiteral("Rate_Scope.png"),
        QStringLiteral("PNG Image (*.png)"));

    if (fileName.isEmpty())
        return;

    if (!ui->RatePlot->grab().save(fileName, "PNG"))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Rate Scope"),
            QStringLiteral("Unable to export the Rate Scope image."));
    }
}

void MainWindow::ExportEventScopeImage(void)
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Event Scope"),
        QStringLiteral("Event_Scope.png"),
        QStringLiteral("PNG Image (*.png)"));

    if (fileName.isEmpty())
        return;

    if (!ui->EventScopePlot->grab().save(fileName, "PNG"))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Event Scope"),
            QStringLiteral("Unable to export the Event Scope image."));
    }
}

void MainWindow::ExportCombinedScopeImage(void)
{
    if (!mCombinedRatePlot || !mCombinedEventScopePlot)
        return;

    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Rate/Event Scope"),
        QStringLiteral("Rate_Event_Scope.png"),
        QStringLiteral("PNG Image (*.png)"));

    if (fileName.isEmpty())
        return;

    const QPixmap rateImage = mCombinedRatePlot->grab();
    const QPixmap eventImage = mCombinedEventScopePlot->grab();
    const int gap = 6;
    const int imageWidth = qMax(rateImage.width(), eventImage.width());
    const int imageHeight = rateImage.height() + gap + eventImage.height();

    QPixmap combinedImage(imageWidth, imageHeight);
    combinedImage.fill(ChronoPulseTheme::plotBackground());

    QPainter painter(&combinedImage);
    painter.drawPixmap((imageWidth - rateImage.width()) / 2, 0, rateImage);
    painter.drawPixmap((imageWidth - eventImage.width()) / 2,
                       rateImage.height() + gap, eventImage);
    painter.end();

    if (!combinedImage.save(fileName, "PNG"))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Rate/Event Scope"),
            QStringLiteral("Unable to export the Rate/Event Scope image."));
    }
}

void  MainWindow::RatePlotClear(void)
{
    // Pre-size both traces to N points with x=i and an off-screen y, so the
    // sweep can overwrite any slot in place. Called on create and on reset.
    int N=mRateErrorEvents.MaxTicTocDataPoints;
    mRateErrorEvents.sweepHead=0;
    mRateErrorEvents.xTic.resize(N); mRateErrorEvents.yTic.resize(N);
    mRateErrorEvents.xToc.resize(N); mRateErrorEvents.yToc.resize(N);
    for (int i=0;i<N;i++)
    {
        mRateErrorEvents.xTic[i]=i; mRateErrorEvents.yTic[i]=RATE_PLOT_OFFSCREEN;
        mRateErrorEvents.xToc[i]=i; mRateErrorEvents.yToc[i]=RATE_PLOT_OFFSCREEN;
    }
}

void MainWindow::ExportBeatScopeImage(void)
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Beat Scope"),
        QStringLiteral("Beat_Scope.png"),
        QStringLiteral("PNG Image (*.png)"));

    if (fileName.isEmpty())
        return;

    if (!ui->BeatScope->grab().save(fileName, "PNG"))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Beat Scope"),
            QStringLiteral("Unable to export the Beat Scope image."));
    }
}

void MainWindow::ExportSoundScopeImage(void)
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Sound Scope"),
        QStringLiteral("Sound_Scope.png"),
        QStringLiteral("PNG Image (*.png)"));

    if (fileName.isEmpty())
        return;

    if (!ui->SoundScope->grab().save(fileName, "PNG"))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Sound Scope"),
            QStringLiteral("Unable to export the Sound Scope image."));
    }
}


void MainWindow::ExportSignalScopeImage(void)
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Signal Scope"),
        QStringLiteral("Signal_Scope.png"),
        QStringLiteral("PNG Image (*.png)"));

    if (fileName.isEmpty())
        return;

    // Export the selected signal display only; omit the surrounding controls.
    QWidget* const display = ui->SignalScopes->findChild<QStackedWidget*>(
        QStringLiteral("SignalScopeDisplayStack"));
    if (!display || !display->grab().save(fileName, "PNG"))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Signal Scope"),
            QStringLiteral("Unable to export the Signal Scope image."));
    }
}

void MainWindow::ExportDeviationImage(void)
{
    const QString fileName = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Deviation"),
        QStringLiteral("Deviation.png"),
        QStringLiteral("PNG Image (*.png)"));

    if (fileName.isEmpty())
        return;

    const QPixmap rateImage = ui->DeviationRatePlot->grab();
    const QPixmap amplitudeImage = ui->DeviationAmpPlot->grab();
    constexpr int gap = 8;
    const int width = std::max(rateImage.width(), amplitudeImage.width());
    const int height = rateImage.height() + gap + amplitudeImage.height();

    QPixmap combined(width, height);
    combined.fill(palette().color(QPalette::Window));
    QPainter painter(&combined);
    painter.drawPixmap(0, 0, rateImage);
    painter.drawPixmap(0, rateImage.height() + gap, amplitudeImage);
    painter.end();

    if (!combined.save(fileName, "PNG"))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Deviation"),
            QStringLiteral("Unable to export the Deviation image."));
    }
}


void MainWindow::ComputeRateError(double A_EventTime,bool haveValidBPH, double BPH)
{
    // Metrics (rate/beat error/amplitude) are produced by mAnalytics.
    // This function now only feeds the RatePlot tic/toc diagram dots, and it
    // takes its parity from the engine's robust gap-based index so a dropped
    // beat cannot swap the tic/toc colours.
    if ((!haveValidBPH) && (mRateErrorEvents.HaveStartTime))
    {
        mRateErrorEvents.HaveStartTime=false;
        mRateErrorEvents.BPH_Valid=false;
    }
    else if ((haveValidBPH) && (!mRateErrorEvents.HaveStartTime))
    {
        mRateErrorEvents.HaveStartTime=true;
        mRateErrorEvents.BPH_Valid=true;
        mRateErrorEvents.BPH=BPH;
        mRateErrorEvents.StartTime=A_EventTime/EffectiveSampleRate();
        mRateErrorEvents.HaveZeroOffset=false;
        mRateErrorEvents.ZeroOffsetValue=0.0;
        mRateErrorEvents.WatchHertz=mRateErrorEvents.BPH/3600;
    }
    else if (haveValidBPH && mRateErrorEvents.BPH_Valid && BPH != mRateErrorEvents.BPH)
    {
        // BPH changed on an already-locked watch (e.g. a different watch placed,
        // or the detector re-estimated). Without this the BPH readout stayed
        // frozen on the first value ever locked. Update the displayed BPH (and
        // the derived hertz) so the readout follows the actual movement.
        mRateErrorEvents.BPH=BPH;
        mRateErrorEvents.WatchHertz=mRateErrorEvents.BPH/3600;
    }
    if ((haveValidBPH) && (mRateErrorEvents.HaveStartTime))
    {
        double ExpectedTimeTarget =3600.0f/BPH;
        double TimeMeasured=A_EventTime/EffectiveSampleRate();

        // Colour comes from the nearest beat slot (taps take their neighbour's
        // tic/toc colour); prevN/prevT anchor that. The WRITE POSITION, though,
        // advances one step per detected A event -- : a
        // beat (or a tap the detector mistook for one) plots its y and steps x.
        const std::int64_t prevN = mAnalytics.lastBeatIndex();
        double prevT = mAnalytics.lastBeatTimeSeconds();
        if (prevN < 0 || prevT < 0.0) return;             // no anchor beat yet
        double frac    = (TimeMeasured - prevT) / ExpectedTimeTarget;
        const std::int64_t beatIdx =
            prevN + static_cast<std::int64_t>(qRound64(frac)); // nearest beat (handles taps)
        const int parity = static_cast<int>(beatIdx & std::int64_t{1});
        int    TicOrToc= (parity==0) ? TIC : TOC;

        int  N    = mRateErrorEvents.MaxTicTocDataPoints;
        int  slot = mRateErrorEvents.sweepHead;           // shared per-event head: tic & toc cannot desync
        mRateErrorEvents.sweepHead = (slot + 1) % N;      // advance and wrap (fixed window)

        // Y = wrapped instantaneous timing error vs the nominal grid (display).
        double beats=(TimeMeasured-mRateErrorEvents.StartTime)/ExpectedTimeTarget;
        double InstTimingError=(qRound64(beats)*ExpectedTimeTarget+mRateErrorEvents.StartTime)-TimeMeasured;
        double InstTimingErrorMs=InstTimingError*1000.0;
        if (!mRateErrorEvents.HaveZeroOffset)
        {
            mRateErrorEvents.HaveZeroOffset=true;
            mRateErrorEvents.ZeroOffsetValue=-InstTimingErrorMs;
        }
        InstTimingErrorMs+=mRateErrorEvents.ZeroOffsetValue;
        double WrappedRateError=WrapInToRange(InstTimingErrorMs,-ERROR_RATE_Y_SCALE,ERROR_RATE_Y_SCALE);

        // FIXED-WINDOW SWEEP: x-axis pinned at [0, N], the
        // per-event head steps left to right and wraps, overwriting the oldest
        // dots in place (NOT a scroll). Each detected event -- real beat or tap
        // -- plants a dot and advances the head, so tapping sprays snow and can
        // jump the rate line, while tic and toc stay locked (one shared head).
        // Writing a slot blanks the OTHER trace's slot, so a slot never keeps a
        // stale dot from a previous sweep (fixes stranded bands).
        if (TicOrToc==TIC)
            SweepWrite(mRateErrorEvents.yTic,mRateErrorEvents.yToc,slot,WrappedRateError);
        else
            SweepWrite(mRateErrorEvents.yToc,mRateErrorEvents.yTic,slot,WrappedRateError);
        // The standalone and Combined Rate Scope graphs share their small
        // fixed-window containers, so populate the history once.
        ui->RatePlot->graph(0)->setData(mRateErrorEvents.xTic,
                                        mRateErrorEvents.yTic);
        ui->RatePlot->graph(1)->setData(mRateErrorEvents.xToc,
                                        mRateErrorEvents.yToc);
        ui->RatePlot->replot(QCustomPlot::rpQueuedReplot);
        if (mCombinedRatePlot
            && mCombinedScopeTab
            && mCombinedScopeTab->isVisible())
        {
            mCombinedRatePlot->replot(QCustomPlot::rpQueuedReplot);
        }
    }
}

void MainWindow::A_Event(double A_EventTime,bool haveValidBPH, double BPH)
{
  // ChronoAnalytics rejects double triggers and off-grid handling noise by
  // leaving its accepted beat index unchanged. Drive the LED and beat tone
  // only from accepted A events; the Rate Scope intentionally continues to
  // receive every raw event so it can display traditional timegrapher "snow".
  const bool acceptedAEvent = mAnalytics.onA(A_EventTime);

  if (acceptedAEvent)
  {
      if (haveValidBPH && BPH > 0.0
          && mActiveMeasurementRunType == MeasurementRunType::PowerReserve
          && MeasurementDataCollectionActive() && mPowerReserveWidget)
      {
          mPowerReserveWidget->controller()->acceptedBeat(
              qRound64(A_EventTime * 1000.0 / EffectiveSampleRate()), 3600000.0 / BPH);
      }
      QueueBeatIndicator(A_EventTime);
      if (CurrentAudioOutputMode() == AudioOutputMode::BeatTone)
      {
          emit LocalScheduleBeatTone(A_EventTime,
                                     EffectiveSampleRate());
      }

      // P000 is anchored to the first accepted escapement beat after the
      // Tourbillon Polar worker starts. ChronoAnalytics' beat index is already
      // gap-aware, so later missed detector events do not shear cage phase.
      if (haveValidBPH
          && BPH > 0.0
          && mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar
          && mMeasurementTimingPhase == MeasurementTimingPhase::Measuring
          && mTourbillonPolarWidget
          && !mTourbillonPolarWidget->phaseReferenceEstablished())
      {
          mTourbillonPolarWidget->beginPhaseAtBeatIndex(
              static_cast<qint64>(mAnalytics.lastBeatIndex()),
              qRound(BPH));
      }
  }

  // Plot EVERY raw A event on the rate diagram so the display sprays "snow"
  // under tapping/handling, like a traditional timegrapher. The diagram's
  // x-axis remains anchored to the engine's robust accepted-beat index.
  ComputeRateError(A_EventTime,haveValidBPH,BPH);
  // Refresh the readout on A events as well, not only on C (amplitude) events.
  // Rate and beat error are driven by A events and reach their warming phase
  // before the first C event fires; with a C-only refresh that warming window
  // was never painted, so rate/beat appeared to jump straight from no-reading to
  // a settled value. Refreshing here makes their warming state visible too.
  UpdateLiveMeasurementDisplay();
}

void MainWindow::SetBeatIndicatorState(BeatIndicatorState state)
{
    if (!ui || !ui->BeatLedLabel)
        return;

    mBeatIndicatorState = state;
    if (mBeatLedBright)
        return; // Keep the short A-event flash visible; the base state follows.

    QString style;
    QString toolTip;

    // Qt uses the hovered widget as the stylesheet parent for its native
    // tooltip.  Keep this local rule object-scoped so the LED styling cannot
    // override the application-wide QToolTip font or colors.
    switch (state)
    {
    case BeatIndicatorState::Stopped:
        style = QStringLiteral("QLabel#BeatLedLabel { "
                               "background-color: rgb(48, 52, 56); "
                               "border: 1px solid rgb(78, 84, 90); "
                               "border-radius: 4px; }");
        toolTip = QStringLiteral("Stopped");
        break;
    case BeatIndicatorState::Stabilizing:
        style = QStringLiteral("QLabel#BeatLedLabel { "
                               "background-color: rgb(210, 145, 24); "
                               "border: 1px solid rgb(255, 190, 64); "
                               "border-radius: 4px; }");
        toolTip = QStringLiteral("Waiting for stabilization");
        break;
    case BeatIndicatorState::WaitingForLock:
        style = QStringLiteral("QLabel#BeatLedLabel { "
                               "background-color: rgb(170, 34, 42); "
                               "border: 1px solid rgb(235, 78, 88); "
                               "border-radius: 4px; }");
        toolTip = QStringLiteral("No audio input or detector is not locked");
        break;
    case BeatIndicatorState::Locked:
        style = QStringLiteral("QLabel#BeatLedLabel { "
                               "background-color: rgb(7, 32, 18); "
                               "border: 1px solid rgb(21, 70, 40); "
                               "border-radius: 4px; }");
        toolTip = QStringLiteral("Detector locked; flashes for each accepted A event");
        break;
    }

    if (ui->BeatLedLabel->styleSheet() != style)
        ui->BeatLedLabel->setStyleSheet(style);
    if (ui->BeatLedLabel->toolTip() != toolTip)
        ui->BeatLedLabel->setToolTip(toolTip);
}

void MainWindow::UpdateBeatIndicatorState(void)
{
    if (!mUiRunMode || mMeasurementTimingPhase == MeasurementTimingPhase::Idle
        || mMeasurementTimingPhase == MeasurementTimingPhase::Completing)
    {
        SetBeatIndicatorState(BeatIndicatorState::Stopped);
        return;
    }

    if (mMeasurementTimingPhase == MeasurementTimingPhase::Stabilizing)
    {
        SetBeatIndicatorState(BeatIndicatorState::Stabilizing);
        return;
    }

    const bool liveWithoutInput =
        mMeasurementTimingKind == WorkerSessionKind::Live
        && (mLockedInputDeviceMissing || ui->InputDeviceComboBox->count() == 0);
    if (liveWithoutInput || !mEverSynced || mNoData)
    {
        SetBeatIndicatorState(BeatIndicatorState::WaitingForLock);
        return;
    }

    SetBeatIndicatorState(BeatIndicatorState::Locked);
}

void MainWindow::SetBeatLedBright(bool bright)
{
    if (!ui || !ui->BeatLedLabel)
        return;

    mBeatLedBright = bright;
    if (bright)
    {
        const QString flashStyle = QStringLiteral(
            "QLabel#BeatLedLabel { "
            "background-color: rgb(72, 255, 132); "
            "border: 1px solid rgb(160, 255, 190); "
            "border-radius: 4px; }");
        if (ui->BeatLedLabel->styleSheet() != flashStyle)
            ui->BeatLedLabel->setStyleSheet(flashStyle);
        return;
    }

    UpdateBeatIndicatorState();
}

void MainWindow::ResetBeatIndicator(void)
{
    mPendingBeatLedTimesNs.clear();
    mBeatLedHaveAnchor = false;
    mBeatLedAnchorSample = 0.0;
    mBeatLedAnchorTimeNs = 0;
    mBeatLedOffTimer.stop();
    mBeatLedBright = false;
    UpdateBeatIndicatorState();
}

void MainWindow::QueueBeatIndicator(double absoluteSampleIndex)
{
    if (!mUiRunMode || mMeasurementTimingPhase != MeasurementTimingPhase::Measuring
        || mCurrentSamplesPerSecond <= 0)
        return;

    constexpr qint64 visualDelayNs = 300'000'000LL;
    const qint64 nowNs = mBeatLedClock.nsecsElapsed();

    if (!mBeatLedHaveAnchor || absoluteSampleIndex < mBeatLedAnchorSample)
    {
        mBeatLedHaveAnchor = true;
        mBeatLedAnchorSample = absoluteSampleIndex;
        mBeatLedAnchorTimeNs = nowNs + visualDelayNs;
    }

    const double sampleOffset = absoluteSampleIndex - mBeatLedAnchorSample;
    const qint64 eventOffsetNs = static_cast<qint64>(
        sampleOffset * 1'000'000'000.0
        / EffectiveSampleRate());
    qint64 targetNs = mBeatLedAnchorTimeNs + eventOffsetNs;

    // If a source starts with more buffering than the deliberate delay, retain
    // the event without producing a burst. Re-anchor this event and preserve
    // accurate spacing for subsequent A events.
    if (targetNs < nowNs - 75'000'000LL)
    {
        mBeatLedAnchorSample = absoluteSampleIndex;
        mBeatLedAnchorTimeNs = nowNs + visualDelayNs;
        targetNs = mBeatLedAnchorTimeNs;
        mPendingBeatLedTimesNs.clear();
    }

    if (mPendingBeatLedTimesNs.empty()
        || targetNs >= mPendingBeatLedTimesNs.back())
        mPendingBeatLedTimesNs.push_back(targetNs);
}

void MainWindow::ProcessBeatIndicatorQueue(void)
{
    if (mPendingBeatLedTimesNs.empty())
        return;

    const qint64 nowNs = mBeatLedClock.nsecsElapsed();
    while (!mPendingBeatLedTimesNs.empty()
           && mPendingBeatLedTimesNs.front() <= nowNs)
    {
        mPendingBeatLedTimesNs.pop_front();
        SetBeatLedBright(true);
        // Audible timing is scheduled independently on QAudioSink's continuous
        // output clock. Keeping sound out of this GUI timer prevents Pi render
        // stalls from bunching or dropping tones.
        // A 35 ms pulse remains distinct even at 36,000 BPH (100 ms/beat).
        mBeatLedOffTimer.start(35);
    }
}

void MainWindow::SetLabelPixmapFromTheme(QLabel *label, const QString& resourcePath)
{
    if (!label)
        return;

    const QPixmap pixmap(resourcePath);
    if (!pixmap.isNull())
    {
        label->setPixmap(pixmap);
        label->setScaledContents(true);
    }
}

void MainWindow::SetButtonIconFromTheme(QPushButton *button, const QString& resourcePath, int iconSizePx)
{
    if (!button)
        return;

    button->setText(QString());
    button->setIcon(QIcon(resourcePath));
    button->setIconSize(QSize(iconSizePx, iconSizePx));
    button->setMinimumSize(QSize(48, 48));
    button->setMaximumSize(QSize(48, 48));
    button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    /*
     * On macOS, layouts may otherwise use the native style's larger
     * layout-item rectangle instead of the actual QPushButton rectangle.
     * With a tightly packed vertical rail, that can make newly shown
     * 10-position buttons appear to overlap or clip.
     */
    button->setAttribute(Qt::WA_LayoutUsesWidgetRect, true);
    button->setFlat(false);
}

void MainWindow::ConfigureBrandHeaderAndMeasurementIcons(void)
{
    SetLabelPixmapFromTheme(findChild<QLabel*>(QStringLiteral("BrandLogoLabel")),
                            QStringLiteral(":/themes/BrandIcons/balance_logo.png"));
    SetLabelPixmapFromTheme(findChild<QLabel*>(QStringLiteral("BrandWaveformLabel")),
                            QStringLiteral(":/themes/BrandIcons/brand_waveform.svg"));

    SetLabelPixmapFromTheme(findChild<QLabel*>(QStringLiteral("RateIconLabel")),
                            QStringLiteral(":/themes/MeasurementIcons/rate.svg"));
    SetLabelPixmapFromTheme(findChild<QLabel*>(QStringLiteral("BeatErrorIconLabel")),
                            QStringLiteral(":/themes/MeasurementIcons/beat_error.svg"));
    SetLabelPixmapFromTheme(findChild<QLabel*>(QStringLiteral("AmplitudeIconLabel")),
                            QStringLiteral(":/themes/MeasurementIcons/amplitude.svg"));
    SetLabelPixmapFromTheme(findChild<QLabel*>(QStringLiteral("BPHIconLabel")),
                            QStringLiteral(":/themes/MeasurementIcons/bph.svg"));
    SetLabelPixmapFromTheme(findChild<QLabel*>(QStringLiteral("LiftAngleIconLabel")),
                            QStringLiteral(":/themes/MeasurementIcons/lift_angle.svg"));

    if (ui && ui->MeasurementTimerValueLabel)
    {
        // Use a true fixed-pitch font so every digit occupies the same width.
        // Combined with the fixed label width below, this prevents the timer
        // from appearing to expand and contract as different digits are drawn.
        QFont timerFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        timerFont.setPointSizeF(10.0);
        timerFont.setWeight(QFont::ExtraBold);
        timerFont.setKerning(false);
        ui->MeasurementTimerValueLabel->setFont(timerFont);

        const int fixedTimerWidth = ui->MeasurementTimerValueLabel->width();
        ui->MeasurementTimerValueLabel->setFixedWidth(fixedTimerWidth);
        ui->MeasurementTimerValueLabel->setSizePolicy(
            QSizePolicy::Fixed, QSizePolicy::Fixed);
    }

    UpdateModeIndicators();
}

void MainWindow::SynchronizeQuickMicrophoneGainSlider(void)
{
    if (!ui || !ui->QuickMicrophoneGainSlider
        || !ui->MicrophoneGainHorizontalSlider)
        return;

    QSlider* quick = ui->QuickMicrophoneGainSlider;
    QSlider* settings = ui->MicrophoneGainHorizontalSlider;
    const QSignalBlocker blocker(quick);
    quick->setRange(settings->minimum(), settings->maximum());
    quick->setSingleStep(settings->singleStep());
    quick->setPageStep(settings->pageStep());
    quick->setValue(settings->value());
    quick->setEnabled(settings->isEnabled());
    quick->setToolTip(settings->isEnabled()
        ? QStringLiteral("Microphone Gain — release the slider to close")
        : settings->toolTip());
}

void MainWindow::SetQuickMicrophoneGainVisible(bool visible)
{
    if (!ui || !ui->BrandNameLabel || !ui->QuickMicrophoneGainSlider
        || !ui->MeasurementTimerValueLabel)
        return;

    // Do not replace the brand header with a control that the selected audio
    // endpoint cannot use.  The normal Input Device tooltip explains why the
    // hardware control is unavailable.
    if (visible && !ui->MicrophoneGainHorizontalSlider->isEnabled())
        return;

    mQuickMicrophoneGainVisible = visible;
    SynchronizeQuickMicrophoneGainSlider();

    ui->BrandNameLabel->setVisible(!visible);
    ui->QuickMicrophoneGainSlider->setVisible(visible);

    // The measurement timer shares the same header row.  Remember the timer's
    // requested state while the slider is open, then restore that exact state
    // when the slider closes—even if the measurement phase changed meanwhile.
    ui->MeasurementTimerValueLabel->setVisible(
        !visible && mMeasurementTimerRequestedVisible);

    if (visible)
        ui->QuickMicrophoneGainSlider->setFocus(Qt::MouseFocusReason);
}

void MainWindow::ShowHeaderMeasurementSettingPopup(
    HeaderMeasurementSetting setting)
{
    if (!ui || mShuttingDown)
        return;

    if (mWorkerSessionState == WorkerSessionState::Stopping)
    {
        statusBar()->showMessage(
            QStringLiteral("The measurement is pausing; change the setting after it stops."),
            2500);
        return;
    }

    QLabel* anchor = setting == HeaderMeasurementSetting::Bph
        ? ui->BPHValueLabel : ui->LiftAngleValueLabel;
    if (!anchor)
        return;

    if (mHeaderMeasurementSettingPopup)
        mHeaderMeasurementSettingPopup->close();

    QVector<QPair<QString, int>> options;
    int currentValue = 0;
    int columns = 1;
    int pageSize = 1;
    QSize buttonSize;
    QString title;

    if (setting == HeaderMeasurementSetting::Bph)
    {
        title = QStringLiteral("Select BPH");
        columns = 4;
        pageSize = 28; // 4 columns x 7 rows; 56 manual values = two pages.
        buttonSize = QSize(86, 40);
        currentValue = ui->BPHComboBox->currentData().toInt();

        // Read the manual choices from the existing Watch Settings combo box
        // so the popup cannot drift from the detector's supported BPH list.
        // Auto remains permanently visible above the paged manual grid.
        options.reserve(std::max(0, ui->BPHComboBox->count() - 1));
        for (int i = 0; i < ui->BPHComboBox->count(); ++i)
        {
            const int bph = ui->BPHComboBox->itemData(i).toInt();
            if (bph > 0)
                options.append(qMakePair(QString::number(bph), bph));
        }
    }
    else
    {
        title = QStringLiteral("Select Lift Angle");
        columns = 5;
        pageSize = 30; // 5 columns x 6 rows; 1-90 degrees = three pages.
        buttonSize = QSize(62, 40);
        currentValue = ui->LiftAngleSpinBox->value();
        options.reserve(ui->LiftAngleSpinBox->maximum()
                        - ui->LiftAngleSpinBox->minimum() + 1);
        for (int angle = ui->LiftAngleSpinBox->minimum();
             angle <= ui->LiftAngleSpinBox->maximum(); ++angle)
        {
            options.append(qMakePair(QStringLiteral("%1°").arg(angle), angle));
        }
    }

    QFrame* popup = new QFrame(
        this, Qt::Popup | Qt::FramelessWindowHint);
    popup->setObjectName(QStringLiteral("HeaderMeasurementSettingPopup"));
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setFrameShape(QFrame::StyledPanel);
    popup->setFrameShadow(QFrame::Raised);
    mHeaderMeasurementSettingPopup = popup;

    const bool lightTheme = ChronoPulseTheme::isLight();
    const QString selectedText = lightTheme
        ? QStringLiteral("#FFFFFF")
        : ChronoPulsePlotColors::WindowBg.name();
    popup->setStyleSheet(QStringLiteral(
        "QFrame#HeaderMeasurementSettingPopup {"
        " background-color: %1; border: 1px solid %2; border-radius: 8px; }"
        "QLabel#HeaderMeasurementSettingPopupTitle {"
        " color: %3; font-weight: 700; font-size: 12pt; border: none; }"
        "QLabel#HeaderMeasurementSettingPopupRange {"
        " color: %6; font-weight: 700; font-size: 10.5pt; border: none; }"
        "QLabel#HeaderMeasurementSettingPopupHint {"
        " color: %4; font-size: 9.5pt; border: none; }"
        "QLabel#HeaderMeasurementSettingPopupPage {"
        " color: %3; font-weight: 700; font-size: 11pt; border: none; }"
        "QPushButton#HeaderMeasurementSettingPopupButton {"
        " color: %3; background-color: %5; border: 1px solid %2;"
        " border-radius: 6px; padding: 4px 6px;"
        " font-size: 12pt; font-weight: 700; }"
        "QPushButton#HeaderMeasurementSettingPopupButton:hover {"
        " border-color: %6; }"
        "QPushButton#HeaderMeasurementSettingPopupButton:checked {"
        " color: %7; background-color: %6; border-color: %6; }"
        "QPushButton#HeaderMeasurementSettingPopupNavButton {"
        " color: %3; background-color: %5; border: 1px solid %2;"
        " border-radius: 6px; min-width: 58px; min-height: 36px;"
        " font-size: 16pt; font-weight: 800; }"
        "QPushButton#HeaderMeasurementSettingPopupNavButton:hover {"
        " border-color: %6; }"
        "QPushButton#HeaderMeasurementSettingPopupNavButton:disabled {"
        " color: %4; background-color: %1; border-color: %2; }"
        ).arg(ChronoPulsePlotColors::WindowBg.name(),
              ChronoPulsePlotColors::GridMajor.name(),
              ChronoPulsePlotColors::TextPrimary.name(),
              ChronoPulsePlotColors::TextMuted.name(),
              ChronoPulsePlotColors::PlotBg.name(),
              ChronoPulsePlotColors::Cyan.name(),
              selectedText));

    QVBoxLayout* popupLayout = new QVBoxLayout(popup);
    popupLayout->setContentsMargins(10, 9, 10, 10);
    popupLayout->setSpacing(7);

    QLabel* titleLabel = new QLabel(title, popup);
    titleLabel->setObjectName(
        QStringLiteral("HeaderMeasurementSettingPopupTitle"));
    popupLayout->addWidget(titleLabel);

    QLabel* rangeLabel = new QLabel(popup);
    rangeLabel->setObjectName(
        QStringLiteral("HeaderMeasurementSettingPopupRange"));
    popupLayout->addWidget(rangeLabel);

    QLabel* hintLabel = new QLabel(
        mUiRunMode
            ? QStringLiteral("A new value resets the active measurement.")
            : QStringLiteral("Watch Settings updates automatically."),
        popup);
    hintLabel->setObjectName(
        QStringLiteral("HeaderMeasurementSettingPopupHint"));
    popupLayout->addWidget(hintLabel);

    if (setting == HeaderMeasurementSetting::Bph)
    {
        QPushButton* autoButton = new QPushButton(
            QStringLiteral("Auto"), popup);
        autoButton->setObjectName(
            QStringLiteral("HeaderMeasurementSettingPopupButton"));
        autoButton->setCheckable(true);
        autoButton->setChecked(currentValue <= 0);
        autoButton->setMinimumHeight(buttonSize.height());
        autoButton->setToolTip(currentValue <= 0
            ? QStringLiteral("Current selection") : QString());
        connect(autoButton, &QPushButton::clicked, popup,
                [this, popup]()
                {
                    popup->close();
                    ApplyHeaderMeasurementSetting(
                        HeaderMeasurementSetting::Bph, 0);
                });
        popupLayout->addWidget(autoButton);
    }

    QStackedWidget* pageStack = new QStackedWidget(popup);
    pageStack->setObjectName(
        QStringLiteral("HeaderMeasurementSettingPopupPages"));

    const int optionCount = static_cast<int>(options.size());
    const int pageCount = std::max(1,
        (optionCount + pageSize - 1) / pageSize);
    int initialPage = 0;

    for (int pageIndex = 0; pageIndex < pageCount; ++pageIndex)
    {
        QWidget* pageWidget = new QWidget(pageStack);
        QGridLayout* grid = new QGridLayout(pageWidget);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setHorizontalSpacing(6);
        grid->setVerticalSpacing(6);

        const int firstOption = pageIndex * pageSize;
        const int lastOption = std::min(firstOption + pageSize, optionCount);
        for (int optionIndex = firstOption;
             optionIndex < lastOption; ++optionIndex)
        {
            const QString& text = options.at(optionIndex).first;
            const int value = options.at(optionIndex).second;
            QPushButton* button = new QPushButton(text, pageWidget);
            button->setObjectName(
                QStringLiteral("HeaderMeasurementSettingPopupButton"));
            button->setCheckable(true);
            button->setChecked(value == currentValue);
            button->setFixedSize(buttonSize);
            button->setToolTip(value == currentValue
                ? QStringLiteral("Current selection") : QString());

            if (value == currentValue)
                initialPage = pageIndex;

            connect(button, &QPushButton::clicked, popup,
                    [this, popup, setting, value]()
                    {
                        popup->close();
                        ApplyHeaderMeasurementSetting(setting, value);
                    });

            const int pageCell = optionIndex - firstOption;
            grid->addWidget(button,
                            pageCell / columns,
                            pageCell % columns);
        }

        pageStack->addWidget(pageWidget);
    }
    popupLayout->addWidget(pageStack);

    QHBoxLayout* navigationLayout = new QHBoxLayout;
    navigationLayout->setContentsMargins(0, 0, 0, 0);
    navigationLayout->setSpacing(8);

    QPushButton* previousButton = new QPushButton(
        QStringLiteral("◀"), popup);
    previousButton->setObjectName(
        QStringLiteral("HeaderMeasurementSettingPopupNavButton"));
    previousButton->setToolTip(QStringLiteral("Previous page"));

    QLabel* pageLabel = new QLabel(popup);
    pageLabel->setObjectName(
        QStringLiteral("HeaderMeasurementSettingPopupPage"));
    pageLabel->setAlignment(Qt::AlignCenter);
    pageLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    QPushButton* nextButton = new QPushButton(
        QStringLiteral("▶"), popup);
    nextButton->setObjectName(
        QStringLiteral("HeaderMeasurementSettingPopupNavButton"));
    nextButton->setToolTip(QStringLiteral("Next page"));

    navigationLayout->addWidget(previousButton);
    navigationLayout->addWidget(pageLabel, 1);
    navigationLayout->addWidget(nextButton);
    popupLayout->addLayout(navigationLayout);

    const auto updatePagePresentation =
        [setting, pageStack, pageLabel, rangeLabel, previousButton,
         nextButton, options, pageSize, optionCount]()
        {
            const int pageIndex = pageStack->currentIndex();
            const int pages = pageStack->count();
            pageLabel->setText(QStringLiteral("%1 / %2")
                                   .arg(pageIndex + 1)
                                   .arg(pages));
            previousButton->setEnabled(pageIndex > 0);
            nextButton->setEnabled(pageIndex + 1 < pages);

            const int firstOption = pageIndex * pageSize;
            const int lastOption = std::min(
                firstOption + pageSize, optionCount) - 1;
            if (firstOption < 0 || firstOption >= optionCount
                || lastOption < firstOption)
            {
                rangeLabel->clear();
                return;
            }

            if (setting == HeaderMeasurementSetting::Bph)
            {
                rangeLabel->setText(
                    QStringLiteral("Manual %1–%2 bph")
                        .arg(options.at(firstOption).second)
                        .arg(options.at(lastOption).second));
            }
            else
            {
                rangeLabel->setText(
                    QStringLiteral("%1–%2")
                        .arg(options.at(firstOption).first)
                        .arg(options.at(lastOption).first));
            }
        };

    connect(previousButton, &QPushButton::clicked, popup,
            [pageStack]()
            {
                if (pageStack->currentIndex() > 0)
                    pageStack->setCurrentIndex(
                        pageStack->currentIndex() - 1);
            });
    connect(nextButton, &QPushButton::clicked, popup,
            [pageStack]()
            {
                if (pageStack->currentIndex() + 1 < pageStack->count())
                    pageStack->setCurrentIndex(
                        pageStack->currentIndex() + 1);
            });
    connect(pageStack, &QStackedWidget::currentChanged, popup,
            [updatePagePresentation](int)
            {
                updatePagePresentation();
            });

    // Keyboard paging mirrors the visible arrow buttons. Qt::Popup already
    // closes on Escape and when the user clicks outside the popup.
    QShortcut* previousShortcut = new QShortcut(
        QKeySequence(Qt::Key_Left), popup);
    previousShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(previousShortcut, &QShortcut::activated,
            previousButton, &QPushButton::click);

    QShortcut* nextShortcut = new QShortcut(
        QKeySequence(Qt::Key_Right), popup);
    nextShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(nextShortcut, &QShortcut::activated,
            nextButton, &QPushButton::click);

    pageStack->setCurrentIndex(initialPage);
    updatePagePresentation();
    popup->adjustSize();

    const QPoint anchorBottom = anchor->mapToGlobal(
        QPoint(0, anchor->height() + 4));
    const QPoint anchorTop = anchor->mapToGlobal(QPoint(0, -4));
    QScreen* screen = QGuiApplication::screenAt(anchorBottom);
    if (!screen)
        screen = QGuiApplication::primaryScreen();

    QPoint popupPosition = anchorBottom;
    if (screen)
    {
        const QRect available = screen->availableGeometry();
        if (popupPosition.x() + popup->width() > available.right() + 1)
            popupPosition.setX(available.right() + 1 - popup->width());
        if (popupPosition.x() < available.left())
            popupPosition.setX(available.left());

        if (popupPosition.y() + popup->height() > available.bottom() + 1)
            popupPosition.setY(anchorTop.y() - popup->height());
        if (popupPosition.y() < available.top())
            popupPosition.setY(available.top());
    }

    popup->move(popupPosition);
    popup->show();
    popup->raise();
    popup->activateWindow();
}

void MainWindow::ApplyHeaderMeasurementSetting(
    HeaderMeasurementSetting setting, int value)
{
    if (!ui || mShuttingDown
        || mWorkerSessionState == WorkerSessionState::Stopping)
        return;

    bool changed = false;
    QString description;

    if (setting == HeaderMeasurementSetting::Bph)
    {
        const int index = ui->BPHComboBox->findData(value);
        if (index < 0)
            return;

        changed = ui->BPHComboBox->currentIndex() != index;
        if (changed)
            ui->BPHComboBox->setCurrentIndex(index);
        description = value == 0
            ? QStringLiteral("BPH set to Auto")
            : QStringLiteral("BPH set to %1").arg(value);
    }
    else
    {
        const int boundedValue = std::clamp(
            value,
            ui->LiftAngleSpinBox->minimum(),
            ui->LiftAngleSpinBox->maximum());
        changed = ui->LiftAngleSpinBox->value() != boundedValue;
        if (changed)
            ui->LiftAngleSpinBox->setValue(boundedValue);
        description = QStringLiteral("Lift angle set to %1°")
                          .arg(boundedValue);
    }

    if (!changed)
    {
        statusBar()->showMessage(description, 2000);
        return;
    }

    const bool activeMeasurement = mUiRunMode
        && mWorkerSessionState == WorkerSessionState::Running
        && mMeasurementTimingPhase == MeasurementTimingPhase::Measuring;

    if (activeMeasurement)
    {
        // ResetRunningMeasurement recreates the detector from BPHComboBox,
        // reapplies mLiftAngle to every analytics/scope adapter, restarts the
        // measurement timer, and leaves the input worker uninterrupted.
        ResetRunningMeasurement();
        statusBar()->showMessage(
            description + QStringLiteral("; measurement reset"), 3500);
    }
    else if (mUiRunMode
             && mMeasurementTimingPhase == MeasurementTimingPhase::Stabilizing)
    {
        // No samples exist during Live stabilization, but recreate the
        // detector now so the selected setting is ready when acquisition
        // begins. The stabilization countdown itself continues unchanged.
        Reset();
        statusBar()->showMessage(
            description + QStringLiteral("; applied before measurement"),
            3000);
    }
    else
    {
        UpdateLiveMeasurementDisplay();
        statusBar()->showMessage(description, 2500);
    }
}

AudioOutputMode MainWindow::CurrentAudioOutputMode(void) const
{
    if (!ui || !ui->MonitorModeComboBox)
        return AudioOutputMode::None;

    const int storedMode = ui->MonitorModeComboBox->currentData().toInt();
    switch (static_cast<AudioOutputMode>(storedMode))
    {
    case AudioOutputMode::Monitor: return AudioOutputMode::Monitor;
    case AudioOutputMode::BeatTone: return AudioOutputMode::BeatTone;
    default: return AudioOutputMode::None;
    }
}

void MainWindow::CycleAudioOutputModeFromLogo(void)
{
    if (!ui || !ui->MonitorModeComboBox)
        return;

    const AudioOutputMode nextMode =
        NextAudioOutputMode(CurrentAudioOutputMode());

    const int nextIndex = ui->MonitorModeComboBox->findData(
        static_cast<int>(nextMode));
    if (nextIndex < 0)
        return;

    // Setting the shared combo invokes its existing handler, which remains the
    // single authority for updating all Live, Playback, and Simulation workers.
    ui->MonitorModeComboBox->setCurrentIndex(nextIndex);

    statusBar()->showMessage(
        QStringLiteral("Audio output mode: %1.")
            .arg(AudioOutputModeDisplayName(nextMode)),
        2000);
}

void MainWindow::UpdateMonitorLogoToolTip(void)
{
    if (!ui || !ui->BrandLogoLabel || !ui->MonitorModeComboBox)
        return;

    const bool outputAvailable = ui->MonitorModeComboBox->isEnabled()
        && ui->OutputDeviceComboBox->currentIndex() >= 0;
    ui->BrandLogoLabel->setCursor(
        outputAvailable ? Qt::PointingHandCursor : Qt::ArrowCursor);

    if (!outputAvailable)
    {
        ui->BrandLogoLabel->setToolTip(QStringLiteral(
            "Audio output unavailable: no output device is present."));
        return;
    }

    const AudioOutputMode nextMode =
        NextAudioOutputMode(CurrentAudioOutputMode());
    ui->BrandLogoLabel->setToolTip(QStringLiteral(
        "Click to select %1. Cycle: None -> Monitor -> Beat Tone -> None.")
        .arg(AudioOutputModeDisplayName(nextMode)));
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (!ui || !event || event->type() != QEvent::MouseButtonRelease)
        return QMainWindow::eventFilter(watched, event);

    const auto* mouseEvent = static_cast<QMouseEvent*>(event);
    if (mouseEvent->button() != Qt::LeftButton)
        return QMainWindow::eventFilter(watched, event);

    if (watched == ui->BPHValueLabel)
    {
        ShowHeaderMeasurementSettingPopup(HeaderMeasurementSetting::Bph);
        return true;
    }

    if (watched == ui->LiftAngleValueLabel)
    {
        ShowHeaderMeasurementSettingPopup(
            HeaderMeasurementSetting::LiftAngle);
        return true;
    }

    if (watched == ui->BrandNameLabel)
    {
        SetQuickMicrophoneGainVisible(true);
        return true;
    }

    if (watched == ui->BrandLogoLabel)
    {
        if (!ui->MonitorModeComboBox->isEnabled()
            || ui->OutputDeviceComboBox->currentIndex() < 0)
        {
            statusBar()->showMessage(
                QStringLiteral("No audio output device is available."), 3000);
            UpdateMonitorLogoToolTip();
            return true;
        }

        CycleAudioOutputModeFromLogo();
        return true;
    }

    int requestedMode = -1;
    if (watched == ui->ModeLiveStatusLabel)
        requestedMode = LIVE;
    else if (watched == ui->ModePlaybackStatusLabel)
        requestedMode = PLAYBACK;
    else if (watched == ui->ModeSimulationStatusLabel)
        requestedMode = SIM;

    if (requestedMode < 0)
        return QMainWindow::eventFilter(watched, event);

    // Mode changes are intentionally allowed only after the run has fully
    // paused/stopped.  Checking both flags avoids accepting a click during the
    // short worker-shutdown interval where mUiRunMode is already false.
    const bool paused = !mUiRunMode
        && mWorkerSessionState == WorkerSessionState::Idle
        && ui->ModeComboBox->isEnabled();
    if (!paused)
    {
        statusBar()->showMessage(
            QStringLiteral("Pause ChronoPulse before changing mode."), 2500);
        return true;
    }

    const int requestedIndex = ui->ModeComboBox->findData(requestedMode);
    if (requestedIndex < 0)
    {
        const QString unavailableMode = requestedMode == LIVE
            ? QStringLiteral("Live")
            : requestedMode == PLAYBACK
                ? QStringLiteral("Playback")
                : QStringLiteral("Simulator");
        statusBar()->showMessage(
            tr("%1 mode is currently unavailable.").arg(unavailableMode),
            2500);
        return true;
    }

    if (ui->ModeComboBox->currentIndex() != requestedIndex)
        ui->ModeComboBox->setCurrentIndex(requestedIndex);

    return true;
}

void MainWindow::UpdateRunPauseButtonIcon(void)
{
    QPushButton *start = findChild<QPushButton*>(QStringLiteral("StartPushButton"));
    if (!start)
        return;

    const QString controlIconPrefix = ChronoPulseTheme::isLight()
        ? QStringLiteral(":/themes/LightControlIcons/")
        : QStringLiteral(":/themes/ControlIcons/");

    SetButtonIconFromTheme(start,
                           controlIconPrefix +
                               (mUiRunMode ? QStringLiteral("Pause.svg")
                                           : QStringLiteral("Play_Run.svg")),
                           40);
    start->setToolTip(mUiRunMode ? QStringLiteral("Pause / stop current run")
                                 : QStringLiteral("Run"));
}

void MainWindow::UpdateModeIndicators(void)
{
    const QString currentMode = ui && ui->ModeComboBox ? ui->ModeComboBox->currentText() : QString();

    const bool lightTheme = ChronoPulseTheme::isLight();
    auto apply = [lightTheme](QLabel *label, bool active, const QString& darkColor,
                              const QString& lightColor)
    {
        if (!label)
            return;

        const QString activeColor = lightTheme ? lightColor : darkColor;

        // Native Qt tooltips evaluate the hovered widget's local stylesheet.
        // An object-scoped selector preserves the indicator appearance without
        // leaking its 8-point font into the tooltip label.
        if (active)
        {
            label->setStyleSheet(QStringLiteral(
                "QLabel#%1 { font-size: 8pt; font-weight: 700; "
                "border: 1px solid %2; border-radius: 4px; "
                "background-color: %3; color: %2; }")
                .arg(label->objectName(),
                     activeColor,
                     lightTheme ? QStringLiteral("#E7F2F6")
                                : QStringLiteral("#0C3426")));
        }
        else
        {
            label->setStyleSheet(QStringLiteral(
                "QLabel#%1 { font-size: 8pt; font-weight: 700; "
                "border: 1px solid %2; border-radius: 4px; "
                "background-color: %3; color: %4; }")
                .arg(label->objectName(),
                     lightTheme ? QStringLiteral("#9AAEBC") : QStringLiteral("#3E5367"),
                     lightTheme ? QStringLiteral("#EEF3F7") : QStringLiteral("#111F2E"),
                     lightTheme ? QStringLiteral("#60788A") : QStringLiteral("#AEB9C6")));
        }
    };

    const bool modeSelectionAvailable = ui && ui->ModeComboBox
        && ui->ModeComboBox->isEnabled()
        && !mUiRunMode
        && mWorkerSessionState == WorkerSessionState::Idle;
    const auto updateInteraction = [modeSelectionAvailable](QLabel* label,
                                                             const QString& modeName)
    {
        if (!label)
            return;
        label->setCursor(modeSelectionAvailable
            ? Qt::PointingHandCursor
            : Qt::ArrowCursor);
        label->setToolTip(modeSelectionAvailable
            ? QObject::tr("Click to select %1 mode.").arg(modeName)
            : QObject::tr("Pause ChronoPulse to change mode."));
    };

    if (QLabel *live = findChild<QLabel*>(QStringLiteral("ModeLiveStatusLabel")))
    {
        live->setText(QStringLiteral("LIVE"));
        apply(live, currentMode == ModeStrings[LIVE],
              QStringLiteral("#47E38C"), QStringLiteral("#087A4E"));
        updateInteraction(live, QStringLiteral("Live"));
    }
    if (QLabel *playback = findChild<QLabel*>(QStringLiteral("ModePlaybackStatusLabel")))
    {
        playback->setText(QStringLiteral("PLAYBACK"));
        apply(playback, currentMode == ModeStrings[PLAYBACK],
              QStringLiteral("#2ED0FF"), QStringLiteral("#007FA8"));
        updateInteraction(playback, QStringLiteral("Playback"));
    }
    if (QLabel *sim = findChild<QLabel*>(QStringLiteral("ModeSimulationStatusLabel")))
    {
        sim->setText(QStringLiteral("SIM"));
        apply(sim, currentMode == ModeStrings[SIM],
              QStringLiteral("#C179FF"), QStringLiteral("#6E3DB7"));
        updateInteraction(sim, QStringLiteral("Simulator"));
    }
}

void MainWindow::ConfigureIconOnlyRightRail(void)
{
    const QString controlIconPrefix = ChronoPulseTheme::isLight()
        ? QStringLiteral(":/themes/LightControlIcons/")
        : QStringLiteral(":/themes/ControlIcons/");

    SetButtonIconFromTheme(findChild<QPushButton*>(QStringLiteral("ResetPushButton")),
                           controlIconPrefix + QStringLiteral("Reset.svg"), 40);

    const QString positionIconPrefix = ChronoPulseTheme::isLight()
        ? QStringLiteral(":/themes/LightControlIcons/")
        : QStringLiteral(":/themes/ControlIcons/");

    struct PositionIconEntry
    {
        const char* objectName;
        const char* canonicalPosition;
    };
    const PositionIconEntry positionIcons[] = {
        { "PositionDUPushButton",  "DU"  },
        { "PositionDDPushButton",  "DD"  },
        { "PositionCLPushButton",  "CL"  },
        { "PositionCDmPushButton", "CD-" },
        { "PositionCDPushButton",  "CD"  },
        { "PositionCDpPushButton", "CD+" },
        { "PositionCRPushButton",  "CR"  },
        { "PositionCUpPushButton", "CU+" },
        { "PositionCUPushButton",  "CU"  },
        { "PositionCUmPushButton", "CU-" }
    };

    for (const PositionIconEntry& entry : positionIcons)
    {
        if (QPushButton* button = findChild<QPushButton*>(
                QString::fromLatin1(entry.objectName)))
        {
            const QString canonical = QString::fromLatin1(entry.canonicalPosition);
            SetButtonIconFromTheme(
                button,
                positionIconPrefix
                    + WatchAnalysis::positionIconFileName(
                        canonical, mPositionNomenclature),
                40);
            button->setToolTip(
                WatchAnalysis::longPositionName(
                    canonical, mPositionNomenclature));
        }
    }

    if (QPushButton *reset = findChild<QPushButton*>(QStringLiteral("ResetPushButton")))
        reset->setToolTip(QStringLiteral("Reset"));

    UpdateRunPauseButtonIcon();
}

void MainWindow::SetLiveMeasurementLabelText(const QString& objectName, const QString& text)
{
    /*
     * The scopes-primary/right-rail UI contains separate colored labels for
     * each live measurement.  findChild() keeps this helper tolerant of older
     * .ui files during development.
     */
    if (QLabel* label = findChild<QLabel*>(objectName))
        label->setText(text);
}

void MainWindow::UpdateHeaderBphDisplay(void)
{
    if (!ui || !ui->BPHComboBox)
        return;

    const int configuredBph = ui->BPHComboBox->currentData().toInt();
    const bool automaticMode = configuredBph <= 0;

    SetLiveMeasurementLabelText(
        QStringLiteral("BPHLabel"),
        automaticMode ? QStringLiteral("BPH-Auto")
                      : QStringLiteral("BPH-Manual"));

    if (!automaticMode)
    {
        // Manual mode is a setting, not a detector result. Always show the
        // configured value, including before a run, during stabilization, and
        // whenever the input signal is absent.
        SetLiveMeasurementLabelText(
            QStringLiteral("BPHValueLabel"),
            QStringLiteral("%1 bph").arg(configuredBph));
        return;
    }

    // In Auto mode, remember every valid detector result. Do not clear the
    // readout when sync is temporarily lost or Reset starts a new analysis
    // epoch; the label explicitly identifies this as the last Auto result.
    if (mRateErrorEvents.BPH_Valid && mRateErrorEvents.BPH > 0)
        mLastAutoDetectedBph = mRateErrorEvents.BPH;

    SetLiveMeasurementLabelText(
        QStringLiteral("BPHValueLabel"),
        mLastAutoDetectedBph > 0
            ? QStringLiteral("%1 bph").arg(mLastAutoDetectedBph)
            : QStringLiteral("-----"));
}

// --- Trust indicators --------------------------------------------------------
// Per-reading confidence badges. The *State functions are pure logic over a
// chrono::Result (+ the no-data state); thresholds are the agreed starting
// values and are easy to tune here. First match wins, top to bottom.

namespace {
    // Agreed thresholds (see Trust_Indicator_Badges_Design).
    constexpr double RATE_SIGMA_GOOD = 1.0;   // s/day  -> green at/below
    constexpr double RATE_SIGMA_BAD  = 3.0;   // s/day  -> red above
    constexpr double AMP_SIGMA_GOOD  = 12.0;  // deg. Amplitude is the beat-to-beat
                                              // MAD spread of estimates from the weak
                                              // third pulse, so it is naturally noisy
                                              // -- a healthy watch commonly sits at
                                              // 6-10 deg (sigma~6 as
                                              // normal). 5 and even 8 left healthy
                                              // watches stuck amber; 12 reads green for
                                              // a normally-running watch.
    constexpr double AMP_SIGMA_BAD   = 20.0;  // deg. Genuinely collapsing amplitude.
    constexpr int    NOISE_BAD       = 3;     // off-grid taps in window -> red
}

MainWindow::TrustState MainWindow::RateTrustState(const chrono::Result& r, bool noData) const
{
    if (!r.valid || noData)                         { mLastRateState = TrustState::None; return TrustState::None; }
    if (r.rate_sigma > RATE_SIGMA_BAD)              { mLastRateState = TrustState::Bad; return TrustState::Bad; }
    if (!r.full_window)                             { mLastRateState = TrustState::Warming; return TrustState::Warming; }
    if (r.noise_in_window >= NOISE_BAD)             { mLastRateState = TrustState::Bad; return TrustState::Bad; }

    // Good/Loose boundary with hysteresis (same idea as amplitude).
    const double hystMargin = 0.5;   // s/d dead-band above RATE_SIGMA_GOOD
    TrustState s;
    if (mLastRateState == TrustState::Good)
        s = (r.rate_sigma > RATE_SIGMA_GOOD + hystMargin) ? TrustState::Loose : TrustState::Good;
    else
        s = (r.rate_sigma > RATE_SIGMA_GOOD) ? TrustState::Loose : TrustState::Good;
    mLastRateState = s;
    return s;
}

MainWindow::TrustState MainWindow::AmplitudeTrustState(const chrono::Result& r, bool noData) const
{
    if (!r.valid || noData || r.amplitude_deg <= 0.0) { mLastAmpState = TrustState::None; return TrustState::None; }
    if (r.amplitude_sigma > AMP_SIGMA_BAD)          { mLastAmpState = TrustState::Bad; return TrustState::Bad; }
    if (!r.full_window)                             { mLastAmpState = TrustState::Warming; return TrustState::Warming; }
    if (r.noise_in_window >= NOISE_BAD)             { mLastAmpState = TrustState::Bad; return TrustState::Bad; }

    // Good/Loose boundary with hysteresis: if we are already showing Good, don't
    // drop to Loose until sigma climbs a margin ABOVE the good threshold; once
    // Loose, don't return to Good until sigma falls back to/below the good
    // threshold. This stops the green<->amber flicker when sigma sits right on
    // the line (amplitude is naturally noisy, so this happened constantly).
    const double hystMargin = 2.0;   // deg of dead-band above AMP_SIGMA_GOOD
    TrustState s;
    if (mLastAmpState == TrustState::Good)
        s = (r.amplitude_sigma > AMP_SIGMA_GOOD + hystMargin) ? TrustState::Loose : TrustState::Good;
    else
        s = (r.amplitude_sigma > AMP_SIGMA_GOOD) ? TrustState::Loose : TrustState::Good;
    mLastAmpState = s;
    return s;
}

MainWindow::TrustState MainWindow::BeatErrorTrustState(const chrono::Result& r, bool noData) const
{
    // Derived: the engine has no dedicated beat-error stability number, so this
    // inherits from the warming / noise state only (no Loose tier).
    if (!r.valid || noData)            return TrustState::None;
    if (!r.full_window)                return TrustState::Warming;   // warming before noise
    if (r.noise_in_window >= NOISE_BAD) return TrustState::Bad;      // tap on a settled reading
    return TrustState::Good;
}

void MainWindow::ApplyTrustBadge(const QString& objectName, TrustState state)
{
    QLabel* badge = findChild<QLabel*>(objectName);
    if (!badge) return;

    // Style B: a small tinted pill carrying the state glyph, top-right of the
    // card. Colours come from the theme (Green/Amber/Red/TextMuted). A faint
    // outline keeps the pill distinct from a same-coloured value.
    QString glyph, fg;
    const bool lightTheme = ChronoPulseTheme::isLight();
    switch (state)
    {
    case TrustState::Good:    glyph = QStringLiteral("\u2713"); fg = lightTheme ? QStringLiteral("#087A4E") : QStringLiteral("#4DFFB8"); break;
    case TrustState::Warming: glyph = QStringLiteral("\u21BB"); fg = lightTheme ? QStringLiteral("#8A5A00") : QStringLiteral("#F2C94C"); break;
    case TrustState::Loose:   glyph = QStringLiteral("\u26A0"); fg = lightTheme ? QStringLiteral("#8A5A00") : QStringLiteral("#F2C94C"); break;
    case TrustState::Bad:     glyph = QStringLiteral("\u26A0"); fg = lightTheme ? QStringLiteral("#B4233A") : QStringLiteral("#FF5D6C"); break;
    case TrustState::None:
    default:                  glyph = QStringLiteral("\u2014"); fg = lightTheme ? QStringLiteral("#60788A") : QStringLiteral("#7F94AA"); break;
    }

    // Scope the local stylesheet to the badge itself.  Qt's native tooltip
    // label can evaluate the hovered widget's local stylesheet (notably on
    // Windows), so a broad `QLabel { ... }` rule here would leak the badge's
    // 12-point font into its tooltip.  Object-scoping preserves the global
    // 9-point QToolTip appearance used by every other ChronoPulse hint.
    // The tinted background is derived from fg at low alpha; the outline uses
    // the same hue so the badge remains distinct from a similarly coloured value.
    const QString css = QStringLiteral(
        "QLabel#%1 { color:%2; background-color:rgba(%3,%4,%5,0.16);"
        " border:1px solid rgba(%3,%4,%5,0.45); border-radius:8px;"
        " font-size:12pt; font-weight:700; padding:0px; }")
        .arg(objectName, fg)
        .arg(QColor(fg).red()).arg(QColor(fg).green()).arg(QColor(fg).blue());

    badge->setText(glyph);
    badge->setStyleSheet(css);
}

namespace {
QString TrustHintFooter()
{
    return QStringLiteral(
        "Trust describes confidence in the measurement, not whether the value "
        "meets the selected watch tolerance.");
}
}

QString MainWindow::RateTrustHint(TrustState state, const chrono::Result& r) const
{
    QString explanation;
    switch (state)
    {
    case TrustState::Good:
        explanation = QStringLiteral(
            "Rate confidence: Good\n"
            "The rate reading is stable and trusted. Current variation: %1 s/day.")
            .arg(r.rate_sigma, 0, 'f', 1);
        break;

    case TrustState::Loose:
        explanation = QStringLiteral(
            "Rate confidence: Caution\n"
            "The reading is usable, but rate variation is elevated at %1 s/day.")
            .arg(r.rate_sigma, 0, 'f', 1);
        break;

    case TrustState::Bad:
        // Rate sigma is tested before the off-grid-event count in
        // RateTrustState(), so use the same precedence when explaining Bad.
        if (r.rate_sigma > RATE_SIGMA_BAD)
        {
            explanation = QStringLiteral(
                "Rate confidence: Low\n"
                "Rate variation is %1 s/day, above the %2 s/day low-confidence limit.")
                .arg(r.rate_sigma, 0, 'f', 1)
                .arg(RATE_SIGMA_BAD, 0, 'f', 1);
        }
        else
        {
            explanation = QStringLiteral(
                "Rate confidence: Low\n"
                "%1 off-grid events were detected in the current measurement window. "
                "%2 or more lower confidence.")
                .arg(r.noise_in_window)
                .arg(NOISE_BAD);
        }
        break;

    case TrustState::Warming:
        explanation = QStringLiteral(
            "Rate confidence: Warming\n"
            "Confidence is building while ChronoPulse fills a complete measurement window. "
            "The displayed rate may be provisional or the last settled value.");
        break;

    case TrustState::None:
    default:
        explanation = QStringLiteral(
            "Rate confidence: No reading\n"
            "No trustworthy rate measurement is currently available.");
        break;
    }

    return explanation + QStringLiteral("\n\n") + TrustHintFooter();
}

QString MainWindow::AmplitudeTrustHint(TrustState state, const chrono::Result& r) const
{
    QString explanation;
    switch (state)
    {
    case TrustState::Good:
        explanation = QStringLiteral(
            "Amplitude confidence: Good\n"
            "The amplitude reading is stable and trusted. Current variation: %1°.")
            .arg(r.amplitude_sigma, 0, 'f', 1);
        break;

    case TrustState::Loose:
        explanation = QStringLiteral(
            "Amplitude confidence: Caution\n"
            "The reading is usable, but amplitude variation is elevated at %1°.")
            .arg(r.amplitude_sigma, 0, 'f', 1);
        break;

    case TrustState::Bad:
        // Amplitude sigma has the same first-match precedence as the badge
        // state function, so do not report noise when sigma is already Bad.
        if (r.amplitude_sigma > AMP_SIGMA_BAD)
        {
            explanation = QStringLiteral(
                "Amplitude confidence: Low\n"
                "Amplitude variation is %1°, above the %2° low-confidence limit.")
                .arg(r.amplitude_sigma, 0, 'f', 1)
                .arg(AMP_SIGMA_BAD, 0, 'f', 0);
        }
        else
        {
            explanation = QStringLiteral(
                "Amplitude confidence: Low\n"
                "%1 off-grid events were detected in the current measurement window. "
                "%2 or more lower confidence.")
                .arg(r.noise_in_window)
                .arg(NOISE_BAD);
        }
        break;

    case TrustState::Warming:
        explanation = QStringLiteral(
            "Amplitude confidence: Warming\n"
            "Confidence is building while ChronoPulse fills a complete measurement window.");
        break;

    case TrustState::None:
    default:
        explanation = QStringLiteral(
            "Amplitude confidence: No reading\n"
            "No trustworthy amplitude measurement is currently available.");
        break;
    }

    return explanation + QStringLiteral("\n\n") + TrustHintFooter();
}

QString MainWindow::BeatErrorTrustHint(TrustState state, const chrono::Result& r) const
{
    QString explanation;
    switch (state)
    {
    case TrustState::Good:
        explanation = QStringLiteral(
            "Beat Error confidence: Good\n"
            "The measurement window is complete and no excessive off-grid events are present.");
        break;

    case TrustState::Bad:
        explanation = QStringLiteral(
            "Beat Error confidence: Low\n"
            "%1 off-grid events were detected in the current measurement window. "
            "%2 or more lower confidence.")
            .arg(r.noise_in_window)
            .arg(NOISE_BAD);
        break;

    case TrustState::Warming:
        explanation = QStringLiteral(
            "Beat Error confidence: Warming\n"
            "Confidence is building while ChronoPulse fills a complete measurement window.");
        break;

    case TrustState::Loose:
        // Beat Error currently has no independent stability statistic, so the
        // state logic does not normally produce Loose. Keep a defensive hint
        // here so a future state extension never yields an empty tooltip.
        explanation = QStringLiteral(
            "Beat Error confidence: Caution\n"
            "The measurement is available, but confidence is reduced.");
        break;

    case TrustState::None:
    default:
        explanation = QStringLiteral(
            "Beat Error confidence: No reading\n"
            "No trustworthy beat-error measurement is currently available.");
        break;
    }

    return explanation + QStringLiteral("\n\n") + TrustHintFooter();
}

void MainWindow::ApplyTrustHintToMeasurement(const QString& valueLabelObjectName,
                                             const QString& badgeObjectName,
                                             const QString& hint)
{
    /*
     * Keep trust help attached to the two places users naturally associate
     * with measurement confidence: the trust badge and the live numeric
     * value.  Do not blanket the whole card with the tooltip; doing so makes
     * ordinary caption labels ("Rate", "Beat Error", "Amplitude") appear to
     * own the trust explanation and makes the intended value hover area less
     * obvious.
     *
     * These labels have object-scoped styles in MainWindow.ui.  That detail
     * matters on Windows because Qt's native tooltip can otherwise inherit a
     * source QLabel's local font declaration instead of the global 9-pt
     * QToolTip style.
     */
    if (QLabel* valueLabel = findChild<QLabel*>(valueLabelObjectName))
        valueLabel->setToolTip(hint);

    if (QLabel* badge = findChild<QLabel*>(badgeObjectName))
        badge->setToolTip(hint);
}

void MainWindow::SuspendContinuousIntegrationForSignalLoss()
{
    // A lost detector lock does not reset the input sample clock or imply a
    // different watch. Preserve capture rows, ISO 0h, and both modes' elapsed
    // origins. Power Reserve continues listening for its no-beat confirmation.
    // Only the integration spanning the interruption is discarded. This also
    // runs on reacquisition: unsynchronized events must not seed the new fit.
    if ((mActiveMeasurementRunType != MeasurementRunType::Isochronism
         && mActiveMeasurementRunType != MeasurementRunType::PowerReserve)
        || !MeasurementDataCollectionActive())
        return;
    mAnalytics.invalidateIntegrationWindow();
    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve && mPowerReserveWidget)
        mPowerReserveWidget->controller()->invalidateMeasurement();
    mLastPositionCaptureCompletedBeatIndex = -1;
    InvalidateDeviationCollectionGate();
}

void MainWindow::CheckForNoData()
{
    // Active stop detection. Thresholds scale with the beat period so they
    // behave at every rate (1 Hz to ~8 Hz). On the transition into the no-data
    // state this refreshes the readout so values blank and the trust badges drop
    // to grey together (see below), then maintains engine hygiene.
    if (!mUiRunMode
        || mMeasurementTimingPhase != MeasurementTimingPhase::Measuring
        || !mEverSynced)
    {
        return; // nothing meaningful before first lock or after the deadline
    }

    const double beatMs  = (mLastEventBph > 0) ? 3600000.0 / (double)mLastEventBph : 250.0;
    const qint64 noDataMs = (qint64)std::max(NO_DATA_MIN_MS,       NO_DATA_BEATS       * beatMs);
    const qint64 resetMs  = (qint64)std::max(NO_DATA_RESET_MIN_MS, NO_DATA_RESET_BEATS * beatMs);
    const qint64 silent   = mEventClock.elapsed() - mLastEventMs;

    const bool wasNoData = mNoData;
    if (silent > noDataMs)  mNoData = true;           // stop detected

    // When the stop is first detected, events have ceased -- so nothing else
    // will trigger a redraw. Refresh once here so the readout blanks and the
    // trust badges drop to grey immediately, instead of freezing on the last
    // (now stale) live frame.
    if (mNoData && !wasNoData)
    {
        SuspendContinuousIntegrationForSignalLoss();
        if (mActiveMeasurementRunType == MeasurementRunType::Isochronism)
            statusBar()->showMessage(QStringLiteral(
                "ISO signal unavailable: waiting for a fresh integration; 0h and target time are preserved."), 8000);
        UpdateLiveMeasurementDisplay();
        UpdateBeatIndicatorState();
    }

    if (silent > resetMs && !mNoDataReset)            // long silence -> discard stale window
    {
        mNoDataReset = true;                          // once per silence; cleared on next event
        // Silence alone does not destroy a continuous run's acquisition origin.
        // ISO keeps its deadline; Power Reserve keeps listening. Audio clock
        // discontinuities and material BPH changes still fail closed elsewhere.
        if (mActiveMeasurementRunType == MeasurementRunType::Isochronism
            || mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        {
            SuspendContinuousIntegrationForSignalLoss();
            return;
        }
        QString resetError;
        if (!RestartMeasurementEpoch(
                MeasurementEpochResetReason::ExtendedSignalLoss,
                true,
                &resetError))
        {
            StopAfterMeasurementEpochRestartFailure(
                MeasurementEpochResetReason::ExtendedSignalLoss,
                resetError);
            return;
        }

        statusBar()->showMessage(
            QStringLiteral(
                "Extended signal loss: the measurement restarted from zero."),
            5000);
    }
}

void MainWindow::ResetDeviationCollectionGate(void)
{
    mDeviationStartupPhase =
        DeviationStartupPhase::WaitingForCompleteMeasurement;
    mDeviationDisplayStarted = false;
    mDevHaveLastRecord = false;
    mLastDeviationCompletedBeatIndex = -1;
}

void MainWindow::InvalidateDeviationCollectionGate(void)
{
    // Stop accepting deviation samples until a newly completed, full-window
    // measurement arrives. Existing statistics and an already visible graph
    // are preserved; this is a collection pause, not a data reset.
    mDeviationStartupPhase =
        DeviationStartupPhase::WaitingForCompleteMeasurement;

    // If the analytics engine itself was reset, there is no graph to preserve.
    // Restart the visual first-draw threshold along with the empty statistics.
    if (mAnalytics.deviationRate().n == 0
        && mAnalytics.deviationAmplitude().n == 0)
    {
        mDeviationDisplayStarted = false;
    }

    // Mark the current completed beat as examined. This prevents an A-event UI
    // refresh after a dropout from re-inserting the last pre-dropout result; a
    // matching C event must complete a genuinely new beat before recording can
    // resume.
    mLastDeviationCompletedBeatIndex =
        static_cast<qint64>(mAnalytics.latestCompletedBeatIndex());
}

bool MainWindow::IsCompleteDeviationMeasurement(
    const chrono::Result& result) const
{
    // "Complete" describes the measurement process, not whether the watch's
    // values happen to be steady. Both rate and amplitude must come from the
    // fully populated integration window, and the rate fit must have enough
    // points to be past its cold-start condition.
    return WatchAnalysis::isCompleteMeasurement(result);
}

void MainWindow::RecordCompleteDeviationMeasurement(
    const chrono::Result& result)
{
    Q_ASSERT(IsCompleteDeviationMeasurement(result));

    const int currentBph = mLastEventBph;
    if (currentBph <= 0)
    {
        InvalidateDeviationCollectionGate();
        return;
    }

    // A detector/analytics reset clears both cumulative statistics. Mirror
    // that reset in the presentation gate so the replacement signal must again
    // build a substantive first histogram. This avoids relying on exact BPH
    // equality, which can legitimately vary by a count during acquisition.
    if (mAnalytics.deviationRate().n == 0
        && mAnalytics.deviationAmplitude().n == 0)
    {
        mDeviationDisplayStarted = false;
    }

    // recordSample() repeats the completeness checks defensively. Keeping the
    // validation in both layers prevents future call sites from accidentally
    // admitting provisional startup values into the cumulative statistics.
    mAnalytics.recordSample(result);

    const long completeSampleCount = qMin(
        mAnalytics.deviationRate().n,
        mAnalytics.deviationAmplitude().n);

    if (!mDeviationDisplayStarted
        && completeSampleCount >= DEV_INITIAL_DISPLAY_SAMPLES)
    {
        mDeviationDisplayStarted = true;
    }

    mDeviationStartupPhase = mDeviationDisplayStarted
        ? DeviationStartupPhase::Live
        : DeviationStartupPhase::CollectingInitialSamples;
}

void MainWindow::UpdateLiveMeasurementDisplay(void)
{
    /* v17: value strings intentionally include units: s/d, ms, °, bph, °. */
    // Live stabilization now occurs before the audio worker is started, so no
    // new readings can be produced.  Keep this UI guard as a defensive measure
    // to ensure stale values can never be presented during the countdown.
    const bool suppressMeasurementReadout =
        mMeasurementTimingPhase == MeasurementTimingPhase::Stabilizing;

    QString rateError;
    QString beatError;
    QString amplitude;
    QString liftAngle;

    // Engine config (amplitude mode, gate) and the integration selection are
    // settings held in the engine.  The display asks for the current internal
    // result, then publishes it only when the measurement phase is active and
    // the no-data watchdog has not declared the signal stale.
    chrono::Result tgr = mAnalytics.result();

    // A reading is only "live" when the engine reports it valid AND the watchdog
    // has not flagged a stop. Coupling these fixes two faults: (1) stale values
    // kept showing after the watch was removed because the engine window stays
    // valid for a while, and (2) the badges (which key off mNoData) disagreed
    // with the readout (which did not). Now they move together: watch removed ->
    // values blank AND badges go grey.
    const bool haveData =
        !suppressMeasurementReadout && tgr.valid && !mNoData;

    // Deviation recording accepts only complete measurement results. The
    // configured mechanical stabilization delay occurs before acquisition, and
    // this second gate rejects partial integration windows and cold rate fits.
    // It does not judge whether the watch result itself is steady or drifting.
    if (MeasurementDataCollectionActive())
    {
        if (!haveData)
        {
            InvalidateDeviationCollectionGate();
        }
        else
        {
            const qint64 completedBeatIndex = static_cast<qint64>(
                mAnalytics.latestCompletedBeatIndex());
            const bool haveNewCompletedBeat = completedBeatIndex >= 0
                && completedBeatIndex != mLastDeviationCompletedBeatIndex;

            if (haveNewCompletedBeat)
            {
                // Evaluate each completed beat only once. A-event refreshes may
                // occur before the matching C event has committed a new beat,
                // and UI-only refreshes must never duplicate a measurement.
                mLastDeviationCompletedBeatIndex = completedBeatIndex;

                if (!IsCompleteDeviationMeasurement(tgr))
                {
                    InvalidateDeviationCollectionGate();
                }
                else
                {
                    // The current line follows every complete reading. The
                    // cumulative histogram remains capped at 4 Hz below, so a
                    // legitimate newest value may lie outside its min/max.
                    mAnalytics.updateDeviationCurrent(tgr);
                    if (mDeviationDisplayStarted)
                        mDeviationStartupPhase = DeviationStartupPhase::Live;

                    const qint64 nowMs = mEventClock.elapsed();
                    if (!mDevHaveLastRecord
                        || (nowMs - mLastDevRecordMs)
                            >= DEV_RECORD_INTERVAL_MS)
                    {
                        RecordCompleteDeviationMeasurement(tgr);
                        mLastDevRecordMs = nowMs;
                        mDevHaveLastRecord = true;
                    }
                }
            }
        }
    }

    // Rate is a windowed slope; during cold-start warm-up (rate_warming) it is
    // not yet trustworthy, so hold the last settled value rather than flash the
    // spike. The Rate badge already shows the settling glyph. Until a settled
    // rate exists (very first measurement) show the blank. A dropout (!haveData)
    // clears the hold so a fresh watch never inherits the previous one's rate.
    if (!haveData)
    {
        rateError = QStringLiteral("------");
        mHaveDisplayRate = false;
    }
    else if (tgr.rate_warming)
    {
        rateError = mHaveDisplayRate
                        ? QString::asprintf("%+.1f s/d", mLastDisplayRate)
                        : QStringLiteral("------");
    }
    else
    {
        mLastDisplayRate = tgr.rate;
        mHaveDisplayRate = true;
        rateError = QString::asprintf("%+.1f s/d", tgr.rate);
    }

    if (haveData)
        beatError = QStringLiteral("%1 ms").arg(tgr.beat_err_ms, 0, 'f', 1);
    else
        beatError = QStringLiteral("----");

    if (haveData && tgr.amplitude_deg > 0.0)
        amplitude = QStringLiteral("%1°").arg(qRound64(tgr.amplitude_deg));
    else
        amplitude = QStringLiteral("---");

    liftAngle = QStringLiteral("%1°").arg(qRound64(mLiftAngle));

    // Trust indicators use the same publication gate as the numeric values.
    // During stabilization, or after the no-data watchdog declares a stop,
    // badges remain neutral instead of endorsing a provisional/stale reading.
    const bool noPublishedReading = mNoData || suppressMeasurementReadout;
    const TrustState rateTrust = RateTrustState(tgr, noPublishedReading);
    const TrustState amplitudeTrust = AmplitudeTrustState(tgr, noPublishedReading);
    const TrustState beatErrorTrust = BeatErrorTrustState(tgr, noPublishedReading);

    ApplyTrustBadge(QStringLiteral("RateTrustBadge"), rateTrust);
    ApplyTrustBadge(QStringLiteral("AmplitudeTrustBadge"), amplitudeTrust);
    ApplyTrustBadge(QStringLiteral("BeatErrorTrustBadge"), beatErrorTrust);

    // Keep the hover explanation synchronized with the exact badge verdict and
    // the Result that produced it.  This explains *why* a warning is present
    // without duplicating or changing any measurement-engine thresholds.
    ApplyTrustHintToMeasurement(QStringLiteral("RateValueLabel"),
                                QStringLiteral("RateTrustBadge"),
                                RateTrustHint(rateTrust, tgr));
    ApplyTrustHintToMeasurement(QStringLiteral("AmplitudeValueLabel"),
                                QStringLiteral("AmplitudeTrustBadge"),
                                AmplitudeTrustHint(amplitudeTrust, tgr));
    ApplyTrustHintToMeasurement(QStringLiteral("BeatErrorValueLabel"),
                                QStringLiteral("BeatErrorTrustBadge"),
                                BeatErrorTrustHint(beatErrorTrust, tgr));

    // Deviation tab: redraw the cumulative histograms/stats from the engine.
    UpdateDeviationDisplay();

    // Feed the trace displays from the same completed full-window samples
    // that are accepted by the database capture path.  This keeps the live
    // trace visually stable when Pause finalizes and reloads the stored data.
    if (haveData)
    {
        CaptureTourbillonPolarMeasurement(tgr);
        CaptureLiveMeasurementSample(tgr);
    }

    const bool hasDashboardLabels =
        findChild<QLabel*>(QStringLiteral("RateValueLabel")) &&
        findChild<QLabel*>(QStringLiteral("BeatErrorValueLabel")) &&
        findChild<QLabel*>(QStringLiteral("AmplitudeValueLabel")) &&
        findChild<QLabel*>(QStringLiteral("BPHValueLabel"));

    if (hasDashboardLabels)
    {
        SetLiveMeasurementLabelText(QStringLiteral("RateValueLabel"), rateError);
        SetLiveMeasurementLabelText(QStringLiteral("BeatErrorValueLabel"), beatError);
        SetLiveMeasurementLabelText(QStringLiteral("AmplitudeValueLabel"), amplitude);
        UpdateHeaderBphDisplay();
        SetLiveMeasurementLabelText(QStringLiteral("LiftAngleValueLabel"), liftAngle);
        return;
    }

}


void MainWindow::InitializeDeviationDisplay(void)
{
    chrono::resetDeviationStats(mStoredDeviationRate, chrono::kDeviationRateBinWidth);
    chrono::resetDeviationStats(mStoredDeviationAmplitude, chrono::kDeviationAmplitudeBinWidth);
    chrono::resetDeviationStats(mCompletedDeviationRate, chrono::kDeviationRateBinWidth);
    chrono::resetDeviationStats(mCompletedDeviationAmplitude, chrono::kDeviationAmplitudeBinWidth);

    QVBoxLayout* rootLayout = new QVBoxLayout(ui->DeviationTab);
    rootLayout->setContentsMargins(8, 8, 8, 8);
    rootLayout->setSpacing(6);

    QFrame* controlPanel = new QFrame(ui->DeviationTab);
    controlPanel->setObjectName(QStringLiteral("WatchAnalysisPanel"));
    controlPanel->setFrameShape(QFrame::StyledPanel);
    // This header is chrome, not graph content. Keep its height at the layout's
    // size hint so vertical growth is reserved for the two deviation plots.
    controlPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    QHBoxLayout* controls = new QHBoxLayout(controlPanel);
    controls->setContentsMargins(10, 5, 10, 5);
    controls->setSpacing(7);

    mDeviationActiveWatchLabel = new QLabel(
        QStringLiteral("No active watch record"), controlPanel);
    mDeviationActiveWatchLabel->setObjectName(
        QStringLiteral("WatchAnalysisActiveRecord"));
    mDeviationActiveWatchLabel->setMinimumWidth(240);
    mDeviationActiveWatchLabel->setTextInteractionFlags(
        Qt::TextSelectableByMouse);
    controls->addWidget(mDeviationActiveWatchLabel, 1);

    QLabel* positionLabel = new QLabel(
        QStringLiteral("Position"), controlPanel);
    positionLabel->setObjectName(QStringLiteral("WatchAnalysisFieldLabel"));
    controls->addWidget(positionLabel);

    mDeviationPositionComboBox = new QComboBox(controlPanel);
    mDeviationPositionComboBox->setMinimumWidth(145);
    mDeviationPositionComboBox->setToolTip(QStringLiteral(
        "Select a stored watch position from the active position set. This "
        "does not change the right-side position used to record a new run. "
        "When a normal run starts, the selector follows the latched run "
        "position and remains locked until Stop."));
    controls->addWidget(mDeviationPositionComboBox);

    // Populate from PositionSetDefinition instead of allPositions(). The
    // selector is rebuilt again whenever the active position set changes.
    RefreshDeviationPositionChoices();

    QPushButton* deviationExportButton = new QPushButton(
        QStringLiteral("Export Image"), controlPanel);
    deviationExportButton->setObjectName(
        QStringLiteral("WatchAnalysisPrimaryButton"));
    deviationExportButton->setToolTip(QStringLiteral(
        "Export both Deviation graphs as one PNG image."));
    deviationExportButton->setMinimumWidth(132);
    controls->addWidget(deviationExportButton);
    connect(deviationExportButton,
            &QPushButton::clicked,
            this,
            &MainWindow::ExportDeviationImage);

    rootLayout->addWidget(controlPanel);

    mDeviationStatusLabel = new QLabel(ui->DeviationTab);
    mDeviationStatusLabel->setObjectName(QStringLiteral("WatchAnalysisStatus"));
    mDeviationStatusLabel->setMinimumHeight(18);
    mDeviationStatusLabel->setWordWrap(false);
    mDeviationStatusLabel->setSizePolicy(
        QSizePolicy::Expanding, QSizePolicy::Fixed);
    rootLayout->addWidget(mDeviationStatusLabel);

    // The plots were created by MainWindow.ui. The layout is their sole geometry
    // owner: MainWindowResize.cpp must never call setGeometry() on these widgets.
    // A modest minimum height protects axis labels and the live-current marker,
    // while equal stretch factors divide all remaining height evenly.
    constexpr int MinimumDeviationPlotHeight = 180;
    ui->DeviationRatePlot->setMinimumHeight(MinimumDeviationPlotHeight);
    ui->DeviationAmpPlot->setMinimumHeight(MinimumDeviationPlotHeight);
    ui->DeviationRatePlot->setSizePolicy(
        QSizePolicy::Expanding, QSizePolicy::Expanding);
    ui->DeviationAmpPlot->setSizePolicy(
        QSizePolicy::Expanding, QSizePolicy::Expanding);
    rootLayout->addWidget(ui->DeviationRatePlot, 1);
    rootLayout->addWidget(ui->DeviationAmpPlot, 1);
    rootLayout->setStretch(0, 0);
    rootLayout->setStretch(1, 0);
    rootLayout->setStretch(2, 1);
    rootLayout->setStretch(3, 1);

    connect(mDeviationPositionComboBox,
            qOverload<int>(&QComboBox::activated),
            this,
            [this](int)
            {
                // A completed live graph is intentionally frozen when Stop is
                // pressed.  Changing the stored-position selector is an explicit
                // request to leave that frozen view and load database data.
                mShowCompletedDeviation = false;
                mStoredDeviationDirty = true;
                if (!mUiRunMode
                    && ui->GraphicsTabWidget->currentWidget() == ui->DeviationTab)
                {
                    RefreshStoredDeviationDisplay();
                }
            });

    const int tabIndex = ui->GraphicsTabWidget->indexOf(ui->DeviationTab);
    if (tabIndex >= 0)
    {
        ui->GraphicsTabWidget->setTabToolTip(
            tabIndex,
            QStringLiteral(
                "Live deviation plus stored rate and amplitude deviation for "
                "one selected watch position. Right-side position buttons "
                "control database recording."));
    }

    ClearStoredDeviationDisplay(
        QStringLiteral("Select an active watch record in Watch Records."));
}

void MainWindow::RefreshDeviationPositionChoices(void)
{
    if (!mDeviationPositionComboBox)
        return;

    const WatchAnalysis::PositionSetDefinition& definition =
        WatchAnalysis::positionSetDefinition(mCurrentPositionMode);

    // Preserve the current stored-view selection whenever it remains valid.
    // If it no longer belongs to the selected set, prefer the right-rail
    // position, then the first allowed position. Signals stay blocked so a
    // position-set change does not masquerade as a user selection.
    const QString previousPosition =
        mDeviationPositionComboBox->currentData().toString().trimmed().toUpper();
    const QString currentRunPosition =
        mCurrentWatchPosition.trimmed().toUpper();

    QSignalBlocker blocker(mDeviationPositionComboBox);
    mDeviationPositionComboBox->clear();
    for (const QString& position : definition.positions)
    {
        mDeviationPositionComboBox->addItem(
            WatchAnalysis::displayNameForPosition(position, mPositionNomenclature), position);
    }

    int index = mDeviationPositionComboBox->findData(previousPosition);
    if (index < 0 && definition.positions.contains(currentRunPosition))
        index = mDeviationPositionComboBox->findData(currentRunPosition);
    if (index < 0 && mDeviationPositionComboBox->count() > 0)
        index = 0;

    if (index >= 0)
        mDeviationPositionComboBox->setCurrentIndex(index);

    const QString selectedPosition =
        mDeviationPositionComboBox->currentData().toString();
    if (selectedPosition != previousPosition)
    {
        if (!mUiRunMode)
            mShowCompletedDeviation = false;
        mStoredDeviationDirty = true;
    }
}

void MainWindow::SetDeviationActiveWatch(qint64 watchId,
                                         const QString& description)
{
    const bool activeWatchChanged = (watchId != mDeviationWatchId);
    if (activeWatchChanged)
        mShowCompletedDeviation = false;

    mDeviationWatchId = watchId;
    mDeviationWatchDescription = description.trimmed();
    mStoredDeviationDirty = true;

    if (mDeviationActiveWatchLabel)
    {
        mDeviationActiveWatchLabel->setText(
            watchId > 0
                ? QStringLiteral("Active record: %1").arg(
                      mDeviationWatchDescription.isEmpty()
                          ? QStringLiteral("Record %1").arg(watchId)
                          : mDeviationWatchDescription)
                : QStringLiteral("No active watch record"));
    }

    if (watchId > 0 && mWatchDatabase.isOpen()
        && mDeviationPositionComboBox)
    {
        QString error;
        const QVector<WatchPositionSummary> summaries =
            mWatchDatabase.positionSummaries(watchId, &error);
        if (error.isEmpty() && !summaries.isEmpty())
        {
            const QString current =
                mDeviationPositionComboBox->currentData().toString();
            const bool currentAvailable = std::any_of(
                summaries.cbegin(), summaries.cend(),
                [&current](const WatchPositionSummary& summary)
                {
                    return summary.position == current
                        && summary.sampleCount > 0;
                });
            if (!currentAvailable)
            {
                const auto first = std::find_if(
                    summaries.cbegin(), summaries.cend(),
                    [this](const WatchPositionSummary& summary)
                    {
                        return summary.sampleCount > 0
                            && mDeviationPositionComboBox->findData(
                                   summary.position) >= 0;
                    });
                if (first != summaries.cend())
                {
                    const int index = mDeviationPositionComboBox->findData(
                        first->position);
                    if (index >= 0)
                    {
                        const QSignalBlocker blocker(
                            mDeviationPositionComboBox);
                        mDeviationPositionComboBox->setCurrentIndex(index);
                        mStoredDeviationDirty = true;
                    }
                }
            }
        }
    }

    if (!mUiRunMode
        && ui->GraphicsTabWidget->currentWidget() == ui->DeviationTab)
    {
        RefreshStoredDeviationDisplay();
    }
    else if (watchId <= 0)
    {
        ClearStoredDeviationDisplay(
            QStringLiteral("Select an active watch record in Watch Records."));
    }
    else
    {
        ClearStoredDeviationDisplay(
            QStringLiteral("Open this tab to load stored deviation data."));
        mStoredDeviationDirty = true;
    }
}

void MainWindow::SetDeviationPreferredPosition(const QString& position)
{
    if (!mDeviationPositionComboBox)
        return;

    const int index = mDeviationPositionComboBox->findData(
        position.trimmed().toUpper());
    if (index < 0 || index == mDeviationPositionComboBox->currentIndex())
        return;

    const QSignalBlocker blocker(mDeviationPositionComboBox);
    mDeviationPositionComboBox->setCurrentIndex(index);
    if (!mUiRunMode)
        mShowCompletedDeviation = false;
    mStoredDeviationDirty = true;

    if (!mUiRunMode
        && ui->GraphicsTabWidget->currentWidget() == ui->DeviationTab)
    {
        RefreshStoredDeviationDisplay();
    }
}

void MainWindow::SynchronizeDeviationForRunStart(void)
{
    if (!mDeviationPositionComboBox)
        return;

    // A normal positional run owns one immutable right-rail position. Mirror
    // that latched position into Deviation at run start so the disabled combo
    // always identifies the live/stored bucket receiving this run. Do not bind
    // the selector to a Tourbillon cage start position: Polar samples are kept
    // in dedicated tables and never become ordinary CU/CR/CD/CL Deviation
    // records.
    if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar)
        return;

    const QString runPosition = mCurrentWatchPosition.trimmed().toUpper();
    if (runPosition.isEmpty())
        return;

    int index = mDeviationPositionComboBox->findData(runPosition);
    if (index < 0)
    {
        // A missing entry means the selector is stale relative to the active
        // centralized position-set definition. Rebuild once, then warn rather
        // than silently showing a different position during the run.
        RefreshDeviationPositionChoices();
        index = mDeviationPositionComboBox->findData(runPosition);
    }

    if (index < 0)
    {
        qWarning() << "Deviation selector does not contain active run position"
                   << runPosition;
        return;
    }

    const QSignalBlocker blocker(mDeviationPositionComboBox);
    mDeviationPositionComboBox->setCurrentIndex(index);
    mShowCompletedDeviation = false;
    mStoredDeviationDirty = true;
}

void MainWindow::ClearStoredDeviationDisplay(const QString& message)
{
    mShowCompletedDeviation = false;
    chrono::resetDeviationStats(mStoredDeviationRate, chrono::kDeviationRateBinWidth);
    chrono::resetDeviationStats(mStoredDeviationAmplitude, chrono::kDeviationAmplitudeBinWidth);
    mStoredDeviationDirty = false;
    if (mDeviationStatusLabel)
        mDeviationStatusLabel->setText(message);
    UpdateDeviationDisplay();
}

void MainWindow::RefreshStoredDeviationDisplay(void)
{
    // Saving the just-finished run marks stored analysis dirty and can trigger a
    // refresh automatically.  Preserve the exact live histogram until the user
    // explicitly changes the stored-position selector; otherwise Stop appears
    // to add or move a rate sample while the graph is being rebuilt from SQLite.
    if (mShowCompletedDeviation)
    {
        mStoredDeviationDirty = true;
        UpdateDeviationDisplay();
        return;
    }

    if (mUiRunMode)
    {
        mStoredDeviationDirty = true;
        UpdateDeviationDisplay();
        return;
    }

    chrono::resetDeviationStats(mStoredDeviationRate, chrono::kDeviationRateBinWidth);
    chrono::resetDeviationStats(mStoredDeviationAmplitude, chrono::kDeviationAmplitudeBinWidth);
    mStoredDeviationDirty = false;

    if (!mWatchDatabase.isOpen())
    {
        if (mDeviationStatusLabel)
            mDeviationStatusLabel->setText(
                QStringLiteral("The watch database is unavailable."));
        UpdateDeviationDisplay();
        return;
    }
    if (mDeviationWatchId <= 0)
    {
        if (mDeviationStatusLabel)
            mDeviationStatusLabel->setText(
                QStringLiteral("Select an active watch record in Watch Records."));
        UpdateDeviationDisplay();
        return;
    }
    if (!mDeviationPositionComboBox)
        return;

    const QString position =
        mDeviationPositionComboBox->currentData().toString();
    QString error;
    // Very long runs can contain millions of raw trace rows. The database
    // routine returns an evenly spaced subset when necessary, preserving the
    // distribution while keeping the historical Deviation view responsive.
    const QVector<WatchMeasurementSample> samples =
        mWatchDatabase.measurementSamples(
            mDeviationWatchId, position, &error, 100000);
    if (!error.isEmpty())
    {
        if (mDeviationStatusLabel)
            mDeviationStatusLabel->setText(error);
        UpdateDeviationDisplay();
        return;
    }
    if (samples.isEmpty())
    {
        if (mDeviationStatusLabel)
        {
            mDeviationStatusLabel->setText(
                QStringLiteral("No stored deviation data is available for %1.")
                    .arg(WatchAnalysis::displayNameForPosition(position, mPositionNomenclature)));
        }
        UpdateDeviationDisplay();
        return;
    }

    qint64 lastAcceptedElapsed = -DEV_RECORD_INTERVAL_MS;
    for (const WatchMeasurementSample& sample : samples)
    {
        // Match the live Deviation display's four-readings-per-second cadence
        // when the stored trace is dense. For an already decimated long run,
        // every returned sample is naturally farther apart and is retained.
        if (sample.elapsedMilliseconds - lastAcceptedElapsed
            < DEV_RECORD_INTERVAL_MS)
        {
            continue;
        }
        lastAcceptedElapsed = sample.elapsedMilliseconds;
        chrono::addDeviationSample(mStoredDeviationRate,
                          sample.rateSecondsPerDay);
        if (sample.amplitudeDegrees > 0.0)
        {
            chrono::addDeviationSample(mStoredDeviationAmplitude,
                              sample.amplitudeDegrees);
        }
    }

    // The marker line represents the latest completed reading even when that
    // final row fell inside the 250 ms histogram cadence interval.
    const WatchMeasurementSample& latest = samples.constLast();
    if (std::isfinite(latest.rateSecondsPerDay))
    {
        mStoredDeviationRate.current = latest.rateSecondsPerDay;
        mStoredDeviationRate.has_current = true;
    }
    if (latest.amplitudeDegrees > 0.0
        && std::isfinite(latest.amplitudeDegrees))
    {
        mStoredDeviationAmplitude.current = latest.amplitudeDegrees;
        mStoredDeviationAmplitude.has_current = true;
    }

    if (mDeviationStatusLabel)
    {
        mDeviationStatusLabel->setText(
            QStringLiteral(
                "Stored %1 deviation from the latest completed run. "
                "A new recorded run for this position replaces it.")
                .arg(WatchAnalysis::displayNameForPosition(position, mPositionNomenclature)));
    }
    UpdateDeviationDisplay();
}

void MainWindow::UpdateDeviationDisplay(void)
{
    const bool measurementActive = mUiRunMode
        || mMeasurementTimingPhase != MeasurementTimingPhase::Idle;
    const bool showingCompleted = !measurementActive && mShowCompletedDeviation;

    const chrono::DeviationStats& rateStats = measurementActive
        ? mAnalytics.deviationRate()
        : (showingCompleted ? mCompletedDeviationRate : mStoredDeviationRate);
    const chrono::DeviationStats& amplitudeStats = measurementActive
        ? mAnalytics.deviationAmplitude()
        : (showingCompleted
               ? mCompletedDeviationAmplitude
               : mStoredDeviationAmplitude);

    // Measurement-complete samples are recorded immediately, but the first
    // live histogram is held until it contains enough observations to be
    // useful. This is a presentation threshold only; it never decides whether
    // the watch values themselves are stable. Once shown, the graph remains
    // visible and frozen through a temporary signal loss.
    const bool rateDisplayReady = !measurementActive
        || (mDeviationDisplayStarted && rateStats.n > 0);
    const bool amplitudeDisplayReady = !measurementActive
        || (mDeviationDisplayStarted && amplitudeStats.n > 0);

    if (mDeviationPositionComboBox)
        mDeviationPositionComboBox->setEnabled(!measurementActive);

    if (measurementActive && mDeviationStatusLabel)
    {
        if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar)
        {
            mDeviationStatusLabel->setText(
                QStringLiteral(
                    "Tourbillon Polar run — live Deviation is diagnostic only "
                    "and is not stored as a normal watch position."));
        }
        else if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        {
            // Power Reserve keeps separate history and never starts positional
            // capture. Use the latched run type even while visiting other tabs.
            mDeviationStatusLabel->setText(
                QStringLiteral(
                    "Power Reserve run — live Deviation is diagnostic only "
                    "and its histograms are not saved."));
        }
        else if (mMeasurementTimingPhase == MeasurementTimingPhase::Stabilizing)
        {
            mDeviationStatusLabel->setText(
                QStringLiteral(
                    "Stabilizing %1; deviation recording begins after a "
                    "complete integration measurement is available.")
                    .arg(mCurrentWatchPosition.isEmpty()
                             ? QStringLiteral("the live input")
                             : WatchAnalysis::displayNameForPosition(
                                   mCurrentWatchPosition, mPositionNomenclature)));
        }
        else if (mDeviationStartupPhase
                 == DeviationStartupPhase::WaitingForCompleteMeasurement)
        {
            mDeviationStatusLabel->setText(
                mDeviationDisplayStarted
                    ? QStringLiteral(
                          "Deviation collection paused while a complete "
                          "integration measurement is rebuilt. The existing "
                          "graph remains frozen.")
                    : QStringLiteral(
                          "Building a complete integration measurement; "
                          "provisional startup values are not recorded."));
        }
        else if (mDeviationStartupPhase
                 == DeviationStartupPhase::CollectingInitialSamples)
        {
            const long completeSampleCount = qMin(
                rateStats.n, amplitudeStats.n);
            mDeviationStatusLabel->setText(
                QStringLiteral(
                    "Collecting initial deviation samples — %1/%2 complete "
                    "measurements. The first histogram will then be shown.")
                    .arg(qMin(completeSampleCount,
                              DEV_INITIAL_DISPLAY_SAMPLES))
                    .arg(DEV_INITIAL_DISPLAY_SAMPLES));
        }
        else if (!mCurrentWatchPosition.isEmpty()
                 && mWatchRecordsWidget
                 && mWatchRecordsWidget->hasActiveWatchRecord())
        {
            mDeviationStatusLabel->setText(
                QStringLiteral(
                    "Live deviation — recording %1. When complete, this run "
                    "replaces the previous stored %1 run only.")
                    .arg(WatchAnalysis::displayNameForPosition(
                        mCurrentWatchPosition, mPositionNomenclature)));
        }
        else
        {
            mDeviationStatusLabel->setText(
                QStringLiteral(
                    "Live deviation — no right-side watch position is selected, "
                    "so this run will not be stored."));
        }
    }
    else if (showingCompleted && mDeviationStatusLabel)
    {
        mDeviationStatusLabel->setText(
            QStringLiteral(
                "Completed live deviation — frozen at Stop. Select a watch "
                "position to view stored data."));
    }

    // The cumulative statistics continue updating regardless of the visible
    // tab, but rebuilding two QCustomPlot histograms while hidden would waste
    // CPU. currentChanged() redraws immediately when the tab is opened.
    if (ui->GraphicsTabWidget->currentWidget() != ui->DeviationTab)
        return;

    // Keep sigma readable at the same one-decimal precision in both panels.
    // In particular, rounding amplitude sigma to a whole degree can display a
    // real sub-degree spread as zero even though the underlying statistic is
    // correct and retained at full precision.
    constexpr int RateValueDecimals = 2;
    constexpr int RateSigmaDecimals = 1;
    constexpr int AmplitudeValueDecimals = 1;
    constexpr int AmplitudeSigmaDecimals = 1;

    if (ui->DeviationRatePlot)
        DrawDeviationPanel(ui->DeviationRatePlot, mDeviationRatePlotItems, rateStats,
                           QStringLiteral("Rate"), QStringLiteral("s/d"),
                           RateValueDecimals, RateSigmaDecimals,
                           ChronoPulsePlotColors::Amber,
                           rateDisplayReady,
                           measurementActive);
    if (ui->DeviationAmpPlot)
        DrawDeviationPanel(ui->DeviationAmpPlot, mDeviationAmplitudePlotItems, amplitudeStats,
                           QStringLiteral("Amplitude"), QStringLiteral("\u00b0"),
                           AmplitudeValueDecimals, AmplitudeSigmaDecimals,
                           ChronoPulsePlotColors::Green,
                           amplitudeDisplayReady,
                           measurementActive);
}

void MainWindow::FreezeCompletedDeviationDisplay(void)
{
    const chrono::DeviationStats& liveRate = mAnalytics.deviationRate();
    const chrono::DeviationStats& liveAmplitude = mAnalytics.deviationAmplitude();

    if (liveRate.n <= 0 && liveAmplitude.n <= 0)
        return;

    // DeviationStats owns its histogram bins, so normal value-copying creates a
    // stable snapshot.  Subsequent worker shutdown, database finalization, and
    // queued UI callbacks cannot alter the graph the user saw when Stop was
    // pressed.
    mCompletedDeviationRate = liveRate;
    mCompletedDeviationAmplitude = liveAmplitude;
    mShowCompletedDeviation = true;
}

// Creates the fixed QCustomPlot object set used by one Deviation panel. QCustomPlot
// owns every plottable/item; this state only caches non-owning pointers so a
// refresh updates data in place rather than allocating and deleting objects.
void MainWindow::InitializeDeviationPlotItems(QCustomPlot* plot,
                                              DeviationPlotItems& items)
{
    Q_ASSERT(plot);
    if (items.plot)
    {
        Q_ASSERT(items.plot == plot);
        return;
    }

    items.plot = plot;
    items.barsIn = new QCPBars(plot->xAxis, plot->yAxis);
    items.barsOut = new QCPBars(plot->xAxis, plot->yAxis);
    items.meanLine = new QCPItemLine(plot);
    items.currentLine = new QCPItemLine(plot);
    items.minLabel = new QCPItemText(plot);
    items.maxLabel = new QCPItemText(plot);
    items.currentLabel = new QCPItemText(plot);
    items.sigmaChip = new QCPItemText(plot);

    items.sigmaChip->position->setType(QCPItemPosition::ptAxisRectRatio);
    items.sigmaChip->position->setCoords(0.98, 0.04);
    items.sigmaChip->setPositionAlignment(Qt::AlignRight | Qt::AlignTop);
    items.sigmaChip->setPadding(QMargins(8, 3, 8, 3));

    // The average label lives on the overlay layer so it is always painted after
    // the current-value line and label, even though all objects persist.
    items.averageLabel = new QCPItemText(plot);
    items.averageLabel->setLayer(QStringLiteral("overlay"));

    SetDeviationPlotItemsVisible(items, false);
}

void MainWindow::SetDeviationPlotItemsVisible(DeviationPlotItems& items,
                                              bool visible)
{
    if (!items.plot)
        return;

    items.barsIn->setVisible(visible);
    items.barsOut->setVisible(visible);
    items.meanLine->setVisible(visible);
    items.currentLine->setVisible(visible);
    items.minLabel->setVisible(visible);
    items.maxLabel->setVisible(visible);
    items.currentLabel->setVisible(visible);
    items.sigmaChip->setVisible(visible);
    items.averageLabel->setVisible(visible);
}

void MainWindow::ResetDeviationPlotRange(DeviationPlotItems& items)
{
    items.hasDisplayRange = false;
    items.displayRangeLower = 0.0;
    items.displayRangeUpper = 0.0;
    items.hasShrinkCandidate = false;
    items.shrinkCandidateLower = 0.0;
    items.shrinkCandidateUpper = 0.0;
    items.shrinkCandidateElapsed.invalidate();
}

QCPRange MainWindow::ResolveDeviationPlotRange(
    DeviationPlotItems& items,
    const QCPRange& desiredRange,
    bool useLiveHysteresis)
{
    auto commitRange = [&items](const QCPRange& range) {
        items.hasDisplayRange = true;
        items.displayRangeLower = range.lower;
        items.displayRangeUpper = range.upper;
        items.hasShrinkCandidate = false;
        items.shrinkCandidateElapsed.invalidate();
    };

    // Stored/completed views should fit their data immediately. The live view
    // instead retains its current range unless a new extreme no longer fits.
    if (!useLiveHysteresis || !items.hasDisplayRange)
    {
        commitRange(desiredRange);
        return desiredRange;
    }

    QCPRange resolved(items.displayRangeLower, items.displayRangeUpper);
    bool expanded = false;
    if (desiredRange.lower < resolved.lower)
    {
        resolved.lower = desiredRange.lower;
        expanded = true;
    }
    if (desiredRange.upper > resolved.upper)
    {
        resolved.upper = desiredRange.upper;
        expanded = true;
    }

    if (expanded)
    {
        // Expansion is immediate so a genuine new extreme is never clipped.
        // The opposite side is preserved rather than shrinking at the same
        // time, which prevents a distracting sideways axis jump.
        commitRange(resolved);
        return resolved;
    }

    const double currentSpan = std::max(
        resolved.upper - resolved.lower,
        std::numeric_limits<double>::epsilon());
    const double comparisonTolerance = currentSpan * 0.005;
    const bool meaningfulContraction =
        desiredRange.lower > resolved.lower + comparisonTolerance
        || desiredRange.upper < resolved.upper - comparisonTolerance;

    if (!meaningfulContraction)
    {
        items.hasShrinkCandidate = false;
        items.shrinkCandidateElapsed.invalidate();
        return resolved;
    }

    const bool candidateChanged = !items.hasShrinkCandidate
        || std::fabs(desiredRange.lower - items.shrinkCandidateLower)
               > comparisonTolerance
        || std::fabs(desiredRange.upper - items.shrinkCandidateUpper)
               > comparisonTolerance;

    if (candidateChanged)
    {
        items.hasShrinkCandidate = true;
        items.shrinkCandidateLower = desiredRange.lower;
        items.shrinkCandidateUpper = desiredRange.upper;
        items.shrinkCandidateElapsed.start();
        return resolved;
    }

    if (items.shrinkCandidateElapsed.isValid()
        && items.shrinkCandidateElapsed.elapsed()
               >= DEV_AXIS_SHRINK_DELAY_MS)
    {
        commitRange(desiredRange);
        return desiredRange;
    }

    return resolved;
}

// Draws one Deviation panel: histogram bars highlighted inside +/-1 sigma,
// blue min/max/mean markers, the sigma chip, and the current-value line. The
// persistent plot objects above are updated in place on every refresh.
void MainWindow::DrawDeviationPanel(QCustomPlot* plot, DeviationPlotItems& items,
                                    const chrono::DeviationStats& d,
                                    const QString& title, const QString& unit,
                                    int valueDecimals, int sigmaDecimals,
                                    const QColor& currentColor,
                                    bool displayReady,
                                    bool useLiveHysteresis)
{
    using namespace ChronoPulsePlotColors;
    InitializeDeviationPlotItems(plot, items);
    plot->xAxis->setLabel(QStringLiteral("%1  %2").arg(title, unit));

    // Keep the live panel blank while the initial batch is being collected.
    // Stored and completed views bypass this gate and show all available data.
    if (!displayReady || d.n <= 0 || d.bins.empty())
    {
        if (useLiveHysteresis)
            ResetDeviationPlotRange(items);
        SetDeviationPlotItemsVisible(items, false);
        plot->replot(QCustomPlot::rpQueuedReplot);
        return;
    }

    // Build a small, testable display model outside QCustomPlot. All groups,
    // including the final partial group, share one nominal bar width; only the
    // mean +/- sigma color differs across the histogram.
    constexpr int TargetHistogramBarCount = 36;
    constexpr int MaximumUncombinedBarCount = 48;
    const chrono::DeviationDisplayBars displayBars =
        chrono::buildDeviationDisplayBars(
            d, TargetHistogramBarCount, MaximumUncombinedBarCount);
    const double displayBinWidth = displayBars.bar_width;

    // Include the current marker in the axis range. Stored-data reconstruction
    // deliberately lets the final current reading bypass the 250 ms histogram
    // cadence, so it can legitimately lie beyond the histogram min/max.
    double scaleMin = d.min;
    double scaleMax = d.max;
    if (d.has_current && std::isfinite(d.current))
    {
        scaleMin = std::min(scaleMin, d.current);
        scaleMax = std::max(scaleMax, d.current);
    }

    const double observedSpan = std::max(0.0, scaleMax - scaleMin);
    const double dataMid = 0.5 * (scaleMin + scaleMax);
    double xLo = scaleMin;
    double xHi = scaleMax;
    if (observedSpan <= std::numeric_limits<double>::epsilon())
    {
        // A single-value distribution still needs enough width for its bar,
        // marker, and labels.
        xLo = dataMid - 2.0 * displayBinWidth;
        xHi = dataMid + 2.0 * displayBinWidth;
    }
    const double pad = std::max(displayBinWidth, observedSpan * 0.06);
    const QCPRange desiredRange(xLo - pad, xHi + pad);
    plot->xAxis->setRange(
        ResolveDeviationPlotRange(items,
                                  desiredRange,
                                  useLiveHysteresis));

    const double yMax =
        (displayBars.maximum_count > 0 ? displayBars.maximum_count : 1) * 1.52;
    plot->yAxis->setRange(0, yMax);
    plot->yAxis->setVisible(false);

    const QColor inBandColor(0x9F, 0xB2, 0xC6);
    const QColor outBandColor(0x52, 0x60, 0x6E);
    auto configureBars = [](QCPBars* bars,
                            double width,
                            const QColor& color)
    {
        bars->setWidth(width);
        bars->setPen(Qt::NoPen);
        bars->setBrush(QBrush(color));
    };
    configureBars(items.barsIn, displayBars.bar_width, inBandColor);
    configureBars(items.barsOut, displayBars.bar_width, outBandColor);

    auto toQVector = [](const std::vector<double>& source)
    {
        QVector<double> values;
        values.reserve(static_cast<qsizetype>(source.size()));
        for (double value : source)
            values.push_back(value);
        return values;
    };
    auto setSeries = [&toQVector](QCPBars* bars,
                                  const chrono::DeviationDisplaySeries& series)
    {
        bars->setData(toQVector(series.centers), toQVector(series.counts));
    };
    setSeries(items.barsIn, displayBars.in_band);
    setSeries(items.barsOut, displayBars.out_of_band);

    auto updateLine = [yMax](QCPItemLine* line,
                             double x,
                             const QColor& color,
                             double width,
                             Qt::PenStyle style)
    {
        line->start->setCoords(x, 0);
        line->end->setCoords(x, yMax);
        QPen pen(color);
        pen.setWidthF(width);
        pen.setStyle(style);
        line->setPen(pen);
        line->setClipToAxisRect(true);
        line->setVisible(true);
    };

    constexpr int StatisticFontPointSize = 12;
    const QFont statisticFont(font().family(),
                              StatisticFontPointSize,
                              QFont::Bold);
    auto updateLabel = [&statisticFont](QCPItemText* label,
                                        double x,
                                        double y,
                                        const QString& text,
                                        const QColor& color,
                                        Qt::Alignment alignment)
    {
        label->position->setType(QCPItemPosition::ptPlotCoords);
        label->position->setCoords(x, y);
        label->setText(text);
        label->setColor(color);
        label->setFont(statisticFont);
        label->setPositionAlignment(alignment);
        label->setClipToAxisRect(false);
        label->setVisible(true);
    };

    const double xSpan = plot->xAxis->range().size();
    const double nudge = xSpan * 0.012;
    auto updateSideLabel = [&](QCPItemText* label,
                               double x,
                               double y,
                               const QString& text,
                               const QColor& color,
                               bool toRight)
    {
        updateLabel(label,
                    x + (toRight ? nudge : -nudge),
                    y,
                    text,
                    color,
                    toRight ? (Qt::AlignLeft | Qt::AlignVCenter)
                            : (Qt::AlignRight | Qt::AlignVCenter));
    };

    updateLine(items.meanLine, d.mean, SteelBlue, 1.5, Qt::DashLine);

    // Arrows point inward: min is "value ▶" and max is "◀ value".
    updateLabel(items.minLabel,
                d.min,
                yMax * 0.10,
                QStringLiteral("%1 \u25b6").arg(d.min, 0, 'f', valueDecimals),
                SteelBlue,
                Qt::AlignRight | Qt::AlignBottom);
    updateLabel(items.maxLabel,
                d.max,
                yMax * 0.10,
                QStringLiteral("\u25c0 %1").arg(d.max, 0, 'f', valueDecimals),
                SteelBlue,
                Qt::AlignLeft | Qt::AlignBottom);

    if (d.has_current && std::isfinite(d.current))
    {
        updateLine(items.currentLine,
                   d.current,
                   currentColor,
                   2.5,
                   Qt::SolidLine);
        const bool currentLabelToRight = d.current <= dataMid;
        updateSideLabel(items.currentLabel,
                        d.current,
                        yMax * 0.88,
                        QString::number(d.current, 'f', valueDecimals),
                        currentColor,
                        currentLabelToRight);
    }
    else
    {
        items.currentLine->setVisible(false);
        items.currentLabel->setVisible(false);
    }

    items.sigmaChip->setText(
        QStringLiteral("\u03c3 %1").arg(d.sigma, 0, 'f', sigmaDecimals));
    items.sigmaChip->setColor(QColor(0x16, 0x27, 0x3A));
    items.sigmaChip->setFont(statisticFont);
    items.sigmaChip->setBrush(QBrush(inBandColor));
    items.sigmaChip->setPen(QPen(GridMajor));
    items.sigmaChip->setVisible(true);

    // averageLabel remains on the overlay layer and is therefore painted last.
    updateSideLabel(items.averageLabel,
                    d.mean,
                    yMax * 0.80,
                    QStringLiteral("avg %1").arg(d.mean, 0, 'f', valueDecimals),
                    SteelBlue,
                    false);

    items.barsIn->setVisible(true);
    items.barsOut->setVisible(true);
    items.minLabel->setVisible(true);
    items.maxLabel->setVisible(true);
    plot->replot(QCustomPlot::rpQueuedReplot);
}

void MainWindow::SavePersistentUiSetting(const QString& key,
                                           const QString& value)
{
    if (mRestoringPersistentUiSettings || !mWatchDatabase.isOpen())
        return;

    QString error;
    if (!mWatchDatabase.setApplicationSetting(key, value, &error))
        qWarning() << "Unable to save persistent UI setting" << key << ':' << error;
}

void MainWindow::InitializeVisibleTabsSettings(void)
{
    if (!ui || !ui->GraphicsTabWidget || !ui->SetupTabWidget
        || mVisibleTabsSettingsWidget)
    {
        return;
    }

    mVisibleTabsSettingsWidget =
        new VisibleTabsSettingsWidget(ui->SetupTabWidget);

    QVector<VisibleTabOption> options;
    const auto registerTab = [this, &options](const QString& key,
                                               const QString& label,
                                               QWidget* page)
    {
        if (!page)
            return;

        mConfigurableMainTabs.insert(key, page);
        mVisibleTabPreferences.insert(key, true);
        options.append(VisibleTabOption{key, label, true});
    };

    // This is the complete global-visibility contract requested for the main
    // display. Rate Scope, Event Scope, Settings, Watch Records, and the
    // Movement-Type-controlled Polar Display deliberately remain outside it.
    registerTab(QStringLiteral("rate_event"),
                QStringLiteral("Rate/Event"), mCombinedScopeTab);
    registerTab(QStringLiteral("advanced_event_scope_1"),
                QStringLiteral("Adv Event Scope 1"), ui->AdvEventScope1Tab);
    registerTab(QStringLiteral("advanced_event_scope_2"),
                QStringLiteral("Adv Event Scope 2"), ui->AdvEventScope2Tab);
    registerTab(QStringLiteral("beat_scope"),
                QStringLiteral("Beat Scope"), ui->BeatScopeTab);
    registerTab(QStringLiteral("sound_scope"),
                QStringLiteral("Sound Scope"), ui->SoundScopeTab);
    registerTab(QStringLiteral("signal_scopes"),
                QStringLiteral("Signal Scopes"), ui->SignalScopesTab);
    registerTab(QStringLiteral("deviation"),
                QStringLiteral("Deviation"), ui->DeviationTab);
    registerTab(QStringLiteral("radar_display"),
                QStringLiteral("Radar Display"), mRadarDisplayWidget);
    registerTab(QStringLiteral("dial_trace"),
                QStringLiteral("Dial Trace"), mDialPositionTraceWidget);
    registerTab(QStringLiteral("total_trace"),
                QStringLiteral("Total Trace"), mTotalTraceWidget);
    registerTab(QStringLiteral("reg_pins"),
                QStringLiteral("Reg Pins"), mRegPinsWidget);
    registerTab(QStringLiteral("power_reserve"),
                QStringLiteral("Power Reserve"), mPowerReserveWidget);
    registerTab(QStringLiteral("iso_display"),
                QStringLiteral("ISO Display"), mIsochronismWidget);

    mVisibleTabsSettingsWidget->setOptions(options);

    // Resolve the insertion point from the actual page object. This remains
    // correct if another Settings page is inserted earlier in the .ui file.
    const int positionsIndex =
        ui->SetupTabWidget->indexOf(ui->PositionsSetupTab);
    const int visibleTabsIndex = positionsIndex >= 0
        ? ui->SetupTabWidget->insertTab(
              positionsIndex + 1,
              mVisibleTabsSettingsWidget,
              QStringLiteral("Visible Tabs"))
        : ui->SetupTabWidget->addTab(
              mVisibleTabsSettingsWidget,
              QStringLiteral("Visible Tabs"));
    ui->SetupTabWidget->setTabToolTip(
        visibleTabsIndex,
        QStringLiteral("Choose which optional analysis tabs appear in the main display."));

    connect(mVisibleTabsSettingsWidget,
            &VisibleTabsSettingsWidget::visibilityChanged,
            this,
            [this](const QString& key, bool visible)
            {
                SetVisibleTabPreference(key, visible, true);
            });
    connect(mVisibleTabsSettingsWidget,
            &VisibleTabsSettingsWidget::showAllRequested,
            this,
            [this]()
            {
                SetAllVisibleTabPreferences(true, true);
                statusBar()->showMessage(
                    QStringLiteral("All optional display tabs are visible"),
                    2500);
            });

    ApplyVisibleTabPreferences();
    UpdateVisibleTabsControlsEnabled();
}

void MainWindow::ApplyVisibleTabPreferences(void)
{
    if (!ui || !ui->GraphicsTabWidget)
        return;

    for (auto iterator = mConfigurableMainTabs.cbegin();
         iterator != mConfigurableMainTabs.cend(); ++iterator)
    {
        QWidget* const page = iterator.value().data();
        const int index = page ? ui->GraphicsTabWidget->indexOf(page) : -1;
        if (index < 0)
            continue;

        const bool visible = mVisibleTabPreferences.value(iterator.key(), true);

        // Move to the always-available Settings page before hiding the current
        // page. QTabWidget would otherwise select an arbitrary neighboring tab.
        if (!visible && ui->GraphicsTabWidget->currentWidget() == page)
            ui->GraphicsTabWidget->setCurrentWidget(ui->SettingsWorkspaceTab);

        // Pages stay parented to the tab widget. Hiding instead of removing
        // them preserves renderers, loaded history, and signal connections.
        ui->GraphicsTabWidget->setTabVisible(index, visible);
    }
}

void MainWindow::SetVisibleTabPreference(const QString& key,
                                         bool visible,
                                         bool persist)
{
    if (!mVisibleTabPreferences.contains(key))
        return;

    const bool editingAllowed = !mUiRunMode
        && mWorkerSessionState == WorkerSessionState::Idle;
    if (persist && !editingAllowed)
    {
        // The controls are normally disabled for a run. This reversal also
        // protects queued/programmatic signals from changing the UI contract.
        if (mVisibleTabsSettingsWidget)
        {
            mVisibleTabsSettingsWidget->setOptionChecked(
                key, mVisibleTabPreferences.value(key, true));
        }
        return;
    }

    mVisibleTabPreferences.insert(key, visible);
    if (mVisibleTabsSettingsWidget)
        mVisibleTabsSettingsWidget->setOptionChecked(key, visible);
    ApplyVisibleTabPreferences();

    if (persist)
    {
        SavePersistentUiSetting(
            QStringLiteral("visible_tabs/%1").arg(key),
            visible ? QStringLiteral("1") : QStringLiteral("0"));
    }
}

void MainWindow::SetAllVisibleTabPreferences(bool visible, bool persist)
{
    const bool editingAllowed = !mUiRunMode
        && mWorkerSessionState == WorkerSessionState::Idle;
    if (persist && !editingAllowed)
        return;

    for (auto iterator = mVisibleTabPreferences.begin();
         iterator != mVisibleTabPreferences.end(); ++iterator)
    {
        iterator.value() = visible;
        if (mVisibleTabsSettingsWidget)
            mVisibleTabsSettingsWidget->setOptionChecked(iterator.key(), visible);
        if (persist)
        {
            SavePersistentUiSetting(
                QStringLiteral("visible_tabs/%1").arg(iterator.key()),
                visible ? QStringLiteral("1") : QStringLiteral("0"));
        }
    }
    ApplyVisibleTabPreferences();
}

void MainWindow::UpdateVisibleTabsControlsEnabled(void)
{
    if (!mVisibleTabsSettingsWidget)
        return;

    // Tab changes are display configuration, not part of an acquisition.
    // Lock them for stabilization, active capture, and worker shutdown so a
    // run cannot lose the page that owns its latched measurement workflow.
    const bool editingAllowed = !mUiRunMode
        && mWorkerSessionState == WorkerSessionState::Idle;
    mVisibleTabsSettingsWidget->setEditingEnabled(editingAllowed);
}

void MainWindow::LoadPersistentUiSettings(void)
{
    if (!mWatchDatabase.isOpen())
        return;

    mRestoringPersistentUiSettings = true;

    auto storedValue = [this](const QString& key, const QString& defaultValue)
    {
        QString error;
        const QString value =
            mWatchDatabase.applicationSetting(key, defaultValue, &error);
        if (!error.isEmpty())
            qWarning() << "Unable to load persistent UI setting" << key << ':' << error;
        return value;
    };

    auto restoreComboByIntegerData = [&storedValue](QComboBox* combo,
                                                    const QString& key)
    {
        if (!combo || combo->currentIndex() < 0)
            return;

        bool ok = false;
        const qlonglong stored = storedValue(
            key, combo->currentData().toString()).toLongLong(&ok);
        if (!ok)
            return;

        int index = -1;
        for (int i = 0; i < combo->count(); ++i)
        {
            bool itemOk = false;
            const qlonglong itemValue = combo->itemData(i).toLongLong(&itemOk);
            if (itemOk && itemValue == stored)
            {
                index = i;
                break;
            }
        }
        if (index >= 0)
        {
            const QSignalBlocker blocker(combo);
            combo->setCurrentIndex(index);
        }
    };

    auto restoreNormalizedSlider = [&storedValue](QSlider* slider,
                                                  const QString& key)
    {
        if (!slider || slider->maximum() <= slider->minimum())
            return;

        const double defaultNormalized =
            static_cast<double>(slider->value() - slider->minimum())
            / static_cast<double>(slider->maximum() - slider->minimum());

        bool ok = false;
        const double storedNormalized = storedValue(
            key, QString::number(defaultNormalized, 'g', 10)).toDouble(&ok);
        if (!ok)
            return;

        const double normalized = std::clamp(storedNormalized, 0.0, 1.0);
        const int position = slider->minimum() + qRound(
            normalized * (slider->maximum() - slider->minimum()));
        const QSignalBlocker blocker(slider);
        slider->setValue(position);
    };

    restoreNormalizedSlider(ui->StreamGainHorizontalSlider,
                            QStringLiteral("input_stream_gain"));
    restoreNormalizedSlider(ui->MicrophoneGainHorizontalSlider,
                            QStringLiteral("input_microphone_gain"));
    restoreNormalizedSlider(ui->OutputGainHorizontalSlider,
                            QStringLiteral("audio_monitor_gain"));
    mPreferredAudioOutputName = storedValue(
        QStringLiteral("audio_monitor_output_name"), QString());
    {
        const QSignalBlocker blocker(ui->MonitorModeComboBox);
        ui->MonitorModeComboBox->setCurrentIndex(0);
    }

    // IntegrationTimeComboBox stores an option index as its item data, whereas
    // the three duration controls store millisecond values.  Numeric matching
    // keeps the database representation independent of translated display text.
    if (ui->IntegrationTimeComboBox && ui->IntegrationTimeComboBox->currentIndex() >= 0)
    {
        bool ok = false;
        const int option = storedValue(
            QStringLiteral("analysis_integration_option"),
            ui->IntegrationTimeComboBox->currentData().toString()).toInt(&ok);
        const int index = ok ? ui->IntegrationTimeComboBox->findData(option) : -1;
        if (index >= 0)
        {
            const QSignalBlocker blocker(ui->IntegrationTimeComboBox);
            ui->IntegrationTimeComboBox->setCurrentIndex(index);
        }
    }

    restoreComboByIntegerData(
        ui->HorizontalStabilizationTimeComboBox,
        QStringLiteral("analysis_horizontal_stabilization_ms"));
    restoreComboByIntegerData(
        ui->VerticalStabilizationTimeComboBox,
        QStringLiteral("analysis_vertical_stabilization_ms"));
    restoreComboByIntegerData(
        ui->OverallMeasurementTimeComboBox,
        QStringLiteral("analysis_overall_measurement_ms"));

    // v10.7 briefly exposed 17186 in the manual BPH list. Preserve the
    // user's intent when upgrading by mapping that persisted typo to the
    // corrected supported value, 17786, instead of falling back to Auto.
    bool migratedLegacyBph = false;
    if (ui->BPHComboBox && ui->BPHComboBox->currentIndex() >= 0)
    {
        bool ok = false;
        int storedBph = storedValue(
            QStringLiteral("watch_bph"),
            ui->BPHComboBox->currentData().toString()).toInt(&ok);
        if (ok)
        {
            if (storedBph == 17186)
            {
                storedBph = 17786;
                migratedLegacyBph = true;
            }

            const int index = ui->BPHComboBox->findData(storedBph);
            if (index >= 0)
            {
                const QSignalBlocker blocker(ui->BPHComboBox);
                ui->BPHComboBox->setCurrentIndex(index);
            }
        }
    }

    if (ui->LiftAngleSpinBox)
    {
        bool ok = false;
        const int storedLiftAngle = storedValue(
            QStringLiteral("watch_lift_angle"),
            QString::number(ui->LiftAngleSpinBox->value())).toInt(&ok);
        if (ok)
        {
            const int boundedLiftAngle = std::clamp(
                storedLiftAngle,
                ui->LiftAngleSpinBox->minimum(),
                ui->LiftAngleSpinBox->maximum());
            const QSignalBlocker blocker(ui->LiftAngleSpinBox);
            ui->LiftAngleSpinBox->setValue(boundedLiftAngle);
        }
    }

    if (mTourbillonPolarWidget)
    {
        TourbillonPolarWidget::RunConfiguration polar =
            mTourbillonPolarWidget->runConfiguration();

        bool directionOk = false;
        const int direction = storedValue(
            QStringLiteral("tourbillon_polar_direction"),
            QString::number(TourbillonPolar::rotationDirectionStorageValue(
                polar.model.direction)))
            .toInt(&directionOk);
        if (directionOk
            && TourbillonPolar::isValidRotationDirectionStorageValue(direction))
        {
            polar.model.direction =
                TourbillonPolar::rotationDirectionFromStorageValue(direction);
        }

        bool rotationTimeOk = false;
        const int rotationTime = storedValue(
            QStringLiteral("tourbillon_polar_rotation_seconds"),
            QString::number(polar.model.rotationSeconds)).toInt(&rotationTimeOk);
        if (rotationTimeOk
            && TourbillonPolar::Model::isSupportedRotationTime(rotationTime))
        {
            polar.model.rotationSeconds = rotationTime;
        }

        bool rotationsOk = false;
        const int rotations = storedValue(
            QStringLiteral("tourbillon_polar_rotations"),
            QString::number(polar.model.rotations)).toInt(&rotationsOk);
        if (rotationsOk)
        {
            const int maximumRotations =
                TourbillonPolar::Model::maximumRotationsForPeriod(
                    polar.model.rotationSeconds);
            polar.model.rotations = std::clamp(
                rotations, TourbillonPolar::Model::minimumRotations(),
                maximumRotations);
        }

        polar.startPosition = storedValue(
            QStringLiteral("tourbillon_polar_start_position"),
            polar.startPosition).trimmed().toUpper();
        mTourbillonPolarWidget->setConfiguration(polar);

        bool plotModeOk = false;
        const int storedPlotMode = storedValue(
            QStringLiteral("tourbillon_polar_plot_mode"),
            QString::number(static_cast<int>(TourbillonPolar::PlotMode::Averaged)))
            .toInt(&plotModeOk);
        if (plotModeOk
            && (storedPlotMode == static_cast<int>(TourbillonPolar::PlotMode::Averaged)
                || storedPlotMode == static_cast<int>(TourbillonPolar::PlotMode::CurrentWithHistory)))
        {
            mTourbillonPolarWidget->setPlotMode(
                static_cast<TourbillonPolar::PlotMode>(storedPlotMode));
        }

        mTourbillonPolarWidget->setMovementIsTourbillon(IsTourbillonMovement());
    }

    SetPositionNomenclature(
        WatchAnalysis::positionNomenclatureFromDatabaseValue(
            storedValue(QStringLiteral("watch_position_nomenclature"),
                        QStringLiteral("crown")),
            WatchAnalysis::PositionNomenclature::Crown));

    bool positionModeOk = false;
    const int storedPositionMode = storedValue(
        QStringLiteral("watch_position_set"),
        QString::number(mCurrentPositionMode)).toInt(&positionModeOk);
    SetPositionSetMode(
        positionModeOk
            ? WatchAnalysis::normalizePositionMode(storedPositionMode, 6)
            : 6);

    if (mVisibleTabsSettingsWidget)
    {
        for (const QString& key : mVisibleTabsSettingsWidget->optionKeys())
        {
            const QString stored = storedValue(
                QStringLiteral("visible_tabs/%1").arg(key),
                QStringLiteral("1")).trimmed().toLower();
            bool visible = true;
            if (stored == QStringLiteral("0")
                || stored == QStringLiteral("false")
                || stored == QStringLiteral("no")
                || stored == QStringLiteral("off"))
            {
                visible = false;
            }
            else if (stored != QStringLiteral("1")
                     && stored != QStringLiteral("true")
                     && stored != QStringLiteral("yes")
                     && stored != QStringLiteral("on"))
            {
                qWarning() << "Ignoring invalid visible-tab preference"
                           << key << ':' << stored;
            }

            mVisibleTabPreferences.insert(key, visible);
            mVisibleTabsSettingsWidget->setOptionChecked(key, visible);
        }
        ApplyVisibleTabPreferences();
    }

    auto restoreCheckBox = [&storedValue](QCheckBox* checkBox,
                                          const QString& key)
    {
        if (!checkBox)
            return;

        const QString defaultValue = checkBox->isChecked()
            ? QStringLiteral("1") : QStringLiteral("0");
        const QString stored = storedValue(key, defaultValue).trimmed().toLower();
        const bool checked = stored == QStringLiteral("1")
            || stored == QStringLiteral("true")
            || stored == QStringLiteral("yes")
            || stored == QStringLiteral("on");
        const QSignalBlocker blocker(checkBox);
        checkBox->setChecked(checked);
    };

    restoreCheckBox(ui->EventShowAtoATimeCheckBox,
                    QStringLiteral("event_scope_show_a_to_a_times"));
    restoreCheckBox(ui->EventShowAtoCTimeCheckBox,
                    QStringLiteral("event_scope_show_a_to_c_times"));
    restoreCheckBox(ui->MarkAEventsCheckBox,
                    QStringLiteral("sound_scope_mark_a_events"));
    restoreCheckBox(ui->MarkCEventsCheckBox,
                    QStringLiteral("sound_scope_mark_c_events"));
    restoreCheckBox(ui->UseConsetCheckBox,
                    QStringLiteral("c_event_use_onset_amplitude"));
    restoreCheckBox(ui->ElectricalNoiseFilterCheckBox,
                    QStringLiteral("analysis_electrical_noise_filter_enabled"));

    // Preference restoration deliberately blocks the original check-box
    // signals. Mirror the restored values explicitly into the Combined tab.
    if (mCombinedEventShowAtoATimeCheckBox)
        mCombinedEventShowAtoATimeCheckBox->setChecked(
            ui->EventShowAtoATimeCheckBox->isChecked());
    if (mCombinedEventShowAtoCTimeCheckBox)
        mCombinedEventShowAtoCTimeCheckBox->setChecked(
            ui->EventShowAtoCTimeCheckBox->isChecked());

    // Signals were blocked during restoration, so explicitly synchronize the
    // runtime objects that normally update from those signals.
    mLiftAngle = ui->LiftAngleSpinBox->value();
    mAnalytics.setLiftAngle(mLiftAngle);
    mAdvancedEventScopeAdapter.setLiftAngleDegrees(mLiftAngle);
    mBeatScopeAdapter.setLiftAngleDegrees(mLiftAngle);
    mAnalytics.setIntegration(CurrentIntegration());
    mElectricalNoiseFilter.setEnabled(
        ui->ElectricalNoiseFilterCheckBox->isChecked());
    UpdateMeasurementTimingControlsEnabled();
    UpdateGainLevelLabels();

    mRestoringPersistentUiSettings = false;
    if (migratedLegacyBph)
    {
        SavePersistentUiSetting(
            QStringLiteral("watch_bph"), QStringLiteral("17786"));
    }
    UpdateHeaderBphDisplay();
}

void MainWindow::ConnectPersistentUiSettings(void)
{
    if (mPersistentUiSettingsConnected)
        return;
    mPersistentUiSettingsConnected = true;

    connect(ui->IntegrationTimeComboBox,
            qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int)
            {
                SavePersistentUiSetting(
                    QStringLiteral("analysis_integration_option"),
                    ui->IntegrationTimeComboBox->currentData().toString());
            });

    auto connectDurationCombo = [this](QComboBox* combo, const QString& key)
    {
        connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [this, combo, key](int)
                {
                    SavePersistentUiSetting(key, combo->currentData().toString());
                });
    };

    connectDurationCombo(
        ui->HorizontalStabilizationTimeComboBox,
        QStringLiteral("analysis_horizontal_stabilization_ms"));
    connectDurationCombo(
        ui->VerticalStabilizationTimeComboBox,
        QStringLiteral("analysis_vertical_stabilization_ms"));
    connectDurationCombo(
        ui->OverallMeasurementTimeComboBox,
        QStringLiteral("analysis_overall_measurement_ms"));

    connect(ui->BPHComboBox,
            qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int)
            {
                SavePersistentUiSetting(
                    QStringLiteral("watch_bph"),
                    ui->BPHComboBox->currentData().toString());
                UpdateHeaderBphDisplay();
            });

    connect(ui->LiftAngleSpinBox,
            qOverload<int>(&QSpinBox::valueChanged), this,
            [this](int value)
            {
                SavePersistentUiSetting(
                    QStringLiteral("watch_lift_angle"),
                    QString::number(value));
            });

    if (mTourbillonPolarWidget)
    {
        connect(mTourbillonPolarWidget,
                &TourbillonPolarWidget::configurationChanged,
                this, [this]()
                {
                    const auto config = mTourbillonPolarWidget->runConfiguration();
                    SavePersistentUiSetting(
                        QStringLiteral("tourbillon_polar_direction"),
                        QString::number(static_cast<int>(config.model.direction)));
                    SavePersistentUiSetting(
                        QStringLiteral("tourbillon_polar_rotation_seconds"),
                        QString::number(config.model.rotationSeconds));
                    SavePersistentUiSetting(
                        QStringLiteral("tourbillon_polar_rotations"),
                        QString::number(config.model.rotations));
                    SavePersistentUiSetting(
                        QStringLiteral("tourbillon_polar_start_position"),
                        config.startPosition);
                });
        connect(mTourbillonPolarWidget,
                &TourbillonPolarWidget::displayPreferenceChanged,
                this, [this]()
                {
                    SavePersistentUiSetting(
                        QStringLiteral("tourbillon_polar_plot_mode"),
                        QString::number(static_cast<int>(
                            mTourbillonPolarWidget->plotMode())));
                });
    }

    auto connectNormalizedSlider = [this](QSlider* slider,
                                          const QString& key)
    {
        connect(slider, &QSlider::valueChanged, this,
                [this, slider, key](int)
                {
                    if (!slider || slider->maximum() <= slider->minimum())
                        return;
                    const double normalized =
                        static_cast<double>(slider->value() - slider->minimum())
                        / static_cast<double>(slider->maximum() - slider->minimum());
                    SavePersistentUiSetting(
                        key, QString::number(normalized, 'g', 10));
                });
    };

    connectNormalizedSlider(ui->StreamGainHorizontalSlider,
                            QStringLiteral("input_stream_gain"));
    connectNormalizedSlider(ui->MicrophoneGainHorizontalSlider,
                            QStringLiteral("input_microphone_gain"));
    connectNormalizedSlider(ui->OutputGainHorizontalSlider,
                            QStringLiteral("audio_monitor_gain"));

    connect(ui->PositionSetComboBox,
            qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int)
            {
                bool modeOk = false;
                const int mode = ui->PositionSetComboBox->currentData().toInt(&modeOk);
                if (modeOk)
                {
                    SavePersistentUiSetting(
                        QStringLiteral("watch_position_set"),
                        QString::number(WatchAnalysis::normalizePositionMode(mode, 6)));
                }
            });

    connect(ui->PositionNomenclatureComboBox,
            qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int)
            {
                SavePersistentUiSetting(
                    QStringLiteral("watch_position_nomenclature"),
                    ui->PositionNomenclatureComboBox->currentData().toString());
            });

    auto connectCheckBox = [this](QCheckBox* checkBox, const QString& key)
    {
        connect(checkBox, &QCheckBox::toggled, this,
                [this, key](bool checked)
                {
                    SavePersistentUiSetting(
                        key, checked ? QStringLiteral("1") : QStringLiteral("0"));
                });
    };

    connectCheckBox(ui->EventShowAtoATimeCheckBox,
                    QStringLiteral("event_scope_show_a_to_a_times"));
    connectCheckBox(ui->EventShowAtoCTimeCheckBox,
                    QStringLiteral("event_scope_show_a_to_c_times"));
    connectCheckBox(ui->MarkAEventsCheckBox,
                    QStringLiteral("sound_scope_mark_a_events"));
    connectCheckBox(ui->MarkCEventsCheckBox,
                    QStringLiteral("sound_scope_mark_c_events"));
    connectCheckBox(ui->UseConsetCheckBox,
                    QStringLiteral("c_event_use_onset_amplitude"));
    connectCheckBox(ui->ElectricalNoiseFilterCheckBox,
                    QStringLiteral("analysis_electrical_noise_filter_enabled"));

    // The C onset/peak selection changes the A-to-C sample used by every
    // scope that builds complete A/C beat packets.  Reset those packet caches
    // immediately so Advanced Event Scope and Beat Scope cannot mix old C-peak
    // pairs with new C-onset pairs, or vice versa.
    connect(ui->UseConsetCheckBox, &QCheckBox::toggled, this,
            [this](bool checked)
            {
                Q_UNUSED(checked);

                ConfigureBeatScope();
                mBeatScopeAdapter.reset(EffectiveSampleRate());
                mBeatScopeDisplay = BeatScopeDisplayData{};
                if (ui && ui->BeatScope)
                    ui->BeatScope->reset();

                ResetAdvancedEventScope();
            });
}

void MainWindow::InitializeThemeSelector(void)
{
    if (!ui || !ui->ThemeComboBox)
        return;

    const QSignalBlocker blocker(ui->ThemeComboBox);
    ui->ThemeComboBox->clear();
    ui->ThemeComboBox->addItem(QStringLiteral("Dark"), QStringLiteral("dark"));
    ui->ThemeComboBox->addItem(QStringLiteral("Light / Bright"), QStringLiteral("light"));
    ui->ThemeComboBox->setCurrentIndex(0);
}

void MainWindow::LoadThemePreference(void)
{
    QString error;
    const QString storedValue = mWatchDatabase.applicationSetting(
        QStringLiteral("appearance_theme"), QStringLiteral("dark"), &error);

    if (!error.isEmpty())
        qWarning() << "Unable to load appearance theme:" << error;

    const ChronoPulseTheme::Mode mode =
        ChronoPulseTheme::modeFromDatabaseValue(storedValue);
    const QString normalizedValue = ChronoPulseTheme::databaseValue(mode);

    if (ui && ui->ThemeComboBox)
    {
        const QSignalBlocker blocker(ui->ThemeComboBox);
        const int index = ui->ThemeComboBox->findData(normalizedValue);
        ui->ThemeComboBox->setCurrentIndex(index >= 0 ? index : 0);
    }

    ApplyThemeVisuals();

    // Persist the normalized value as well.  This creates the setting on the
    // first run and repairs any unknown/legacy value without emitting the
    // combo-box change signal during startup.
    QString saveError;
    if (!mWatchDatabase.setApplicationSetting(
            QStringLiteral("appearance_theme"), normalizedValue, &saveError))
    {
        qWarning() << "Unable to normalize appearance theme:" << saveError;
    }
}

void MainWindow::on_ThemeComboBox_currentIndexChanged(int index)
{
    if (!ui || !ui->ThemeComboBox || index < 0)
        return;

    ApplyThemeVisuals();

    if (!mWatchDatabase.isOpen())
        return;

    QString error;
    const QString value = ui->ThemeComboBox->itemData(index).toString();
    if (!mWatchDatabase.setApplicationSetting(
            QStringLiteral("appearance_theme"), value, &error))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Theme Preference"),
            QStringLiteral("The theme was changed, but the preference could not be saved.\n\n%1")
                .arg(error));
    }
}

void MainWindow::ConfigureRateScopeSeriesStyles(void)
{
    const bool light = ChronoPulseTheme::isLight();
    const QColor ticFill = ChronoPulsePlotColors::Cyan;
    const QColor tocFill = ChronoPulsePlotColors::Magenta;
    const QColor ticOutline = light ? QColor(0x00566F) : QColor(0xB9F2FF);
    const QColor tocOutline = light ? QColor(0x74113F) : QColor(0xFFD1EF);
    const double dotSize = light ? 5.5 : 5.0;

    for (QCustomPlot* plot : RateScopePlots())
    {
        if (!plot || plot->graphCount() < 2)
            continue;

        plot->graph(0)->setPen(QPen(ticFill, 1.5));
        plot->graph(0)->setScatterStyle(
            QCPScatterStyle(QCPScatterStyle::ssCircle,
                            QPen(ticOutline, 1.8), QBrush(ticFill), dotSize));

        plot->graph(1)->setPen(QPen(tocFill, 1.5));
        plot->graph(1)->setScatterStyle(
            QCPScatterStyle(QCPScatterStyle::ssCircle,
                            QPen(tocOutline, 1.8), QBrush(tocFill), dotSize));
    }
}


void MainWindow::RefreshEventScopeTheme(void)
{
    for (QCustomPlot* plot : EventScopePlots())
    {
        if (!plot)
            continue;

        if (plot->graphCount() > 0)
            plot->graph(0)->setPen(
                QPen(ChronoPulsePlotColors::Cyan, 2.0));

        if (plot->graphCount() > 1)
        {
            QPen triggerPen(ChronoPulsePlotColors::Amber,
                            ChronoPulseTheme::isLight() ? 2.0 : 1.5,
                            Qt::DashLine);
            plot->graph(1)->setPen(triggerPen);
        }

        // Existing annotations remain on each plot when the user changes
        // themes. Their semantic role allows in-place recoloring.
        for (int itemIndex = 0; itemIndex < plot->itemCount(); ++itemIndex)
        {
            QCPAbstractItem* item = plot->item(itemIndex);
            if (!item)
                continue;

            const QString role =
                item->property("chronopulseEventRole").toString();
            if (role.isEmpty())
                continue;

            const QColor color = EventScopeAnnotationColor(role);
            if (QCPItemText* textItem = qobject_cast<QCPItemText*>(item))
            {
                textItem->setColor(color);
                textItem->setPen(QPen(color));
            }
            else if (QCPItemLine* lineItem = qobject_cast<QCPItemLine*>(item))
            {
                QPen pen = lineItem->pen();
                pen.setColor(color);
                lineItem->setPen(pen);
            }
        }
    }
}


void MainWindow::ApplyThemeVisuals(void)
{
    const QString value = (ui && ui->ThemeComboBox)
        ? ui->ThemeComboBox->currentData().toString()
        : QStringLiteral("dark");
    const ChronoPulseTheme::Mode mode =
        ChronoPulseTheme::modeFromDatabaseValue(value);

    if (!ChronoPulseTheme::applyTheme(mode))
        qWarning() << "Unable to load the selected ChronoPulse theme.";

    ChronoPulseTheme::polishMainWindow(this);
    ConfigureIconOnlyRightRail();
    UpdateModeIndicators();

    // Restyle every existing QCustomPlot without disturbing its data-series
    // pens, ranges, or interactions.
    const auto plots = findChildren<QCustomPlot*>();
    const QStringList positionNames = WatchAnalysis::allPositions();
    for (QCustomPlot* plot : plots)
    {
        ChronoPulseTheme::styleCustomPlot(plot);
        for (int graphIndex = 0; graphIndex < plot->graphCount(); ++graphIndex)
        {
            QCPGraph* graph = plot->graph(graphIndex);
            if (positionNames.contains(graph->name()))
            {
                QPen pen = graph->pen();
                pen.setColor(WatchAnalysis::colorForPosition(graph->name()));
                graph->setPen(pen);
            }
        }
        plot->replot(QCustomPlot::rpQueuedReplot);
    }

    ConfigureRateScopeSeriesStyles();
    RefreshEventScopeTheme();

    if (mDialPositionTraceWidget)
        mDialPositionTraceWidget->applyThemeColors();
    if (mRegPinsWidget)
        mRegPinsWidget->applyThemeColors();
    if (mTourbillonPolarWidget)
        mTourbillonPolarWidget->applyThemeColors();
    if (mIsochronismWidget)
        mIsochronismWidget->applyThemeColors();
    if (mPowerReserveWidget)
        mPowerReserveWidget->applyThemeColors();

    const auto legendLabels = findChildren<QLabel*>(
        QStringLiteral("WatchAnalysisLegendItem"));
    for (QLabel* label : legendLabels)
    {
        const QString position = label->text().section(QStringLiteral("&nbsp;"), 1).trimmed();
        if (!position.isEmpty())
        {
            label->setText(QStringLiteral("<span style='color:%1'>■</span>&nbsp;%2")
                               .arg(WatchAnalysis::colorForPosition(position).name(), position));
        }
    }

    ConfigureAdvancedEventScopeTheme();

    if (ui && ui->BeatScope)
    {
        BeatScopeRenderOptions beatOptions =
            ChronoPulseBeatScopeTheme::makeRenderOptions(ChronoPulseTheme::isLight());
        beatOptions.waveformColor = ChronoPulseTheme::isLight()
            ? QColor(154, 101, 0)
            : QColor(255, 219, 77);
        ui->BeatScope->setRenderOptions(beatOptions);
    }

    const signalscope::SignalScopeColorTheme signalTheme =
        ChronoPulseTheme::isLight()
            ? signalscope::SignalScopeColorTheme::chronoPulseLight()
            : signalscope::SignalScopeColorTheme::chronoPulseDark();
    mSignalScopeAdapter.setColorTheme(signalTheme);
    if (ui && ui->SignalScopes)
        ui->SignalScopes->setLightTheme(ChronoPulseTheme::isLight());

    const QColor soundBackground = ChronoPulseTheme::plotBackground();
    const QColor soundTrace = ChronoPulseTheme::accentCyan();
    mSoundScopeRenderer.setBackgroundColor(soundBackground.rgba());
    mSoundScopeRenderer.setSoundColor(soundTrace.rgba());
    if (ui && ui->SoundScope && ui->SoundScope->GetImage())
    {
        mSoundScopeRenderer.reset(mSoundScopeRenderer.nextInputAbsoluteSampleIndex());
        ui->SoundScope->DrawImage();
    }

    if (ui && ui->MeasurementTimerValueLabel)
        ApplyMeasurementTimerStyle(
            mMeasurementTimingPhase == MeasurementTimingPhase::Stabilizing);

    if (mResizeHandlingEnabled)
        UpdateLiveMeasurementDisplay();

    // Rebuild theme-owned table brushes and repaint custom QPainter widgets.
    RefreshWatchAnalysisDisplays();
    update();
}

QString MainWindow::WatchDatabaseFilePath(void) const
{
    QString dataDirectory = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (dataDirectory.isEmpty())
        dataDirectory = QDir::homePath() + QStringLiteral("/.ChronoPulse");

    return QDir(dataDirectory).filePath(
        QStringLiteral("ChronoPulseWatchRecords.sqlite"));
}

void MainWindow::on_ShowDatabaseLocationPushButton_clicked()
{
    const QString databasePath = WatchDatabaseFilePath();
    const QFileInfo databaseInfo(databasePath);

    QMessageBox locationDialog(this);
    locationDialog.setWindowTitle(QStringLiteral("Watch Database Location"));
    locationDialog.setIcon(QMessageBox::Information);
    locationDialog.setText(QStringLiteral("ChronoPulse stores the watch database at:"));
    locationDialog.setInformativeText(QDir::toNativeSeparators(databasePath));
    locationDialog.setTextInteractionFlags(
        Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);

    QPushButton* const openFolderButton = locationDialog.addButton(
        QStringLiteral("Open Folder"), QMessageBox::ActionRole);
    QPushButton* const closeButton = locationDialog.addButton(QMessageBox::Close);
    locationDialog.setDefaultButton(closeButton);
    locationDialog.exec();

    if (locationDialog.clickedButton() != openFolderButton)
        return;

    const QUrl folderUrl = QUrl::fromLocalFile(databaseInfo.absolutePath());
    if (!QDesktopServices::openUrl(folderUrl))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Unable to Open Database Folder"),
            QStringLiteral("ChronoPulse could not open the database folder.\n\n%1")
                .arg(QDir::toNativeSeparators(databaseInfo.absolutePath())));
    }
}

void MainWindow::InitializeWatchRecords(void)
{
    const QString databasePath = WatchDatabaseFilePath();

    QString error;
    const bool databaseOpened = mWatchDatabase.open(databasePath, &error);

    if (databaseOpened)
        LoadThemePreference();

    mWatchRecordsWidget = new WatchRecordsWidget(&mWatchDatabase, ui->GraphicsTabWidget);
    mWatchRecordsWidget->setPositionNomenclature(mPositionNomenclature);

    // Watch Records belongs with the primary measurement tabs rather than at
    // the end of the dynamically added analysis pages.  Insert it immediately
    // before Rate Scope while retaining a safe fallback if the UI tab is ever
    // renamed or removed.
    const int rateScopeIndex = ui->GraphicsTabWidget->indexOf(ui->RateScopeTab);
    const int tabIndex = (rateScopeIndex >= 0)
        ? ui->GraphicsTabWidget->insertTab(
              rateScopeIndex, mWatchRecordsWidget, QStringLiteral("Watch Records"))
        : ui->GraphicsTabWidget->addTab(
              mWatchRecordsWidget, QStringLiteral("Watch Records"));
    ui->GraphicsTabWidget->setTabToolTip(
        tabIndex,
        QStringLiteral("Find or create a watch record and review stored position summaries."));

    InitializeWatchAnalysisDisplays();

    connect(mWatchRecordsWidget, &WatchRecordsWidget::activeWatchChanged,
            this, [this](qint64 watchId)
            {
                const QString description =
                    (watchId > 0 && mWatchRecordsWidget)
                        ? mWatchRecordsWidget->activeWatchDescription()
                        : QString();
                if (mRadarDisplayWidget)
                    mRadarDisplayWidget->setActiveWatch(watchId, description);
                if (mRegPinsWidget)
                    mRegPinsWidget->setActiveWatch(watchId, description);
                if (mDialPositionTraceWidget)
                    mDialPositionTraceWidget->setActiveWatch(watchId, description);
                if (mTotalTraceWidget)
                    mTotalTraceWidget->setActiveWatch(watchId, description);
                if (mIsochronismWidget)
                    mIsochronismWidget->setActiveWatch(watchId, description);
                if (mPowerReserveWidget)
                    mPowerReserveWidget->setActiveWatch(watchId, description);
                SetDeviationActiveWatch(watchId, description);
                UpdateTourbillonPolarUiState();
                UpdateIsochronismUiState();
                UpdatePowerReserveUiState();
                UpdatePositionControlsEnabled();

                // A retained live/historical Polar result belongs to the old
                // watch record. Never carry it across an active-watch change.
                if (mTourbillonPolarWidget)
                    mTourbillonPolarWidget->clearDisplayData();
                UpdateTourbillonRunHistoryAvailability();

                if (watchId > 0)
                    statusBar()->showMessage(QStringLiteral("Active watch record selected"), 2500);
                else
                    statusBar()->showMessage(QStringLiteral("No active watch record"), 2500);
            });

    if (!databaseOpened)
    {
        mWatchRecordsWidget->setEnabled(false);
        if (mRadarDisplayWidget)
            mRadarDisplayWidget->setEnabled(false);
        if (mRegPinsWidget)
            mRegPinsWidget->setEnabled(false);
        if (mDialPositionTraceWidget)
            mDialPositionTraceWidget->setEnabled(false);
        if (mTotalTraceWidget)
            mTotalTraceWidget->setEnabled(false);
        if (mIsochronismWidget)
            mIsochronismWidget->setEnabled(false);
        if (mPowerReserveWidget)
            mPowerReserveWidget->setEnabled(false);
        ClearStoredDeviationDisplay(
            QStringLiteral("The watch database is unavailable; live deviation remains available."));
        QMessageBox::critical(
            this,
            QStringLiteral("Watch Database Error"),
            QStringLiteral("The Watch Records tab could not open its SQLite database.\n\n%1")
                .arg(error));
        return;
    }

    RecoverPendingPositionCapture();
}

void MainWindow::InitializeWatchAnalysisDisplays(void)
{
    mRadarDisplayWidget = new RadarDisplayWidget(&mWatchDatabase, ui->GraphicsTabWidget);
    mRadarDisplayWidget->setPositionMode(mCurrentPositionMode);
    mRadarDisplayWidget->setPositionNomenclature(mPositionNomenclature);
    mTourbillonPolarWidget = new TourbillonPolarWidget(ui->GraphicsTabWidget);
    mTourbillonPolarWidget->setPositionNomenclature(mPositionNomenclature);
    mTourbillonPolarWidget->setMovementIsTourbillon(IsTourbillonMovement());
    mIsochronismWidget = new IsochronismWidget(
        &mWatchDatabase, ui->GraphicsTabWidget);
    mIsochronismWidget->setPositionNomenclature(mPositionNomenclature);
    mPowerReserveWidget = new PowerReserveWidget(&mWatchDatabase, ui->GraphicsTabWidget);
    mPowerReserveWidget->setPositionNomenclature(mPositionNomenclature);
    mDialPositionTraceWidget = new DialPositionTraceWidget(
        &mWatchDatabase, ui->GraphicsTabWidget);
    mDialPositionTraceWidget->setPositionMode(mCurrentPositionMode);
    mDialPositionTraceWidget->setPositionNomenclature(mPositionNomenclature);
    mTotalTraceWidget = new TotalTraceWidget(&mWatchDatabase, ui->GraphicsTabWidget);
    mTotalTraceWidget->setPositionNomenclature(mPositionNomenclature);
    mRegPinsWidget = new RegPinsWidget(&mWatchDatabase, ui->GraphicsTabWidget);
    mRegPinsWidget->setPositionMode(mCurrentPositionMode);
    mRegPinsWidget->setPositionNomenclature(mPositionNomenclature);

    const int radarIndex = ui->GraphicsTabWidget->addTab(
        mRadarDisplayWidget, QStringLiteral("Radar Display"));
    ui->GraphicsTabWidget->setTabToolTip(
        radarIndex,
        QStringLiteral("Position results evaluated against the active watch-type tolerance profile."));

    const int polarIndex = ui->GraphicsTabWidget->addTab(
        mTourbillonPolarWidget, QStringLiteral("Polar Display"));
    ui->GraphicsTabWidget->setTabToolTip(
        polarIndex,
        QStringLiteral("Tourbillon-only polar analysis versus cage angle. Start the run from this tab."));
    // Polar is a per-watch capability. Keep the widget alive but hide its tab
    // until a saved Tourbillon Watch Record becomes active.
    ui->GraphicsTabWidget->setTabVisible(polarIndex, false);

    const int dialTraceIndex = ui->GraphicsTabWidget->addTab(
        mDialPositionTraceWidget, QStringLiteral("Dial Trace"));
    ui->GraphicsTabWidget->setTabToolTip(
        dialTraceIndex,
        QStringLiteral("Stored rate and amplitude trace for one selected watch position."));

    const int totalTraceIndex = ui->GraphicsTabWidget->addTab(
        mTotalTraceWidget, QStringLiteral("Total Trace"));
    ui->GraphicsTabWidget->setTabToolTip(
        totalTraceIndex,
        QStringLiteral("Continuous rate, amplitude and beat-error traces for all positions."));

    const int regPinsIndex = ui->GraphicsTabWidget->addTab(
        mRegPinsWidget, QStringLiteral("Reg Pins"));
    ui->GraphicsTabWidget->setTabToolTip(
        regPinsIndex,
        QStringLiteral("Compare Dial and Vertical rate ranges to evaluate regulator-pin adjustment."));

    // Power Reserve is second-to-last; ISO remains last. Visible Tabs uses
    // this same order and stable preference keys rather than numeric indexes.
    const int powerReserveIndex = ui->GraphicsTabWidget->addTab(
        mPowerReserveWidget, QStringLiteral("Power Reserve"));
    ui->GraphicsTabWidget->setTabToolTip(powerReserveIndex, QStringLiteral(
        "Measure running time after full wind. Start from this tab in LIVE mode."));

    connect(mPowerReserveWidget->controller(), &PowerReserve::Controller::stopRequested,
            this, [this] {
        if (mActiveMeasurementRunType != MeasurementRunType::PowerReserve) return;
        // Close collection now; defer worker teardown until the detector or
        // timer callback which detected the stop has unwound.
        mMeasurementTimingPhase = MeasurementTimingPhase::Completing;
        QTimer::singleShot(0, this, [this] {
            if (mWorkerSessionState == WorkerSessionState::Running) StopWorkerSession(true);
            else SetGuiStopMode();
        });
    });
    connect(mPowerReserveWidget->controller(), &PowerReserve::Controller::changed,
            this, &MainWindow::UpdatePowerReserveRecordAccess);
    connect(mPowerReserveWidget, &PowerReserveWidget::historyChanged,
            mWatchRecordsWidget, &WatchRecordsWidget::refreshStoredData);

    const int isoIndex = ui->GraphicsTabWidget->addTab(
        mIsochronismWidget, QStringLiteral("ISO Display"));
    ui->GraphicsTabWidget->setTabToolTip(
        isoIndex,
        QStringLiteral(
            "Guided six-position 0h/Nh isochronism test and rate-versus-amplitude curve."));

    connect(this, &MainWindow::WatchPositionChanged,
            this, [this](const QString& position, int positionMode)
            {
                if (mRadarDisplayWidget)
                    mRadarDisplayWidget->setPositionMode(positionMode);
                if (mRegPinsWidget)
                    mRegPinsWidget->setPositionMode(positionMode);
                if (mDialPositionTraceWidget)
                    mDialPositionTraceWidget->setPositionMode(positionMode);
                if (mDialPositionTraceWidget && !position.isEmpty())
                    mDialPositionTraceWidget->setPreferredPosition(position);
                if (mTourbillonPolarWidget
                    && TourbillonPolar::isVerticalCardinalPosition(position))
                {
                    mTourbillonPolarWidget->setStartPosition(position);
                }
                // Polar's cardinal position is a cage-reference setup value,
                // not an ordinary positional Deviation database bucket. Keep
                // the Deviation inspection selector unchanged while Polar is
                // configured; normal positional selections still follow the
                // right rail.
                if (!position.isEmpty()
                    && !(IsTourbillonMovement() && IsTourbillonPolarTabActive()))
                {
                    SetDeviationPreferredPosition(position);
                }
            });

    connect(mTourbillonPolarWidget, &TourbillonPolarWidget::configurationChanged,
            this, [this]()
            {
                UpdateTourbillonPolarUiState();
            });

    // A user change in the Polar Start Position is a physical watch-position
    // change too. Keep the right rail and the Polar combo as two views of the
    // same state while idle. Programmatic rail-to-combo updates do not emit
    // this signal, preventing a feedback loop.
    connect(mTourbillonPolarWidget, &TourbillonPolarWidget::startPositionChanged,
            this, [this](const QString& position)
            {
                if (PositionControlsLocked()
                    || !IsTourbillonMovement()
                    || !IsTourbillonPolarTabActive())
                {
                    return;
                }

                UpdatePositionControlsEnabled();
                if (!SetWatchPosition(position))
                {
                    qWarning() << "Unable to synchronize Polar start position"
                               << position << "to the right-rail position";
                }
            });

    connect(mTourbillonPolarWidget, &TourbillonPolarWidget::runHistoryRequested,
            this, &MainWindow::ManageTourbillonRunHistory);
    connect(mIsochronismWidget, &IsochronismWidget::activeTestChanged,
            this, [this]()
            {
                UpdateIsochronismUiState();
                UpdatePowerReserveUiState();
                UpdatePositionControlsEnabled();
            });
    UpdateTourbillonRunHistoryAvailability();
    UpdateTourbillonPolarTabVisibility();

    // Large captures are loaded lazily. Only the stored-analysis tab the user
    // opens performs its database query, avoiding simultaneous full-history
    // loads when an active watch record is selected.
    connect(ui->GraphicsTabWidget, &QTabWidget::currentChanged,
            this, [this](int)
            {
                // Tab selection changes display only. If a run is already
                // active, mActiveMeasurementRunType remains latched. The
                // position rail is refreshed so Polar setup visibly excludes
                // horizontal/intermediate positions while idle.
                // ISO temporarily presents the established six-position rail
                // without changing the user's ordinary Position Set choice.
                UpdatePositionControlsEnabled();
                UpdateTourbillonPolarUiState();
                UpdateIsochronismUiState();
                UpdatePowerReserveUiState();
                UpdateMeasurementTimingControlsEnabled();

                // QTabWidget emits currentChanged before the newly selected
                // page has necessarily completed its layout. Deferring the
                // refresh by one event-loop turn prevents QCustomPlot from
                // creating a zero-sized pixmap paint buffer.
                QTimer::singleShot(0, this, [this]
                {
                    RefreshWatchAnalysisDisplays();
                });
            });
}

void MainWindow::RefreshWatchAnalysisDisplays(void)
{
    QWidget* current = ui->GraphicsTabWidget->currentWidget();
    if (current == ui->DeviationTab)
    {
        if (!mUiRunMode && mStoredDeviationDirty)
            RefreshStoredDeviationDisplay();
        else
            UpdateDeviationDisplay();
    }
    else if (current == mRadarDisplayWidget && mRadarDisplayWidget)
        mRadarDisplayWidget->refresh();
    else if (current == mRegPinsWidget && mRegPinsWidget)
        mRegPinsWidget->refresh();
    else if (current == mDialPositionTraceWidget && mDialPositionTraceWidget)
        mDialPositionTraceWidget->refresh();
    else if (current == mTotalTraceWidget && mTotalTraceWidget)
        mTotalTraceWidget->refresh();
    else if (current == mIsochronismWidget && mIsochronismWidget)
        mIsochronismWidget->refresh();
}

bool MainWindow::IsTourbillonMovement(void) const
{
    // Movement Type is persisted watch metadata. Unsaved Watch Records edits
    // deliberately do not alter capabilities until Save Changes succeeds.
    return mWatchRecordsWidget
        && mWatchRecordsWidget->activeWatchId() > 0
        && mWatchRecordsWidget->activeMovementType()
            == ChronoPulse::MovementType::Tourbillon;
}

bool MainWindow::IsTourbillonPolarTabActive(void) const
{
    return ui && mTourbillonPolarWidget
        && ui->GraphicsTabWidget->currentWidget() == mTourbillonPolarWidget;
}

bool MainWindow::IsIsochronismTabActive(void) const
{
    return ui && mIsochronismWidget
        && ui->GraphicsTabWidget->currentWidget() == mIsochronismWidget;
}

bool MainWindow::IsPowerReserveTabActive(void) const
{
    return ui && mPowerReserveWidget
        && ui->GraphicsTabWidget->currentWidget() == mPowerReserveWidget;
}

bool MainWindow::ValidatePowerReserveStart(void)
{
    QString error;
    if (ui->ModeComboBox->currentText() != ModeStrings[LIVE])
        error = QStringLiteral("Power Reserve measures a running watch. Select LIVE mode before starting.");
    else if (mPowerReserveWidget && mPowerReserveWidget->validateStart(mCurrentWatchPosition, &error))
        return true;
    QMessageBox::warning(this, QStringLiteral("Power Reserve"), error);
    return false;
}

void MainWindow::UpdatePowerReserveUiState(void)
{
    if (mPowerReserveWidget)
    {
        mPowerReserveWidget->setHostRunState(mUiRunMode || mWorkerSessionState != WorkerSessionState::Idle);
        // This is also reached after host shutdown. The final save callback
        // may already have arrived while the audio session was still active.
        UpdatePowerReserveRecordAccess();
    }
}

void MainWindow::UpdatePowerReserveRecordAccess(void)
{
    if (!mWatchRecordsWidget || mShuttingDown)
        return;

    PowerReserve::RecordActivity activity;
    activity.hostActive = mUiRunMode || mWorkerSessionState != WorkerSessionState::Idle;
    if (mPowerReserveWidget)
    {
        const auto* controller = mPowerReserveWidget->controller();
        activity.runActive = controller->active();
        activity.savePending = controller->saving();
        activity.saveFailed = !controller->saveError().isEmpty();
    }
    const auto access = mPowerReserveRecordAccess.update(activity);

    // Reapply the lock because normal host UI transitions also set it. Refresh
    // committed history before enabling export, once per finished observation.
    if (access.refreshStoredData)
        mWatchRecordsWidget->refreshStoredData();
    mWatchRecordsWidget->setTestRunning(access.locked);
}

void MainWindow::UpdatePowerReserveTiming(void)
{
    if (!mPowerReserveWidget || mActiveMeasurementRunType != MeasurementRunType::PowerReserve) return;
    PowerReserve::AudioHealth health;
    if (mRawAudio)
    {
        QMutexLocker lock(&mRawAudio->Mutex);
        health.startedSteadyMs = mRawAudio->CaptureStartedSteadyMs;
        health.lastPacketSteadyMs = mRawAudio->LastPacketSteadyMs;
        health.maximumPacketGapMs = mRawAudio->MaximumPacketGapMs;
    }
    mPowerReserveWidget->controller()->tick(health);
}

bool MainWindow::ValidateIsochronismStart(void)
{
    if (!mIsochronismWidget)
        return false;

    if (!mWatchRecordsWidget
        || !mWatchRecordsWidget->hasActiveWatchRecord())
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Watch Record Required"),
            QStringLiteral(
                "Open a saved Watch Record before starting an ISO measurement."));
        return false;
    }

    QString error;
    if (mIsochronismWidget->preparePositionRun(
            mCurrentWatchPosition, &error))
    {
        return true;
    }

    // A blank message means the operator canceled the fully-wound start
    // confirmation. That is a normal dismissal, not a validation failure.
    if (error.isEmpty())
        return false;

    QMessageBox::warning(
        this,
        QStringLiteral("Isochronism Test"),
        error.isEmpty()
            ? QStringLiteral("The ISO test is not ready for a position measurement.")
            : error);
    return false;
}

bool MainWindow::ValidateTourbillonPolarStart(void)
{
    if (!mTourbillonPolarWidget)
        return false;

    // A Polar run has persistent watch-specific history, so it must always be
    // anchored to an open, saved Tourbillon Watch Record. The tab is normally
    // hidden otherwise; this defensive guard protects non-UI call paths too.
    if (!mWatchRecordsWidget
        || mWatchRecordsWidget->activeWatchId() <= 0
        || !IsTourbillonMovement())
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Tourbillon Watch Record Required"),
            QStringLiteral(
                "Open a saved Watch Record whose Movement Type is Tourbillon "
                "before starting a Polar measurement."));
        return false;
    }

    QString error;
    if (mTourbillonPolarWidget->validateConfiguration(&error))
    {
        // The Polar combo and the common right-rail position represent the
        // same physical orientation. Synchronize once more at Run time so a
        // stale DU/DD/intermediate selection can never leak into a Polar run,
        // even if a future UI path bypasses the normal tab-change callback.
        SynchronizeTourbillonPolarSetupPosition();

        const QString configuredPosition =
            mTourbillonPolarWidget->startPosition().trimmed().toUpper();
        const QString activePosition = mCurrentWatchPosition.trimmed().toUpper();
        if (TourbillonPolar::isVerticalCardinalPosition(configuredPosition)
            && activePosition == configuredPosition)
        {
            return true;
        }

        error = QStringLiteral(
            "ChronoPulse could not synchronize the Polar start position with "
            "the physical watch-position selector. Select CU, CR, CD, or CL "
            "and try again.");
    }

    QMessageBox::warning(
        this,
        QStringLiteral("Tourbillon Polar Configuration"),
        error.isEmpty()
            ? QStringLiteral("The Tourbillon Polar configuration is invalid.")
            : error);
    return false;
}

void MainWindow::SynchronizeTourbillonPolarSetupPosition(void)
{
    if (!mTourbillonPolarWidget
        || PositionControlsLocked()
        || !IsTourbillonMovement()
        || !IsTourbillonPolarTabActive())
    {
        return;
    }

    const QString desiredPosition =
        mTourbillonPolarWidget->startPosition().trimmed().toUpper();
    if (!TourbillonPolar::isVerticalCardinalPosition(desiredPosition))
        return;

    // Refresh visibility first because Polar deliberately ignores the normal
    // Position Set and always exposes the four cardinal vertical buttons.
    UpdatePositionControlsEnabled();

    if (mCurrentWatchPosition.trimmed().toUpper() == desiredPosition)
        return;

    if (!SetWatchPosition(desiredPosition))
    {
        qWarning() << "Failed to synchronize Tourbillon Polar start position"
                   << desiredPosition << "to the common watch-position state";
    }
}

void MainWindow::UpdateTourbillonPolarUiState(void)
{
    if (!mTourbillonPolarWidget)
        return;

    UpdateTourbillonPolarTabVisibility();
    mTourbillonPolarWidget->setMovementIsTourbillon(IsTourbillonMovement());
    const bool runActive = mUiRunMode
        || mWorkerSessionState != WorkerSessionState::Idle;
    mTourbillonPolarWidget->setHostRunState(
        runActive,
        runActive
            && mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar);

    // Entering Polar while idle must replace any stale DU/DD/intermediate
    // selection with the configured Polar start position. During a running
    // normal measurement this helper intentionally does nothing; visiting the
    // Polar tab remains display-only and cannot alter the latched run.
    if (!runActive)
        SynchronizeTourbillonPolarSetupPosition();
}

void MainWindow::UpdateIsochronismUiState(void)
{
    if (!mIsochronismWidget)
        return;

    const bool runActive = mUiRunMode
        || mWorkerSessionState != WorkerSessionState::Idle;
    mIsochronismWidget->setHostRunState(
        runActive,
        runActive
            && mActiveMeasurementRunType == MeasurementRunType::Isochronism);
}

void MainWindow::CaptureTourbillonPolarMeasurement(
    const chrono::Result& result)
{
    if (mActiveMeasurementRunType != MeasurementRunType::TourbillonPolar
        || !mTourbillonPolarWidget
        || mMeasurementTimingPhase != MeasurementTimingPhase::Measuring
        || !IsCompleteDeviationMeasurement(result))
    {
        return;
    }

    const qint64 completedBeatIndex = static_cast<qint64>(
        mAnalytics.latestCompletedBeatIndex());
    if (completedBeatIndex < 0
        || completedBeatIndex == mLastTourbillonPolarCompletedBeatIndex)
    {
        return;
    }
    mLastTourbillonPolarCompletedBeatIndex = completedBeatIndex;

    // Prefer the detector's most recent accepted BPH, with the Rate Scope
    // value as a defensive fallback.  Do not derive BPH from any Polar
    // configuration field: rotation period and escapement frequency are
    // independent properties of the movement.
    const int currentBph = mLastEventBph > 0
        ? mLastEventBph
        : (mRateErrorEvents.BPH_Valid ? mRateErrorEvents.BPH : 0);
    if (currentBph <= 0)
        return;

    const TourbillonPolar::IngestStatus status =
        mTourbillonPolarWidget->ingestMeasurement(
            completedBeatIndex,
            currentBph,
            result.rate,
            result.beat_err_ms,
            result.amplitude_deg);

    if (status == TourbillonPolar::IngestStatus::PhaseLost)
    {
        mTourbillonPolarCompletedNormally = false;
        mMeasurementTimingPhase = MeasurementTimingPhase::Completing;
        UpdateResetButtonEnabled();
        mMeasurementTimingTimer.stop();
        SetMeasurementTimerVisible(false);
        statusBar()->showMessage(
            QStringLiteral("Tourbillon Polar phase lock lost; stopping measurement"),
            6000);
        QTimer::singleShot(0, this, [this]() {
            if (mWorkerSessionState == WorkerSessionState::Running)
                StopWorkerSession(true);
        });
        return;
    }

    if (status == TourbillonPolar::IngestStatus::Completed)
    {
        // Completion is deliberately triggered by the gap-aware mechanical
        // beat index, not by the nominal wall-clock cage period. The matching C
        // event has already completed this final beat, so the final reading is
        // present in the polar bins before the worker is asked to stop.
        mTourbillonPolarCompletedNormally = true;
        mMeasurementTimingPhase = MeasurementTimingPhase::Completing;
        UpdateResetButtonEnabled();
        mMeasurementTimingTimer.stop();
        SetMeasurementTimerVisible(false);
        statusBar()->showMessage(
            QStringLiteral("Tourbillon Polar rotations complete; stopping measurement"),
            4000);
        QTimer::singleShot(0, this, [this]() {
            if (mWorkerSessionState == WorkerSessionState::Running)
                StopWorkerSession(true);
        });
    }
}

void MainWindow::UpdateTourbillonPolarTabVisibility(void)
{
    if (!ui || !mTourbillonPolarWidget || !ui->GraphicsTabWidget)
        return;

    const int polarIndex = ui->GraphicsTabWidget->indexOf(mTourbillonPolarWidget);
    if (polarIndex < 0)
        return;

    // The widget remains alive so its renderer, history-selection state, and
    // signal connections have stable ownership. Only tab visibility follows
    // the saved active Watch Record. A new/unsaved record therefore cannot
    // expose Polar acquisition until its Tourbillon metadata is committed.
    const bool shouldShow = IsTourbillonMovement();

    // If a future code path changes Movement Type while Polar is current, move
    // to Watch Records *before* hiding it. QTabWidget may otherwise choose an
    // arbitrary neighboring tab as soon as setTabVisible(false) is applied.
    if (!shouldShow
        && ui->GraphicsTabWidget->currentWidget() == mTourbillonPolarWidget
        && mWatchRecordsWidget)
    {
        ui->GraphicsTabWidget->setCurrentWidget(mWatchRecordsWidget);
    }
    ui->GraphicsTabWidget->setTabVisible(polarIndex, shouldShow);
}

WatchTourbillonTimebaseContext MainWindow::CaptureTourbillonTimebaseContext(void) const
{
    WatchTourbillonTimebaseContext context;
    // This is a new acquisition, so even an uncorrected nominal timebase is
    // known explicitly rather than inferred from a legacy database field.
    context.provenanceAvailable = true;
    context.nominalSampleRateHz = mCurrentSamplesPerSecond;
    context.effectiveSampleRateHz = EffectiveSampleRate();

    const QString mode = (ui && ui->ModeComboBox)
        ? ui->ModeComboBox->currentText() : QString();

    // Live measurements use the selected sound-card calibration.  Capture the
    // exact record at run start so later calibration selection cannot rewrite
    // the provenance of an already acquired Polar run.
    if (mode == ModeStrings[LIVE] && mAudioCalibrationController)
    {
        const AudioCalibrationRecord& calibration =
            mAudioCalibrationController->selectedCalibration();
        if (calibration.valid && calibration.enabled
            && std::isfinite(calibration.measuredSampleRate)
            && calibration.measuredSampleRate > 0.0)
        {
            context.correctionApplied = true;
            context.effectiveSampleRateHz = calibration.measuredSampleRate;
            context.calibrationId = calibration.calibrationId;
            context.clockErrorPpm = AudioCalibrationUnits::sampleRateErrorPpm(
                calibration.measuredSampleRate,
                static_cast<double>(mCurrentSamplesPerSecond));
            context.uncertaintyPpm = calibration.uncertaintyPpm;
            context.calibrationMethod = calibration.method;
            context.calibrationDateUtc = calibration.calibratedUtc;
        }
        return context;
    }

    // Playback must use the calibration embedded beside the recording, never
    // the calibration of the computer currently replaying it.
    if (mode == ModeStrings[PLAYBACK]
        && mPlaybackCalibration.status == RecordingCalibrationLoadStatus::ValidCalibrated
        && mPlaybackCalibration.data.calibrationApplied
        && std::isfinite(mPlaybackCalibration.data.measuredSampleRateHz)
        && mPlaybackCalibration.data.measuredSampleRateHz > 0.0)
    {
        const RecordingCalibrationData& calibration = mPlaybackCalibration.data;
        context.nominalSampleRateHz = calibration.nominalSampleRateHz > 0
            ? calibration.nominalSampleRateHz : mCurrentSamplesPerSecond;
        context.effectiveSampleRateHz = calibration.measuredSampleRateHz;
        context.correctionApplied = true;
        context.calibrationId = calibration.calibrationId;
        context.clockErrorPpm = calibration.clockErrorPpm;
        context.uncertaintyPpm = calibration.uncertaintyPpm;
        context.calibrationMethod = calibration.calibrationMethod;
        context.calibrationDateUtc = calibration.calibrationDateUtc;
    }

    return context;
}

void MainWindow::PersistTourbillonPolarRun(bool completedNormally)
{
    if (mTourbillonRunPersisted || !mTourbillonPolarWidget
        || !mWatchRecordsWidget || !mWatchDatabase.isOpen())
        return;

    const qint64 watchId = mWatchRecordsWidget->activeWatchId();
    if (watchId <= 0)
    {
        // ValidateTourbillonPolarStart() requires an open saved Tourbillon
        // record, so reaching this branch indicates a broken run invariant.
        qWarning() << "Tourbillon Polar run has no active Watch Record; not persisting";
        return;
    }

    const TourbillonPolar::Model& model = mTourbillonPolarWidget->resultModel();
    if (model.history().empty())
        return;

    WatchTourbillonRun run;
    run.watchId = watchId;
    run.startedUtc = mTourbillonRunStartedUtc.isValid()
        ? mTourbillonRunStartedUtc : QDateTime::currentDateTimeUtc();
    run.endedUtc = QDateTime::currentDateTimeUtc();
    run.completedNormally = completedNormally && model.isComplete();
    const auto config = mTourbillonPolarWidget->activeRunConfiguration();
    run.startPosition = config.startPosition;
    run.rotationDirection = TourbillonPolar::rotationDirectionStorageValue(
        config.model.direction);
    run.rotationSeconds = config.model.rotationSeconds;
    run.rotations = config.model.rotations;
    run.binWidthDegrees = config.model.binWidthDegrees;
    run.referenceBph = model.referenceBph();
    run.referenceBeatIndex = model.referenceBeatIndex();
    run.applicationVersion = QLatin1String(CHRONOPULSE_SPLASH_VERSION);
    run.inputMode = ui->ModeComboBox ? ui->ModeComboBox->currentText() : QString();
    run.inputDevice = ui->InputDeviceComboBox ? ui->InputDeviceComboBox->currentText() : QString();
    run.bphMode = ui->BPHComboBox ? ui->BPHComboBox->currentText() : QString();
    run.liftAngleDegrees = ui->LiftAngleSpinBox ? ui->LiftAngleSpinBox->value() : 0;
    run.integrationSetting = ui->IntegrationTimeComboBox ? ui->IntegrationTimeComboBox->currentText() : QString();
    run.timebase = mTourbillonRunTimebaseContext;
    run.samples.reserve(static_cast<int>(model.history().size()));
    for (const TourbillonPolar::HistoryPoint& point : model.history())
    {
        if (!point.measurement.valid)
            continue;
        WatchTourbillonSample sample;
        sample.completedBeatIndex = point.completedBeatIndex;
        sample.angleDegrees = point.angleDegrees;
        sample.revolution = point.revolution;
        sample.rateSecondsPerDay = point.measurement.rateSecondsPerDay;
        sample.beatErrorMilliseconds = point.measurement.beatErrorMilliseconds;
        sample.amplitudeDegrees = point.measurement.amplitudeDegrees;
        run.samples.push_back(sample);
    }

    QString error;
    if (!mWatchDatabase.saveTourbillonRun(run, &error))
    {
        qWarning() << "Unable to save Tourbillon Polar run:" << error;
        statusBar()->showMessage(QStringLiteral("Tourbillon run was not saved: %1").arg(error), 7000);
        return;
    }
    mTourbillonRunPersisted = true;
    mWatchRecordsWidget->refreshStoredData();
    UpdateTourbillonRunHistoryAvailability();
    statusBar()->showMessage(QStringLiteral("Tourbillon Polar run saved to the active watch record"), 4000);
}

void MainWindow::UpdateTourbillonRunHistoryAvailability(void)
{
    if (!mTourbillonPolarWidget)
        return;

    bool available = false;
    if (mWatchRecordsWidget && mWatchDatabase.isOpen())
    {
        const qint64 watchId = mWatchRecordsWidget->activeWatchId();
        if (watchId > 0)
        {
            QString error;
            available = mWatchDatabase.hasTourbillonData(watchId, &error);
            if (!error.isEmpty())
                qWarning() << "Unable to query Tourbillon run history:" << error;
        }
    }
    mTourbillonPolarWidget->setRunHistoryAvailable(available);
}

bool MainWindow::DisplayStoredTourbillonRun(qint64 runId, QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (!mTourbillonPolarWidget || !mWatchRecordsWidget || !mWatchDatabase.isOpen())
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("The Tourbillon Polar display or watch database is unavailable.");
        return false;
    }
    if (PositionControlsLocked())
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("Stop the current measurement before viewing stored Tourbillon runs.");
        return false;
    }

    const qint64 watchId = mWatchRecordsWidget->activeWatchId();
    if (watchId <= 0)
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("Open a watch record before viewing Tourbillon run history.");
        return false;
    }

    QString error;
    WatchTourbillonRun stored;
    if (!mWatchDatabase.tourbillonRunById(watchId, runId, &stored, &error))
    {
        if (errorMessage)
            *errorMessage = error.isEmpty()
                ? QStringLiteral("The selected Tourbillon run no longer exists.")
                : error;
        return false;
    }
    TourbillonPolarWidget::HistoricalRunView view;
    view.runId = stored.id;
    view.configuration.startPosition = stored.startPosition;
    view.configuration.model.direction =
        TourbillonPolar::rotationDirectionFromStorageValue(
            stored.rotationDirection);
    view.configuration.model.rotationSeconds = stored.rotationSeconds;
    view.configuration.model.rotations = stored.rotations;
    view.configuration.model.binWidthDegrees = stored.binWidthDegrees;
    view.referenceBph = stored.referenceBph;
    view.referenceBeatIndex = stored.referenceBeatIndex;
    view.completedNormally = stored.completedNormally;
    view.description = stored.startedUtc.isValid()
        ? stored.startedUtc.toLocalTime().toString(QStringLiteral("yyyy-MM-dd h:mm:ss AP"))
        : QStringLiteral("stored run");
    view.history.reserve(static_cast<std::size_t>(stored.samples.size()));
    for (const WatchTourbillonSample& sample : stored.samples)
    {
        TourbillonPolar::HistoryPoint point;
        point.completedBeatIndex = sample.completedBeatIndex;
        point.angleDegrees = sample.angleDegrees;
        point.revolution = sample.revolution;
        point.measurement.valid = true;
        point.measurement.rateSecondsPerDay = sample.rateSecondsPerDay;
        point.measurement.beatErrorMilliseconds = sample.beatErrorMilliseconds;
        point.measurement.amplitudeDegrees = sample.amplitudeDegrees;
        view.history.push_back(point);
    }

    if (!mTourbillonPolarWidget->showHistoricalRun(view, &error))
    {
        if (errorMessage)
            *errorMessage = error;
        return false;
    }

    ui->GraphicsTabWidget->setCurrentWidget(mTourbillonPolarWidget);
    statusBar()->showMessage(
        QStringLiteral("Viewing stored Tourbillon Polar run from %1")
            .arg(view.description),
        4000);
    return true;
}

void MainWindow::ManageTourbillonRunHistory(void)
{
    if (!mWatchRecordsWidget || !mTourbillonPolarWidget || !mWatchDatabase.isOpen())
        return;
    if (PositionControlsLocked())
    {
        QMessageBox::information(
            this,
            QStringLiteral("Tourbillon Run History"),
            QStringLiteral("Stop the current measurement before managing stored Tourbillon runs."));
        return;
    }

    const qint64 watchId = mWatchRecordsWidget->activeWatchId();
    if (watchId <= 0)
    {
        QMessageBox::information(
            this,
            QStringLiteral("Tourbillon Run History"),
            QStringLiteral("Open a watch record before managing Tourbillon runs."));
        return;
    }

    QString error;
    QVector<WatchTourbillonRunSummary> runs =
        mWatchDatabase.tourbillonRunSummaries(watchId, &error);
    if (!error.isEmpty())
    {
        QMessageBox::critical(this, QStringLiteral("Tourbillon Run History"), error);
        return;
    }
    if (runs.isEmpty())
    {
        QMessageBox::information(
            this,
            QStringLiteral("Tourbillon Run History"),
            QStringLiteral("This watch record has no stored Tourbillon Polar runs."));
        UpdateTourbillonRunHistoryAvailability();
        return;
    }

    TourbillonRunHistoryDialog dialog(
        runs, mPositionNomenclature,
        TourbillonRunHistoryDialog::Mode::Manage, this);

    connect(&dialog, &TourbillonRunHistoryDialog::viewRequested,
            this, [this, &dialog](qint64 selectedRunId)
            {
                QString viewError;
                if (!DisplayStoredTourbillonRun(selectedRunId, &viewError))
                {
                    QMessageBox::warning(
                        &dialog,
                        QStringLiteral("Unable to View Tourbillon Run"),
                        viewError);
                    return;
                }
                dialog.accept();
            });

    connect(&dialog, &TourbillonRunHistoryDialog::deleteRequested,
            this, [this, watchId, &dialog](const QVector<qint64>& runIds)
            {
                if (runIds.isEmpty())
                    return;

                const int count = runIds.size();
                const QMessageBox::StandardButton choice = QMessageBox::warning(
                    &dialog,
                    QStringLiteral("Delete Tourbillon Runs"),
                    QStringLiteral(
                        "Permanently delete %1 selected Tourbillon Polar run%2 and all of "
                        "their stored samples?\n\nThe watch record, standard-position data, "
                        "and unselected Tourbillon runs will not be changed.")
                        .arg(count)
                        .arg(count == 1 ? QString() : QStringLiteral("s")),
                    QMessageBox::Yes | QMessageBox::Cancel,
                    QMessageBox::Cancel);
                if (choice != QMessageBox::Yes)
                    return;

                QString deleteError;
                int deletedCount = 0;
                if (!mWatchDatabase.deleteTourbillonRuns(
                        watchId, runIds, &deletedCount, &deleteError))
                {
                    QMessageBox::critical(
                        &dialog,
                        QStringLiteral("Tourbillon Run Delete Failed"),
                        deleteError);
                    return;
                }

                if (mTourbillonPolarWidget->isShowingHistoricalRun()
                    && runIds.contains(mTourbillonPolarWidget->historicalRunId()))
                {
                    mTourbillonPolarWidget->returnToLiveSetup();
                }

                if (mWatchRecordsWidget)
                    mWatchRecordsWidget->refreshStoredData();
                UpdateTourbillonRunHistoryAvailability();

                QString refreshError;
                const QVector<WatchTourbillonRunSummary> remaining =
                    mWatchDatabase.tourbillonRunSummaries(watchId, &refreshError);
                if (!refreshError.isEmpty())
                {
                    QMessageBox::warning(
                        &dialog,
                        QStringLiteral("Tourbillon Run History"),
                        refreshError);
                    dialog.reject();
                    return;
                }

                dialog.setRuns(remaining);
                statusBar()->showMessage(
                    QStringLiteral("Deleted %1 Tourbillon Polar run%2")
                        .arg(deletedCount)
                        .arg(deletedCount == 1 ? QString() : QStringLiteral("s")),
                    4000);
                if (remaining.isEmpty())
                    dialog.accept();
            });

    dialog.exec();
}

void MainWindow::RecoverPendingPositionCapture(void)
{
    WatchPendingPositionCapture pending;
    QString error;
    if (!mWatchDatabase.latestPendingPositionCapture(&pending, &error))
    {
        QMessageBox::warning(
            this,
            QStringLiteral("Pending Capture Check Failed"),
            error);
        return;
    }
    if (pending.id <= 0 || pending.sampleCount <= 0)
        return;

    mPositionCaptureActive = false;
    mPositionCaptureSavePending = true;
    mPositionCaptureSessionId = pending.id;
    mPositionCaptureWatchId = pending.watchId;
    mPositionCapturePosition = pending.position;
    mPositionCaptureStartedUtc = pending.startedUtc;
    mPositionCaptureSampleCount = pending.sampleCount;
    mPendingPositionCaptureEndedUtc = pending.endedUtc.isValid()
        ? pending.endedUtc
        : QDateTime::currentDateTimeUtc();
    mPendingPositionCaptureDurationMs = qMax<qint64>(0, pending.durationMilliseconds);
    mPositionCaptureBuffer.clear();
    mPositionCaptureWriteFailed = false;
    mWatchRecordsWidget->setEnabled(false);

    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(QStringLiteral("Recovered Pending Position Capture"));
    box.setText(
        QStringLiteral("ChronoPulse found %1 preserved samples for position %2 that were not committed previously.")
            .arg(pending.sampleCount)
            .arg(WatchAnalysis::shortPositionName(
                pending.position, mPositionNomenclature)));
    box.setInformativeText(
        QStringLiteral("Retry the save now, keep the capture pending, or discard it."));
    QPushButton* retryButton = box.addButton(QStringLiteral("Retry Save"), QMessageBox::AcceptRole);
    QPushButton* keepButton = box.addButton(QStringLiteral("Keep Pending"), QMessageBox::RejectRole);
    QPushButton* discardButton = box.addButton(QStringLiteral("Discard Capture"), QMessageBox::DestructiveRole);
    box.setDefaultButton(retryButton);
    box.exec();

    if (box.clickedButton() == retryButton)
    {
        ResolvePendingPositionCapture(true);
        return;
    }
    if (box.clickedButton() == discardButton)
    {
        QString discardError;
        if (!mWatchDatabase.discardPositionCapture(pending.id, &discardError))
        {
            QMessageBox::critical(this, QStringLiteral("Unable to Discard Capture"), discardError);
            return;
        }
        ResetPositionCaptureState();
        mWatchRecordsWidget->setEnabled(true);
        return;
    }

    Q_UNUSED(keepButton);
    statusBar()->showMessage(
        QStringLiteral("Recovered position capture remains pending retry."), 5000);
}

bool MainWindow::ValidateWatchRecordForSelectedPosition(void)
{
    // Tourbillon Polar uses cage-angle bins and has its own start-position
    // configuration. It must never be forced through the normal DU/DD/CU/...
    // database position-capture contract merely because the right rail still
    // has a position selected from an earlier ordinary test.
    if (mRequestedMeasurementRunType == MeasurementRunType::TourbillonPolar)
        return true;

    // ISO always represents one of its six required positions. Unlike an
    // ordinary unpositioned timing run, it cannot proceed without a selected
    // database bucket and saved watch record.
    if (mRequestedMeasurementRunType == MeasurementRunType::Isochronism
        && mCurrentWatchPosition.isEmpty())
    {
        QMessageBox::warning(
            this,
            QStringLiteral("ISO Position Required"),
            QStringLiteral(
                "Select DU, DD, CL, CD, CR, or CU before starting the ISO measurement."));
        return false;
    }

    // With no position selected, the run intentionally performs no database
    // recording and may proceed even if an earlier positioned save is pending.
    if (mCurrentWatchPosition.isEmpty())
        return true;

    // A failed completed-test save must be resolved before another positioned
    // capture can start.  Staged samples remain intact until Retry or Discard.
    if (mPositionCaptureSavePending && !ResolvePendingPositionCapture(true))
        return false;

    if (!mWatchDatabase.isOpen())
    {
        QMessageBox::critical(
            this,
            QStringLiteral("Watch Database Unavailable"),
            QStringLiteral(
                "A watch position is selected, but the watch database is not available. "
                "Clear the selected watch position to run without database recording."));
        return false;
    }

    if (mWatchRecordsWidget && mWatchRecordsWidget->hasActiveWatchRecord())
    {
        if (!mWatchRecordsWidget->confirmReadyForPositionTest())
        {
            ui->GraphicsTabWidget->setCurrentWidget(mWatchRecordsWidget);
            return false;
        }
        return true;
    }

    if (mWatchRecordsWidget)
        ui->GraphicsTabWidget->setCurrentWidget(mWatchRecordsWidget);

    QMessageBox::critical(
        this,
        QStringLiteral("No Watch Record Selected"),
        QStringLiteral(
            "A watch position is selected, but no watch database record is active. "
            "Open or create a watch record before starting the test, or click the selected watch position again to clear it and run without saving database values."));
    return false;
}

WatchPositionTestContext MainWindow::BuildPositionTestContext(void) const
{
    WatchPositionTestContext context;
    context.position = mCurrentWatchPosition.trimmed().toUpper();
    context.metadataAvailable = true;
    context.applicationVersion = QCoreApplication::applicationVersion().trimmed();
    context.positionMode = mCurrentPositionMode;
    context.inputMode = ui->ModeComboBox->currentText().trimmed();
    context.inputDevice = context.inputMode == ModeStrings[LIVE]
        ? ui->InputDeviceComboBox->currentText().trimmed()
        : (context.inputMode == ModeStrings[PLAYBACK]
               ? QFileInfo(mActiveRecordingPath).fileName()
               : QStringLiteral("ChronoPulse simulation"));

    const int configuredBph = ui->BPHComboBox->currentData().toInt();
    if (context.inputMode == ModeStrings[SIM])
    {
        context.bphMode = QStringLiteral("Simulation");
        context.resolvedBph = ui->SimBPHComboBox->currentData().toInt();
    }
    else if (configuredBph > 0)
    {
        context.bphMode = QStringLiteral("Manual");
        context.resolvedBph = configuredBph;
    }
    else
    {
        context.bphMode = QStringLiteral("Auto");
        // Auto BPH may still show a previous detector result before this run's
        // first complete reading. CaptureLiveMeasurementSample resolves it
        // from the current run before the first staged batch is created.
        context.resolvedBph = 0;
    }

    context.liftAngleDegrees = ui->LiftAngleSpinBox->value();
    context.integrationSetting = ui->IntegrationTimeComboBox->currentText().trimmed();
    context.sampleRateHz = qRound(EffectiveSampleRate());
    bool highPassOk = false;
    const double highPass = ui->HighLineEdit->text().trimmed().toDouble(&highPassOk);
    context.highPassCutoffHz = highPassOk ? qMax(0.0, highPass) : 0.0;
    context.electricalNoiseFilterEnabled =
        ui->ElectricalNoiseFilterCheckBox->isChecked();
    context.cEventTimingMode = ui->UseConsetCheckBox->isChecked()
        ? QStringLiteral("Onset (peak fallback)")
        : QStringLiteral("Peak");

    const bool liveInput = context.inputMode == ModeStrings[LIVE];
    context.agcAvailable = liveInput && MicrophoneHasAGC();
    context.agcEnabled = context.agcAvailable && GetMicrophoneAGC();
    context.enhancementsAvailable = liveInput && MicrophoneHasEnhancements();
    context.enhancementsEnabled =
        context.enhancementsAvailable && GetMicrophoneEnhancements();
    context.stabilizationMilliseconds = qMax<qint64>(0, mStabilizationDurationMs);
    context.plannedMeasurementMilliseconds =
        qMax<qint64>(0, mOverallMeasurementDurationMs);
    if (mActiveMeasurementRunType == MeasurementRunType::Isochronism
        && mIsochronismWidget)
    {
        context.positionMode = 6;
        context.isoTestId = mIsochronismWidget->activeTestId();
        // The schema-49 metadata field is retained as a capture marker. In the
        // continuous workflow both 0h and Nh are extracted from this one run.
        context.isoPhase = static_cast<int>(Isochronism::Phase::FullyWound);
    }
    return context;
}

bool MainWindow::BeginPositionCaptureIfNeeded(void)
{
    if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar
        || mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        return true;

    if (mCurrentWatchPosition.isEmpty()
        || !mWatchRecordsWidget
        || !mWatchRecordsWidget->hasActiveWatchRecord())
    {
        return true;
    }

    if (mPositionCaptureSavePending && !ResolvePendingPositionCapture(true))
        return false;

    if (mPositionCaptureActive)
    {
        if (mPositionCaptureWatchId == mWatchRecordsWidget->activeWatchId()
            && mPositionCapturePosition == mCurrentWatchPosition)
        {
            return true;
        }

        FinalizePositionCapture();
        if (mPositionCaptureSavePending)
            return false;
    }

    mPositionCaptureActive = true;
    mPositionCaptureWatchId = mWatchRecordsWidget->activeWatchId();
    mPositionCapturePosition = mCurrentWatchPosition;
    mPositionCaptureStartedUtc = QDateTime::currentDateTimeUtc();
    mPositionCaptureContext = BuildPositionTestContext();
    mPositionCaptureSessionId = -1;
    mPositionCaptureSampleCount = 0;
    mPositionCaptureWriteFailed = false;
    mLastPositionCaptureCompletedBeatIndex = -1;
    mPositionCaptureDurationOverrideMs = -1;
    mPositionCaptureBuffer.clear();
    mPositionCaptureBuffer.reserve(POSITION_CAPTURE_BATCH_SIZE);
    mPositionCaptureElapsed.start();

    const QString watchDescription = mWatchRecordsWidget
        ? mWatchRecordsWidget->activeWatchDescription()
        : QString();
    if (mDialPositionTraceWidget)
        mDialPositionTraceWidget->beginLiveCapture(
            mPositionCaptureWatchId, watchDescription, mPositionCapturePosition);
    if (mTotalTraceWidget)
        mTotalTraceWidget->beginLiveCapture(
            mPositionCaptureWatchId, watchDescription, mPositionCapturePosition);
    if (mActiveMeasurementRunType == MeasurementRunType::Isochronism
        && mIsochronismWidget)
    {
        mIsochronismWidget->beginLiveCapture(mPositionCapturePosition);
    }

    statusBar()->showMessage(
        QStringLiteral("Recording database samples for position %1")
            .arg(WatchAnalysis::shortPositionName(
                mPositionCapturePosition, mPositionNomenclature)),
        2500);
    return true;
}

bool MainWindow::RestartPositionCaptureForReset(QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    // No selected position means the run has no database-backed live traces.
    if (!mPositionCaptureActive)
        return true;

    // A reset starts the current position test over. Discard any staged rows
    // from the pre-reset portion so the database, Dial Trace, and Total Trace
    // all begin at the same new zero point. Previously finalized position data
    // remains untouched until this restarted capture is completed normally.
    if (mPositionCaptureSessionId > 0
        && !mWatchDatabase.discardPositionCapture(
            mPositionCaptureSessionId, errorMessage))
    {
        return false;
    }

    ResetPositionCaptureState();
    return BeginPositionCaptureIfNeeded();
}

bool MainWindow::FlushPositionCaptureBuffer(QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (mPositionCaptureBuffer.isEmpty())
        return true;

    if (mPositionCaptureSessionId <= 0)
    {
        mPositionCaptureSessionId = mWatchDatabase.beginPositionCapture(
            mPositionCaptureWatchId,
            mPositionCapturePosition,
            mPositionCaptureStartedUtc,
            mPositionCaptureContext,
            errorMessage);
        if (mPositionCaptureSessionId <= 0)
            return false;
    }

    if (!mWatchDatabase.appendPositionCaptureSamples(
            mPositionCaptureSessionId,
            mPositionCaptureBuffer,
            errorMessage))
    {
        return false;
    }

    // Historical trace navigation can now read this batch from staging.
    // Notify only after success; failed writes must retain their unsaved tail.
    if (mDialPositionTraceWidget)
        mDialPositionTraceWidget->samplesStaged(mPositionCaptureSessionId);
    if (mTotalTraceWidget)
        mTotalTraceWidget->samplesStaged(mPositionCaptureSessionId);
    mPositionCaptureBuffer.clear();
    mPositionCaptureWriteFailed = false;
    return true;
}

void MainWindow::CaptureLiveMeasurementSample(const chrono::Result& result)
{
    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
    {
        if (mPowerReserveWidget && MeasurementDataCollectionActive()
            && mProcessSamplesPrevSync && WatchAnalysis::isTraceMeasurement(result))
        {
            mPowerReserveWidget->controller()->measurement(
                mAnalytics.latestCompletedBeatIndex(),
                qRound64(mAnalytics.latestCompletedBeatTimeSeconds() * 1000.0),
                result.rate, result.amplitude_deg, !result.full_window);
        }
        return; // Separate history; never replace ordinary positional traces.
    }
    const bool isoCapture =
        mActiveMeasurementRunType == MeasurementRunType::Isochronism;
    if (!MeasurementDataCollectionActive()
        || !mPositionCaptureActive
        || mPositionCaptureWriteFailed
        || !WatchAnalysis::isTraceMeasurement(result)
        // Provisional readings also require current detector lock; a held
        // headline value is never a new source sample.
        || (!result.full_window && !mProcessSamplesPrevSync)
        // The main readout may calmly hold the last BPH through a brief lock
        // fluctuation. Persisted ISO diagnostics admit source rows only while
        // the detector currently confirms synchronization.
        || (isoCapture && !mProcessSamplesPrevSync))
    {
        return;
    }

    const qint64 completedBeatIndex = static_cast<qint64>(
        mAnalytics.latestCompletedBeatIndex());
    if (completedBeatIndex < 0
        || completedBeatIndex == mLastPositionCaptureCompletedBeatIndex)
    {
        return;
    }
    mLastPositionCaptureCompletedBeatIndex = completedBeatIndex;

    // Capture fresh source estimates once per completed beat. Provisional
    // rows are display-only and are staged in separate storage; accepted-only
    // queries continue to reconstruct statistics and Deviation histograms.
    WatchMeasurementSample sample;
    sample.recordedAtUtc = QDateTime::currentDateTimeUtc();
    sample.elapsedMilliseconds = mPositionCaptureElapsed.isValid()
                                     ? mPositionCaptureElapsed.elapsed()
                                     : 0;
    sample.provisional = !result.full_window;
    sample.rateSecondsPerDay = result.rate;
    sample.beatErrorMilliseconds = result.beat_err_ms;
    sample.amplitudeDegrees = result.amplitude_deg;
    sample.rateSigmaSecondsPerDay = result.rate_sigma;
    sample.amplitudeSigmaDegrees = result.amplitude_sigma;
    sample.residualRmsMicroseconds = result.resid_rms_us;
    sample.rejectedEventCount = result.n_rejected;
    sample.noiseEventCount = result.noise_in_window;
    sample.integrationWindowSeconds = result.chosen_window_s;
    if (mPositionCaptureContext.resolvedBph <= 0 && mLastEventBph > 0)
        mPositionCaptureContext.resolvedBph = mLastEventBph;
    mPositionCaptureBuffer.push_back(sample);
    ++mPositionCaptureSampleCount;

    // Publish exactly the same sample to the live trace widgets.  The trace
    // then matches the accepted/provisional union that is saved when the run
    // is paused or stopped. ISO curves receive only complete measurements.
    if (mDialPositionTraceWidget)
        mDialPositionTraceWidget->appendLiveSample(
            mPositionCaptureWatchId, mPositionCapturePosition, sample);
    if (mTotalTraceWidget)
        mTotalTraceWidget->appendLiveSample(
            mPositionCaptureWatchId, mPositionCapturePosition, sample);
    if (isoCapture && mIsochronismWidget && !sample.provisional)
    {
        mIsochronismWidget->appendLiveSample(sample);
    }

    if (mPositionCaptureBuffer.size() < POSITION_CAPTURE_BATCH_SIZE)
        return;

    QString error;
    if (!FlushPositionCaptureBuffer(&error))
    {
        // Stop accepting more samples so a database failure cannot turn into
        // unbounded memory growth.  The bounded unsaved batch is retried when
        // the test stops, while already-staged samples remain in SQLite.
        mPositionCaptureWriteFailed = true;
        qWarning() << "Unable to stage position-capture batch:" << error;
        statusBar()->showMessage(
            QStringLiteral("Database sample staging paused; captured data will be retried when the test stops."),
            6000);
    }
}

bool MainWindow::TryFinalizePendingPositionCapture(
    QString* errorMessage,
    WatchPositionCaptureFinalizeResult* finalizeResult)
{
    if (finalizeResult)
        *finalizeResult = WatchPositionCaptureFinalizeResult{};
    if (!mPositionCaptureSavePending)
        return true;

    mPositionCaptureWriteFailed = false;
    if (!FlushPositionCaptureBuffer(errorMessage))
    {
        mPositionCaptureWriteFailed = true;
        return false;
    }

    if (mPositionCaptureSessionId <= 0)
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("The staged capture could not be created.");
        return false;
    }

    // Retry the durable marker before promotion if its first write failed.
    // Never finalize an invalidated run while that write remains unsuccessful.
    if (!mPositionCaptureContext.isoInvalidationReason.isEmpty()
        && !mWatchDatabase.invalidateIsoPositionCapture(
            mPositionCaptureSessionId,
            mPositionCaptureContext.isoInvalidationReason, errorMessage))
        return false;

    return mWatchDatabase.finalizePositionCapture(
        mPositionCaptureSessionId,
        mPendingPositionCaptureEndedUtc,
        mPendingPositionCaptureDurationMs,
        errorMessage,
        finalizeResult);
}

bool MainWindow::ResolvePendingPositionCapture(bool interactive)
{
    while (mPositionCaptureSavePending)
    {
        QString error;
        WatchPositionCaptureFinalizeResult finalizeResult;
        if (TryFinalizePendingPositionCapture(&error, &finalizeResult))
        {
            const QString savedPosition = mPositionCapturePosition;
            const bool isoCapture = mPositionCaptureContext.isoTestId > 0;
            const bool incompleteIsoCapture =
                finalizeResult.isoPromotionStatus
                == WatchIsoCapturePromotionStatus::TargetNotReached;
            const bool rejectedIsoContinuity =
                finalizeResult.isoPromotionStatus
                == WatchIsoCapturePromotionStatus::ContinuityRejected;
            const bool invalidatedIsoCapture = finalizeResult.isoPromotionStatus
                == WatchIsoCapturePromotionStatus::Invalidated;
            mStoredDeviationDirty = true;
            ResetPositionCaptureState();
            if (mWatchRecordsWidget && !mShuttingDown)
            {
                mWatchRecordsWidget->setEnabled(mWatchDatabase.isOpen());
                mWatchRecordsWidget->refreshAfterPositionSave();
                RefreshWatchAnalysisDisplays();
            }
            if (!mShuttingDown)
            {
                const QString positionName = WatchAnalysis::shortPositionName(
                    savedPosition, mPositionNomenclature);
                QString saveMessage;
                if (invalidatedIsoCapture)
                {
                    saveMessage = QStringLiteral(
                        "Saved position %1 diagnostic data; invalidated ISO run did not replace ISO results")
                                      .arg(positionName);
                }
                else if (rejectedIsoContinuity)
                {
                    saveMessage = QStringLiteral(
                        "Saved position %1, but ISO results were unchanged "
                        "because endpoint timing or continuity requirements failed")
                                      .arg(positionName);
                }
                else if (incompleteIsoCapture)
                {
                    saveMessage = QStringLiteral(
                        "ISO %1 stopped before its target; ISO results were unchanged")
                                      .arg(positionName);
                }
                else
                {
                    saveMessage = isoCapture
                        ? QStringLiteral("Saved completed ISO %1 run").arg(positionName)
                        : QStringLiteral("Saved position %1 data").arg(positionName);
                    if (isoCapture && finalizeResult.acceptedSampleGapCount > 0)
                        saveMessage += QStringLiteral(
                            " — %1 accepted-measurement gaps; longest %2 s (recorded in position metadata)")
                            .arg(finalizeResult.acceptedSampleGapCount)
                            .arg(finalizeResult.maximumAcceptedSampleGapMilliseconds / 1000.0, 0, 'f', 1);
                }
                statusBar()->showMessage(
                    saveMessage,
                    (incompleteIsoCapture || rejectedIsoContinuity || invalidatedIsoCapture
                     || finalizeResult.acceptedSampleGapCount > 0) ? 8000 : 3000);
            }
            return true;
        }

        if (!interactive || mShuttingDown)
        {
            qCritical() << "Position test remains staged for retry:" << error;
            return false;
        }

        QMessageBox box(this);
        box.setIcon(QMessageBox::Critical);
        box.setWindowTitle(QStringLiteral("Unable to Save Position Test"));
        box.setText(
            QStringLiteral("The %1 position data could not be saved.")
                .arg(WatchAnalysis::shortPositionName(
                    mPositionCapturePosition, mPositionNomenclature)));
        box.setInformativeText(
            error + QStringLiteral(
                "\n\nThe captured samples are still preserved. Retry now, keep them pending for a later retry, or discard this failed capture."));
        QPushButton* retryButton = box.addButton(QStringLiteral("Retry Save"), QMessageBox::AcceptRole);
        QPushButton* keepButton = box.addButton(QStringLiteral("Keep Pending"), QMessageBox::RejectRole);
        QPushButton* discardButton = box.addButton(QStringLiteral("Discard Capture"), QMessageBox::DestructiveRole);
        box.setDefaultButton(retryButton);
        box.exec();

        if (box.clickedButton() == retryButton)
            continue;
        if (box.clickedButton() == keepButton)
        {
            if (mWatchRecordsWidget)
                mWatchRecordsWidget->setEnabled(false);
            statusBar()->showMessage(
                QStringLiteral("Position capture is preserved and pending retry."), 5000);
            return false;
        }
        if (box.clickedButton() == discardButton)
        {
            QString discardError;
            if (mPositionCaptureSessionId > 0
                && !mWatchDatabase.discardPositionCapture(
                    mPositionCaptureSessionId, &discardError))
            {
                QMessageBox::critical(
                    this,
                    QStringLiteral("Unable to Discard Capture"),
                    discardError);
                continue;
            }

            ResetPositionCaptureState();
            if (mWatchRecordsWidget)
                mWatchRecordsWidget->setEnabled(mWatchDatabase.isOpen());
            statusBar()->showMessage(QStringLiteral("Pending position capture discarded"), 3000);
            return true;
        }

        return false;
    }
    return true;
}

void MainWindow::ResetPositionCaptureState(void)
{
    mPositionCaptureActive = false;
    mPositionCaptureWatchId = -1;
    mPositionCapturePosition.clear();
    mPositionCaptureStartedUtc = QDateTime();
    mPositionCaptureElapsed.invalidate();
    mPositionCaptureBuffer.clear();
    mPositionCaptureContext = WatchPositionTestContext();
    mPositionCaptureSessionId = -1;
    mPositionCaptureSampleCount = 0;
    mPositionCaptureWriteFailed = false;
    mLastPositionCaptureCompletedBeatIndex = -1;
    mPositionCaptureSavePending = false;
    mPendingPositionCaptureEndedUtc = QDateTime();
    mPendingPositionCaptureDurationMs = 0;
    mPositionCaptureDurationOverrideMs = -1;
    if (mDialPositionTraceWidget)
        mDialPositionTraceWidget->clearLiveCapture();
    if (mTotalTraceWidget)
        mTotalTraceWidget->clearLiveCapture();
}

void MainWindow::FinalizePositionCapture(void)
{
    if (!mPositionCaptureActive)
        return;

    mPendingPositionCaptureEndedUtc = QDateTime::currentDateTimeUtc();
    mPendingPositionCaptureDurationMs =
        mPositionCaptureDurationOverrideMs >= 0
            ? mPositionCaptureDurationOverrideMs
            : (mPositionCaptureElapsed.isValid()
                ? mPositionCaptureElapsed.elapsed()
                : qMax<qint64>(0,
                    mPositionCaptureStartedUtc.msecsTo(
                        mPendingPositionCaptureEndedUtc)));
    mPositionCaptureActive = false;
    mPositionCaptureElapsed.invalidate();

    if (mPositionCaptureSampleCount <= 0)
    {
        // Never replace a previously good test with an empty capture.
        QString discardError;
        if (mPositionCaptureSessionId > 0
            && !mWatchDatabase.discardPositionCapture(
                mPositionCaptureSessionId, &discardError))
        {
            qWarning() << "Unable to discard empty staged capture:" << discardError;
        }

        const QString position = mPositionCapturePosition;
        ResetPositionCaptureState();
        if (!mShuttingDown)
        {
            statusBar()->showMessage(
                QStringLiteral("No valid samples were captured for %1; existing position data was unchanged.")
                    .arg(WatchAnalysis::shortPositionName(
                        position, mPositionNomenclature)),
                5000);
        }
        return;
    }

    // From this point the bounded in-memory batch and all staged rows must be
    // retained until finalization succeeds or the user explicitly discards it.
    mPositionCaptureSavePending = true;
    if (mDialPositionTraceWidget)
        mDialPositionTraceWidget->finishLiveCapture();
    if (mTotalTraceWidget)
        mTotalTraceWidget->finishLiveCapture();
    if (mWatchRecordsWidget)
        mWatchRecordsWidget->setEnabled(false);
    ResolvePendingPositionCapture(!mShuttingDown);
}


void MainWindow::SetPositionSetMode(int positionMode)
{
    if (PositionControlsLocked())
        return;

    // Normalize all callers through the central position-set catalogue.  The
    // combo box stores the numerical mode as item data, so UI order can change
    // without changing the meaning of persisted settings.
    const int normalizedMode =
        WatchAnalysis::normalizePositionMode(positionMode, 6);
    mCurrentPositionMode = normalizedMode;

    if (QComboBox* combo = findChild<QComboBox*>(QStringLiteral("PositionSetComboBox")))
    {
        const int targetIndex = combo->findData(normalizedMode);
        if (targetIndex >= 0 && combo->currentIndex() != targetIndex)
        {
            const QSignalBlocker blocker(combo);
            combo->setCurrentIndex(targetIndex);
        }
    }

    UpdatePositionSetVisibility();
}

void MainWindow::SetPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (PositionControlsLocked())
        return;

    mPositionNomenclature = nomenclature;
    if (QComboBox* combo = findChild<QComboBox*>(
            QStringLiteral("PositionNomenclatureComboBox")))
    {
        const QString key =
            WatchAnalysis::positionNomenclatureDatabaseValue(nomenclature);
        const int targetIndex = combo->findData(key);
        if (targetIndex >= 0 && combo->currentIndex() != targetIndex)
        {
            const QSignalBlocker blocker(combo);
            combo->setCurrentIndex(targetIndex);
        }
    }

    UpdatePositionPresentation();
}

void MainWindow::UpdatePositionPresentation(void)
{
    ConfigureIconOnlyRightRail();

    const struct
    {
        int mode;
        const char* labelObjectName;
    } descriptions[] = {
        {3,  "ThreePositionSetLabel"},
        {5,  "FivePositionSetLabel"},
        {6,  "ReducedPositionSetLabel"},
        {10, "FullPositionSetLabel"}
    };

    for (const auto& entry : descriptions)
    {
        if (QLabel* label = findChild<QLabel*>(
                QString::fromLatin1(entry.labelObjectName)))
        {
            const auto& definition =
                WatchAnalysis::positionSetDefinition(entry.mode);
            label->setText(QStringLiteral("%1: %2")
                .arg(entry.mode)
                .arg(WatchAnalysis::positionListText(
                    definition.positions, mPositionNomenclature)));
        }
    }

    if (mWatchRecordsWidget)
        mWatchRecordsWidget->setPositionNomenclature(mPositionNomenclature);
    if (mRadarDisplayWidget)
        mRadarDisplayWidget->setPositionNomenclature(mPositionNomenclature);
    if (mRegPinsWidget)
        mRegPinsWidget->setPositionNomenclature(mPositionNomenclature);
    if (mDialPositionTraceWidget)
        mDialPositionTraceWidget->setPositionNomenclature(mPositionNomenclature);
    if (mTotalTraceWidget)
        mTotalTraceWidget->setPositionNomenclature(mPositionNomenclature);
    if (mTourbillonPolarWidget)
        mTourbillonPolarWidget->setPositionNomenclature(mPositionNomenclature);
    if (mIsochronismWidget)
        mIsochronismWidget->setPositionNomenclature(mPositionNomenclature);
    if (mPowerReserveWidget)
        mPowerReserveWidget->setPositionNomenclature(mPositionNomenclature);

    RefreshDeviationPositionChoices();
    if (!mUiRunMode
        && ui->GraphicsTabWidget->currentWidget() == ui->DeviationTab)
    {
        RefreshStoredDeviationDisplay();
    }
}

void MainWindow::HandlePositionButtonSelected(QAbstractButton* button)
{
    if (!button)
        return;

    const QString selectedPosition = button->property("watchPosition").toString();
    if (selectedPosition.isEmpty())
        return;

    if (PositionControlsLocked())
    {
        const QSignalBlocker blocker(button);
        button->setChecked(selectedPosition == mCurrentWatchPosition);
        return;
    }

    if (button->isChecked())
    {
        if (mUiRunMode
            && (!mWatchRecordsWidget || !mWatchRecordsWidget->hasActiveWatchRecord()))
        {
            {
                const QSignalBlocker blocker(button);
                button->setChecked(false);
            }

            QMessageBox::critical(
                this,
                QStringLiteral("No Watch Record Selected"),
                QStringLiteral(
                    "A watch position cannot be recorded because no watch database record is active. "
                    "Open or create a watch record first, or leave all watch positions unselected to run without saving database values."));
            return;
        }

        if (mPositionCaptureActive
            && mPositionCapturePosition != selectedPosition)
        {
            FinalizePositionCapture();
            if (mPositionCaptureSavePending)
            {
                const QSignalBlocker blocker(button);
                button->setChecked(false);
                return;
            }
        }

        if (mPositionButtonGroup)
        {
            for (QAbstractButton* other : mPositionButtonGroup->buttons())
            {
                if (other == button)
                    continue;
                const QSignalBlocker blocker(other);
                other->setChecked(false);
            }
        }

        mCurrentWatchPosition = selectedPosition;

        if (mUiRunMode && !BeginPositionCaptureIfNeeded())
        {
            const QSignalBlocker blocker(button);
            button->setChecked(false);
            mCurrentWatchPosition.clear();
            return;
        }
    }
    else if (mCurrentWatchPosition == selectedPosition)
    {
        // Polar always has one explicit cardinal start position.  Treat the
        // right rail as a radio selection while configuring Polar rather than
        // allowing a second click to leave the run with no physical position.
        if (IsTourbillonMovement() && IsTourbillonPolarTabActive())
        {
            const QSignalBlocker blocker(button);
            button->setChecked(true);
            return;
        }

        if (mPositionCaptureActive)
            FinalizePositionCapture();
        mCurrentWatchPosition.clear();
    }

    qDebug() << "Selected watch position:"
             << (mCurrentWatchPosition.isEmpty() ? QStringLiteral("none")
                                                 : mCurrentWatchPosition)
             << "position mode:" << mCurrentPositionMode;

    emit WatchPositionChanged(mCurrentWatchPosition, mCurrentPositionMode);
}

void MainWindow::UpdatePositionSetVisibility(void)
{
    if (QComboBox* combo = findChild<QComboBox*>(QStringLiteral("PositionSetComboBox")))
    {
        bool modeOk = false;
        const int selectedMode = combo->currentData().toInt(&modeOk);
        if (modeOk)
            mCurrentPositionMode =
                WatchAnalysis::normalizePositionMode(selectedMode, mCurrentPositionMode);
    }

    const WatchAnalysis::PositionSetDefinition& positionSet =
        WatchAnalysis::positionSetDefinition(mCurrentPositionMode);

    struct PositionButtonInfo
    {
        const char* objectName;
        const char* positionName;
    };

    const PositionButtonInfo buttons[] =
    {
        { "PositionDUPushButton",  "DU"  },
        { "PositionDDPushButton",  "DD"  },
        { "PositionCLPushButton",  "CL"  },
        { "PositionCDmPushButton", "CD-" },
        { "PositionCDPushButton",  "CD"  },
        { "PositionCDpPushButton", "CD+" },
        { "PositionCRPushButton",  "CR"  },
        { "PositionCUpPushButton", "CU+" },
        { "PositionCUPushButton",  "CU"  },
        { "PositionCUmPushButton", "CU-" }
    };

    bool selectedPositionWasHidden = false;
    for (const PositionButtonInfo& info : buttons)
    {
        QPushButton* button = findChild<QPushButton*>(QString::fromLatin1(info.objectName));
        if (!button)
            continue;

        const bool showButton =
            positionSet.positions.contains(QString::fromLatin1(info.positionName));
        if (!showButton && button->isChecked())
        {
            const QSignalBlocker blocker(button);
            button->setChecked(false);
            selectedPositionWasHidden = true;
        }
        button->setVisible(showButton);
    }

    if (selectedPositionWasHidden)
    {
        if (mPositionCaptureActive)
            FinalizePositionCapture();
        mCurrentWatchPosition.clear();
    }

    /*
     * Keep the position container at its full 10-position size in every mode.
     * Only button visibility changes. This preserves the macOS layout-item
     * geometry fix used by v4.3 and prevents the right rail from jumping when
     * the user changes sets.
     */
    if (QWidget* frame = findChild<QWidget*>(QStringLiteral("PositionButtonsFrame")))
    {
        constexpr int frameWidthPx = 56;
        constexpr int fullFrameHeightPx = 502;
        constexpr int buttonSpacingPx = 2;
        constexpr int bottomSafetyPadPx = 4;

        frame->setGeometry(6, 108, frameWidthPx, fullFrameHeightPx);
        frame->setMinimumSize(QSize(frameWidthPx, fullFrameHeightPx));
        frame->setMaximumSize(QSize(frameWidthPx, fullFrameHeightPx));

        if (QLayout* layout = frame->layout())
        {
            layout->setContentsMargins(0, 0, 0, bottomSafetyPadPx);
            layout->setSpacing(buttonSpacingPx);
            layout->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
            layout->setSizeConstraint(QLayout::SetNoConstraint);
            layout->invalidate();
            layout->activate();
        }

        frame->update();
        QTimer::singleShot(0, frame, [frame]()
        {
            if (QLayout* layout = frame->layout())
            {
                layout->invalidate();
                layout->activate();
            }
            frame->update();
        });
    }

    if (QLabel* status = findChild<QLabel*>(QStringLiteral("PositionSetStatusLabel")))
        status->setText(QString::number(positionSet.mode));

    // Keep the stored-position viewer synchronized with the same active set.
    // RefreshStoredDeviationDisplay() will run when the user opens the tab or
    // immediately below when it is already visible and ChronoPulse is idle.
    RefreshDeviationPositionChoices();
    if (!mUiRunMode
        && ui->GraphicsTabWidget->currentWidget() == ui->DeviationTab)
    {
        RefreshStoredDeviationDisplay();
    }

    emit WatchPositionChanged(mCurrentWatchPosition, mCurrentPositionMode);
}

void MainWindow::InitializeRightRailAndPositionControls(void)
{
    ConfigureIconOnlyRightRail();

    if (QWidget* frame = findChild<QWidget*>(QStringLiteral("PositionButtonsFrame")))
    {
        // Full 10-position mode:
        // 10 x 48 px buttons + 9 x 2 px gaps + 4 px bottom safety pad = 502 px.
        frame->setGeometry(6, 108, 56, 502);

        if (QLayout* layout = frame->layout())
        {
            layout->setContentsMargins(0, 0, 0, 4);
            layout->setSpacing(2);
            layout->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
            layout->setSizeConstraint(QLayout::SetNoConstraint);
        }
    }

    /*
     * The right rail uses StartPushButton as the visible RUN/PAUSE button.
     * StopPushButton is kept hidden in the .ui as a compatibility object for
     * existing code that still calls on_StopPushButton_clicked().
     */
    if (QPushButton* stop = findChild<QPushButton*>(QStringLiteral("StopPushButton")))
        stop->hide();

    if (QPushButton* reset = findChild<QPushButton*>(QStringLiteral("ResetPushButton")))
    {
        connect(reset, &QPushButton::clicked,
                this, &MainWindow::ResetRunningMeasurement);
        UpdateResetButtonEnabled();
    }

    if (QComboBox* combo = findChild<QComboBox*>(
            QStringLiteral("PositionNomenclatureComboBox")))
    {
        // Presentation choice only: canonical database position identifiers
        // and all analytical calculations remain unchanged.
        const QSignalBlocker blocker(combo);
        combo->clear();
        combo->addItem(QStringLiteral("Crown Positions"),
                       QStringLiteral("crown"));
        combo->addItem(QStringLiteral("Dial Positions"),
                       QStringLiteral("dial"));
        combo->setCurrentIndex(combo->findData(
            WatchAnalysis::positionNomenclatureDatabaseValue(
                mPositionNomenclature)));

        connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [this, combo](int)
                {
                    if (PositionControlsLocked())
                    {
                        const QSignalBlocker restoreBlocker(combo);
                        combo->setCurrentIndex(combo->findData(
                            WatchAnalysis::positionNomenclatureDatabaseValue(
                                mPositionNomenclature)));
                        return;
                    }

                    SetPositionNomenclature(
                        WatchAnalysis::positionNomenclatureFromDatabaseValue(
                            combo->currentData().toString(),
                            WatchAnalysis::PositionNomenclature::Crown));
                });
    }

    if (QComboBox* combo = findChild<QComboBox*>(QStringLiteral("PositionSetComboBox")))
    {
        // Rebuild the selector with stable numerical item data.  Persisted
        // values and logic therefore never depend on the visual item order.
        const QSignalBlocker blocker(combo);
        combo->clear();
        for (const int mode : {3, 5, 6, 10})
        {
            const WatchAnalysis::PositionSetDefinition& definition =
                WatchAnalysis::positionSetDefinition(mode);
            combo->addItem(definition.displayName, definition.mode);
        }
        combo->setCurrentIndex(combo->findData(mCurrentPositionMode));

        connect(combo, qOverload<int>(&QComboBox::currentIndexChanged), this,
                [this, combo](int)
                {
                    if (PositionControlsLocked())
                    {
                        const QSignalBlocker restoreBlocker(combo);
                        const int restoreIndex = combo->findData(mCurrentPositionMode);
                        if (restoreIndex >= 0)
                            combo->setCurrentIndex(restoreIndex);
                        return;
                    }

                    bool modeOk = false;
                    const int selectedMode = combo->currentData().toInt(&modeOk);
                    if (!modeOk)
                        return;

                    mCurrentPositionMode =
                        WatchAnalysis::normalizePositionMode(selectedMode, 6);
                    UpdatePositionSetVisibility();
                });
    }

    mPositionButtonGroup = new QButtonGroup(this);
    // Non-exclusive at the Qt level so clicking the selected button can clear it.
    // HandlePositionButtonSelected() still enforces at most one checked position.
    mPositionButtonGroup->setExclusive(false);

    struct PositionButtonInfo
    {
        const char* objectName;
        const char* positionName;
    };

    const PositionButtonInfo positionButtons[] =
    {
        { "PositionDUPushButton",   "DU"     },
        { "PositionDDPushButton",   "DD"     },
        { "PositionCLPushButton",   "CL"     },
        { "PositionCDmPushButton",  "CD-"    },
        { "PositionCDPushButton",   "CD"     },
        { "PositionCDpPushButton",  "CD+"    },
        { "PositionCRPushButton",   "CR"     },
        { "PositionCUpPushButton",  "CU+"    },
        { "PositionCUPushButton",   "CU"     },
        { "PositionCUmPushButton",  "CU-"    }
    };

    int id = 0;
    for (const PositionButtonInfo& info : positionButtons)
    {
        QPushButton* button = findChild<QPushButton*>(QString::fromLatin1(info.objectName));
        if (!button)
            continue;

        button->setCheckable(true);
        button->setChecked(false);
        button->setProperty("watchPosition", QString::fromLatin1(info.positionName));
        button->setToolTip(WatchAnalysis::longPositionName(
            QString::fromLatin1(info.positionName), mPositionNomenclature));
        mPositionButtonGroup->addButton(button, id++);
        connect(button, &QPushButton::clicked, this,
                [this, button]() { HandlePositionButtonSelected(button); });
    }

    // No watch position is selected at startup. A selected position can be
    // cleared by clicking it again.
    mCurrentWatchPosition.clear();
    SetPositionSetMode(mStartupPositionMode);
    UpdatePositionPresentation();
    UpdatePositionControlsEnabled();
}
double MainWindow::Amplitude(double LiftAngle,double T1,double BPH)
{
  double Amplitude;
  //Amplitude=(3600.00*LiftAngle)/(T1*M_PI*BPH);    // Other Equation 1
  //Amplitude=(LiftAngle*(7200.0/BPH))/(2*M_PI*T1); // Other Equation 2
  Amplitude=0.5*LiftAngle/sin((M_PI*T1)/(7200.0/BPH));
  return(Amplitude);
}

void MainWindow::C_Event(double C_EventTime,bool haveValidBPH, double BPH)
{
  mAnalytics.onC(C_EventTime);
  UpdateLiveMeasurementDisplay();
}
void MainWindow::CreateDectectors(void)
{
    DeleteDectectors(); // Delete old ones if present
    // A new detector epoch must not inherit sinusoid estimates from an earlier
    // source, sample rate, playback position, or discontinuous ring segment.
    mElectricalNoiseFilter.reset();
    tg_config_default(&mCfg);
    mCfg.sample_rate     = EffectiveSampleRate();
    const int selectedBph = ui->BPHComboBox->currentData().toInt();
    if (selectedBph <= 0)
        mCfg.bph_mode= TG_BPH_MODE_AUTO;
    else
    {
     mCfg.bph_mode=TG_BPH_MODE_MANUAL;
     mCfg.manual_bph=selectedBph;
    }
    //mCfg.onset_fraction_init=0.2;
    mCfg.suppress_pre_sync_events=true;

    mCfg.hpf_cutoff_hz=ui->HighLineEdit->text().toDouble();

    mCtx.reset(tg_init(&mCfg));
    if (!mCtx)
        throw std::runtime_error("allocation failed-could not initialize detector");

    //qInfo()<<"Rate "<<mCurrentSamplesPerSecond;

    std::unique_ptr<float[]> inputBlock(
        new (std::nothrow) float[DETECTOR_NUMBER_OF_SAMPLES]);
    if (!inputBlock)
    {
        mCtx.reset();
        throw std::runtime_error("allocation failed");
    }
    mInputBlock = std::move(inputBlock);
}
void MainWindow::DeleteDectectors(void)
{
    mInputBlock.reset();
    mCtx.reset();
}



void MainWindow::BeginWorkerSession(WorkerSessionKind kind)
{
    Q_ASSERT(mWorkerSessionState == WorkerSessionState::Idle);
    Q_ASSERT(mWorkerSessionKind == WorkerSessionKind::None);
    Q_ASSERT(mWorkerThread.isNull());
    Q_ASSERT(mAudioWorker.isNull());
    Q_ASSERT(mPlaybackWorker.isNull());
    Q_ASSERT(mSimWorker.isNull());
    Q_ASSERT(!mRawAudio);
    Q_ASSERT(mCtx);
    Q_ASSERT(mInputBlock);

    // Measurement displays, detector state, and analytics are prepared once by
    // PrepareMeasurementRun().  Keeping that work outside worker construction
    // lets a Live stabilization countdown run with no audio device open and
    // avoids resetting the detector a second time when the countdown expires.
    auto rawAudio = std::make_unique<TMasterAudioDataRaw>();
    rawAudio->NumberOfAudioSamples = mCurrentSamplesPerSecond * SECONDS_OF_BUFFER;
    rawAudio->Samples = new float[rawAudio->NumberOfAudioSamples];
    mRawAudio = std::move(rawAudio);

    ++mWorkerSessionGeneration;
    mWorkerSessionKind = kind;
    mWorkerSessionState = WorkerSessionState::Running;
    mAudioInputErrorPending = false;
    mInputDataNotificationCount = 0;
}

bool MainWindow::PrepareMeasurementRun(void)
{
    Q_ASSERT(mWorkerSessionState == WorkerSessionState::Idle);
    Q_ASSERT(mWorkerSessionKind == WorkerSessionKind::None);
    Q_ASSERT(mMeasurementTimingPhase == MeasurementTimingPhase::Idle);

    // Clear all prior readings and plots before either the stabilization
    // countdown or the worker begins. Tourbillon Polar retains completed data
    // after a stop for inspection, so explicitly clear that retained result as
    // well. This applies to every new Normal, Polar, or ISO run.
    if (mTourbillonPolarWidget)
        mTourbillonPolarWidget->clearDisplayData();
    Reset();

    mActiveMeasurementRunType = mRequestedMeasurementRunType;
    SynchronizeDeviationForRunStart();
    mTourbillonPolarCompletedNormally = false;
    mLastTourbillonPolarCompletedBeatIndex = -1;
    mTourbillonRunStartedUtc = QDateTime();
    mTourbillonRunTimebaseContext = WatchTourbillonTimebaseContext{};
    mTourbillonRunPersisted = false;

    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
    {
        const auto context = BuildPositionTestContext();
        const auto timebase = CaptureTourbillonTimebaseContext();
        const QJsonObject metadata{
            {QStringLiteral("format_version"), 1},
            {QStringLiteral("application_version"), QCoreApplication::applicationVersion()},
            {QStringLiteral("input_mode"), QStringLiteral("LIVE")},
            {QStringLiteral("input_device"), context.inputDevice},
            {QStringLiteral("nominal_sample_rate_hz"), mCurrentSamplesPerSecond},
            {QStringLiteral("effective_sample_rate_hz"), EffectiveSampleRate()},
            {QStringLiteral("calibration_id"), timebase.calibrationId},
            {QStringLiteral("clock_correction_applied"), timebase.correctionApplied},
            {QStringLiteral("integration"), context.integrationSetting},
            {QStringLiteral("bph_mode"), context.bphMode},
            {QStringLiteral("configured_bph"), context.resolvedBph},
            {QStringLiteral("lift_angle_degrees"), context.liftAngleDegrees},
            {QStringLiteral("high_pass_hz"), context.highPassCutoffHz},
            {QStringLiteral("electrical_noise_filter"), context.electricalNoiseFilterEnabled},
            {QStringLiteral("confirmation_ms"), static_cast<qint64>(PowerReserve::confirmationMilliseconds)},
            {QStringLiteral("trend_bucket_ms"), static_cast<qint64>(PowerReserve::trendBucketMilliseconds)}
        };
        QString error;
        if (!mPowerReserveWidget || !mPowerReserveWidget->beginRun(mCurrentWatchPosition,
                QString::fromUtf8(QJsonDocument(metadata).toJson(QJsonDocument::Compact)), &error))
        {
            mActiveMeasurementRunType = mRequestedMeasurementRunType = MeasurementRunType::Normal;
            QMessageBox::warning(this, QStringLiteral("Unable to Start Power Reserve"), error);
            return false;
        }
    }

    if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar)
    {
        if (!mTourbillonPolarWidget || !mTourbillonPolarWidget->beginRun())
        {
            qCritical() << "Unable to arm Tourbillon Polar run after validation";
            mActiveMeasurementRunType = MeasurementRunType::Normal;
            mRequestedMeasurementRunType = MeasurementRunType::Normal;
            UpdateTourbillonPolarUiState();
            return false;
        }
        mTourbillonRunStartedUtc = QDateTime::currentDateTimeUtc();
        // Latch the exact nominal/effective timebase and calibration record at
        // P000 run start. Measurement values use this effective rate; cage
        // angle remains derived from mechanical beat index.
        mTourbillonRunTimebaseContext = CaptureTourbillonTimebaseContext();
    }

    // Acquire only after preparation succeeds, but before workers or settling
    // start. Failure is visible throughout the run, even when ordinary status
    // messages change; machines without a sleep service can still measure.
    std::string sleepError;
    const bool sleepProtected = mRunSleepInhibitor.acquire(sleepError);
    mRunSleepStatusLabel->setText(sleepProtected
        ? QStringLiteral("Sleep protection active")
        : QStringLiteral("Warning: system sleep NOT prevented"));
    mRunSleepStatusLabel->setToolTip(sleepProtected
        ? QStringLiteral("Active during settling and measurement. Display sleep and screen lock remain available. Forced sleep may override protection.")
        : QString::fromStdString(sleepError));
    mRunSleepStatusLabel->show();
    if (!sleepProtected)
        qWarning() << "Measurement will run without sleep protection:"
                   << QString::fromStdString(sleepError);

    SetGuiRunMode();
    // Apply the live Deviation source immediately, including during a Live
    // stabilization countdown before any worker starts. This hides stale
    // stored graph presentation and locks the selector for the whole run.
    UpdateDeviationDisplay();
    UpdateTourbillonPolarUiState();
    UpdateIsochronismUiState();
    UpdatePowerReserveUiState();
    return true;
}
bool MainWindow::EnsureMeasurementWorkerRunning(void)
{
    if (mWorkerSessionState == WorkerSessionState::Running)
        return mWorkerSessionKind == mMeasurementTimingKind;

    // Only Live mode is intentionally allowed to reach the timed-measurement
    // transition without an existing worker.  Playback and Simulation start
    // their workers immediately because they do not use stabilization.
    if (mMeasurementTimingKind != WorkerSessionKind::Live
        || mWorkerSessionState != WorkerSessionState::Idle)
    {
        return false;
    }

    // The microphone and audio worker are opened only after the mechanical
    // stabilization countdown has completed.  No audio samples, detector
    // events, graph points, WAV data, or database rows exist before this call.
    // Never silently substitute a newly attached endpoint if the selected
    // microphone disappeared during stabilization.
    if (mLockedInputDeviceMissing) {
        QMessageBox::critical(
            this,
            QStringLiteral("Input Device Disconnected"),
            QStringLiteral(
                "The selected input device was disconnected during "
                "stabilization. Reconnect it or select another device and "
                "start the measurement again."));
        return false;
    }

    // Rebind immediately before opening capture, then reassert the Live policy.
    // Most bindings are read-only for processing state. The macOS CM108 bind
    // may disable its device-side UAC1 AGC immediately; the Live policy below
    // deliberately repeats the Off request as a startup safeguard.
    LogMicrophoneEnhancementsDiagnostics(
        QStringLiteral("post-stabilization rebind"));
    BindSelectedMicrophoneControls();
    EnforceLiveMicrophoneProcessingPolicy();
    StartAudioThread();
    return mWorkerSessionState == WorkerSessionState::Running
        && mWorkerSessionKind == WorkerSessionKind::Live;
}

void MainWindow::StartMeasurementMonitoring(void)
{
    // The no-data watchdog belongs to active signal acquisition, not to the
    // pre-measurement stabilization delay.  Starting it here prevents timeout
    // callbacks from running while no audio worker exists.
    mLastEventMs = mEventClock.elapsed();
    mNoData = false;
    mNoDataReset = false;
    mEverSynced = false;
    mLastEventBph = 0;
    mNoDataTimer.start();
}

void MainWindow::CancelPendingMeasurementStart(void)
{
    Q_ASSERT(mMeasurementTimingPhase == MeasurementTimingPhase::Stabilizing);
    Q_ASSERT(mWorkerSessionState == WorkerSessionState::Idle);

    // A WAV destination may already have been selected before the countdown.
    // Finalize it cleanly on cancellation even though it contains no samples.
    AudioCloseCheck();
    SetGuiStopMode();
    statusBar()->showMessage(QStringLiteral("Stabilization canceled"), 2500);
}

bool MainWindow::IsCurrentWorkerSignal(
    quint64 generation,
    const TMasterAudioDataRaw *buffer) const
{
    return mWorkerSessionState == WorkerSessionState::Running
        && generation == mWorkerSessionGeneration
        && buffer != nullptr
        && mRawAudio.get() == buffer;
}

void MainWindow::ConnectWorkerThreadFinished(QThread *thread, quint64 generation)
{
    QObject::connect(thread, &QThread::finished, this,
                     [this, generation, thread]() {
        FinishWorkerSession(generation, thread);
    });
}

void MainWindow::FinishWorkerSession(quint64 generation, QThread *thread)
{
    // A QThread::finished signal can already be queued when a manual stop joins
    // and finalizes the same session.  Generation and identity make this
    // routine idempotent without dereferencing an obsolete object.
    if (generation != mWorkerSessionGeneration || thread != mWorkerThread.data())
        return;

    Q_ASSERT(thread == nullptr || !thread->isRunning());

    const bool showAudioError = mAudioInputErrorPending;

    if (mPowerReserveWidget && mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        mPowerReserveWidget->controller()->finish(true, QStringLiteral(
            "The audio session ended before a watch stop was confirmed."));

    // The worker thread is fully stopped here.  No worker can read or write the
    // shared buffer after this point, so ownership can now be released safely.
    mAudioWorker = nullptr;
    mPlaybackWorker = nullptr;
    mSimWorker = nullptr;
    mWorkerThread = nullptr;
    mRawAudio.reset();

    mWorkerSessionKind = WorkerSessionKind::None;
    mWorkerSessionState = WorkerSessionState::Idle;
    mAudioInputErrorPending = false;

    if (thread) {
        if (mShuttingDown)
            delete thread;
        else
            thread->deleteLater();
    }


    const bool finishingIsoRun =
        mActiveMeasurementRunType == MeasurementRunType::Isochronism;
    AudioCloseCheck();
    StopMeasurementSequence();
    FinalizePositionCapture();

    if (mShuttingDown)
        return;

    SetGuiStopMode();
    // FinalizePositionCapture provides the useful completed/early-stop ISO
    // result. Do not immediately replace it with the generic Stopped message.
    if (!finishingIsoRun)
        statusBar()->showMessage(QStringLiteral("Stopped"));

    if (showAudioError) {
        QMessageBox msgBox(this);
        msgBox.setWindowTitle(QStringLiteral("Audio Device Error"));
        msgBox.setText(QStringLiteral("Operation Failed Audio\nDevice Unplugged?"));
        msgBox.setStandardButtons(QMessageBox::Ok);
        msgBox.setIcon(QMessageBox::Information);
        msgBox.exec();
    }
}

void MainWindow::AbandonWorkerSession(quint64 generation,
                                      QThread *thread,
                                      bool updateUi)
{
    if (generation != mWorkerSessionGeneration || thread != mWorkerThread.data())
        return;

    // A hung operating-system audio backend must not be allowed to freeze the
    // GUI or application shutdown.  Disconnect every route back into this
    // MainWindow, detach the QThread from MainWindow ownership, and keep the
    // shared audio buffer alive until the thread eventually exits.  This is a
    // fail-closed path: no memory touched by the worker is released early.
    QObject *worker = nullptr;
    switch (mWorkerSessionKind) {
    case WorkerSessionKind::Live:
        worker = mAudioWorker.data();
        break;
    case WorkerSessionKind::Playback:
        worker = mPlaybackWorker.data();
        break;
    case WorkerSessionKind::Simulation:
        worker = mSimWorker.data();
        break;
    case WorkerSessionKind::None:
        break;
    }

    if (worker) {
        QObject::disconnect(worker, nullptr, this, nullptr);
        QObject::disconnect(this, nullptr, worker, nullptr);
    }
    QObject::disconnect(thread, nullptr, this, nullptr);

    TMasterAudioDataRaw * const retainedBuffer = mRawAudio.release();
    thread->setParent(nullptr);

    // Context-free connection: if the quarantined thread later exits, reclaim
    // the shared buffer and schedule deletion of the QThread object.  The
    // atomic guard also covers the narrow race where the thread finishes just
    // before the finished connection is installed.  If the backend never
    // returns, both objects intentionally remain alive until process exit.
    const auto cleanupDone = std::make_shared<std::atomic_bool>(false);
    const auto cleanup = [thread, retainedBuffer, cleanupDone]() {
        if (cleanupDone->exchange(true, std::memory_order_acq_rel))
            return;

        delete retainedBuffer;
        thread->deleteLater();
    };

    QObject::connect(thread, &QThread::finished, cleanup);
    if (thread->isFinished())
        cleanup();


    mAudioWorker = nullptr;
    mPlaybackWorker = nullptr;
    mSimWorker = nullptr;
    mWorkerThread = nullptr;
    mWorkerSessionKind = WorkerSessionKind::None;
    mWorkerSessionState = WorkerSessionState::Idle;
    mAudioInputErrorPending = false;
    mWorkerShutdownFailed = true;

    AudioCloseCheck();
    StopMeasurementSequence();
    FinalizePositionCapture();

    if (!mShuttingDown && updateUi) {
        SetGuiStopMode();
        ui->StartPushButton->setEnabled(false);
        statusBar()->showMessage(
            QStringLiteral("Audio worker did not stop; session isolated. Close ChronoPulse before starting another session."));

        QMessageBox::critical(
            this,
            QStringLiteral("Audio Worker Did Not Stop"),
            QStringLiteral("The operating-system audio backend did not stop within the safety timeout. "
                           "ChronoPulse isolated the session so the application will not freeze or release memory still in use. "
                           "Close ChronoPulse before starting another measurement."));
    }
}

void MainWindow::StopWorkerSession(bool updateUi)
{
    if (mWorkerSessionState == WorkerSessionState::Idle)
        return;

    if (mPowerReserveWidget && mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        mPowerReserveWidget->controller()->finish(mShuttingDown, mShuttingDown
            ? QStringLiteral("Application closed before a watch stop was confirmed.")
            : QStringLiteral("Stopped by user before a watch stop was confirmed."));

    Q_ASSERT(mWorkerSessionState == WorkerSessionState::Running);

    const quint64 generation = mWorkerSessionGeneration;
    QThread *thread = mWorkerThread.data();

    mWorkerSessionState = WorkerSessionState::Stopping;
    if (updateUi)
        SetGuiStoppingMode();

    if (thread && thread->isRunning()) {
        switch (mWorkerSessionKind) {
        case WorkerSessionKind::Live:
            if (mAudioWorker) {
                // QAudioSource belongs to the worker thread.  Queue the normal
                // stop there; never call it directly from the GUI thread.
                QMetaObject::invokeMethod(mAudioWorker.data(),
                                          "StopAudioRecording",
                                          Qt::QueuedConnection);
            } else {
                thread->quit();
            }
            break;

        case WorkerSessionKind::Playback:
        case WorkerSessionKind::Simulation:
            thread->requestInterruption();
            thread->quit();
            break;

        case WorkerSessionKind::None:
            Q_UNREACHABLE();
        }

        bool stopped = thread->wait(WORKER_GRACEFUL_STOP_TIMEOUT_MS);
        if (!stopped) {
            qWarning() << "Worker did not stop within"
                       << WORKER_GRACEFUL_STOP_TIMEOUT_MS
                       << "ms; issuing final cooperative interruption.";

            thread->requestInterruption();
            thread->quit();
            stopped = thread->wait(WORKER_FINAL_STOP_TIMEOUT_MS);
        }

        if (!stopped) {
            qCritical() << "Worker remained blocked after bounded shutdown; "
                           "isolating the session instead of waiting indefinitely.";
            AbandonWorkerSession(generation, thread, updateUi);
            return;
        }
    }

    FinishWorkerSession(generation, thread);
}

void MainWindow::HandleAudioInputDoneInternalError(quint64 generation)
{
    if (generation == mWorkerSessionGeneration
        && mWorkerSessionKind == WorkerSessionKind::Live) {
        mAudioInputErrorPending = true;
        if (mPowerReserveWidget && mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
            mPowerReserveWidget->controller()->interrupt(QStringLiteral(
                "The audio device reported a recording error or was disconnected."));
    }
}

void MainWindow::StartAudioThread(void)
{
    const QAudioDevice inputDevice =
        ui->InputDeviceComboBox->currentData().value<QAudioDevice>();
    bool rateOk = false;
    const int sampleRate = ui->SampleRatesComboBox->currentData().toInt(&rateOk);

    // A device can legitimately support none of ChronoPulse's preferred sample
    // rates. In that case the combo box has no selection; never use its -1 index
    // to access the fixed rate array or start an invalid audio format.
    if (inputDevice.isNull()
        || ui->SampleRatesComboBox->currentIndex() < 0
        || !rateOk
        || sampleRate <= 0)
    {
        qWarning() << "Live start blocked: no valid input device/sample rate";
        QMessageBox::critical(
            this,
            QStringLiteral("No Supported Audio Format"),
            QStringLiteral(
                "The selected input device does not provide a supported sample "
                "rate. Select another input device and try again."));
        return;
    }

    QAudioFormat format;
    format.setSampleRate(sampleRate);
    format.setChannelCount(CHANNELS);
    format.setSampleFormat(SAMPLE_FORMAT);
    if (!inputDevice.isFormatSupported(format))
    {
        qWarning() << "Live start blocked: selected format is no longer supported"
                   << sampleRate << inputDevice.description();
        QMessageBox::critical(
            this,
            QStringLiteral("Unsupported Audio Format"),
            QStringLiteral(
                "The selected device no longer supports %1 Hz mono floating-point "
                "audio. Refresh the audio-device list and choose another rate.")
                .arg(sampleRate));
        return;
    }

    mCurrentSamplesPerSecond = sampleRate;
    const int streamGainRange = ui->StreamGainHorizontalSlider->maximum()
        - ui->StreamGainHorizontalSlider->minimum();
    const float streamGain = streamGainRange > 0
        ? std::clamp(
              static_cast<float>(ui->StreamGainHorizontalSlider->value()
                                 - ui->StreamGainHorizontalSlider->minimum())
                  / static_cast<float>(streamGainRange),
              0.0f,
              1.0f)
        : DEFAULT_STREAM_GAIN;

    BeginWorkerSession(WorkerSessionKind::Live);

    TMasterAudioDataRaw * const buffer = mRawAudio.get();
    const quint64 generation = mWorkerSessionGeneration;
    QThread * const thread = new QThread(this);
    TAudioWorker * const worker = new TAudioWorker(buffer);

    mWorkerThread = thread;
    mAudioWorker = worker;
    worker->moveToThread(thread);

    // Qt's worker-object lifetime pattern: the worker is destroyed in its own
    // thread when that thread finishes.  The QPointer clears automatically.
    QObject::connect(thread, &QThread::finished,
                     worker, &QObject::deleteLater);
    QObject::connect(worker, &TAudioWorker::finished,
                     thread, &QThread::quit, Qt::DirectConnection);

    QObject::connect(worker, &TAudioWorker::AudioDataReady, this,
                     [this, generation, buffer]() {
        if (IsCurrentWorkerSignal(generation, buffer))
            HandleInputData(buffer);
    });
    QObject::connect(worker, &TAudioWorker::AudioInputDoneInternalError, this,
                     [this, generation]() {
        HandleAudioInputDoneInternalError(generation);
    });
    QObject::connect(this, &MainWindow::LocalSetAudioInputGain,
                     worker, &TAudioWorker::SetAudioInputGain);
    QObject::connect(this, &MainWindow::LocalSetAudioOutputMode,
                     worker, &TAudioWorker::SetAudioOutputMode);
    QObject::connect(this, &MainWindow::LocalSetAudioOutputGain,
                     worker, &TAudioWorker::SetAudioOutputGain);
    QObject::connect(this, &MainWindow::LocalSetAudioOutputDevice,
                     worker, &TAudioWorker::SetAudioOutputDevice);
    QObject::connect(this, &MainWindow::LocalScheduleBeatTone,
                     worker, &TAudioWorker::ScheduleBeatTone);
    const QAudioDevice outputDevice =
        ui->OutputDeviceComboBox->currentData().value<QAudioDevice>();
    const int outputGainRange = ui->OutputGainHorizontalSlider->maximum()
        - ui->OutputGainHorizontalSlider->minimum();
    const float outputGain = outputGainRange > 0
        ? static_cast<float>(ui->OutputGainHorizontalSlider->value()
                             - ui->OutputGainHorizontalSlider->minimum())
            / static_cast<float>(outputGainRange)
        : 0.20f;
    const AudioOutputMode outputMode = CurrentAudioOutputMode();
    QObject::connect(thread, &QThread::started, worker,
                     [worker, inputDevice, sampleRate, streamGain, outputDevice, outputGain, outputMode]() {
        worker->SetAudioOutputDevice(outputDevice);
        worker->SetAudioOutputGain(outputGain);
        worker->SetAudioOutputMode(outputMode);
        worker->StartAudioRecording(inputDevice, sampleRate, streamGain);
    });

    ConnectWorkerThreadFinished(thread, generation);
    thread->start(QThread::TimeCriticalPriority);
}

void MainWindow::StartPlaybackThread(const QString &FileName)
{
    BeginWorkerSession(WorkerSessionKind::Playback);

    TMasterAudioDataRaw * const buffer = mRawAudio.get();
    const quint64 generation = mWorkerSessionGeneration;
    QThread * const thread = new QThread(this);
    TPlaybackWorker * const worker =
        new TPlaybackWorker(buffer, mCurrentSamplesPerSecond);

    mWorkerThread = thread;
    mPlaybackWorker = worker;
    worker->moveToThread(thread);

    QObject::connect(thread, &QThread::finished,
                     worker, &QObject::deleteLater);
    QObject::connect(worker, &TPlaybackWorker::finished,
                     thread, &QThread::quit, Qt::DirectConnection);
    QObject::connect(worker, &TPlaybackWorker::PlaybackDataReady, this,
                     [this, generation, buffer]() {
        if (IsCurrentWorkerSignal(generation, buffer))
            HandleInputData(buffer);
    });
    QObject::connect(this, &MainWindow::LocalSetAudioOutputMode,
                     worker, &TPlaybackWorker::SetAudioOutputMode);
    QObject::connect(this, &MainWindow::LocalSetAudioOutputGain,
                     worker, &TPlaybackWorker::SetAudioOutputGain);
    QObject::connect(this, &MainWindow::LocalSetAudioOutputDevice,
                     worker, &TPlaybackWorker::SetAudioOutputDevice);
    QObject::connect(this, &MainWindow::LocalScheduleBeatTone,
                     worker, &TPlaybackWorker::ScheduleBeatTone);
    const QAudioDevice outputDevice =
        ui->OutputDeviceComboBox->currentData().value<QAudioDevice>();
    const int outputGainRange = ui->OutputGainHorizontalSlider->maximum()
        - ui->OutputGainHorizontalSlider->minimum();
    const float outputGain = outputGainRange > 0
        ? static_cast<float>(ui->OutputGainHorizontalSlider->value()
                             - ui->OutputGainHorizontalSlider->minimum())
            / static_cast<float>(outputGainRange)
        : 0.20f;
    const AudioOutputMode outputMode = CurrentAudioOutputMode();
    QObject::connect(thread, &QThread::started, worker,
                     [worker, FileName, outputDevice, outputGain, outputMode]() {
        worker->SetAudioOutputDevice(outputDevice);
        worker->SetAudioOutputGain(outputGain);
        worker->SetAudioOutputMode(outputMode);
        worker->StartPlayback(FileName);
    });

    ConnectWorkerThreadFinished(thread, generation);
    thread->start(QThread::TimeCriticalPriority);
}

void MainWindow::StartSimThread(tgw_synth_config_t cfg)
{
    BeginWorkerSession(WorkerSessionKind::Simulation);

    TMasterAudioDataRaw * const buffer = mRawAudio.get();
    const quint64 generation = mWorkerSessionGeneration;
    QThread * const thread = new QThread(this);
    TSimWorker * const worker = new TSimWorker(buffer, mCurrentSamplesPerSecond);

    mWorkerThread = thread;
    mSimWorker = worker;
    worker->moveToThread(thread);

    QObject::connect(thread, &QThread::finished,
                     worker, &QObject::deleteLater);
    QObject::connect(worker, &TSimWorker::finished,
                     thread, &QThread::quit, Qt::DirectConnection);
    QObject::connect(worker, &TSimWorker::SimDataReady, this,
                     [this, generation, buffer]() {
        if (IsCurrentWorkerSignal(generation, buffer))
            HandleInputData(buffer);
    });
    QObject::connect(this, &MainWindow::LocalSetAudioOutputMode,
                     worker, &TSimWorker::SetAudioOutputMode);
    QObject::connect(this, &MainWindow::LocalSetAudioOutputGain,
                     worker, &TSimWorker::SetAudioOutputGain);
    QObject::connect(this, &MainWindow::LocalSetAudioOutputDevice,
                     worker, &TSimWorker::SetAudioOutputDevice);
    QObject::connect(this, &MainWindow::LocalScheduleBeatTone,
                     worker, &TSimWorker::ScheduleBeatTone);
    const QAudioDevice outputDevice =
        ui->OutputDeviceComboBox->currentData().value<QAudioDevice>();
    const int outputGainRange = ui->OutputGainHorizontalSlider->maximum()
        - ui->OutputGainHorizontalSlider->minimum();
    const float outputGain = outputGainRange > 0
        ? static_cast<float>(ui->OutputGainHorizontalSlider->value()
                             - ui->OutputGainHorizontalSlider->minimum())
            / static_cast<float>(outputGainRange)
        : 0.20f;
    const AudioOutputMode outputMode = CurrentAudioOutputMode();
    QObject::connect(thread, &QThread::started, worker,
                     [worker, cfg, outputDevice, outputGain, outputMode]() {
        worker->SetAudioOutputDevice(outputDevice);
        worker->SetAudioOutputGain(outputGain);
        worker->SetAudioOutputMode(outputMode);
        worker->StartSim(cfg);
    });

    ConnectWorkerThreadFinished(thread, generation);
    thread->start(QThread::TimeCriticalPriority);
}


void MainWindow::AddVerticalMarker(QCustomPlot *Plot, double x, double height,
                                   const QColor outercolor, const QColor innercolor,
                                   const QString& themeRole)
{

 QCPItemLine *outermarker = new QCPItemLine(Plot);
 outermarker->start->setType(QCPItemPosition::ptPlotCoords);
 outermarker->end->setType(QCPItemPosition::ptPlotCoords);
 outermarker->start->setCoords(x, 0.0);
 outermarker->end->setCoords(x, height);
 outermarker->setPen(QPen(outercolor, 3.0, Qt::SolidLine, Qt::RoundCap));
 if (!themeRole.isEmpty())
     outermarker->setProperty("chronopulseEventRole", themeRole + QStringLiteral("Outer"));

 QCPItemLine *innermarker = new QCPItemLine(Plot);
 innermarker->start->setType(QCPItemPosition::ptPlotCoords);
 innermarker->end->setType(QCPItemPosition::ptPlotCoords);
 innermarker->start->setCoords(x, 0.0);
 innermarker->end->setCoords(x, height);
 innermarker->setPen(QPen(innercolor, 1.0, Qt::SolidLine, Qt::RoundCap));
 if (!themeRole.isEmpty())
     innermarker->setProperty("chronopulseEventRole", themeRole + QStringLiteral("Inner"));
}
void MainWindow::AddText(QCustomPlot *Plot, double x, double height, QString text,
                         const QColor color, Qt::Alignment alignment,
                         const QString& themeRole)
{
    QCPItemText *textLabel = new QCPItemText(Plot);
    textLabel->setColor(color);
    const QFont annotationFont(font().family(), 11, QFont::DemiBold);
    textLabel->setFont(annotationFont);
    if (!themeRole.isEmpty())
        textLabel->setProperty("chronopulseEventRole", themeRole);

    textLabel->setPositionAlignment(alignment);
    textLabel->position->setType(QCPItemPosition::ptPlotCoords);
    //QFontMetricsF fm(textLabel->font());
    //QRectF textRect = fm.boundingRect(text);

    textLabel->position->setCoords(x,height);

    textLabel->setText(text);
    textLabel->setFont(annotationFont);
    textLabel->setPen(QPen(color));
}
void MainWindow::AddHorizontalMarkerInward(QCustomPlot *Plot, double xLeft, double xRight,
                                            double Length, double Height, const QColor Color,
                                            const QString& themeRole)
{
    // Make it look like a marker
    QPen pen;
    pen.setColor(Color);
    pen.setWidth(1);
    //pen.setStyle(Qt::DashLine);
    pen.setStyle(Qt::SolidLine);

    // Create the lines
    QCPItemLine *markerLeft = new QCPItemLine(Plot);
    markerLeft->start->setCoords(xLeft-Length,Height); //Plot->yAxis->range().lower);
    markerLeft->end->setCoords(xLeft, Height); //Plot->yAxis->range().upper);
    markerLeft->setHead(QCPLineEnding::esSpikeArrow); // Arrow at start
    markerLeft->setPen(pen);
    if (!themeRole.isEmpty())
        markerLeft->setProperty("chronopulseEventRole", themeRole);

    // Create the lines
    QCPItemLine *markerRight = new QCPItemLine(Plot);
    markerRight->start->setCoords(xRight,Height); //Plot->yAxis->range().lower);
    markerRight->end->setCoords(xRight+Length, Height); //Plot->yAxis->range().upper);
    markerRight->setTail(QCPLineEnding::esSpikeArrow); // Arrow at start
    markerRight->setPen(pen);
    if (!themeRole.isEmpty())
        markerRight->setProperty("chronopulseEventRole", themeRole);

}
void MainWindow::AddHorizontalMarkerOutward(QCustomPlot *Plot, double xLeft, double xRight,
                                             double Height, const QColor Color,
                                             const QString& themeRole)
{
    // Create the line
    QCPItemLine *marker = new QCPItemLine(Plot);
    marker->start->setCoords(xLeft,Height); //Plot->yAxis->range().lower);
    marker->end->setCoords(xRight, Height); //Plot->yAxis->range().upper);

    // Make it look like a marker
    QPen pen;
    pen.setColor(Color);
    pen.setWidth(1);
    //pen.setStyle(Qt::DashLine);
    pen.setStyle(Qt::SolidLine);
    marker->setHead(QCPLineEnding::esSpikeArrow); // Arrow at end
    marker->setTail(QCPLineEnding::esSpikeArrow); // Arrow at start
    marker->setPen(pen);
    if (!themeRole.isEmpty())
        marker->setProperty("chronopulseEventRole", themeRole);
}
void MainWindow::RemoveMarkersAndText(QCustomPlot *Plot,double rangeMin,double rangeMax)
{
 // Iterate backwards to safely remove items while iterating
 for (int i = Plot->itemCount() - 1; i >= 0; --i)
 {
    QCPAbstractItem *baseItem = Plot->item(i);
    QCPItemLine *lineItem = qobject_cast<QCPItemLine*>(baseItem);
    QCPItemText *textLabel= qobject_cast<QCPItemText*>(baseItem);

    if (lineItem) {
        // Get key coordinates for start and end
        double startKey = lineItem->start->coords().x();
        double endKey = lineItem->end->coords().x();

        // logic: Remove if any part of the line is within range
        if ((startKey >= rangeMin && startKey <= rangeMax) ||
            (endKey >= rangeMin && endKey <= rangeMax)) {
            Plot->removeItem(lineItem);
        }
    }
    else if (textLabel)
    {
        // Get key coordinates for start and end
        double Key = textLabel->position->coords().x();

        // logic: Remove if any part of the line is within range
        if (Key >= rangeMin && Key <= rangeMax)
        {
            Plot->removeItem(textLabel);
        }
    }
 }
}

void MainWindow::HandleInputData(TMasterAudioDataRaw *SharedDataPtr)
{
    if ((mInputDataNotificationCount % PROCESS_DATA_RATE) == 0)
    {
        double backgroundFps = 0.0;
        double backgroundSps = 0.0;
        double backgroundSpf = 0.0;
        {
            // The producer publishes the ring position, total count, and
            // diagnostics under the same mutex.  Snapshot them together so
            // the GUI never observes a torn or internally inconsistent set.
            QMutexLocker lock(&SharedDataPtr->Mutex);
            mLocalWriteIndex = SharedDataPtr->WriteIndex;
            mLocalTotalSamplesWritten = SharedDataPtr->TotalSamplesWritten;
            backgroundFps = SharedDataPtr->FPS;
            backgroundSps = SharedDataPtr->SPS;
            backgroundSpf = SharedDataPtr->SPF;
        }

        ProcessSamples(SharedDataPtr);
        if ((mBackgroundLastFPS != backgroundFps) ||
            (mBackgroundLastSPS != backgroundSps) ||
            (mBackgroundLastSPF != backgroundSpf) ||
            (mForegroundLastFPS != mForegroundFPS) ||
            (mForegroundLastSPS != mForegroundSPS) ||
            (mForegroundLastSPF != mForegroundSPF))
        {
            mBackgroundLastFPS = backgroundFps;
            mBackgroundLastSPS = backgroundSps;
            mBackgroundLastSPF = backgroundSpf;
            mForegroundLastFPS=mForegroundFPS;
            mForegroundLastSPS=mForegroundSPS;
            mForegroundLastSPF=mForegroundSPF;

            statusBar()->showMessage(
                QString("Sample Rate %1, Backgroud Audio Thread Average - FPS:%2, SPS:%3, SPF: %4 Foregroud Audio Handler Average - FPS:%5, SPS:%6, SPF: %7")
                    .arg(mCurrentSamplesPerSecond)
                    .arg(mBackgroundLastFPS, 0, 'f', 0)
                    .arg(mBackgroundLastSPS, 0, 'f', 0)
                    .arg(mBackgroundLastSPF, 0, 'f', 0)
                    .arg(mForegroundLastFPS, 0, 'f', 0)
                    .arg(mForegroundLastSPS, 0, 'f', 0)
                    .arg(mForegroundLastSPF, 0, 'f', 0));
        }

       // qDebug() << "Main thread: handleResults slot is running in thread" << QThread::currentThreadId()<<" "<<mInputDataNotificationCount;
    }
    ++mInputDataNotificationCount;
}

void MainWindow::BeatScopeConsumeResults(BeatScopeTimegrapherAdapter& adapter,
                                 BeatScopeDisplayData& display,
                                 BeatScopeQImageWidget* widget,
                                 const tg_result_t& result) {
    QString error;

    if (!adapter.appendResult(result, &error)) {
        qInfo() << "BeatScope adapter input error:" << error;
        return;
    }

    /*
        Optional UI/log hooks. These flags describe the most recent result.
    */
    if (adapter.syncGainedSinceLastResult()) {
        qInfo() << "BeatScope sync gained. BPH:" << adapter.currentDetectedBph();
    }
    if (adapter.bphChangedSinceLastResult()) {
        qInfo() << "BeatScope BPH changed. BPH:" << adapter.currentDetectedBph();
    }
    if (adapter.syncLostSinceLastResult()) {
        qInfo() << "BeatScope sync lost. Last synced BPH:" << adapter.lastSyncedBph();
    }

    if (!adapter.shouldBuildDisplay()) {
        return;
    }

    if (!adapter.buildDisplay(&display, &error)) {
        // Usually means not enough complete A/C pairs yet.
        // qInfo() << "BeatScope build pending:" << error;
        return;
    }

    if (widget) {
        widget->setDisplayData(display);
    }

    adapter.markDisplayBuilt();
}
void MainWindow::ConfigureSoundScope(void)
{
    SoundScopeRenderer::Config SoundScopeCfg;
    SoundScopeCfg.bph = 0.0; // unknown at initialization
    SoundScopeCfg.sample_rate_hz = EffectiveSampleRate();
    //SoundScopeCfg.sound_color = qRgba(255, 0, 0, 255);         // red intensity for sound
    //SoundScopeCfg.background_color = qRgba(255, 255, 255, 255); // white background
    const QColor soundBackground = ChronoPulseTheme::plotBackground();
    const QColor soundTrace = ChronoPulseTheme::accentCyan();
    SoundScopeCfg.background_color = soundBackground.rgba();
    SoundScopeCfg.sound_color = soundTrace.rgba();

    //SoundScopeCfg.vertical_time_direction = SoundScopeRenderer::TimeStartsAtBottomMovesUp;
    SoundScopeCfg.vertical_time_direction = SoundScopeRenderer::TimeStartsAtTopMovesDown;

    SoundScopeCfg.warmup_columns = 2;
    SoundScopeCfg.anchor_columns = 12;
    SoundScopeCfg.gamma = 0.5f;//1.0f;
    SoundScopeCfg.live_preview_current_column = true;

    if (!mSoundScopeRenderer.initialize(ui->SoundScope->GetImage(), SoundScopeCfg)) {
        qCritical() << "Failed to initialize SoundScopeRenderer.";
        throw std::runtime_error("Failed to initialize SoundScopeRenderer.");
    }
    mSoundScopeRenderer.reset();
}

/*
    UpdateSoundScopeSynchronization()
    ---------------------------------
    The Sound Scope folds PCM using the detected beat period.  That period must
    never survive detector sync loss or a change to a watch with a different BPH.

    Sync lost:
        - invalidate the old BPH
        - clear the stale image
        - keep counting absolute input samples without rendering

    Sync gained / BPH changed:
        - set the newly detected BPH
        - start a clean render epoch at the next input sample

    SoundScopeRenderer preserves its absolute sample counter in both transitions,
    so A/C markers remain aligned with the PCM stream after reacquisition.
*/
void MainWindow::UpdateSoundScopeSynchronization(bool haveSync, int detectedBph)
{
    if (!haveSync || detectedBph <= 0)
    {
        if (mSoundScopeRenderer.bphValid())
        {
            qInfo() << "Sound Scope BPH invalidated after sync loss. Previous BPH:"
                    << mSoundScopeRenderer.currentBph();
            mSoundScopeRenderer.invalidateBph();
        }
        return;
    }

    const int currentBph = qRound(mSoundScopeRenderer.currentBph());
    if (!mSoundScopeRenderer.bphValid() || currentBph != detectedBph)
    {
        if (mSoundScopeRenderer.bphValid())
        {
            //qInfo() << "Sound Scope BPH changed from" << currentBph
            //        << "to" << detectedBph << "; clearing and restarting.";
        }
        else
        {
            //qInfo() << "Sound Scope BPH acquired:" << detectedBph;
        }

        mSoundScopeRenderer.setBph(static_cast<double>(detectedBph));
    }
}

void MainWindow::ConfigureSignalScopes(void)
{
    static bool configured = false;
    if (configured) {
        return;
    }
    configured = true;
    /*
        SignalScopes is the QWidget you promoted in Qt Designer.

        Object name:
            SignalScopes

        Promoted class:
            SignalScopeFourDisplayWidget

        Header:
            SignalScopeFourDisplayWidget.h
    */
    ui->SignalScopes->attachTo(mSignalScopeAdapter.innerAdapter());

    /*
        Keep the TimeGrapher packet assembly synchronized with the bottom
        time-range and zoom controls.
    */
    ui->SignalScopes->setVisibleTimeChangedCallback([this](double visibleMs) {
        mSignalScopeAdapter.setFixedVisibleTimeMs(visibleMs);
    });
    ui->SignalScopes->setExportImageCallback([this]() {
        ExportSignalScopeImage();
    });

    signalscope::SignalScopeTimegrapherFourQImageAdapter::Options opt =
        mSignalScopeAdapter.options();

    /*
        One unified theme controls all graph colors.
    */
    opt.colorTheme = ChronoPulseTheme::isLight()
        ? signalscope::SignalScopeColorTheme::chronoPulseLight()
        : signalscope::SignalScopeColorTheme::chronoPulseDark();
    ui->SignalScopes->setLightTheme(ChronoPulseTheme::isLight());

    mSignalScopeAdapter.setOptions(opt);

    signalscope::SignalScopeTimegrapherFourQImageAdapter::PacketAssemblyOptions packetOpt;
    packetOpt.enabled = true;
    packetOpt.fixedVisibleTimeWindowEnabled = true;
    packetOpt.fixedVisibleTimeMs = 400.0;

    mSignalScopeAdapter.setPacketAssemblyOptions(packetOpt);

    QString error;
    if (!mSignalScopeAdapter.setSampleRateHz(EffectiveSampleRate(), &error)) {
        qWarning() << "Signal Scope sample-rate setup failed:" << error;
    }

    ui->SignalScopes->setReady(mSignalScopeAdapter.isReady());
    mSignalScopeAdapter.resetDisplays();
}

void MainWindow::ConfigureBeatScope(void)
{
    BeatScopeTimegrapherAdapter::Options opt;
    opt.maxHistorySeconds = 8.0;
    opt.minEventPairsForBuild = 8;
    opt.buildEveryNewPairs = 2;
    // Match the user-facing C Event option used by the other event displays:
    // unchecked = C peak, checked = C onset when the detector marked it valid
    //            with automatic fallback to C peak.
    opt.useCOnsetWhenValid =
        (ui && ui->UseConsetCheckBox && ui->UseConsetCheckBox->isChecked());

    /*
        The adapter now reads result.sync_status and result.detected_bph from
        every tg_process() result.

        When result.sync_status == TG_SYNC_SYNCED and result.detected_bph > 0,
        BeatScope uses result.detected_bph as its BPH override.

        When sync is lost, the detector-owned BPH override is cleared by default
        and BeatScope falls back to A-spacing inference until sync returns.
    */
    opt.useDetectedBphWhenSynced = true;
    opt.clearDetectorBphOverrideOnSyncLost = true;
    opt.buildConfig.sampleRateHz = EffectiveSampleRate();
    opt.buildConfig.liftAngleDegrees = mLiftAngle;
    opt.buildConfig.bphOverride = 0.0; // 0 = use detected BPH when synced, otherwise infer from A spacing.
    opt.buildConfig.alignmentMode = BeatScopeAlignmentMode::AlignAtC;
    opt.buildConfig.drawDegreeScale = true;
    mBeatScopeAdapter.setOptions(opt);

    BeatScopeRenderOptions opt2 =
        ChronoPulseBeatScopeTheme::makeRenderOptions(ChronoPulseTheme::isLight());
    opt2.waveformColor = ChronoPulseTheme::isLight()
        ? QColor(154, 101, 0)
        : QColor(255, 219, 77);
    ui->BeatScope->setRenderOptions(opt2);
}
void MainWindow::ConfigureAdvancedEventScopeTheme(void)
{
    using namespace AdvancedEventScope;

    RenderConfig cfg;

    // QImage-drawn colors must be updated explicitly because QSS does not
    // reach pixels painted by AdvancedEventScopeRenderer.
    if (ChronoPulseTheme::isLight())
    {
        cfg.outerBackgroundColor = QColor(242, 246, 250);
        cfg.panelBackgroundColor = QColor(255, 255, 255);
        cfg.plotBackgroundColor = QColor(255, 255, 255);
        cfg.footerFillTop = QColor(247, 250, 252);
        cfg.footerFillBottom = QColor(235, 242, 247);
        cfg.borderColor = QColor(119, 149, 170);
        cfg.textColor = QColor(23, 40, 56);
        cfg.secondaryTextColor = QColor(64, 90, 110);
        cfg.disabledTextColor = QColor(96, 120, 138);
        cfg.gridMinorColor = QColor(157, 178, 194, 80);
        cfg.gridMajorColor = QColor(95, 127, 150, 135);
        cfg.axisLineColor = QColor(95, 127, 150, 185);
        cfg.waveformFillColor = QColor(154, 101, 0, 80);
        cfg.waveformLineColor = QColor(154, 101, 0);
        cfg.aMarkerColor = QColor(0, 127, 168);
        cfg.cMarkerColor = QColor(181, 29, 115);
        cfg.markerLabelTextColor = QColor(255, 255, 255);
        cfg.acBracketColor = QColor(154, 101, 0);
        cfg.cursorLineColor = QColor(0, 127, 168, 160);
        cfg.amplitudeBoxFill = QColor(255, 255, 255);
        cfg.amplitudeBoxBorder = QColor(0, 127, 168);
        cfg.amplitudeBoxText = QColor(0, 99, 133);
        cfg.readyIndicatorColor = QColor(0, 127, 168);
        cfg.controlFillTop = QColor(255, 255, 255);
        cfg.controlFillBottom = QColor(235, 242, 247);
        cfg.controlSelectedTop = QColor(213, 234, 242);
        cfg.controlSelectedBottom = QColor(196, 224, 235);
        cfg.controlBorder = QColor(0, 127, 168);
        cfg.controlSelectedBorder = QColor(181, 29, 115);
        cfg.controlTextColor = QColor(0, 99, 133);
        cfg.controlSelectedTextColor = QColor(23, 40, 56);
        cfg.controlGlyphColor = QColor(0, 99, 133);
        cfg.tooltipFillColor = QColor(255, 255, 255);
        cfg.tooltipBorderColor = QColor(0, 127, 168);
        cfg.tooltipTextColor = QColor(23, 40, 56);
        cfg.stripBackgroundColor = QColor(247, 250, 252);
        cfg.stripBorderColor = QColor(119, 149, 170);
        cfg.stripTextColor = QColor(23, 40, 56);
        cfg.stripSelectedBorderColor = QColor(181, 29, 115);
        cfg.stripSelectedTextColor = QColor(145, 20, 88);
        cfg.stripHoverBorderColor = QColor(0, 127, 168);
    }
    else
    {
        cfg.waveformFillColor = QColor(238, 193, 36, 118);
        cfg.waveformLineColor = QColor(255, 219, 77);
        cfg.aMarkerColor = QColor(46, 208, 255);
        cfg.cMarkerColor = QColor(255, 92, 186);
        cfg.acBracketColor = QColor(255, 181, 71);
        cfg.stripSelectedBorderColor = QColor(255, 92, 186);
    }

    if (ui && ui->AdvancedEventScope1) {
        ui->AdvancedEventScope1->setRenderConfig(cfg);
    }

    if (ui && ui->AdvancedEventScope2) {
        ui->AdvancedEventScope2->setRenderConfig(cfg);
    }
}

void MainWindow::ConfigureAdvancedEventScope(void)
{
    using namespace AdvancedEventScope;

    TimegrapherAdapter::Options opt;
    opt.maxHistorySeconds = 8.0;
    opt.minEventPairsForBuild = 1;
    opt.buildEveryNewPairs = 1;
    // Match the user-facing C Event option used by the old Event Scope and
    // Sound Scope markers: unchecked = C peak, checked = C onset when valid
    // with automatic fallback to C peak.
    opt.useCOnsetWhenValid =
        (ui && ui->UseConsetCheckBox && ui->UseConsetCheckBox->isChecked());
    opt.useDetectedBphWhenSynced = true;
    opt.clearDetectorBphOverrideOnSyncLost = true;
    opt.firstPacketIsTic = true;

    // Sample rate and lift angle are intentionally set through adapter setters so
    // runtime UI/device changes do not require rebuilding the whole Options structure.
    opt.buildConfig.bph = 0.0;               // 0 = wait for synced detected BPH before amplitude is valid.
    opt.buildConfig.scope1TimeRange = TimeRange::Ms20;
    opt.buildConfig.scope2AveragingEnabled = true;
    // Scope 2 selectable histories are fixed at Raw, 5, 10, 15, 25 and 30.
    // This compatibility field is the largest retained packet count.
    opt.buildConfig.scope2AverageTargetCount = 30;
    opt.buildConfig.packetPreAMs = 20.0;
    opt.buildConfig.packetWindowMs = 400.0;

    mAdvancedEventScopeAdapter.setOptions(opt);
    mAdvancedEventScopeAdapter.setSampleRateHz(EffectiveSampleRate());
    mAdvancedEventScopeAdapter.setLiftAngleDegrees(mLiftAngle);
}

void MainWindow::ResetAdvancedEventScope(void)
{
    using namespace AdvancedEventScope;

    mAdvancedEventScopeAdapter.reset(EffectiveSampleRate());
    ConfigureAdvancedEventScope();
    ConfigureAdvancedEventScopeTheme();
    mAdvancedEventScopeDisplay = DisplayData{};

    if (ui && ui->AdvancedEventScope1) {
        ui->AdvancedEventScope1->reset();
        ui->AdvancedEventScope1->setTimeRange(TimeRange::Ms20);
        ui->AdvancedEventScope1->setVerticalZoom(1.0);
    }

    if (ui && ui->AdvancedEventScope2) {
        ui->AdvancedEventScope2->reset();
        ui->AdvancedEventScope2->setAveragingEnabled(true);
        ui->AdvancedEventScope2->setVerticalZoom(1.0);
    }
}
void MainWindow::AdvancedEventScopeConsumeResults(
    AdvancedEventScope::TimegrapherAdapter& adapter,
    AdvancedEventScope::DisplayData& display,
    AdvancedEventScope::Scope1QImageWidget* scope1Widget,
    AdvancedEventScope::Scope2QImageWidget* scope2Widget,
    const tg_result_t& result)
{
    QString error;

    if (!adapter.appendResult(result, &error)) {
        qInfo() << "Advanced Event Scope adapter input error:" << error;
        return;
    }

    if (!adapter.shouldBuildDisplay()) {
        return;
    }

    if (!adapter.buildDisplay(&display, &error)) {
        return;
    }
#if 0
    if (scope1Widget) {
        AdvancedEventScope::DisplayData scope1Display = display;
        scope1Display.mode = AdvancedEventScope::Mode::Scope1;
        scope1Widget->setDisplayData(scope1Display);
    }

    if (scope2Widget) {
        AdvancedEventScope::DisplayData scope2Display = display;
        scope2Display.mode = AdvancedEventScope::Mode::Scope2;
        scope2Widget->setDisplayData(scope2Display);
    }
#else
    if (scope1Widget && scope1Widget->isVisible()) {
            AdvancedEventScope::DisplayData scope1Display = display;
            scope1Display.mode = AdvancedEventScope::Mode::Scope1;
            scope1Widget->setDisplayData(scope1Display);
        }

        if (scope2Widget && scope2Widget->isVisible()) {
            AdvancedEventScope::DisplayData scope2Display = display;
            scope2Display.mode = AdvancedEventScope::Mode::Scope2;
            scope2Widget->setDisplayData(scope2Display);
        }
#endif

    adapter.markDisplayBuilt();
}

bool MainWindow::ResetAfterAudioDiscontinuity(quint64 droppedSamples)
{
    // A queued data-ready notification can arrive after the measurement gate
    // has closed but before worker shutdown completes. Preserve the frozen
    // Deviation epoch and let normal shutdown consume that notification.
    if (mMeasurementTimingPhase != MeasurementTimingPhase::Measuring)
        return false;

    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve && mPowerReserveWidget)
    {
        // A nominal BPH change is recoverable; a discontinuous audio sample
        // timeline is not. Retain its exact cause in the saved observation.
        const QString reason = droppedSamples > 0
            ? QStringLiteral("Audio ring buffer overrun: %1 samples were dropped. "
                             "Power Reserve stopping time was not confirmed.").arg(droppedSamples)
            : QStringLiteral("Audio producer sample counter moved backwards or reset. "
                             "Power Reserve stopping time was not confirmed.");
        qWarning() << reason;
        mPowerReserveWidget->controller()->interrupt(reason);
        return false;
    }

    if (droppedSamples > 0)
    {
        qWarning() << "Audio ring buffer overrun; dropped samples:" << droppedSamples;
        statusBar()->showMessage(
            QStringLiteral("Audio input overrun: %1 samples were dropped; measurement state was reset.")
                .arg(droppedSamples),
            6000);
    }
    else
    {
        qWarning() << "Audio producer counter reset; measurement state resynchronized.";
        statusBar()->showMessage(
            QStringLiteral("Audio stream restarted; measurement state was reset."),
            5000);
    }

    // A discontinuity invalidates detector phase, beat indexing, and every
    // result derived from their absolute order. Restart all layers of the
    // measurement epoch together; retained post-gap ring samples can then seed
    // the replacement epoch without mixing with pre-gap database rows.
    QString resetError;
    if (!RestartMeasurementEpoch(
            MeasurementEpochResetReason::AudioDiscontinuity,
            false,
            &resetError))
    {
        StopAfterMeasurementEpochRestartFailure(
            MeasurementEpochResetReason::AudioDiscontinuity,
            resetError);
        return false;
    }

    if (ui && ui->SignalScopes)
        ui->SignalScopes->setReady(false);

    mProcessSamplesPrevSync = false;
    return true;
}
///////////////////////////
#define USE_NON_OPTIMIZED 0
///////////////////////////
void MainWindow::ProcessSamples(TMasterAudioDataRaw *SharedDataPtr)
{
    if (!SharedDataPtr || !SharedDataPtr->Samples
        || SharedDataPtr->NumberOfAudioSamples <= 0)
    {
        return;
    }

    UpdatePowerReserveTiming();
    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve && !MeasurementDataCollectionActive())
        return;

    quint64 targetProduced = mLocalTotalSamplesWritten;
    const quint64 capacity =
        static_cast<quint64>(SharedDataPtr->NumberOfAudioSamples);

    quint64 consumed = 0;
    unsigned int readIndex = 0;
    {
        QMutexLocker lock(&SharedDataPtr->Mutex);
        consumed = SharedDataPtr->MainThrd_LastTotalSamplesWritten;
        readIndex = SharedDataPtr->MainThrd_LastWriteIndex;
    }

    quint64 samplesToAdd = 0;
    quint64 droppedSamples = 0;
    bool discontinuity = false;

    if (targetProduced < consumed)
    {
        // The producer was restarted and its monotonic counter began again.
        // Retain only samples that exist in the new counter epoch.
        const quint64 retained = std::min(targetProduced, capacity);
        droppedSamples = targetProduced - retained;
        const quint64 retainedModulo = retained % capacity;
        readIndex = static_cast<unsigned int>(
            (static_cast<quint64>(mLocalWriteIndex) + capacity - retainedModulo)
            % capacity);
        consumed = targetProduced - retained;
        samplesToAdd = retained;
        discontinuity = true;
    }
    else
    {
        samplesToAdd = targetProduced - consumed;
        if (samplesToAdd > capacity)
        {
            // The producer lapped the consumer.  The current write index is
            // the oldest retained sample when a complete ring is available.
            droppedSamples = samplesToAdd - capacity;
            samplesToAdd = capacity;
            consumed = targetProduced - capacity;
            readIndex = mLocalWriteIndex;
            discontinuity = true;
        }
    }

    if (discontinuity)
    {
        {
            QMutexLocker lock(&SharedDataPtr->Mutex);
            SharedDataPtr->MainThrd_LastTotalSamplesWritten = consumed;
            SharedDataPtr->MainThrd_LastWriteIndex = readIndex;
        }
        if (!ResetAfterAudioDiscontinuity(droppedSamples))
            return;
    }

    double ScaleSpan;
    bool HaveSync;
    int slice;

    if (!mEventScopeRateSet)
     {
      QString signalScopeError;
      mEventScopeTicker->SetSampleRate(EffectiveSampleRate());
      mEventScopeRateSet=true;
      mBeatScopeAdapter.reset(EffectiveSampleRate());
      mAdvancedEventScopeAdapter.setSampleRateHz(EffectiveSampleRate());
      ui->BeatScope->reset();

      if (!mSignalScopeAdapter.setSampleRateHz(EffectiveSampleRate(),&signalScopeError))
        {
          qInfo() << "Signal Scope sample-rate setup failed:" << signalScopeError;
        }
     }
    if (!mForegroundTimerStarted)
    {
        mForegroundTimer.restart();
        mForegroundTimerStarted=true;
        mForegroundLastTime=0.0;
        mForegroundFrameCount=0;
        mForegroundSampleCount=0;
    }
    if (samplesToAdd > 0)
    {
        while (samplesToAdd > 0)
        {
         // Processing a large backlog can take long enough for the producer to
         // lap the consumer again.  Recheck the live producer clock before
         // every slice and resynchronize immediately if that happens.
         quint64 currentProduced = 0;
         unsigned int currentWriteIndex = 0;
         {
             QMutexLocker lock(&SharedDataPtr->Mutex);
             currentProduced = SharedDataPtr->TotalSamplesWritten;
             currentWriteIndex = SharedDataPtr->WriteIndex;
         }

         if (currentProduced < consumed
             || currentProduced - consumed > capacity)
         {
             quint64 retained = 0;
             quint64 newlyDropped = 0;
             if (currentProduced < consumed)
             {
                 retained = std::min(currentProduced, capacity);
                 newlyDropped = currentProduced - retained;
                 const quint64 retainedModulo = retained % capacity;
                 readIndex = static_cast<unsigned int>(
                     (static_cast<quint64>(currentWriteIndex) + capacity
                      - retainedModulo) % capacity);
                 consumed = currentProduced - retained;
             }
             else
             {
                 retained = capacity;
                 newlyDropped = currentProduced - consumed - capacity;
                 consumed = currentProduced - capacity;
                 readIndex = currentWriteIndex;
             }

             targetProduced = currentProduced;
             samplesToAdd = retained;
             {
                 QMutexLocker lock(&SharedDataPtr->Mutex);
                 SharedDataPtr->MainThrd_LastTotalSamplesWritten = consumed;
                 SharedDataPtr->MainThrd_LastWriteIndex = readIndex;
             }
             if (!ResetAfterAudioDiscontinuity(newlyDropped))
                 return;
             if (samplesToAdd == 0)
                 break;
         }

         if (samplesToAdd > DETECTOR_NUMBER_OF_SAMPLES)
             slice = static_cast<int>(DETECTOR_NUMBER_OF_SAMPLES);
         else
             slice = static_cast<int>(samplesToAdd);

         // The workers publish and write the ring under this mutex.  Copy the
         // current detector slice while holding the same mutex so the producer
         // cannot overwrite a sample while the GUI is reading it.
         {
             QMutexLocker lock(&SharedDataPtr->Mutex);
             for (int i = 0; i < slice; ++i)
             {
                 mInputBlock[i] = SharedDataPtr->Samples[readIndex];
                 readIndex = (readIndex + 1u)
                     % static_cast<unsigned int>(SharedDataPtr->NumberOfAudioSamples);
             }
             SharedDataPtr->MainThrd_LastWriteIndex = readIndex;
         }

         if (mWavWriter
             && MeasurementDataCollectionActive()
             && !mWavWriter->write(mInputBlock.get(), slice))
         {
             HandleWavWriteFailure();
         }

          // Preserve raw WAV recordings and monitor audio.  Only the analysis
          // copy is cleaned, keeping the original signal available for later
          // review while every scope and detector below sees the same samples.
          mElectricalNoiseFilter.processInPlace(
              mInputBlock.get(), static_cast<std::size_t>(slice),
              EffectiveSampleRate());

          mSoundScopeRenderer.processSamples(mInputBlock.get(),slice);


          tg_result_t r;
          if (tg_process(mCtx.get(), mInputBlock.get(), slice, &r) != 0)
          {
              // The slice was removed from the ring even though detector
              // processing failed.  Advance the consumer clock with its read
              // index so a later callback cannot replay mismatched samples.
              consumed += static_cast<quint64>(slice);
              {
                  QMutexLocker lock(&SharedDataPtr->Mutex);
                  SharedDataPtr->MainThrd_LastTotalSamplesWritten = consumed;
                  SharedDataPtr->MainThrd_LastWriteIndex = readIndex;
              }
              qWarning() << "tg_process failed";
              if (mPowerReserveWidget && mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
                  mPowerReserveWidget->controller()->interrupt(QStringLiteral("Audio detector processing failed."));
              return;
          }

          if (r.sync_status==TG_SYNC_SYNCED) HaveSync=true;
          else
          {
              HaveSync=false;
              mEventScopeHaveSyncData=false;
          }
          if (mProcessSamplesPrevSync != HaveSync)
          {
              SuspendContinuousIntegrationForSignalLoss();
              mProcessSamplesPrevSync = HaveSync;
          }
          // BPH/sync is engine state now (set on change, not per event).
          // Power Reserve keeps observing through a new nominal BPH estimate;
          // only its fit and beat qualification restart. Other modes retain
          // the existing epoch-reset preflight before setBph() clears history.
          const int analyticsBph = HaveSync ? (int)r.detected_bph : 0;
          if (mAnalytics.requiresResetForBph(analyticsBph)
              && MeasurementDataCollectionActive()
              && !ContinuePowerReserveAfterBphChange(analyticsBph))
          {
              QString resetError;
              if (!RestartMeasurementEpoch(
                      MeasurementEpochResetReason::MaterialBphChange,
                      true,
                      &resetError))
              {
                  StopAfterMeasurementEpochRestartFailure(
                      MeasurementEpochResetReason::MaterialBphChange,
                      resetError);
              }
              else
              {
                  statusBar()->showMessage(
                      QStringLiteral(
                          "Material BPH change: the measurement restarted from zero."),
                      5000);
              }

              // RestartMeasurementEpoch() recreated the detector and moved the
              // ring consumer to the current producer position. Do not process
              // this result from the discarded detector epoch.
              return;
          }
          // bph<=0 tells the engine sync is lost. Once the collection deadline
          // has closed, do not allow a late material change to clear the graph
          // that Stop is about to freeze.
          if (!mAnalytics.requiresResetForBph(analyticsBph))
              mAnalytics.setBph(analyticsBph);
          if (HaveSync && r.measured_period_s > 0.0)
              mAnalytics.setTrackedPeriod(r.measured_period_s);
#if USE_NON_OPTIMIZED
          double threshhold=r.onset_threshold;
          for (int i=0;i<r.processed_pcm_len;i++)
           {
            ui->EventScopePlot->graph(0)->addData(mLocalGraphTicks, r.processed_pcm[i]);
            ui->EventScopePlot->graph(1)->addData(mLocalGraphTicks, threshhold);
            mLocalGraphTicks++;
           }
#else
          double threshhold = r.onset_threshold;

          QVector<double> keys, pcmVals, thrVals;
          keys.reserve(r.processed_pcm_len);
          pcmVals.reserve(r.processed_pcm_len);
          thrVals.reserve(r.processed_pcm_len);

          for (int i = 0; i < r.processed_pcm_len; i++)
          {
              keys.append(mLocalGraphTicks);
              pcmVals.append(r.processed_pcm[i]);
              thrVals.append(threshhold);
              mLocalGraphTicks++;
          }

          // alreadySorted = true: keys are monotonic, so no per-point sort check.
          ui->EventScopePlot->graph(0)->addData(keys, pcmVals, true);
          ui->EventScopePlot->graph(1)->addData(keys, thrVals,  true);
#endif
          if (ui->BeatScopeTab->isVisible())
           {
            BeatScopeConsumeResults(mBeatScopeAdapter,
                                      mBeatScopeDisplay,
                                      ui->BeatScope, r);
           }
          else if (ui->AdvEventScope1Tab->isVisible() || ui->AdvEventScope2Tab->isVisible())
           {
              AdvancedEventScopeConsumeResults(
                  mAdvancedEventScopeAdapter,
                  mAdvancedEventScopeDisplay,
                  ui->AdvancedEventScope1,
                  ui->AdvancedEventScope2,r);
           }
           else if (ui->SignalScopes->isVisible())
           {
               QString error;

               if (!mSignalScopeAdapter.appendResult(r, &error))
               {
                   qWarning() << "Signal Scope update failed:" << error;
               }

               ui->SignalScopes->setReady(mSignalScopeAdapter.isReady());
           }
          // Keep the Sound Scope folding period synchronized with the detector.
          // This clears stale output on sync loss and also handles changing to a
          // watch with a different BPH without requiring a full application reset.
          UpdateSoundScopeSynchronization(HaveSync, r.detected_bph);

          for (int i=0;i<r.num_events;i++)
             {
               double val;
               if (r.events[i].type==TG_EVENT_A)
               {
                    mLocal_A_Event_Count++;
                   if((mLocal_A_Event_Count%ui->ScopeScaleSpinBox->value())==0) //(r.detected_bph/3600/ui->ScopeScaleSpinBox->value()))==0)
                     {
                       mEventScopeLocalSyncTick=r.events[i].sample_index+(EffectiveSampleRate()/(r.detected_bph/1800));
                       mEventScopeScaleSpan=(3600.00/r.detected_bph)*ui->ScopeScaleSpinBox->value()*EffectiveSampleRate();
                       mEventScopeHaveSyncData=true;
                     }
                    val=r.events[i].sample_index+r.events[i].sub_sample_offset;
                    if (ui->EventShowAtoATimeCheckBox->isChecked() ||
                        ui->EventShowAtoCTimeCheckBox->isChecked())
                       {
                        for (QCustomPlot* plot : EventScopePlots())
                        {
                            AddVerticalMarker(
                                plot, val, r.events[i].peak_value,
                                EventScopeAnnotationColor(
                                    QStringLiteral("AOuter")),
                                EventScopeAnnotationColor(
                                    QStringLiteral("AInner")),
                                QStringLiteral("A"));
                        }
                       }
                    if (ui->EventShowAtoATimeCheckBox->isChecked())
                      {
                       if (mHaveLastA)
                        {
                         double delta=val-mLastA;
                         QString text = QString(" %1 ms ").arg(
                             delta * 1000.0 / EffectiveSampleRate(),
                             0, 'f', 2);
                         for (QCustomPlot* plot : EventScopePlots())
                         {
                             AddHorizontalMarkerOutward(
                                 plot, mLastA, val,
                                 r.events[i].peak_value / 2.0,
                                 EventScopeAnnotationColor(
                                     QStringLiteral("ALine")),
                                 QStringLiteral("ALine"));
                             AddText(
                                 plot, mLastA + (delta / 2.0),
                                 r.events[i].peak_value / 2.0, text,
                                 EventScopeAnnotationColor(
                                     QStringLiteral("AText")),
                                 Qt::AlignHCenter | Qt::AlignTop,
                                 QStringLiteral("AText"));
                         }
                        }
                      }
                    mLastA=val;
                    mHaveLastA=true;
                    mNowSeconds=val/EffectiveSampleRate();
                    mLastEventMs=mEventClock.elapsed(); mNoData=false; mNoDataReset=false;
                    mLastEventBph=r.detected_bph; if (HaveSync) mEverSynced=true;
                    UpdateBeatIndicatorState();
                    A_Event(val,HaveSync,r.detected_bph);
                    if (mSoundScopeRenderer.bphValid() && ui->MarkAEventsCheckBox->isChecked())
                    {
                     mSoundScopeRenderer.markAEventAbsoluteSampleIndex(val, qRgba(244, 251, 255, 255), SND_PIXEL_SIZE);
                    }
               }
               else if (r.events[i].type==TG_EVENT_C)
               {                  
                   if(ui->UseConsetCheckBox->isChecked())
                   {
                       if (r.events[i].onset_valid)
                       {
                           val=r.events[i].onset_sample_index+r.events[i].onset_sub_sample_offset;
                       }
                       else
                       {
                           qInfo()<< "Invalid C Onset using C peak";
                           val=r.events[i].sample_index+r.events[i].sub_sample_offset; // Use C PEAK
                       }
                   }
                   else val=r.events[i].sample_index+r.events[i].sub_sample_offset; // C PEAK


                   // A-to-C timing is meaningful only after a valid A event
                   // has been observed in the current detector run.  A C event
                   // can legitimately arrive first after startup/reset, so do
                   // not read mLastA until mHaveLastA confirms it is valid.
                   if (ui->EventShowAtoCTimeCheckBox->isChecked() && mHaveLastA)
                     {
                      double delta;
                      QString text;
                      delta=val-mLastA;
                      if (HaveSync) // Have BPH
                       {
                        int Amp=qRound(Amplitude(mLiftAngle,delta/EffectiveSampleRate(),r.detected_bph));
                        if (Amp<360)
                          {
                           text= QString(" %1 ms\n%2°").arg(delta*1000.0/EffectiveSampleRate(), 0, 'f', 1).arg(Amp);
                          }
                        else text= QString(" %1 ms ").arg(delta*1000.0/EffectiveSampleRate(), 0, 'f', 1);
                       }
                      else text= QString(" %1 ms ").arg(delta*1000.0/EffectiveSampleRate(), 0, 'f', 1);
                      for (QCustomPlot* plot : EventScopePlots())
                      {
                          AddVerticalMarker(
                              plot, val, r.events[i].peak_value,
                              EventScopeAnnotationColor(
                                  QStringLiteral("COuter")),
                              EventScopeAnnotationColor(
                                  QStringLiteral("CInner")),
                              QStringLiteral("C"));
                          AddHorizontalMarkerInward(
                              plot, mLastA, val, INWARD_MARKER_LENGTH,
                              r.events[i].peak_value,
                              EventScopeAnnotationColor(
                                  QStringLiteral("CLine")),
                              QStringLiteral("CLine"));
                          AddText(
                              plot, val + INWARD_MARKER_LENGTH,
                              r.events[i].peak_value, text,
                              EventScopeAnnotationColor(
                                  QStringLiteral("CText")),
                              Qt::AlignLeft | Qt::AlignTop,
                              QStringLiteral("CText"));
                      }
                     }
                   mNowSeconds=val/EffectiveSampleRate();
                   mLastEventMs=mEventClock.elapsed(); mNoData=false; mNoDataReset=false;
                   mLastEventBph=r.detected_bph; if (HaveSync) mEverSynced=true;
                   C_Event(val,HaveSync,r.detected_bph);
                   if (mSoundScopeRenderer.bphValid() && ui->MarkCEventsCheckBox->isChecked())
                   {
                    mSoundScopeRenderer.markCEventAbsoluteSampleIndex(val, qRgba(255, 92, 186, 255), SND_PIXEL_SIZE);
                   }
               }
               else qInfo()<< "Unkown Event Type";

             }
        mForegroundSampleCount += slice;
        consumed += static_cast<quint64>(slice);
        samplesToAdd -= static_cast<quint64>(slice);
        {
            // Publish progress after each detector slice.  This keeps the
            // consumer count aligned with the ring index even if processing
            // exits early and reduces the apparent backlog for overrun checks.
            QMutexLocker lock(&SharedDataPtr->Mutex);
            SharedDataPtr->MainThrd_LastTotalSamplesWritten = consumed;
            SharedDataPtr->MainThrd_LastWriteIndex = readIndex;
        }
        if (mPowerReserveWidget && mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        {
            // Confirmation follows analyzed PCM, not delayed GUI delivery.
            // A queued backlog therefore cannot manufacture three minutes of
            // missing beats while valid beats are still waiting for analysis.
            mPowerReserveWidget->controller()->audioAdvanced(
                qRound64(consumed * 1000.0 / EffectiveSampleRate()));
            if (!MeasurementDataCollectionActive()) return;
        }
        }
        PurgeHistory();
        for (QCustomPlot* plot : EventScopePlots())
        {
            if (!plot)
                continue;

            if (mEventScopeHaveSyncData)
            {
                plot->xAxis->setRange(
                    mEventScopeLocalSyncTick, mEventScopeScaleSpan,
                    Qt::AlignRight);
            }
            else
            {
                plot->xAxis->setRange(
                    mLocalGraphTicks,
                    EffectiveSampleRate()
                        / ((ui->ScopeScaleSpinBox->maximum()
                            - ui->ScopeScaleSpinBox->value()) + 1),
                    Qt::AlignRight);
            }
#if USE_NON_OPTIMIZED
            plot->yAxis->rescale();
#else
            RescaleValueAxisToVisible(plot);
#endif
            if (plot == ui->EventScopePlot
                || (mCombinedScopeTab && mCombinedScopeTab->isVisible()))
            {
                plot->replot(QCustomPlot::rpQueuedReplot);
            }
        }
        ui->SoundScope->DrawImage();

        mForegroundFrameCount++;
        double CurrentTime;
        CurrentTime = mForegroundTimer.elapsed()/1000.0;

        if (CurrentTime-mForegroundLastTime > 2) // average fps over 2 seconds
        {
            double fdelta;
            fdelta=CurrentTime-mForegroundLastTime;
            mForegroundFPS=mForegroundFrameCount/fdelta;
            mForegroundSPS=mForegroundSampleCount/fdelta;
            mForegroundSPF=mForegroundSampleCount/mForegroundFrameCount;
            mForegroundLastTime=CurrentTime;
            mForegroundFrameCount=0;
            mForegroundSampleCount=0;
        }
    }
}
void MainWindow::PurgeHistory(void)
{
#if USE_NON_OPTIMIZED
    for (int i=0;i<ui->EventScopePlot->graphCount();i++)
    {
        if (ui->EventScopePlot->graph(i)->data()->size()>(GRAPH_HISTORY_IN_SECONDS*EffectiveSampleRate()))
        {
            //qInfo()<<"Data Size 1 -"<<ui->Scope->graph(i)->data()->size();
            bool foundRange;
            QCPRange keyRange = ui->EventScopePlot->graph(i)->getKeyRange(foundRange, QCP::sdBoth);
            if (foundRange)
            {
                double minKey = keyRange.lower;
                double maxKey = keyRange.upper;
                double NumKeys=maxKey-minKey;
                //qInfo()<<"Min "<< minKey<<" Max "<<maxKey;
                //qInfo()<<"Data Size 2 -"<< NumKeys;
                double NumToRemove= NumKeys-((GRAPH_HISTORY_IN_SECONDS*EffectiveSampleRate())/2);
                double RemoveStart=minKey;
                double RemoveEnd=minKey+NumToRemove;
                // qInfo()<<"Remove "<< RemoveStart<<"  "<<RemoveEnd;
                for (QCustomPlot* plot : EventScopePlots())
                    RemoveMarkersAndText(plot, RemoveStart, RemoveEnd);
                ui->EventScopePlot->graph(i)->data()->remove(RemoveStart, RemoveEnd);
            }
            else  qInfo()<<"getKeyRange not found";
        }
    }
#else
    // Retain GRAPH_HISTORY_IN_SECONDS so the widest scope-scale window stays
    // fully populated. Same trim-to-half hysteresis as before; the only change
    // is O(1) end-key reads instead of an O(n) getKeyRange() scan each fire.
    const double maxSamples  = double(GRAPH_HISTORY_IN_SECONDS) * EffectiveSampleRate();
    const double keepSamples = maxSamples * 0.5;

    for (int i = 0; i < ui->EventScopePlot->graphCount(); ++i)
    {
        QCPGraphDataContainer *d = ui->EventScopePlot->graph(i)->data().data();
        if (double(d->size()) <= maxSamples) continue;

        const double minKey = d->constBegin()->key;       // O(1), sorted by key
        const double maxKey = (d->constEnd() - 1)->key;    // O(1)
        const double cutKey = maxKey - keepSamples;        // keep newest half

        for (QCustomPlot* plot : EventScopePlots())
            RemoveMarkersAndText(plot, minKey, cutKey);
        d->removeBefore(cutKey);
    }
#endif
}
void MainWindow::RescaleValueAxisToVisible(QCustomPlot *plot, double padFraction)
{
    if (!plot) return;

    const QCPRange keyRange = plot->xAxis->range();   // only the visible X window
    bool any = false;
    QCPRange vr;

    for (int i = 0; i < plot->graphCount(); ++i)
    {
        bool found = false;
        // 3-arg overload: binary-searches the sorted container and scans only
        // the points inside keyRange -> O(log n + visible), not O(n).
        const QCPRange r =
            plot->graph(i)->getValueRange(found, QCP::sdBoth, keyRange);
        if (!found) continue;
        if (!any) { vr = r; any = true; }
        else      { vr.lower = std::min(vr.lower, r.lower);
                    vr.upper = std::max(vr.upper, r.upper); }
    }

    if (!any) return;                       // nothing visible yet: keep current range

    double span = vr.upper - vr.lower;
    if (span <= 0.0) span = 1.0;            // flat-line guard
    const double pad = span * padFraction;
    plot->yAxis->setRange(vr.lower - pad, vr.upper + pad);
}
void MainWindow::Reset(void)
{
    // Reset analysis and every live visualization without touching the worker
    // session, input device, playback position, simulator, or WAV writer.
    mShowCompletedDeviation = false;
    chrono::resetDeviationStats(
        mCompletedDeviationRate, chrono::kDeviationRateBinWidth);
    chrono::resetDeviationStats(
        mCompletedDeviationAmplitude, chrono::kDeviationAmplitudeBinWidth);
    ResetDeviationPlotRange(mDeviationRatePlotItems);
    ResetDeviationPlotRange(mDeviationAmplitudePlotItems);

    ConfigureSoundScope();

    ConfigureBeatScope();
    mBeatScopeAdapter.reset(EffectiveSampleRate());
    mBeatScopeDisplay = BeatScopeDisplayData{};
    if (ui && ui->BeatScope)
        ui->BeatScope->reset();

    ResetAdvancedEventScope();

    ConfigureSignalScopes();
    QString signalScopeError;
    if (!mSignalScopeAdapter.reset(
            EffectiveSampleRate(), &signalScopeError))
    {
        qWarning() << "Unable to reset Signal Scopes:" << signalScopeError;
    }
    if (ui && ui->SignalScopes)
        ui->SignalScopes->setReady(mSignalScopeAdapter.isReady());

    mLocalGraphTicks = 0;
    mEventScopeLocalSyncTick = 0;
    mEventScopeHaveSyncData = false;
    mEventScopeScaleSpan = 0.0;
    mLocal_A_Event_Count = 0;
    mNowSeconds = 0.0;

    // The standalone and Combined Event Scope graphs share data containers,
    // so clear each history once and clear plot-owned annotations separately.
    for (int i = 0; i < ui->EventScopePlot->graphCount(); ++i)
        ui->EventScopePlot->graph(i)->data()->clear();
    for (QCustomPlot* plot : EventScopePlots())
    {
        if (!plot)
            continue;
        plot->clearItems();
        plot->replot();
    }

    mLastA = 0.0;
    mHaveLastA = false;
    mHaveDisplayRate = false;
    mLastDisplayRate = 0.0;
    mLastRateState = TrustState::None;
    mLastAmpState = TrustState::None;

    CreateDectectors();
    EventsReset();

    mBackgroundLastFPS = 0.0;
    mBackgroundLastSPF = 0.0;
    mBackgroundLastSPS = 0.0;
    mForegroundFPS = 0.0;
    mForegroundSPF = 0.0;
    mForegroundSPS = 0.0;
    mForegroundLastFPS = 0.0;
    mForegroundLastSPF = 0.0;
    mForegroundLastSPS = 0.0;
    mForegroundTimerStarted = false;
    mForegroundLastTime = 0.0;
    mForegroundFrameCount = 0;
    mForegroundSampleCount = 0;
    mInputDataNotificationCount = 0;

    mEventScopeRateSet = false;
    mProcessSamplesPrevSync = false;
    mLastEventMs = mEventClock.elapsed();
    mNoData = false;
    mNoDataReset = false;
    mEverSynced = false;
    mLastEventBph = 0;

    UpdateLiveMeasurementDisplay();
}

void MainWindow::UpdateResetButtonEnabled(void)
{
    if (!ui)
        return;

    QPushButton* reset =
        findChild<QPushButton*>(QStringLiteral("ResetPushButton"));
    if (!reset)
        return;

    const bool polarRunActive =
        mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar;
    const bool isoRunActive =
        mActiveMeasurementRunType == MeasurementRunType::Isochronism;
    const bool canReset = !mShuttingDown
        && mUiRunMode
        && mWorkerSessionState == WorkerSessionState::Running
        && mMeasurementTimingPhase == MeasurementTimingPhase::Measuring
        && !polarRunActive
        && !isoRunActive
        && mActiveMeasurementRunType != MeasurementRunType::PowerReserve;

    reset->setEnabled(canReset);
    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve && mUiRunMode)
    {
        reset->setToolTip(QStringLiteral("Reset is disabled during Power Reserve. Stop and fully wind the watch to begin a new test."));
    }
    else if (polarRunActive && mUiRunMode)
    {
        reset->setToolTip(QStringLiteral(
            "Reset is disabled during a Tourbillon Polar run because resetting "
            "the analytics would destroy the P000 cage-phase reference."));
    }
    else if (isoRunActive && mUiRunMode)
    {
        reset->setToolTip(QStringLiteral(
            "Reset is disabled during an ISO run because 0h must remain anchored "
            "to the beginning of the settled continuous measurement."));
    }
    else
    {
        reset->setToolTip(canReset
            ? QStringLiteral(
                  "Reset all live displays and calculations without stopping the input source")
            : QStringLiteral("Reset is available while a measurement is running"));
    }
}

bool MainWindow::ContinuePowerReserveAfterBphChange(int bph)
{
    if (mActiveMeasurementRunType != MeasurementRunType::PowerReserve
        || !MeasurementDataCollectionActive() || !mPowerReserveWidget
        || !mPowerReserveWidget->controller()->active()
        || !mAnalytics.requiresResetForBph(bph))
        return false;

    // Auto detection remains unrestricted. Adopt its new estimate without
    // recreating the detector, discarding PCM, or changing any run time origin.
    // Preserve saved trends/integral and live Deviation statistics, but warm
    // up a new fit and require fresh credible ticking before renewing lastBeat.
    mAnalytics.setBphPreservingStatistics(bph);
    mPowerReserveWidget->controller()->nominalBphChanged();
    InvalidateDeviationCollectionGate();
    mHaveLastA = false; // A-to-C annotations must not bridge the changed fit.
    return true;
}

bool MainWindow::RestartMeasurementEpoch(
    MeasurementEpochResetReason reason,
    bool discardUnreadSamples,
    QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();

    if (mMeasurementTimingPhase != MeasurementTimingPhase::Measuring
        || mWorkerSessionState != WorkerSessionState::Running)
    {
        if (errorMessage)
        {
            *errorMessage = QStringLiteral(
                "A measurement epoch can only be restarted while a run is active.");
        }
        return false;
    }

    // A normal measurement can safely establish a fresh analytics/database
    // epoch without stopping the input stream. ISO and Polar runs cannot:
    // ISO's 0h endpoint is tied to the fully-wound state at the settled start,
    // while Polar's P000 reference is tied to the current beat ordinal.
    // Re-anchoring either run would create plausible but incorrect results.
    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
    {
        if (errorMessage) *errorMessage = QStringLiteral(
            "The measurement timeline changed. Power Reserve cannot certify a stopping time across this interruption.");
        return false;
    }
    if (mActiveMeasurementRunType == MeasurementRunType::Isochronism)
    {
        if (errorMessage)
        {
            *errorMessage = QStringLiteral(
                "ISO 0h cannot be re-anchored after the measurement epoch changes. "
                "Fully wind the watch and start this ISO position again.");
        }
        return false;
    }

    if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar)
    {
        if (errorMessage)
        {
            *errorMessage = QStringLiteral(
                "Tourbillon Polar phase cannot be re-anchored during a run. "
                "Stop the measurement, realign the cage at P000, and start a new Polar run.");
        }
        return false;
    }

    // Restart persistent capture first. If SQLite refuses the operation, the
    // live analytics have not yet been cleared and the caller can stop without
    // creating a live/stored mismatch. Previously finalized position data is
    // never touched by this staging reset.
    if (!RestartPositionCaptureForReset(errorMessage))
        return false;

    // User, no-data, and BPH resets begin at the current producer boundary and
    // intentionally skip any queued samples from the old epoch. An overrun has
    // already selected a continuous retained region in ProcessSamples(), so its
    // replacement epoch keeps that region instead.
    if (discardUnreadSamples && mRawAudio)
    {
        QMutexLocker lock(&mRawAudio->Mutex);
        mRawAudio->MainThrd_LastTotalSamplesWritten =
            mRawAudio->TotalSamplesWritten;
        mRawAudio->MainThrd_LastWriteIndex = mRawAudio->WriteIndex;
        mLocalTotalSamplesWritten = mRawAudio->TotalSamplesWritten;
        mLocalWriteIndex = mRawAudio->WriteIndex;
    }

    ResetBeatIndicator();
    Reset();
    StartMeasurementMonitoring();

    // A measurement epoch is the unit represented by the Deviation histogram
    // and the position database row. Restart its elapsed clocks together so a
    // late automatic reset cannot leave only a short tail before the old timer
    // deadline.
    mMeasurementPhaseElapsed.restart();
    mOverallMeasurementDurationMs = CurrentOverallMeasurementDurationMs();
    mPositionCaptureDurationOverrideMs = -1;
    UpdateMeasurementTimerDisplay(0, false, false);
    UpdateResetButtonEnabled();

    const char* reasonName = "unknown";
    switch (reason)
    {
    case MeasurementEpochResetReason::UserRequest:
        reasonName = "user request";
        break;
    case MeasurementEpochResetReason::ExtendedSignalLoss:
        reasonName = "extended signal loss";
        break;
    case MeasurementEpochResetReason::AudioDiscontinuity:
        reasonName = "audio discontinuity";
        break;
    case MeasurementEpochResetReason::MaterialBphChange:
        reasonName = "material BPH change";
        break;
    }
    qInfo() << "Measurement epoch restarted:" << reasonName;
    return true;
}

void MainWindow::StopAfterMeasurementEpochRestartFailure(
    MeasurementEpochResetReason reason,
    const QString& errorMessage)
{
    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve && mPowerReserveWidget)
    {
        mPowerReserveWidget->controller()->interrupt(errorMessage);
        return;
    }
    QString reasonText;
    switch (reason)
    {
    case MeasurementEpochResetReason::UserRequest:
        reasonText = QStringLiteral("the requested reset");
        break;
    case MeasurementEpochResetReason::ExtendedSignalLoss:
        reasonText = QStringLiteral("extended signal loss");
        break;
    case MeasurementEpochResetReason::AudioDiscontinuity:
        reasonText = QStringLiteral("an audio-stream discontinuity");
        break;
    case MeasurementEpochResetReason::MaterialBphChange:
        reasonText = QStringLiteral("a material BPH change");
        break;
    }

    const bool polarRun =
        mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar;
    const bool isoRun =
        mActiveMeasurementRunType == MeasurementRunType::Isochronism;
    QString detail = errorMessage;
    if (detail.isEmpty())
    {
        if (isoRun)
        {
            detail = QStringLiteral(
                "The fully-wound 0h reference can no longer be guaranteed.");
        }
        else if (polarRun)
        {
            detail = QStringLiteral(
                "The P000 cage-phase reference can no longer be guaranteed.");
        }
        else
        {
            detail = QStringLiteral(
                "The active watch-position capture could not be restarted.");
        }
    }

    QString message;
    QString windowTitle;
    QString statusMessage;
    if (isoRun)
    {
        message = QStringLiteral(
              "ChronoPulse stopped the ISO run after %1 because continuing "
              "would require replacing the fully-wound 0h reference. Fully "
              "wind the watch and start this ISO position again. Previously "
              "completed ISO positions were not changed.\n\n%2")
                      .arg(reasonText, detail);
        windowTitle = QStringLiteral("ISO Measurement Stopped");
        statusMessage = QStringLiteral(
            "ISO stopped: fully-wound 0h reference was lost.");
    }
    else if (polarRun)
    {
        message = QStringLiteral(
              "ChronoPulse stopped the Tourbillon Polar run after %1 because "
              "continuing would require re-anchoring the P000 cage phase. "
              "Realign the cage at P000 and start a new Polar run.\n\n%2")
                      .arg(reasonText, detail);
        windowTitle = QStringLiteral("Tourbillon Polar Stopped");
        statusMessage = QStringLiteral(
            "Tourbillon Polar stopped: P000 phase reference was lost.");
    }
    else
    {
        message = QStringLiteral(
              "ChronoPulse could not restart the complete measurement epoch after %1. "
              "The run was stopped to prevent live and stored Deviation data from "
              "representing different samples.\n\n%2")
                      .arg(reasonText, detail);
        windowTitle = QStringLiteral("Unable to Restart Measurement");
        statusMessage = QStringLiteral(
            "Measurement stopped: unable to restart its data capture.");
    }

    qCritical().noquote() << message;
    mMeasurementTimingPhase = MeasurementTimingPhase::Completing;
    if (isoRun && mPositionCaptureActive)
    {
        // Latch before deferred shutdown: a near-target failure must never
        // turn into a successful ISO run just because the clock advances.
        if (mPositionCaptureContext.isoInvalidationReason.isEmpty())
            mPositionCaptureContext.isoInvalidationReason = reasonText;
        if (mPositionCaptureSessionId > 0)
        {
            QString persistenceError;
            if (!mWatchDatabase.invalidateIsoPositionCapture(
                    mPositionCaptureSessionId,
                    mPositionCaptureContext.isoInvalidationReason, &persistenceError))
                qCritical() << "ISO invalidation pending save retry:" << persistenceError;
        }
    }
    mMeasurementTimingTimer.stop();
    UpdateResetButtonEnabled();
    SetMeasurementTimerVisible(false);
    statusBar()->showMessage(statusMessage, 6000);

    // Defer shutdown until the current timer/data callback unwinds. This avoids
    // re-entering worker cleanup from ProcessSamples while still guaranteeing
    // that the collection gate above is already closed.
    QTimer::singleShot(0, this, [this, message, windowTitle]() {
        if (mWorkerSessionState == WorkerSessionState::Running)
            StopWorkerSession(true);
        else if (mWorkerSessionState == WorkerSessionState::Idle)
            SetGuiStopMode();

        if (!mShuttingDown)
        {
            QMessageBox::critical(
                this,
                windowTitle,
                message);
        }
    });
}

void MainWindow::ResetRunningMeasurement(void)
{
    const bool canReset = mUiRunMode
        && mWorkerSessionState == WorkerSessionState::Running
        && mMeasurementTimingPhase == MeasurementTimingPhase::Measuring
        && mActiveMeasurementRunType != MeasurementRunType::TourbillonPolar
        && mActiveMeasurementRunType != MeasurementRunType::Isochronism
        && mActiveMeasurementRunType != MeasurementRunType::PowerReserve;
    if (!canReset)
    {
        UpdateResetButtonEnabled();
        return;
    }

    QString resetError;
    if (!RestartMeasurementEpoch(
            MeasurementEpochResetReason::UserRequest,
            true,
            &resetError))
    {
        QMessageBox::critical(
            this,
            QStringLiteral("Unable to Reset Measurement"),
            resetError.isEmpty()
                ? QStringLiteral(
                      "The active watch-position capture could not be restarted.")
                : resetError);
        return;
    }

    statusBar()->showMessage(
        QStringLiteral(
            "Displays and calculations reset; input source continues running"),
        3500);
}


bool MainWindow::RecordSessionCheck(void)
{
 // A previous recording should already be closed when its worker finishes.
 // Keep this idempotent so an abnormal/partial session cannot be overwritten
 // without first finalizing its WAV header.
 AudioCloseCheck();

 if (ui->RecordCheckBox->isChecked())
    {
        QString fileName = QFileDialog::getSaveFileName(this,
                                                        tr("Save Output File"),
                                                        "../../Output/",
                                                        tr("Wav Files (*.wav);;All Files (*)"));

        if (!fileName.isEmpty())
        {
            // QFileDialog does not append the selected filter suffix on every
            // platform. Keep the recording and its sidecar unambiguous.
            if (QFileInfo(fileName).suffix().isEmpty())
                fileName += QStringLiteral(".wav");

            auto writer = std::make_unique<WavStreamWriter>();
            if (!writer->open(fileName, mCurrentSamplesPerSecond, 1))
            {
                QMessageBox::critical(
                    this,
                    QStringLiteral("Unable to Record WAV"),
                    writer->lastError());
                return false;
            }
            mWavWriter = std::move(writer);

            // Sidecars are created only for physical Live recordings. A
            // playback or simulator output recording must not inherit a
            // calibration that belongs to a different source stream.
            CreateLiveRecordingCalibrationSidecar(fileName);
        }
        else return(false);
        ui->RecordCheckBox->setChecked(false);
        return (true);
    }
 else return true;
#if 0
    QMessageBox msgBox;
    msgBox.setText("Record Session");
    msgBox.setInformativeText("Do you want to record this session ?");
    msgBox.setStandardButtons(QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
    msgBox.setDefaultButton(QMessageBox::No);

    int ret = msgBox.exec(); // Returns the enum value of the clicked button

    if (ret==QMessageBox::Yes)
    {
        QString fileName = QFileDialog::getSaveFileName(this,
                                                        tr("Save Output File"),
                                                        "../../Output/",
                                                        tr("Wav Files (*.wav);;All Files (*)"));

        if (!fileName.isEmpty())
        {
            // Process the selected file path (e.g., open for writing)
            auto writer = std::make_unique<WavStreamWriter>();
            if (!writer->open(fileName, mCurrentSamplesPerSecond, 1))
            {
                QMessageBox::critical(
                    this,
                    QStringLiteral("Unable to Record WAV"),
                    writer->lastError());
                return false;
            }
            mWavWriter = std::move(writer);
        }
        else return(false);
        return (true);
    }
    else if (ret==QMessageBox::No) return (true);
    else if (ret==QMessageBox::QMessageBox::Cancel) return (false);

    return (true);
#endif

}
void MainWindow::AudioCloseCheck(void)
{
    if (mWavWriter)
    {
        if (!mWavWriter->close())
            qWarning() << "Unable to finalize WAV recording:" << mWavWriter->lastError();
        mWavWriter.reset();
    }

    // Update the sidecar after the RIFF header and final file size are known.
    // The calibration values themselves remain the immutable start snapshot.
    FinalizeLiveRecordingCalibrationSidecar();
}

void MainWindow::HandleWavWriteFailure(void)
{
    if (!mWavWriter)
        return;

    const QString error = mWavWriter->lastError().isEmpty()
        ? QStringLiteral("An unknown WAV write error occurred.")
        : mWavWriter->lastError();
    const bool reachedSizeLimit = mWavWriter->sizeLimitReached();
    const bool finalized = mWavWriter->close();
    mWavWriter.reset();
    FinalizeLiveRecordingCalibrationSidecar();

    // Recording has stopped, but live timing analysis continues normally.
    // Uncheck the option so the visible UI matches the actual writer state.
    if (ui && ui->RecordCheckBox)
        ui->RecordCheckBox->setChecked(false);

    QString message = error;
    if (!finalized)
    {
        message += QStringLiteral(
            "\n\nThe partial WAV file could not be finalized cleanly.");
    }
    else if (reachedSizeLimit)
    {
        message += QStringLiteral(
            "\n\nThe file was finalized at the largest size supported by classic RIFF/WAV. "
            "Start another recording to continue capturing audio.");
    }

    qWarning() << "WAV recording stopped:" << message;
    statusBar()->showMessage(QStringLiteral("WAV recording stopped: %1").arg(error), 8000);

    // Defer the modal message until the current audio-processing callback has
    // returned, avoiding nested processing while a detector slice is active.
    QTimer::singleShot(0, this, [this, message]()
    {
        QMessageBox::warning(
            this,
            QStringLiteral("WAV Recording Stopped"),
            message);
    });
}

bool MainWindow::OpenFile(const QString &FileName)
{
    QFile *file = new QFile(FileName);
    TWaveHeader header;
    if (!file->exists()) {
        statusBar()->showMessage(tr("File %1 could not be opened").arg(QDir::toNativeSeparators(FileName)));
        delete file;
        return false;
    }

    QFileInfo fileInfo(*file);
    mCurrentDir = fileInfo.dir();

    if (!file->open(QIODevice::ReadOnly))
    {
        statusBar()->showMessage(tr("File %1 could not be opened")
                                     .arg(QDir::toNativeSeparators(FileName)));
        delete file;
        return false;
    }

    QDataStream in(file);
    in.setByteOrder(QDataStream::LittleEndian); // WAV is Little Endian

    file->read(header.riffId, 4);
    in >> header.fileSize;
    file->read(header.waveId, 4);
    file->read(header.fmtId, 4);
    in >> header.fmtSize;
    in >> header.audioFormat;
    in >> header.numChannels;
    in >> header.sampleRate;
    in >> header.byteRate;
    in >> header.blockAlign;
    in >> header.bitsPerSample;

    // Skip any extra fmt bytes if fmtSize > 16
    if (header.fmtSize > 16) file->seek(file->pos() + (header.fmtSize - 16));

    // Look for "data" chunk (it might not be immediately after fmt)
    char chunkId[4];
    while (!file->atEnd()) {
        file->read(chunkId, 4);
        uint32_t chunkSize;
        in >> chunkSize;
        if (qstrncmp(chunkId, "data", 4) == 0) {
            header.dataSize = chunkSize;
            break;
        }
        file->seek(file->pos() + chunkSize);
    }
    if ((header.sampleRate!=48000)  &&
        (header.sampleRate!=96000)  &&
        (header.sampleRate!=192000) &&
        (header.sampleRate!=384000))
    {
        statusBar()->showMessage(tr("File %1 has a rate of %2 that is not a supported  WAV file")
                                     .arg(FileName).arg(header.sampleRate));
        file->close();
        delete file;
        QMessageBox::critical(this, "Error", "Invalid PCM Wave File");
        return false;
    }
    mCurrentSamplesPerSecond=header.sampleRate;


    if (qstrncmp(header.riffId, "RIFF", 4) != 0 || (header.sampleRate!=mCurrentSamplesPerSecond) ||
        (header.numChannels!=1)|| (header.bitsPerSample != 32)||
        (header.audioFormat != 3))
      {
        statusBar()->showMessage(tr("File %1 Not a single channel 32-bit Float WAV file")
                                     .arg(FileName));
        file->close();
        delete file;
        QMessageBox::critical(this, "Error", "Invalid PCM Wave File");
        return false;
      }

    file->close();
    delete file;
    return true;
}
void MainWindow::PopulateSampleRates(QComboBox *comboBox, const QAudioDevice &device)
{
    const QList<int> standardRates = {48000, 96000, 192000, 384000};
    comboBox->clear();
    mNumberOfAudioDeviceRates = 0;

    if (device.isNull())
    {
        qInfo() << "Audio device is null; no live sample rates available";
    }
    else
    {
        for (int rate : standardRates)
        {
            QAudioFormat format;
            format.setSampleRate(rate);
            format.setChannelCount(CHANNELS);
            format.setSampleFormat(SAMPLE_FORMAT);

            if (device.isFormatSupported(format))
            {
                comboBox->addItem(QString::number(rate) + " Hz", rate);
                ++mNumberOfAudioDeviceRates;
            }
        }
    }

    const bool haveSupportedRate = mNumberOfAudioDeviceRates > 0;
    comboBox->setEnabled(haveSupportedRate && !mUiRunMode);
    comboBox->setCurrentIndex(haveSupportedRate ? 0 : -1);
    if (!haveSupportedRate && !device.isNull())
    {
        comboBox->setToolTip(QStringLiteral(
            "This device supports none of the required ChronoPulse sample rates."));
    }
    else
    {
        comboBox->setToolTip(QString());
    }
}

void MainWindow::PopulateSimSampleRates(QComboBox *comboBox)
{
    QList<int> standardRates = {48000, 96000, 192000, 384000};
    comboBox->clear();
    mNumberOfSimRates=0;

    qInfo()<<"Audio Device is Null";
    for (int rate : standardRates)
      {
       comboBox->addItem(QString::number(rate) + " Hz", rate);
       mAvalableSimRates[mNumberOfSimRates]=rate;
       mNumberOfSimRates++;
      }
}

void   MainWindow::SetGuiRunMode(void)
{
    mUiRunMode=true;
    // Movement Type determines whether Polar acquisition is eligible.  It is
    // part of the latched run contract and must not be changed underneath an
    // any active Normal, Polar, or ISO measurement.
    UpdatePositionControlsEnabled();
    if (mWatchRecordsWidget)
        mWatchRecordsWidget->setTestRunning(true);

    // This method only locks and styles the interface.  Runtime signal state
    // and the no-data watchdog begin in StartMeasurementMonitoring(), after an
    // actual worker is running.  Live stabilization therefore has no audio or
    // background measurement activity.
    mNoDataTimer.stop();

    // Snapshot the exact endpoint before locking the selector. Device-change
    // notifications and Rescan may still rebuild the list during a run, but
    // RefreshAudioDevices() preserves this endpoint. Disabling the combo makes
    // the run lock explicit and prevents even a momentary visual selection of
    // a different microphone; the guarded change handler remains a defensive
    // backstop for programmatic or queued index changes.
    mInputDeviceSelectionLocked = true;
    mLockedInputDevice =
        ui->InputDeviceComboBox->currentData().value<QAudioDevice>();
    mLockedInputDeviceMissing = false;
    ui->InputDeviceComboBox->setEnabled(false);
    ui->InputDeviceComboBox->setToolTip(QStringLiteral(
        "The input device is locked for the current run. Stop the run to "
        "select a different device."));
    ui->SampleRatesComboBox->setEnabled(false);
    ui->SimSampleRatesComboBox->setEnabled(false);
    ui->BPHComboBox->setEnabled(false);
    ui->ModeComboBox->setEnabled(false);
    UpdateModeIndicators();

    /* In the right-rail UI, StartPushButton is the visible RUN/PAUSE control. */
    ui->StartPushButton->setEnabled(true);
    ui->StartPushButton->setText(QString());
    UpdateRunPauseButtonIcon();
    UpdateResetButtonEnabled();

    ui->IntegrationTimeComboBox->setEnabled(false);
    ui->HorizontalStabilizationTimeComboBox->setEnabled(false);
    ui->VerticalStabilizationTimeComboBox->setEnabled(false);
    ui->OverallMeasurementTimeComboBox->setEnabled(false);
    ui->LiftAngleSpinBox->setEnabled(false);
    ui->SimAmplitudeSpinBox->setEnabled(false);
    ui->SimBeatErrorSpinBox->setEnabled(false);
    ui->SimBPHComboBox->setEnabled(false);
    ui->SimErrorRateSpinBox->setEnabled(false);
    ui->SimArchetypeComboBox->setEnabled(false);
    ui->UseConsetCheckBox->setEnabled(false);
    ui->HighLineEdit->setEnabled(false);
    ui->ElectricalNoiseFilterCheckBox->setEnabled(false);
    ui->RestoreAnalysisDefaultsPushButton->setEnabled(false);
    ui->RestoreSimulationDefaultsPushButton->setEnabled(false);
    ui->RestoreMiscDefaultsPushButton->setEnabled(false);
#if 0
    SetWatchPosition("CD"); // Just for testing
#endif
    UpdateAudioCalibrationHostState();
    UpdateTourbillonPolarUiState();
    UpdateIsochronismUiState();
    UpdatePowerReserveUiState();
    UpdateVisibleTabsControlsEnabled();
}

void MainWindow::SetGuiStoppingMode(void)
{
    StopMeasurementSequence();
    mUiRunMode = false;
    UpdatePositionControlsEnabled();
    UpdateResetButtonEnabled();
    mNoDataTimer.stop();

    // StopWorkerSession() either joins the worker or safely isolates a stuck
    // backend before returning, so a new Start cannot race session cleanup.
    ui->StartPushButton->setEnabled(false);
    ui->StartPushButton->setText(QString());
    UpdateRunPauseButtonIcon();
    UpdateModeIndicators();
    UpdateAudioCalibrationHostState();
    UpdateTourbillonPolarUiState();
    UpdateIsochronismUiState();
    UpdatePowerReserveUiState();
    UpdateVisibleTabsControlsEnabled();
}

void   MainWindow::SetGuiStopMode(void)
{
    if (mPowerReserveWidget && mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        mPowerReserveWidget->controller()->finish(true, QStringLiteral("Power Reserve startup or audio session was interrupted."));
    const bool finishingPolarRun =
        mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar;
    const bool finishingIsoRun =
        mActiveMeasurementRunType == MeasurementRunType::Isochronism;

    ResetBeatIndicator();
    StopMeasurementSequence();
    mUiRunMode=false;

    // Retain the completed/partial Polar result for inspection and PNG export.
    // Only the run latch is cleared here; beginRun() clears the model when the
    // user explicitly starts the next Polar acquisition.
    if (finishingPolarRun && mTourbillonPolarWidget)
    {
        mTourbillonPolarWidget->finishRun(mTourbillonPolarCompletedNormally);
        PersistTourbillonPolarRun(mTourbillonPolarCompletedNormally);
    }

    mActiveMeasurementRunType = MeasurementRunType::Normal;
    mRequestedMeasurementRunType = MeasurementRunType::Normal;
    mTourbillonPolarCompletedNormally = false;
    mLastTourbillonPolarCompletedBeatIndex = -1;

    UpdatePositionControlsEnabled();
    UpdatePowerReserveRecordAccess();
    mNoDataTimer.stop();
    ui->ModeComboBox->setEnabled(true);
    UpdateModeIndicators();
    ui->StartPushButton->setEnabled(true);
    ui->StartPushButton->setText(QString());
    UpdateRunPauseButtonIcon();
    UpdateResetButtonEnabled();

    mInputDeviceSelectionLocked = false;
    mLockedInputDevice = QAudioDevice();
    ui->InputDeviceComboBox->setEnabled(true);
    ui->InputDeviceComboBox->setToolTip(QString());

    // If the endpoint disappeared during the run, remove the temporary
    // "current run" entry now and choose/configure an available device.
    const bool refreshAfterMissingDevice = mLockedInputDeviceMissing;
    mLockedInputDeviceMissing = false;
    if (refreshAfterMissingDevice)
        LoadAudioDevices();

    ui->SampleRatesComboBox->setEnabled(mNumberOfAudioDeviceRates > 0);
    ui->SimSampleRatesComboBox->setEnabled(true);
    ui->IntegrationTimeComboBox->setEnabled(true);
    UpdateMeasurementTimingControlsEnabled();
    ui->LiftAngleSpinBox->setEnabled(true);
    ui->BPHComboBox->setEnabled(true);
    ui->SimAmplitudeSpinBox->setEnabled(true);
    ui->SimBeatErrorSpinBox->setEnabled(true);
    ui->SimBPHComboBox->setEnabled(true);
    ui->SimErrorRateSpinBox->setEnabled(true);
    ui->SimArchetypeComboBox->setEnabled(true);
    ui->UseConsetCheckBox->setEnabled(true);
    ui->HighLineEdit->setEnabled(true);
    ui->ElectricalNoiseFilterCheckBox->setEnabled(true);
    ui->RestoreAnalysisDefaultsPushButton->setEnabled(true);
    ui->RestoreSimulationDefaultsPushButton->setEnabled(true);
    ui->RestoreMiscDefaultsPushButton->setEnabled(true);

    if (ui->GraphicsTabWidget->currentWidget() == ui->DeviationTab)
        RefreshStoredDeviationDisplay();
    else if (mDeviationPositionComboBox)
        mDeviationPositionComboBox->setEnabled(true);
    UpdateAudioCalibrationHostState();
    UpdateTourbillonPolarUiState();
    UpdateIsochronismUiState();
    UpdatePowerReserveUiState();
    UpdateVisibleTabsControlsEnabled();
    if (finishingIsoRun && mIsochronismWidget)
        mIsochronismWidget->refresh();
}
void MainWindow::LiveStart(void)
{
    if (!ValidateWatchRecordForSelectedPosition())
        return;
    if (!RecordSessionCheck())
        return;

    // Chronometric analysis must use the unprocessed input. Apply the policy
    // immediately when Start is accepted, even when stabilization delays
    // opening the audio worker.
    LogMicrophoneEnhancementsDiagnostics(
        QStringLiteral("Live Start accepted"));
    EnforceLiveMicrophoneProcessingPolicy();

    // Live stabilization is a mechanical settling delay.  Prepare and lock the
    // UI now, but do not open the microphone or start the audio worker until the
    // countdown reaches zero.
    if (!PrepareMeasurementRun())
    {
        AudioCloseCheck();
        return;
    }
    StartMeasurementSequence(WorkerSessionKind::Live);
}
void MainWindow::PlaybackStart(void)
{
    bool status = false;

    if (!ValidateWatchRecordForSelectedPosition())
        return;

    QFileDialog fileDialog(this,
                           tr("Open Document"),
                           mCurrentDir.absolutePath(),
                           tr("WAV Files (*.wav)"));
    fileDialog.setOptions(QFileDialog::DontUseNativeDialog);
    while (fileDialog.exec() == QDialog::Accepted
           && !(status = OpenFile(fileDialog.selectedFiles().constFirst()))) {
    }
    if (!status)
        return;

    const QString playbackPath = fileDialog.selectedFiles().constFirst();
    LoadPlaybackCalibrationForRecording(playbackPath);

    // Ask for an optional output recording only after a valid playback file is
    // selected.  This avoids leaving an empty WAV open when the file dialog is
    // canceled or the selected input is invalid.
    if (!RecordSessionCheck())
        return;

    if (!PrepareMeasurementRun())
    {
        AudioCloseCheck();
        return;
    }
    StartPlaybackThread(playbackPath);
    StartMeasurementSequence(WorkerSessionKind::Playback);
}
void MainWindow::SimStart(void)
{
    /* Build the simulator config from the GUI. The archetype combo box
     * picks which Tgw_synth helper to prime cfg with; the other GUI
     * controls then override BPH, sample rate, beat error, etc.
     *
     * The archetype helper is the authoritative source of per-shock
     * mode amplitudes, frequencies, ringdown taus, and case-resonance
     * parameters - those are NOT exposed in the GUI. The exposed
     * controls (BPH, sample rate, beat error, watch amplitude, lift
     * angle, rate error) override the corresponding archetype defaults.
     *
     * The Realistic check box from earlier versions is gone; "Realistic
     * (generic)" is the first archetype option and is selected by
     * default for parity with the old behaviour. */
    tgw_synth_config_t cfg;

    int archIdx = ui->SimArchetypeComboBox->currentIndex();
    if (archIdx < 0 || archIdx >= kSimArchetypeCount)
        archIdx = 0;
    kSimArchetypes[archIdx].apply(&cfg);

    cfg.bph = SimBPH[ui->SimBPHComboBox->currentIndex()];
    mCurrentSamplesPerSecond =
        mAvalableSimRates[ui->SimSampleRatesComboBox->currentIndex()];
    cfg.sample_rate         = mCurrentSamplesPerSecond;
    cfg.beat_error_ms       = -ui->SimBeatErrorSpinBox->value();
    cfg.pcm_peak_amplitude  = 0.40; /* Normalized floating-point PCM level. */
    cfg.amplitude_deg       = ui->SimAmplitudeSpinBox->value();
    cfg.lift_angle_deg      = ui->LiftAngleSpinBox->value();
    cfg.rate_error_s_per_day= ui->SimErrorRateSpinBox->value();

    if (!ValidateWatchRecordForSelectedPosition())
        return;
    if (!RecordSessionCheck())
        return;

    if (!PrepareMeasurementRun())
    {
        AudioCloseCheck();
        return;
    }
    StartSimThread(cfg);
    StartMeasurementSequence(WorkerSessionKind::Simulation);
}

void MainWindow::on_ModeComboBox_currentTextChanged(const QString &arg1)
{
    Q_UNUSED(arg1);
    UpdateModeIndicators();
    UpdateMeasurementTimingControlsEnabled();
    UpdateAudioCalibrationHostState();
    UpdatePlaybackCalibrationUi();
}
void MainWindow::on_RescanPushButton_clicked()
{
    LoadAudioDevices();
}

void MainWindow::on_ResetGainDefaultsPushButton_clicked()
{
    const int streamPosition = qRound(
        DEFAULT_STREAM_GAIN * ui->StreamGainHorizontalSlider->maximum());
    const int microphonePosition = qRound(
        DEFAULT_MICROPHONE_GAIN
        * ui->MicrophoneGainHorizontalSlider->maximum());

    // Block the ordinary handlers so reset is one atomic operation.  Apply and
    // persist both defaults explicitly, including when a slider already shows
    // the default but the operating-system endpoint has changed independently.
    {
        const QSignalBlocker streamBlocker(ui->StreamGainHorizontalSlider);
        const QSignalBlocker microphoneBlocker(
            ui->MicrophoneGainHorizontalSlider);
        ui->StreamGainHorizontalSlider->setValue(streamPosition);
        ui->MicrophoneGainHorizontalSlider->setValue(microphonePosition);
    }

    SavePersistentUiSetting(
        QStringLiteral("input_stream_gain"),
        QString::number(DEFAULT_STREAM_GAIN, 'g', 10));
    SavePersistentUiSetting(
        QStringLiteral("input_microphone_gain"),
        QString::number(DEFAULT_MICROPHONE_GAIN, 'g', 10));

    emit LocalSetAudioInputGain(DEFAULT_STREAM_GAIN);

    if (MicrophoneHasGain() && !SetGain(DEFAULT_MICROPHONE_GAIN))
        qWarning() << "Could not reset microphone gain to its default.";

    UpdateGainLevelLabels();
    statusBar()->showMessage(
        QStringLiteral("Stream and microphone gains reset to defaults."),
        3000);
}

void MainWindow::on_LiftAngleSpinBox_valueChanged(int arg1)
{
    mLiftAngle=arg1;
    mAnalytics.setLiftAngle(mLiftAngle);
    mAdvancedEventScopeAdapter.setLiftAngleDegrees(mLiftAngle);
    mBeatScopeAdapter.setLiftAngleDegrees(mLiftAngle);
    UpdateLiveMeasurementDisplay();
    qInfo()<<"Lift Angle Value="<<mLiftAngle;
}
void MainWindow::on_IntegrationTimeComboBox_currentIndexChanged(int index)
{
    Q_UNUSED(index);
    // Hand the selected integration mode/value to the analytics engine.  The
    // combo is disabled during a run so each measurement uses one consistent
    // integration setting from worker startup through completion.
    mAnalytics.setIntegration(CurrentIntegration());
    qInfo()<<"Integration ="<<ui->IntegrationTimeComboBox->currentText();
}

chrono::Integration MainWindow::CurrentIntegration(void) const
{
    chrono::Integration integration;
    integration.auto_target_sd = RATE_SIGMA_TARGET_SD;
    integration.auto_min_window_s = AUTO_MIN_WINDOW_S;

    bool ok = false;
    int optionIndex = ui->IntegrationTimeComboBox->currentData().toInt(&ok);
    if (!ok || optionIndex < 0
        || optionIndex >= static_cast<int>(std::size(IntegrationTimeOptions)))
    {
        optionIndex = 7; // 20 s
    }

    const IntegrationTimeOption& option = IntegrationTimeOptions[optionIndex];
    integration.mode = option.mode;
    integration.value = option.value;
    return integration;
}

qint64 MainWindow::CurrentStabilizationDurationMs(WorkerSessionKind kind) const
{
    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        return 0; // Power reserve includes all elapsed time from Start.
    // Polar P000 is established by the operator immediately before pressing
    // Run.  Applying the ordinary post-Run stabilization delay would allow the
    // cage to rotate away from that visible reference before acquisition even
    // begins.  The Polar tab therefore instructs the user to stabilize first.
    if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar)
        return 0;

    // Stabilization is only meaningful for a physical Live measurement.  The
    // worker has intentionally not started yet when this function is called,
    // so use the requested run kind rather than the current worker-session kind.
    // Playback and Simulation begin immediately, and no selected position also
    // intentionally means no delay.
    if (kind != WorkerSessionKind::Live)
        return 0;

    // ISO 0h begins only after a deliberate one-minute mechanical settling
    // interval. The audio worker and database capture do not exist during this
    // countdown, so settling samples cannot leak into the ISO curve.
    if (mActiveMeasurementRunType == MeasurementRunType::Isochronism
        && mIsochronismWidget)
    {
        return mIsochronismWidget->settlingMilliseconds();
    }

    const QString position = mCurrentWatchPosition.trimmed().toUpper();
    if (position.isEmpty())
        return 0;

    const QComboBox* combo =
        (position == QStringLiteral("DU") || position == QStringLiteral("DD"))
            ? ui->HorizontalStabilizationTimeComboBox
            : ui->VerticalStabilizationTimeComboBox;
    return qMax<qint64>(0, combo->currentData().toLongLong());
}

void MainWindow::UpdateMeasurementTimingControlsEnabled(void)
{
    if (!ui)
        return;

    const bool controlsAvailable =
        mWorkerSessionState == WorkerSessionState::Idle && !mUiRunMode;
    const bool liveMode =
        ui->ModeComboBox->currentText() == ModeStrings[LIVE];

    // Stabilization settings apply only to a physical live input.  Disabling
    // them in Playback and Simulation prevents the UI from implying otherwise.
    const bool stabilizationAvailable = controlsAvailable && liveMode;
    ui->HorizontalStabilizationTimeLabel->setEnabled(stabilizationAvailable);
    ui->HorizontalStabilizationTimeComboBox->setEnabled(stabilizationAvailable);
    ui->VerticalStabilizationTimeLabel->setEnabled(stabilizationAvailable);
    ui->VerticalStabilizationTimeComboBox->setEnabled(stabilizationAvailable);

    // These tests own their stopping policy: ISO has an elapsed target,
    // while Power Reserve listens until its no-beat confirmation completes.
    const bool testOwnsDuration = IsIsochronismTabActive() || IsPowerReserveTabActive();
    ui->OverallMeasurementTimeLabel->setEnabled(
        controlsAvailable && !testOwnsDuration);
    ui->OverallMeasurementTimeComboBox->setEnabled(
        controlsAvailable && !testOwnsDuration);
    ui->OverallMeasurementTimeComboBox->setToolTip(
        IsPowerReserveTabActive()
            ? QStringLiteral("Power Reserve stops after three minutes without credible beats; expected reserve is a comparison only.")
            : (IsIsochronismTabActive()
                ? QStringLiteral("ISO Display uses its Elapsed Target as the measurement duration.")
                : QStringLiteral("Applies to Live, Playback, and Simulation measurements")));
}

qint64 MainWindow::CurrentOverallMeasurementDurationMs(void) const
{
    if (mActiveMeasurementRunType == MeasurementRunType::PowerReserve)
        return 0; // The expected reserve is a comparison, never a deadline.
    if (mActiveMeasurementRunType == MeasurementRunType::Isochronism
        && mIsochronismWidget)
    {
        return qMax<qint64>(1,
            mIsochronismWidget->targetElapsedMilliseconds());
    }
    if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar
        && mTourbillonPolarWidget)
    {
        const auto config = mTourbillonPolarWidget->runConfiguration().model;
        // This nominal duration is used for metadata/UI context only. Polar
        // completion itself is driven by the escapement beat ordinal so a
        // gaining or losing watch remains mechanically phase-correct.
        return qMax<qint64>(1,
            static_cast<qint64>(config.rotationSeconds)
                * static_cast<qint64>(config.rotations) * 1000);
    }
    return qMax<qint64>(1, ui->OverallMeasurementTimeComboBox->currentData().toLongLong());
}

bool MainWindow::MeasurementDataCollectionActive(void) const
{
    if (mMeasurementTimingPhase != MeasurementTimingPhase::Measuring)
        return false;

    // The nominal cage period is not a wall-clock deadline.  Continue feeding
    // Polar analytics until TourbillonPolarModel observes the configured
    // mechanical number of escapement beats and requests completion.
    if (mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar)
        return true;

    // Close the data gate at the exact configured deadline even if the UI
    // timer callback is delayed briefly by painting or database work.
    return !mMeasurementPhaseElapsed.isValid()
        || mOverallMeasurementDurationMs <= 0
        || mMeasurementPhaseElapsed.elapsed() < mOverallMeasurementDurationMs;
}

void MainWindow::SetMeasurementTimerVisible(bool visible)
{
    if (!ui || !ui->MeasurementTimerValueLabel)
        return;

    // Preserve the logical timer state while the quick microphone-gain slider
    // temporarily owns the brand-header row.  Closing the slider restores the
    // timer only when the measurement sequence still wants it visible.
    mMeasurementTimerRequestedVisible = visible;
    const bool shouldBeVisible = visible && !mQuickMicrophoneGainVisible;
    if (ui->MeasurementTimerValueLabel->isVisible() != shouldBeVisible)
        ui->MeasurementTimerValueLabel->setVisible(shouldBeVisible);
}

void MainWindow::ApplyMeasurementTimerStyle(bool stabilizing)
{
    if (!ui || !ui->MeasurementTimerValueLabel)
        return;

    const QColor color = stabilizing
        ? ChronoPulseTheme::accentAmber()
        : ChronoPulseTheme::accentGreen();
    const QString desiredStyle = QStringLiteral("color: %1;")
        .arg(color.name());

    // A stylesheet repolish is noticeably more expensive than changing the
    // timer text. Only do it when the phase or theme actually changes color.
    if (ui->MeasurementTimerValueLabel->styleSheet() != desiredStyle)
        ui->MeasurementTimerValueLabel->setStyleSheet(desiredStyle);
}

void MainWindow::UpdateMeasurementTimerDisplay(qint64 displayMilliseconds,
                                                bool countdown,
                                                bool stabilizing)
{
    if (!ui || !ui->MeasurementTimerValueLabel)
        return;

    const QString displayText = FormatRunTimer(displayMilliseconds, countdown);
    if (ui->MeasurementTimerValueLabel->text() != displayText)
        ui->MeasurementTimerValueLabel->setText(displayText);

    ApplyMeasurementTimerStyle(stabilizing);
    SetMeasurementTimerVisible(true);
}

void MainWindow::StartMeasurementSequence(WorkerSessionKind kind)
{
    Q_ASSERT(kind != WorkerSessionKind::None);
    Q_ASSERT(mMeasurementTimingPhase == MeasurementTimingPhase::Idle);
    Q_ASSERT(mMeasurementTimingKind == WorkerSessionKind::None);
    Q_ASSERT(mUiRunMode);

    // Live may intentionally have no worker yet because its stabilization
    // countdown happens before the microphone is opened.  Playback and
    // Simulation do not stabilize, so their workers must already be running.
    if (kind == WorkerSessionKind::Live)
    {
        Q_ASSERT(mWorkerSessionState == WorkerSessionState::Idle);
        Q_ASSERT(mWorkerSessionKind == WorkerSessionKind::None);
    }
    else
    {
        Q_ASSERT(mWorkerSessionState == WorkerSessionState::Running);
        Q_ASSERT(mWorkerSessionKind == kind);
    }

    mMeasurementTimingKind = kind;
    mStabilizationDurationMs = CurrentStabilizationDurationMs(kind);
    mOverallMeasurementDurationMs = CurrentOverallMeasurementDurationMs();
    mPositionCaptureDurationOverrideMs = -1;

    if (mStabilizationDurationMs > 0)
    {
        mMeasurementTimingPhase = MeasurementTimingPhase::Stabilizing;
        mMeasurementPhaseElapsed.restart();
        UpdateMeasurementTimerDisplay(mStabilizationDurationMs,
                                      true,
                                      true);
        mMeasurementTimingTimer.start();
        UpdateBeatIndicatorState();
        statusBar()->showMessage(
            QStringLiteral("Stabilizing %1 position before measurement")
                .arg(WatchAnalysis::shortPositionName(
                    mCurrentWatchPosition, mPositionNomenclature)),
            3000);
        return;
    }

    BeginTimedMeasurement();
}

void MainWindow::BeginTimedMeasurement(void)
{
    // For Live mode this is the only place that opens the microphone and starts
    // the audio worker.  If stabilization was configured, the countdown has
    // already completed; if it was zero, acquisition starts immediately.
    if (!EnsureMeasurementWorkerRunning())
    {
        qCritical() << "Unable to start the requested measurement worker";
        AudioCloseCheck();
        SetGuiStopMode();
        statusBar()->showMessage(
            QStringLiteral("Unable to start measurement"), 5000);
        return;
    }

    StartMeasurementMonitoring();

    if (!BeginPositionCaptureIfNeeded())
    {
        mMeasurementTimingPhase = MeasurementTimingPhase::Completing;
        UpdateResetButtonEnabled();
        mMeasurementTimingTimer.stop();
        SetMeasurementTimerVisible(false);
        QTimer::singleShot(0, this, [this]() {
            if (mWorkerSessionState == WorkerSessionState::Running)
                StopWorkerSession(true);
        });
        return;
    }

    mMeasurementTimingPhase = MeasurementTimingPhase::Measuring;
    mMeasurementPhaseElapsed.restart();
    UpdateBeatIndicatorState();
    UpdateResetButtonEnabled();
    UpdateMeasurementTimerDisplay(0, false, false);
    mMeasurementTimingTimer.start();
    statusBar()->showMessage(
        mActiveMeasurementRunType == MeasurementRunType::TourbillonPolar
            ? QStringLiteral("Running Tourbillon Polar measurement")
            : QStringLiteral("Running measurement"),
        2500);
}

void MainWindow::UpdateMeasurementTiming(void)
{
    UpdatePowerReserveTiming();
    // Only inspect local state here; Linux service notifications arrive through
    // D-Bus signals. Never issue a blocking reacquisition in this timing path.
    if (mRunSleepInhibitor.isActive())
    {
        std::string sleepError;
        if (!mRunSleepInhibitor.checkHealth(sleepError))
        {
            mRunSleepStatusLabel->setText(
                QStringLiteral("Warning: sleep protection lost"));
            mRunSleepStatusLabel->setToolTip(QString::fromStdString(sleepError));
            mRunSleepStatusLabel->show();
            qWarning() << QString::fromStdString(sleepError);
        }
    }

    const qint64 elapsedMs = mMeasurementPhaseElapsed.isValid()
        ? mMeasurementPhaseElapsed.elapsed()
        : 0;

    if (mMeasurementTimingPhase == MeasurementTimingPhase::Stabilizing)
    {
        // Stabilization is a quiet mechanical settling delay.  No worker,
        // microphone, audio samples, graph updates, WAV writes, or database
        // capture should exist during this phase.
        if (mMeasurementTimingKind != WorkerSessionKind::Live
            || mWorkerSessionState != WorkerSessionState::Idle
            || mWorkerSessionKind != WorkerSessionKind::None)
        {
            qCritical() << "Invalid worker state during Live stabilization";
            if (mWorkerSessionState == WorkerSessionState::Running)
                StopWorkerSession(true);
            else
            {
                AudioCloseCheck();
                SetGuiStopMode();
            }
            return;
        }

        const qint64 remainingMs = mStabilizationDurationMs - elapsedMs;
        if (remainingMs <= 0)
        {
            BeginTimedMeasurement();
            return;
        }

        UpdateMeasurementTimerDisplay(remainingMs,
                                      true,
                                      true);
        return;
    }

    if (mMeasurementTimingPhase != MeasurementTimingPhase::Measuring)
        return;

    if (mWorkerSessionState != WorkerSessionState::Running
        || mWorkerSessionKind != mMeasurementTimingKind)
    {
        // A worker can finish naturally (for example, playback reaches EOF)
        // before the next timer tick.  Its finished handler performs normal
        // cleanup; this guard simply prevents the timing UI from running on.
        StopMeasurementSequence();
        return;
    }

    if (mActiveMeasurementRunType != MeasurementRunType::TourbillonPolar
        && mActiveMeasurementRunType != MeasurementRunType::PowerReserve
        && elapsedMs >= mOverallMeasurementDurationMs)
    {
        // Close the collection gate immediately so neither queued display
        // updates nor audio slices extend the configured measurement period.
        mMeasurementTimingPhase = MeasurementTimingPhase::Completing;
        UpdateResetButtonEnabled();
        mMeasurementTimingTimer.stop();
        SetMeasurementTimerVisible(false);
        if (mPositionCaptureActive && mPositionCaptureElapsed.isValid())
            mPositionCaptureDurationOverrideMs = mOverallMeasurementDurationMs;

        statusBar()->showMessage(QStringLiteral("Measurement time complete; stopping"));
        QTimer::singleShot(0, this, [this]() {
            if (mWorkerSessionState == WorkerSessionState::Running)
                StopWorkerSession(true);
        });
        return;
    }

    UpdateMeasurementTimerDisplay(elapsedMs, false, false);
}

void MainWindow::StopMeasurementSequence(void)
{
    const bool sleepReleased = mRunSleepInhibitor.release();
    if (mRunSleepStatusLabel)
    {
        if (sleepReleased)
            mRunSleepStatusLabel->hide();
        else
        {
            mRunSleepStatusLabel->setText(
                QStringLiteral("Warning: sleep cleanup pending"));
            mRunSleepStatusLabel->setToolTip(QStringLiteral(
                "The operating system did not release the sleep resource. "
                "ChronoPulse retains it for retry on cleanup, the next start, or exit. See the application log."));
            mRunSleepStatusLabel->show();
        }
    }

    if (mMeasurementTimingPhase == MeasurementTimingPhase::Measuring
        || mMeasurementTimingPhase == MeasurementTimingPhase::Completing)
    {
        FreezeCompletedDeviationDisplay();
    }

    if (mPositionCaptureActive
        && mPositionCaptureDurationOverrideMs < 0
        && mPositionCaptureElapsed.isValid()
        && (mMeasurementTimingPhase == MeasurementTimingPhase::Measuring
            || mMeasurementTimingPhase == MeasurementTimingPhase::Completing))
    {
        mPositionCaptureDurationOverrideMs = mPositionCaptureElapsed.elapsed();
    }

    mMeasurementTimingTimer.stop();
    mMeasurementPhaseElapsed.invalidate();
    mMeasurementTimingPhase = MeasurementTimingPhase::Idle;
    mMeasurementTimingKind = WorkerSessionKind::None;
    UpdateBeatIndicatorState();
    mStabilizationDurationMs = 0;
    mOverallMeasurementDurationMs = 0;
    UpdateResetButtonEnabled();
    if (ui)
        SetMeasurementTimerVisible(false);
}

void MainWindow::on_StreamGainHorizontalSlider_sliderMoved(int position)
{
    Q_UNUSED(position);
    // valueChanged() handles mouse, keyboard, wheel, and programmatic changes.
}

void MainWindow::on_StreamGainHorizontalSlider_valueChanged(int position)
{
    Q_UNUSED(position);
    UpdateGainLevelLabels();

    const int range = ui->StreamGainHorizontalSlider->maximum()
        - ui->StreamGainHorizontalSlider->minimum();
    const float gain = range > 0
        ? static_cast<float>(ui->StreamGainHorizontalSlider->value()
                             - ui->StreamGainHorizontalSlider->minimum())
            / static_cast<float>(range)
        : 0.0f;
    emit LocalSetAudioInputGain(std::clamp(gain, 0.0f, 1.0f));
}

void MainWindow::on_MonitorModeComboBox_currentIndexChanged(int index)
{
    AudioOutputMode mode = AudioOutputMode::None;
    if (index >= 0)
    {
        const int storedMode = ui->MonitorModeComboBox->itemData(index).toInt();
        const AudioOutputMode requested =
            static_cast<AudioOutputMode>(storedMode);
        if (requested == AudioOutputMode::Monitor
            || requested == AudioOutputMode::BeatTone)
            mode = requested;
    }

    if (mode != AudioOutputMode::None
        && ui->OutputDeviceComboBox->currentIndex() < 0)
    {
        const QSignalBlocker blocker(ui->MonitorModeComboBox);
        ui->MonitorModeComboBox->setCurrentIndex(0);
        mode = AudioOutputMode::None;
    }

    emit LocalSetAudioOutputMode(mode);
    UpdateMonitorLogoToolTip();
}

void MainWindow::on_OutputGainHorizontalSlider_valueChanged(int position)
{
    Q_UNUSED(position);
    UpdateGainLevelLabels();
    const int range = ui->OutputGainHorizontalSlider->maximum()
        - ui->OutputGainHorizontalSlider->minimum();
    const float gain = range > 0
        ? static_cast<float>(ui->OutputGainHorizontalSlider->value()
                             - ui->OutputGainHorizontalSlider->minimum())
            / static_cast<float>(range)
        : 0.0f;
    emit LocalSetAudioOutputGain(std::clamp(gain, 0.0f, 1.0f));
}

void MainWindow::on_OutputDeviceComboBox_currentIndexChanged(int index)
{
    if (index < 0)
        return;

    const QAudioDevice device =
        ui->OutputDeviceComboBox->itemData(index).value<QAudioDevice>();
    mPreferredAudioOutputName = device.description();
    SavePersistentUiSetting(QStringLiteral("audio_monitor_output_name"),
                            mPreferredAudioOutputName);
    emit LocalSetAudioOutputDevice(device);
}

void MainWindow::on_StartPushButton_clicked()
{
    if (mAudioCalibrationController
        && mAudioCalibrationController->isRunning()) {
        statusBar()->showMessage(
            QStringLiteral("Finish or cancel sound-card calibration before starting a measurement."),
            3500);
        return;
    }

    if (mWorkerShutdownFailed) {
        QMessageBox::critical(
            this,
            QStringLiteral("Restart Required"),
            QStringLiteral("A previous audio worker was isolated because the operating-system audio backend did not stop. "
                           "Close and reopen ChronoPulse before starting another session."));
        return;
    }

    if (mMeasurementTimingPhase == MeasurementTimingPhase::Stabilizing
        && mWorkerSessionState == WorkerSessionState::Idle)
    {
        // During stabilization there is intentionally no worker to stop.  The
        // Run/Pause button therefore cancels the pending Live start directly.
        CancelPendingMeasurementStart();
        return;
    }

    if (mWorkerSessionState == WorkerSessionState::Running) {
        StopWorkerSession(true);
        return;
    }

    // StopWorkerSession() completes normal ownership cleanup or isolates a
    // stuck backend before returning.  A GUI click can therefore only observe
    // Idle or Running; Stopping would indicate a programming error.
    Q_ASSERT(mWorkerSessionState == WorkerSessionState::Idle);

    if (IsTourbillonPolarTabActive()
        && mTourbillonPolarWidget
        && mTourbillonPolarWidget->isShowingHistoricalRun())
    {
        QMessageBox::information(
            this,
            QStringLiteral("Historical Tourbillon Polar Result"),
            QStringLiteral(
                "A stored Tourbillon Polar run is currently displayed. "
                "Choose Return to Live Setup before starting a new measurement."));
        return;
    }

    if (mPowerReserveWidget && (mPowerReserveWidget->controller()->saving()
        || !mPowerReserveWidget->controller()->saveError().isEmpty()))
    {
        QMessageBox::information(this, QStringLiteral("Power Reserve Save Pending"),
            QStringLiteral("Finish saving the previous Power Reserve test before starting another run. "
                "If saving failed, choose Retry Save in Power Reserve."));
        return;
    }

    // The tab from which Run is initiated selects the run contract. This is
    // only a request until PrepareMeasurementRun() succeeds; once prepared the
    // active type is latched and subsequent tab changes are display-only.
    mRequestedMeasurementRunType = IsTourbillonPolarTabActive()
        ? MeasurementRunType::TourbillonPolar
        : (IsIsochronismTabActive()
               ? MeasurementRunType::Isochronism
               : (IsPowerReserveTabActive() ? MeasurementRunType::PowerReserve : MeasurementRunType::Normal));

    if (mRequestedMeasurementRunType == MeasurementRunType::PowerReserve && !ValidatePowerReserveStart())
    {
        mRequestedMeasurementRunType = MeasurementRunType::Normal;
        return;
    }

    if (mRequestedMeasurementRunType == MeasurementRunType::TourbillonPolar
        && !ValidateTourbillonPolarStart())
    {
        mRequestedMeasurementRunType = MeasurementRunType::Normal;
        return;
    }
    if (mRequestedMeasurementRunType == MeasurementRunType::Isochronism
        && !ValidateIsochronismStart())
    {
        mRequestedMeasurementRunType = MeasurementRunType::Normal;
        return;
    }

    if (ui->ModeComboBox->currentText() == ModeStrings[LIVE]) {
        LiveStart();
    } else if (ui->ModeComboBox->currentText() == ModeStrings[PLAYBACK]) {
        PlaybackStart();
    } else if (ui->ModeComboBox->currentText() == ModeStrings[SIM]) {
        SimStart();
    }
}
void MainWindow::on_InputDeviceComboBox_currentIndexChanged(int index)
{
    if (mAudioCalibrationController
        && mAudioCalibrationController->isRunning())
    {
        mAudioCalibrationController->cancelBecause(QStringLiteral(
            "Input device selection changed; calibration was canceled."));
        return;
    }
    if (mInputDeviceSelectionLocked) {
        int lockedIndex = -1;
        for (int i = 0; i < ui->InputDeviceComboBox->count(); ++i) {
            const QAudioDevice device =
                ui->InputDeviceComboBox->itemData(i).value<QAudioDevice>();
            const bool sameDevice =
                (!device.isNull() && !mLockedInputDevice.isNull()
                 && ((!device.id().isEmpty()
                      && !mLockedInputDevice.id().isEmpty()
                      && device.id() == mLockedInputDevice.id())
                     || ((device.id().isEmpty()
                          || mLockedInputDevice.id().isEmpty())
                         && device.description()
                            == mLockedInputDevice.description())))
                || (device.isNull() && mLockedInputDevice.isNull());
            if (sameDevice) {
                lockedIndex = i;
                break;
            }
        }

        if (index != lockedIndex) {
            const QSignalBlocker blocker(ui->InputDeviceComboBox);
            ui->InputDeviceComboBox->setCurrentIndex(lockedIndex);
            statusBar()->showMessage(
                QStringLiteral(
                    "The input device remains fixed until the current run stops."),
                3000);
        }
        return;
    }

    ApplyInputDeviceSelection(index);
}

void MainWindow::ApplyInputDeviceSelection(int index)
{
    Q_UNUSED(index);

    const QAudioDevice inputDevice =
        ui->InputDeviceComboBox->currentData().value<QAudioDevice>();
    PopulateSampleRates(ui->SampleRatesComboBox, inputDevice);

    // Selecting an input binds its operating-system controls and reads their
    // current values. Normally this is observational. The macOS CM108
    // (0D8C:013C) is intentionally different: binding disables and verifies
    // its device-side UAC1 AGC so it cannot boost the signal before capture.
    BindSelectedMicrophoneControls();
    RefreshAudioCalibrationSelection();
}
void MainWindow::on_SampleRatesComboBox_currentIndexChanged(int index)
{
    if (mAudioCalibrationController
        && mAudioCalibrationController->isRunning())
    {
        mAudioCalibrationController->cancelBecause(QStringLiteral(
            "Sample-rate selection changed; calibration was canceled."));
        return;
    }

    if (index < 0)
        return;

    bool ok = false;
    const int sampleRate = ui->SampleRatesComboBox->itemData(index).toInt(&ok);
    if (!ok || sampleRate <= 0)
        return;

    mCurrentSamplesPerSecond = sampleRate;
    qInfo() << "Sample Rate is" << mCurrentSamplesPerSecond << "Index" << index;
    RefreshAudioCalibrationSelection();
}
/************************************************************************************/
/* Cross-platform microphone-control callbacks                                     */
/************************************************************************************/
void MainWindow::MicrophoneControlInit(void)
{
    SetMicrophoneCallbackContext(this);

    // Backend callbacks may originate on CoreAudio or Windows system threads.
    // Queued connections guarantee that all UI work runs on the GUI thread.
    connect(this, &MainWindow::MicrophoneGainChanged,
            this, &MainWindow::on_MicrophoneGainChanged,
            Qt::QueuedConnection);
    connect(this, &MainWindow::MicrophoneAgcStatusChanged,
            this, &MainWindow::on_MicrophoneAgcStatusChanged,
            Qt::QueuedConnection);
    connect(this, &MainWindow::MicrophoneEnhancementsStatusChanged,
            this, &MainWindow::on_MicrophoneEnhancementsStatusChanged,
            Qt::QueuedConnection);
}

void MainWindow::on_MicrophoneGainChanged(float gain)
{
    const float actualGain = std::clamp(gain, 0.0f, 1.0f);
    const int maximum = ui->MicrophoneGainHorizontalSlider->maximum();
    const float displayedGain = maximum > 0
        ? static_cast<float>(ui->MicrophoneGainHorizontalSlider->value())
            / static_cast<float>(maximum)
        : actualGain;

    // CoreAudio can quantize a requested scalar to a nearby hardware step.
    // Ignore that small read-back difference so a user-selected 75.0% remains
    // 75.0% in the UI and persistent settings. Larger changes are treated as
    // genuine external hardware changes.
    if (std::fabs(actualGain - displayedGain)
        <= MICROPHONE_GAIN_READBACK_TOLERANCE)
    {
        return;
    }

    const QSignalBlocker blocker(ui->MicrophoneGainHorizontalSlider);
    ui->MicrophoneGainHorizontalSlider->setSliderPosition(
        qRound(actualGain * maximum));
    UpdateGainLevelLabels();
    SavePersistentUiSetting(
        QStringLiteral("input_microphone_gain"),
        QString::number(actualGain, 'g', 10));
    qDebug() << "Microphone hardware gain changed externally to"
             << actualGain
             << '(' << actualGain * 100.0f << "%)";
}

void MainWindow::on_MicrophoneAgcStatusChanged(bool enabled)
{
    const QSignalBlocker blocker(ui->MicrophoneAgcCheckBox);
    ui->MicrophoneAgcCheckBox->setChecked(enabled);
    qDebug() << "Microphone AGC changed to"
             << (enabled ? "Enabled" : "Disabled");
}

void MainWindow::on_MicrophoneEnhancementsStatusChanged(bool enabled)
{
    SetMicrophoneEnhancementsUiState(enabled);
    qDebug() << "Microphone enhancements changed to"
             << (enabled ? "Enabled" : "Disabled");
}

#if defined(Q_OS_APPLE)
void MainWindow::AppleCheckMicrophoneAccess(void)
{
    QMicrophonePermission micPermission;
    switch (qApp->checkPermission(micPermission)) {
    case Qt::PermissionStatus::Undetermined:
        qApp->requestPermission(micPermission, [](const QPermission &permission) {
            if (permission.status() == Qt::PermissionStatus::Granted)
                qInfo() << "Microphone permission granted";
            else
                qInfo() << "Microphone permission denied by the operating system";
        });
        break;
    case Qt::PermissionStatus::Granted:
        qInfo() << "Microphone permission granted";
        break;
    case Qt::PermissionStatus::Denied:
        qInfo() << "Microphone permission denied";
        break;
    }
}
#endif

/************************************************************************************/
/* END                                                                              */
/************************************************************************************/

void MainWindow::on_MicrophoneGainHorizontalSlider_valueChanged(int position)
{
    UpdateGainLevelLabels();

    if (!MicrophoneHasGain())
        return;

    const int maximum = ui->MicrophoneGainHorizontalSlider->maximum();
    const float gain = maximum > 0
        ? std::clamp(static_cast<float>(position) / maximum, 0.0f, 1.0f)
        : 0.0f;

    if (!SetGain(gain)) {
        qWarning() << "Could not set microphone gain to" << gain;
        const float actualGain = GetGain();
        if (actualGain >= 0.0f)
            on_MicrophoneGainChanged(actualGain);
        return;
    }

    qInfo() << "Microphone gain set to" << gain;
}

void MainWindow::on_MicrophoneAgcCheckBox_checkStateChanged(
    const Qt::CheckState &state)
{
    if (!MicrophoneHasAGC())
        return;

    const bool enabled = state == Qt::Checked;
    if (!SetMicrophoneAGC(enabled)) {
        qWarning() << "Could not set microphone AGC to" << enabled;
        const QSignalBlocker blocker(ui->MicrophoneAgcCheckBox);
        ui->MicrophoneAgcCheckBox->setChecked(GetMicrophoneAGC());
        return;
    }

    qInfo() << "Microphone AGC set to" << enabled;
}

void MainWindow::on_MicrophoneEnhancementsCheckBox_checkStateChanged(
    const Qt::CheckState &state)
{
    if (!ui->MicrophoneEnhancementsCheckBox->isVisible()
        || !MicrophoneHasEnhancements())
    {
        return;
    }

    const bool enabled = state == Qt::Checked;
    if (!SetMicrophoneEnhancements(enabled)) {
        qWarning() << "Could not set microphone enhancements to" << enabled;
        SetMicrophoneEnhancementsUiState(GetMicrophoneEnhancements());
        return;
    }

    qInfo() << "Microphone enhancements set to" << enabled;
}

void MainWindow::on_MicrophoneEnhancementsModeComboBox_currentIndexChanged(
    int index)
{
    Q_UNUSED(index);

    if (!ui->MicrophoneEnhancementsModeComboBox->isVisible()
        || !MicrophoneHasEnhancements())
    {
        return;
    }

    const bool enabled =
        ui->MicrophoneEnhancementsModeComboBox->currentData().toBool();
    if (!SetMicrophoneEnhancements(enabled)) {
        qWarning() << "Could not set Windows audio enhancements mode to"
                   << (enabled ? "Use Windows device effects" : "Off");
        SetMicrophoneEnhancementsUiState(GetMicrophoneEnhancements());
        return;
    }

    qInfo() << "Windows audio enhancements mode set to"
            << (enabled ? "Use Windows device effects" : "Off");
}
