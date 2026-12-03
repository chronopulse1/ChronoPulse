#ifndef MAINWINDOW_H
#define MAINWINDOW_H
#include <QtGlobal>
#include <QDir>
#include <QDateTime>
#include <QMainWindow>
#include <QComboBox>
#include <QAudioDevice>
#include <QTimer>
#include <QElapsedTimer>
#include <QPointer>
#include <QHash>
#include <QSize>
#include <QVector>
#include <QList>
#include <QThread>
#include <memory>
#include <deque>

#include "qcustomplot.h"
#include "AudioWorker.h"
#include "ElectricalNoiseFilter.h"
#include "PlaybackWorker.h"
#include "SimWorker.h"
#include "WavStreamWriter.h"
#include "RecordingCalibrationSidecar.h"
#include "Timegrapher.h"
#include "SoundScopeRenderer.h"
#include "ChronoAnalytics.h"
#include "MovementType.h"
#include "TgwSynth.h"
#include "WatchDatabase.h"
#include "EventScopeTicker.h"
#include "BeatScopeTimegrapherAdapter.h"
#include "BeatScopeQImageWidget.h"
#include "AdvancedEventScopeTimegrapherAdapter.h"
#include "AdvancedEventScopeQImageWidget.h"
#include "SignalScopeTimegrapherFourQImageAdapter.h"
#include "PositionPresentation.h"
#include "SystemSleepInhibitor.h"
#include "PowerReserve/PowerReserveRecordAccessState.h"

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

#define AUDIO_OUTPUT 0
#define DEBUG_OUTPUT 0

class QButtonGroup;
class QResizeEvent;
class QEvent;
class QAbstractButton;
class QLabel;
class QPushButton;
class QCheckBox;
class QSpinBox;
class QWidget;
class QTabWidget;
class WatchRecordsWidget;
class RadarDisplayWidget;
class RegPinsWidget;
class DialPositionTraceWidget;
class TotalTraceWidget;
class TourbillonPolarWidget;
class IsochronismWidget;
class PowerReserveWidget;
class PlaybackCalibrationWidget;
class AudioCalibrationWidget;
class AudioCalibrationController;
class VisibleTabsSettingsWidget;

struct TimegrapherContextDeleter
{
    void operator()(tg_context_t *context) const noexcept
    {
        if (context)
            tg_destroy(context);
    }
};

// RatePlot tic/toc diagram-feed state only. Rate / beat error / amplitude are
// produced by ChronoAnalytics (mAnalytics), not here.
typedef struct
{
 QVector<double>      xTic;
 QVector<double>      xToc;
 QVector<double>      yTic;
 QVector<double>      yToc;
 bool                 HaveStartTime;
 bool                 HaveZeroOffset;
 double               StartTime;
 double               ZeroOffsetValue;
 int                  MaxTicTocDataPoints;
 int                  sweepHead;          // per-event write position
 int                  BPH;
 bool                 BPH_Valid;
 int                  WatchHertz;
} TRateErrorEvents;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    MainWindow(QWidget *parent = nullptr);
    ~MainWindow();
    void DeferredInit(void);

private slots:
    void on_RescanPushButton_clicked();
    void on_ResetGainDefaultsPushButton_clicked();
    void on_StreamGainHorizontalSlider_sliderMoved(int position);
    void on_StreamGainHorizontalSlider_valueChanged(int position);
    void on_StartPushButton_clicked();
    void on_InputDeviceComboBox_currentIndexChanged(int index);
    void on_SampleRatesComboBox_currentIndexChanged(int index);
    void on_LiftAngleSpinBox_valueChanged(int arg1);
    void on_IntegrationTimeComboBox_currentIndexChanged(int index);
    void on_ModeComboBox_currentTextChanged(const QString &arg1);
    void on_ShowDatabaseLocationPushButton_clicked();
    void on_ThemeComboBox_currentIndexChanged(int index);
    void HandlePositionButtonSelected(QAbstractButton* button);
    void SuspendContinuousIntegrationForSignalLoss();
    void CheckForNoData();   // no-data watchdog (no A/C events arriving)
    void on_MicrophoneGainHorizontalSlider_valueChanged(int position);
    void on_MicrophoneAgcCheckBox_checkStateChanged(const Qt::CheckState &arg1);
    void on_MicrophoneEnhancementsCheckBox_checkStateChanged(const Qt::CheckState &arg1);
    void on_MicrophoneEnhancementsModeComboBox_currentIndexChanged(int index);
    void on_MonitorModeComboBox_currentIndexChanged(int index);
    void on_OutputGainHorizontalSlider_valueChanged(int position);
    void on_OutputDeviceComboBox_currentIndexChanged(int index);

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

public slots:
    void on_MicrophoneGainChanged(float gain);
    void on_MicrophoneAgcStatusChanged(bool enabled);
    void on_MicrophoneEnhancementsStatusChanged(bool enabled);

signals:
    void LocalSetAudioInputGain(float gain);
    void LocalSetAudioOutputMode(AudioOutputMode mode);
    void LocalSetAudioOutputGain(float gain);
    void LocalSetAudioOutputDevice(const QAudioDevice &device);
    void LocalScheduleBeatTone(double absoluteSampleIndex, double sourceSampleRate);
    void WatchPositionChanged(const QString& position, int positionMode);
    void MicrophoneGainChanged(float gain);
    void MicrophoneAgcStatusChanged(bool enabled);
    void MicrophoneEnhancementsStatusChanged(bool enabled);

private:
    enum class WorkerSessionState
    {
        Idle,
        Running,
        Stopping
    };

    enum class WorkerSessionKind
    {
        None,
        Live,
        Playback,
        Simulation
    };

    enum class MeasurementTimingPhase
    {
        Idle,
        Stabilizing,
        Measuring,
        Completing
    };

    // The tab from which Run is initiated selects the measurement contract.
    // This value is latched for the complete worker session; changing display
    // tabs while running never changes how samples are accumulated.
    enum class MeasurementRunType
    {
        Normal,
        TourbillonPolar,
        Isochronism,
        PowerReserve
    };

    enum class BeatIndicatorState
    {
        Stopped,
        Stabilizing,
        WaitingForLock,
        Locked
    };

    enum class HeaderMeasurementSetting
    {
        Bph,
        LiftAngle
    };

    // Startup state for the Deviation display. Measurement validity and visual
    // presentation are deliberately separate: incomplete integration-window
    // results are rejected, while complete results may be accumulated briefly
    // before the first histogram is shown so that it has useful substance.
    enum class DeviationStartupPhase
    {
        WaitingForCompleteMeasurement,
        CollectingInitialSamples,
        Live
    };

    // Every condition that invalidates a measurement run must restart the
    // analytics, database staging, live traces, sampling gates, and timer as
    // one epoch. Keeping the reason explicit makes automatic-reset behavior
    // auditable and prevents future call sites from resetting only one layer.
    enum class MeasurementEpochResetReason
    {
        UserRequest,
        ExtendedSignalLoss,
        AudioDiscontinuity,
        MaterialBphChange
    };

    // Persistent QCustomPlot objects for one Deviation histogram. The plot owns
    // these objects; MainWindow keeps non-owning pointers so refreshes update
    // data and geometry instead of allocating and deleting every frame.
    struct DeviationPlotItems
    {
        QCustomPlot* plot = nullptr;
        QCPBars* barsIn = nullptr;
        QCPBars* barsOut = nullptr;
        QCPItemLine* meanLine = nullptr;
        QCPItemLine* currentLine = nullptr;
        QCPItemText* minLabel = nullptr;
        QCPItemText* maxLabel = nullptr;
        QCPItemText* currentLabel = nullptr;
        QCPItemText* sigmaChip = nullptr;
        QCPItemText* averageLabel = nullptr;

        // Live-axis hysteresis. The range expands immediately when a new
        // extreme no longer fits, but it does not contract on every small
        // change. This keeps the histogram visually steady while readings are
        // still settling.
        bool hasDisplayRange = false;
        double displayRangeLower = 0.0;
        double displayRangeUpper = 0.0;
        bool hasShrinkCandidate = false;
        double shrinkCandidateLower = 0.0;
        double shrinkCandidateUpper = 0.0;
        QElapsedTimer shrinkCandidateElapsed;
    };

    void    InputDevicesChanged(void);
    void    StartAudioThread(void);
    void    BindSelectedMicrophoneControls(void);
    void    RestoreMicrophoneEnhancementsAfterAutomaticRebind(bool enabled);
    void    EnforceLiveMicrophoneProcessingPolicy(void);
    QString MicrophoneEnhancementsToolTip(bool hasEnhancements) const;
    void    LogMicrophoneEnhancementsDiagnostics(const QString& context);
    bool    MicrophoneEnhancementsUiRequestsEffects(void) const;
    void    SetMicrophoneEnhancementsUiAvailable(
                bool available,
                const QString& toolTip);
    void    SetMicrophoneEnhancementsUiState(bool enabled);
    void    ApplyInputDeviceSelection(int index);
    void    UpdateGainLevelLabels(void);
    void    InitializeLiveControlSubTabs(void);
    void    InitializeInputDeviceSubTabs(void);
    void    LoadPlaybackCalibrationForRecording(const QString& recordingPath);
    void    UpdatePlaybackCalibrationUi(void);
    void    CreateLiveRecordingCalibrationSidecar(const QString& recordingPath);
    void    FinalizeLiveRecordingCalibrationSidecar(void);
    void    RefreshAudioCalibrationSelection(void);
    void    UpdateAudioCalibrationHostState(void);
    double  EffectiveSampleRate(void) const;
    void    QueueBeatIndicator(double absoluteSampleIndex);
    void    ProcessBeatIndicatorQueue(void);
    void    ResetBeatIndicator(void);
    void    SetBeatIndicatorState(BeatIndicatorState state);
    void    UpdateBeatIndicatorState(void);
    void    SetBeatLedBright(bool bright);

    // Resizable-window lifecycle. Absolute-positioned pages use the exact
    // MainWindow.ui baseline plus growth beyond 1280 x 750. Pages that install
    // their own layouts, such as Deviation and Watch Records, remain layout-owned.
    void    ApplyResizableGeometry(void);
    QSize   ResizeGrowth(void) const;
    void    ResizeOuterShell(const QSize& growth);
    void    ResizeFullPageScopes(const QSize& growth);
    void    ResizeRateScopePage(const QSize& growth);
    void    ResizeEventScopePage(const QSize& growth);
    void    ResizeEventScopeControls(const QSize& growth);
    void    ResizeSetupPage(const QSize& growth);
    void    ResizeSoundScopePage(const QSize& growth);

    void    Reset(void);
    void    ResetRunningMeasurement(void);
    bool    RestartMeasurementEpoch(MeasurementEpochResetReason reason,
                                    bool discardUnreadSamples,
                                    QString* errorMessage);
    bool    ContinuePowerReserveAfterBphChange(int bph);
    void    StopAfterMeasurementEpochRestartFailure(
                MeasurementEpochResetReason reason,
                const QString& errorMessage);
    void    UpdateResetButtonEnabled(void);
    void    PurgeHistory(void);
    void    RescaleValueAxisToVisible(QCustomPlot *plot, double padFraction = 0.05);
    void    InitializeCombinedScope(void);
    QList<QCustomPlot*> RateScopePlots(void) const;
    QList<QCustomPlot*> EventScopePlots(void) const;
    void    CreateGraphs(void);
    void    CreateDectectors(void);
    void    DeleteDectectors(void);
    void    LoadAudioDevices(void);
    void    RefreshAudioDevices(bool preserveIdleInputSelection);
    void    StartPlaybackThread(const QString &FileName);
    void    StartSimThread(tgw_synth_config_t cfg);
    void    BeginWorkerSession(WorkerSessionKind kind);
    bool    PrepareMeasurementRun(void);
    bool    EnsureMeasurementWorkerRunning(void);
    void    StartMeasurementMonitoring(void);
    void    CancelPendingMeasurementStart(void);
    void    StopWorkerSession(bool updateUi);
    void    AbandonWorkerSession(quint64 generation, QThread *thread, bool updateUi);
    void    FinishWorkerSession(quint64 generation, QThread *thread);
    void    ConnectWorkerThreadFinished(QThread *thread, quint64 generation);
    bool    IsCurrentWorkerSignal(quint64 generation,
                                  const TMasterAudioDataRaw *buffer) const;
    void    HandleAudioInputDoneInternalError(quint64 generation);
    void    SweepWrite(QVector<double>& yActive,QVector<double>& yOther, int slot, double y);
    void    RatePlotClear(void);
    void    ExportRateScopeImage(void);
    void    ExportEventScopeImage(void);
    void    ExportCombinedScopeImage(void);
    void    ExportBeatScopeImage(void);
    void    ExportSoundScopeImage(void);
    void    ExportSignalScopeImage(void);
    void    ExportDeviationImage(void);
    void    AddVerticalMarker(QCustomPlot *Plot, double x, double height,
                              const QColor outercolor, const QColor innercolor,
                              const QString& themeRole = QString());
    void    AddHorizontalMarkerOutward(QCustomPlot *Plot, double xLeft, double xRight,
                                       double Height, const QColor Color,
                                       const QString& themeRole = QString());
    void    AddHorizontalMarkerInward(QCustomPlot *Plot, double xLeft, double xRight,
                                      double Length, double Height, const QColor Color,
                                      const QString& themeRole = QString());
    void    AddText(QCustomPlot *Plot, double x, double height, QString text,
                    const QColor color, Qt::Alignment alignment,
                    const QString& themeRole = QString());
    void    RemoveMarkersAndText(QCustomPlot *Plot, double rangeMin,double rangeMax);
    bool    OpenFile(const QString &FileName);
    void    HandleInputData(TMasterAudioDataRaw *SharedDataPtr);
    void    CreateEvents(void);
    void    EventsReset(void);
    double  WrapInToRange(double number, double lower_bound, double upper_bound);
    bool    RecordSessionCheck(void);
    void    AudioCloseCheck(void);
    void    HandleWavWriteFailure(void);
    double  Amplitude(double LiftAngle,double T1,double BPH);
    void    ProcessSamples(TMasterAudioDataRaw *SharedDataPtr);
    bool    ResetAfterAudioDiscontinuity(quint64 droppedSamples);
    void    PopulateSampleRates(QComboBox *comboBox, const QAudioDevice &device);
    void    PopulateSimSampleRates(QComboBox *comboBox);
    void    A_Event(double A_EventTime,bool haveValidBPH, double BPH);
    void    C_Event(double C_EventTime,bool haveValidBPH, double BPH);
    void    ComputeRateError(double A_EventTime,bool haveValidBPH, double BPH);
    void    UpdateLiveMeasurementDisplay(void);
    // Deviation tab: live cumulative display plus stored per-position viewing.
    void    InitializeDeviationDisplay(void);
    // Rebuild the Deviation selector from the same centralized position-set
    // definition used by the right rail, Radar Display, Reg Pins, and traces.
    // This prevents positions outside the active 3/5/6/10-position set from
    // appearing after the user changes the set.
    void    RefreshDeviationPositionChoices(void);
    void    SetDeviationActiveWatch(qint64 watchId, const QString& description);
    void    SetDeviationPreferredPosition(const QString& position);
    // At normal-run start, mirror the immutable right-rail position into the
    // Deviation selector. Polar uses a separate cage-angle storage contract.
    void    SynchronizeDeviationForRunStart(void);
    void    RefreshStoredDeviationDisplay(void);
    void    ClearStoredDeviationDisplay(const QString& message);
    void    UpdateDeviationDisplay(void);
    void    FreezeCompletedDeviationDisplay(void);
    void    ResetDeviationCollectionGate(void);
    void    InvalidateDeviationCollectionGate(void);
    bool    IsCompleteDeviationMeasurement(const chrono::Result& result) const;
    void    RecordCompleteDeviationMeasurement(const chrono::Result& result);
    void    InitializeDeviationPlotItems(QCustomPlot* plot,
                                         DeviationPlotItems& items);
    void    SetDeviationPlotItemsVisible(DeviationPlotItems& items, bool visible);
    void    ResetDeviationPlotRange(DeviationPlotItems& items);
    QCPRange ResolveDeviationPlotRange(DeviationPlotItems& items,
                                       const QCPRange& desiredRange,
                                       bool useLiveHysteresis);
    void    DrawDeviationPanel(QCustomPlot* plot, DeviationPlotItems& items,
                               const chrono::DeviationStats& d,
                               const QString& title, const QString& unit,
                               int valueDecimals, int sigmaDecimals,
                               const QColor& currentColor,
                               bool displayReady,
                               bool useLiveHysteresis);
    void    SetLiveMeasurementLabelText(const QString& objectName, const QString& text);
    void    UpdateHeaderBphDisplay(void);

    // Trust indicators (per-reading confidence badges). TrustState is the
    // display verdict; the *State functions are pure logic over a chrono::Result
    // plus the no-data state, following the agreed badge logic. ApplyTrustBadge
    // styles one pill QLabel for a given state.
    enum class TrustState { None, Warming, Loose, Bad, Good };
    TrustState RateTrustState(const chrono::Result& r, bool noData) const;
    TrustState AmplitudeTrustState(const chrono::Result& r, bool noData) const;
    TrustState BeatErrorTrustState(const chrono::Result& r, bool noData) const;
    // Last shown state per metric, for badge hysteresis (stops green<->amber
    // flicker when sigma sits right on a threshold). mutable: the *State queries
    // are const but must remember what they last reported.
    mutable TrustState mLastRateState = TrustState::None;
    mutable TrustState mLastAmpState  = TrustState::None;
    void    ApplyTrustBadge(const QString& objectName, TrustState state);
    QString RateTrustHint(TrustState state, const chrono::Result& r) const;
    QString AmplitudeTrustHint(TrustState state, const chrono::Result& r) const;
    QString BeatErrorTrustHint(TrustState state, const chrono::Result& r) const;
    void    ApplyTrustHintToMeasurement(const QString& valueLabelObjectName,
                                        const QString& badgeObjectName,
                                        const QString& hint);
    void    InitializeRightRailAndPositionControls(void);
    bool    PositionControlsLocked(void) const;
    void    UpdatePositionControlsEnabled(void);
    void    UpdatePositionSetVisibility(void);
    void    SetPositionSetMode(int positionMode);
    void    SetPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature);
    void    UpdatePositionPresentation(void);
    void    LoadBPH(void);
    void    LoadSimBPH(void);
    void    LoadSimArchetype(void);
    void    LoadMode(void);
    void    LoadIntegrationTimes(void);
    void    LoadMeasurementTimingOptions(void);
    // First-run initialization and the per-tab buttons share these defaults.
    // Normal widget signals apply runtime changes and save existing preferences.
    void    RestoreAnalysisParameterDefaults(void);
    void    RestoreSimulationParameterDefaults(void);
    void    RestoreMiscParameterDefaults(void);
    chrono::Integration CurrentIntegration(void) const;
    qint64  CurrentStabilizationDurationMs(WorkerSessionKind kind) const;
    qint64  CurrentOverallMeasurementDurationMs(void) const;
    void    UpdateMeasurementTimingControlsEnabled(void);
    void    StartMeasurementSequence(WorkerSessionKind kind);
    void    BeginTimedMeasurement(void);
    void    UpdateMeasurementTiming(void);
    void    StopMeasurementSequence(void);
    bool    MeasurementDataCollectionActive(void) const;
    void    UpdateMeasurementTimerDisplay(qint64 displayMilliseconds,
                                          bool countdown,
                                          bool stabilizing);
    void    ApplyMeasurementTimerStyle(bool stabilizing);
    void    SetMeasurementTimerVisible(bool visible);
    void    SetGuiRunMode(void);
    void    SetGuiStoppingMode(void);
    void    SetGuiStopMode(void);
    void    LiveStart(void);
    void    PlaybackStart(void);
    void    SimStart(void);
    void    ConfigureSoundScope(void);
    void    UpdateSoundScopeSynchronization(bool haveSync, int detectedBph);
    void    ConfigureBeatScope(void);
    void    BeatScopeConsumeResults(BeatScopeTimegrapherAdapter& adapter,
                                     BeatScopeDisplayData& display,
                                     BeatScopeQImageWidget* widget,
                                     const tg_result_t& result);
    void    ConfigureAdvancedEventScope(void);
    void    ResetAdvancedEventScope(void);
    void    ConfigureAdvancedEventScopeTheme(void);
    void    AdvancedEventScopeConsumeResults(
               AdvancedEventScope::TimegrapherAdapter& adapter,
               AdvancedEventScope::DisplayData& display,
               AdvancedEventScope::Scope1QImageWidget* scope1Widget,
               AdvancedEventScope::Scope2QImageWidget* scope2Widget,
              const tg_result_t& result);
    void    ConfigureSignalScopes(void);
    void    ConfigureBrandHeaderAndMeasurementIcons(void);
    void    SetQuickMicrophoneGainVisible(bool visible);
    void    SynchronizeQuickMicrophoneGainSlider(void);
    void    ShowHeaderMeasurementSettingPopup(HeaderMeasurementSetting setting);
    void    ApplyHeaderMeasurementSetting(HeaderMeasurementSetting setting,
                                          int value);
    void    CycleAudioOutputModeFromLogo(void);
    void    UpdateMonitorLogoToolTip(void);
    AudioOutputMode CurrentAudioOutputMode(void) const;
    void    InitializeThemeSelector(void);
    void    InitializeVisibleTabsSettings(void);
    void    ApplyVisibleTabPreferences(void);
    void    SetVisibleTabPreference(const QString& key, bool visible,
                                    bool persist);
    void    SetAllVisibleTabPreferences(bool visible, bool persist);
    void    UpdateVisibleTabsControlsEnabled(void);
    void    LoadThemePreference(void);
    void    LoadPersistentUiSettings(void);
    void    ConnectPersistentUiSettings(void);
    void    SavePersistentUiSetting(const QString& key, const QString& value);
    void    ApplyThemeVisuals(void);
    void    ConfigureRateScopeSeriesStyles(void);
    void    RefreshEventScopeTheme(void);
    void    ConfigureIconOnlyRightRail(void);
    void    SetLabelPixmapFromTheme(QLabel *label, const QString& resourcePath);
    void    SetButtonIconFromTheme(QPushButton *button, const QString& resourcePath, int iconSizePx);
    void    UpdateRunPauseButtonIcon(void);
    void    UpdateModeIndicators(void);
    QString WatchDatabaseFilePath(void) const;
    void    InitializeWatchRecords(void);
    void    InitializeWatchAnalysisDisplays(void);
    void    RefreshWatchAnalysisDisplays(void);
    bool    IsTourbillonMovement(void) const;
    bool    IsTourbillonPolarTabActive(void) const;
    bool    IsIsochronismTabActive(void) const;
    bool    IsPowerReserveTabActive(void) const;
    bool    ValidatePowerReserveStart(void);
    void    UpdatePowerReserveUiState(void);
    void    UpdatePowerReserveRecordAccess(void);
    void    UpdatePowerReserveTiming(void);
    bool    ValidateTourbillonPolarStart(void);
    bool    ValidateIsochronismStart(void);
    void    SynchronizeTourbillonPolarSetupPosition(void);
    void    UpdateTourbillonPolarUiState(void);
    void    UpdateIsochronismUiState(void);
    void    CaptureTourbillonPolarMeasurement(const chrono::Result& result);
    WatchTourbillonTimebaseContext CaptureTourbillonTimebaseContext(void) const;
    void    PersistTourbillonPolarRun(bool completedNormally);
    void    UpdateTourbillonRunHistoryAvailability(void);
    void    ManageTourbillonRunHistory(void);
    bool    DisplayStoredTourbillonRun(qint64 runId, QString* errorMessage = nullptr);
    void    UpdateTourbillonPolarTabVisibility(void);
    void    RecoverPendingPositionCapture(void);
    bool    ValidateWatchRecordForSelectedPosition(void);
    bool    BeginPositionCaptureIfNeeded(void);
    bool    RestartPositionCaptureForReset(QString* errorMessage);
    void    FinalizePositionCapture(void);
    bool    FlushPositionCaptureBuffer(QString* errorMessage);
    bool    TryFinalizePendingPositionCapture(
                QString* errorMessage,
                WatchPositionCaptureFinalizeResult* finalizeResult = nullptr);
    bool    ResolvePendingPositionCapture(bool interactive);
    void    ResetPositionCaptureState(void);
    WatchPositionTestContext BuildPositionTestContext(void) const;
    void    CaptureLiveMeasurementSample(const chrono::Result& result);
    void    ClearWatchPosition(void);
    bool    SetWatchPosition(const QString& position);
    QString CurrentWatchPosition(void) const;
    int     CurrentPositionMode(void) const;
    void    MicrophoneControlInit(void);
#if defined(Q_OS_APPLE)
    void    AppleCheckMicrophoneAccess(void);
#endif

    Ui::MainWindow                               *ui;
    // False until DeferredInit() runs after show(), preventing constructor-time
    // resize events from changing the designer baseline before startup.
    bool                                          mResizeHandlingEnabled=false;
    QMediaDevices                                 mDevices; // Instantiate the media devices monitor
    bool                                          mUiRunMode=false;
    QButtonGroup                                 *mPositionButtonGroup=nullptr;
    QString                                       mCurrentWatchPosition;
    int                                           mCurrentPositionMode=6;
    WatchAnalysis::PositionNomenclature            mPositionNomenclature=WatchAnalysis::PositionNomenclature::Crown;
    int                                           mStartupPositionMode=6;
    bool                                          mRestoringPersistentUiSettings=false;
    bool                                          mPersistentUiSettingsConnected=false;
    WatchDatabase                                 mWatchDatabase;
    WatchRecordsWidget                           *mWatchRecordsWidget=nullptr;
    RadarDisplayWidget                           *mRadarDisplayWidget=nullptr;
    RegPinsWidget                                *mRegPinsWidget=nullptr;
    DialPositionTraceWidget                      *mDialPositionTraceWidget=nullptr;
    TotalTraceWidget                             *mTotalTraceWidget=nullptr;
    TourbillonPolarWidget                        *mTourbillonPolarWidget=nullptr;
    IsochronismWidget                            *mIsochronismWidget=nullptr;
    PowerReserveWidget                          *mPowerReserveWidget=nullptr;
    PowerReserve::RecordAccessState               mPowerReserveRecordAccess;
    MeasurementRunType                            mRequestedMeasurementRunType=MeasurementRunType::Normal;
    MeasurementRunType                            mActiveMeasurementRunType=MeasurementRunType::Normal;
    bool                                          mTourbillonPolarCompletedNormally=false;
    qint64                                        mLastTourbillonPolarCompletedBeatIndex=-1;
    QDateTime                                     mTourbillonRunStartedUtc;
    WatchTourbillonTimebaseContext                mTourbillonRunTimebaseContext;
    bool                                          mTourbillonRunPersisted=false;
    QLabel                                        *mDeviationActiveWatchLabel=nullptr;
    QLabel                                        *mDeviationStatusLabel=nullptr;
    QComboBox                                     *mDeviationPositionComboBox=nullptr;
    qint64                                         mDeviationWatchId=-1;
    QString                                        mDeviationWatchDescription;
    chrono::DeviationStats                         mStoredDeviationRate;
    chrono::DeviationStats                         mStoredDeviationAmplitude;
    chrono::DeviationStats                         mCompletedDeviationRate;
    chrono::DeviationStats                         mCompletedDeviationAmplitude;
    DeviationPlotItems                              mDeviationRatePlotItems;
    DeviationPlotItems                              mDeviationAmplitudePlotItems;
    DeviationStartupPhase                           mDeviationStartupPhase=DeviationStartupPhase::WaitingForCompleteMeasurement;
    bool                                            mDeviationDisplayStarted=false;
    bool                                           mShowCompletedDeviation=false;
    bool                                           mStoredDeviationDirty=true;
    bool                                          mPositionCaptureActive=false;
    qint64                                        mPositionCaptureWatchId=-1;
    QString                                       mPositionCapturePosition;
    QDateTime                                     mPositionCaptureStartedUtc;
    QElapsedTimer                                 mPositionCaptureElapsed;
    QVector<WatchMeasurementSample>               mPositionCaptureBuffer;
    WatchPositionTestContext                      mPositionCaptureContext;
    qint64                                        mPositionCaptureSessionId=-1;
    // Combined tab: a layout-owned, splitter-based simultaneous view of the
    // existing Rate Scope and Event Scope. The Event Scope graphs share their
    // large data containers with the original Event Scope; only QCustomPlot
    // items (A/C annotations) are mirrored because plot items have one owner.
    QPointer<QWidget>                              mCombinedScopeTab;
    QPointer<QCustomPlot>                          mCombinedRatePlot;
    QPointer<QCustomPlot>                          mCombinedEventScopePlot;
    QPointer<QSpinBox>                             mCombinedScopeScaleSpinBox;
    QPointer<QCheckBox>                            mCombinedEventShowAtoATimeCheckBox;
    QPointer<QCheckBox>                            mCombinedEventShowAtoCTimeCheckBox;
    QPointer<QPushButton>                          mCombinedScopeExportImageButton;

    // Global display preferences. Page pointers are non-owning because the
    // main QTabWidget owns every registered page. Polar is intentionally not
    // registered: its visibility remains a per-watch Movement Type capability.
    QPointer<VisibleTabsSettingsWidget>             mVisibleTabsSettingsWidget;
    QHash<QString, QPointer<QWidget>>                mConfigurableMainTabs;
    QHash<QString, bool>                             mVisibleTabPreferences;

    // Live Control contains a normal setup page plus a playback-only page that
    // reports the recording-specific .wav.cal sidecar selected for playback.
    QPointer<QTabWidget>                           mLiveControlSubTabWidget;
    int                                            mPlaybackCalibrationTabIndex=-1;
    QPointer<PlaybackCalibrationWidget>             mPlaybackCalibrationWidget;
    RecordingCalibrationLoadResult                 mPlaybackCalibration;
    QString                                        mPlaybackRecordingPath;

    // Input Device contains the existing Input Setup page plus a dedicated
    // AudioCalibrationWidget. The controller owns calibration persistence,
    // worker-thread lifecycle, and selected calibration state; MainWindow only
    // supplies the selected device/rate and host run-state constraints.
    QPointer<QTabWidget>                           mInputDeviceSubTabWidget;
    QPointer<AudioCalibrationWidget>               mAudioCalibrationWidget;
    std::unique_ptr<AudioCalibrationController>    mAudioCalibrationController;

    qint64                                        mPositionCaptureSampleCount=0;
    bool                                          mPositionCaptureWriteFailed=false;
    qint64                                        mLastPositionCaptureCompletedBeatIndex=-1;
    double                                        mLastDisplayRate=0.0;
    bool                                          mHaveDisplayRate=false;
    bool                                          mPositionCaptureSavePending=false;
    QDateTime                                     mPendingPositionCaptureEndedUtc;
    qint64                                        mPendingPositionCaptureDurationMs=0;
    qint64                                        mPositionCaptureDurationOverrideMs=-1;
    std::unique_ptr<WavStreamWriter>              mWavWriter;
    QString                                        mActiveRecordingPath;
    RecordingCalibrationData                       mActiveRecordingCalibration;
    bool                                           mActiveRecordingHasSidecar=false;
    TRateErrorEvents                              mRateErrorEvents{};
    // Last BPH acquired while the Watch Settings selector was in Auto.
    // Retained across detector resets and temporary sync loss so the
    // header can continue to show the most recent automatic result.
    int                                           mLastAutoDetectedBph=0;
    chrono::ChronoAnalytics                       mAnalytics;
    double                                        mNowSeconds=0.0;
    // A run owns sleep protection from accepted start through stop, independent
    // of the worker (which does not exist yet during Live settling).
    SystemSleepInhibitor                           mRunSleepInhibitor;
    QLabel                                       *mRunSleepStatusLabel = nullptr;
    QTimer                                        mMeasurementTimingTimer;
    bool                                          mMeasurementTimerRequestedVisible=false;
    bool                                          mQuickMicrophoneGainVisible=false;
    QPointer<QWidget>                             mHeaderMeasurementSettingPopup;
    QElapsedTimer                                 mMeasurementPhaseElapsed;
    MeasurementTimingPhase                        mMeasurementTimingPhase=MeasurementTimingPhase::Idle;
    WorkerSessionKind                             mMeasurementTimingKind=WorkerSessionKind::None;
    qint64                                        mStabilizationDurationMs=0;
    qint64                                        mOverallMeasurementDurationMs=0;
    QTimer                                        mNoDataTimer;
    QElapsedTimer                                 mEventClock;
    qint64                                        mLastEventMs=0;
    bool                                          mNoData=true;
    // Deviation statistics are sampled at no more than 4 Hz and only once per
    // newly completed beat. The marker itself follows every complete reading;
    // the beat index prevents UI-only refreshes from duplicating either update.
    qint64                                        mLastDevRecordMs=0;
    bool                                          mDevHaveLastRecord=false;
    qint64                                        mLastDeviationCompletedBeatIndex=-1;
    bool                                          mNoDataReset=false;
    bool                                          mEverSynced=false;
    int                                           mLastEventBph=0;
    std::unique_ptr<TMasterAudioDataRaw>          mRawAudio;
    QPointer<QThread>                             mWorkerThread;
    QPointer<TAudioWorker>                        mAudioWorker;
    QPointer<TPlaybackWorker>                     mPlaybackWorker;
    QPointer<TSimWorker>                          mSimWorker;
    WorkerSessionState                            mWorkerSessionState=WorkerSessionState::Idle;
    WorkerSessionKind                             mWorkerSessionKind=WorkerSessionKind::None;
    quint64                                       mWorkerSessionGeneration=0;
    bool                                          mAudioInputErrorPending=false;
    bool                                          mShuttingDown=false;
    bool                                          mWorkerShutdownFailed=false;
    // Counts worker data-ready notifications for the current session only.
    // Resetting this when a session begins makes the first processing dispatch
    // deterministic and prevents cadence from leaking between run modes.
    quint64                                       mInputDataNotificationCount=0;
    // The device list can still refresh during a run, but its selector is
    // disabled and the selected endpoint is immutable until SetGuiStopMode().
    bool                                          mInputDeviceSelectionLocked=false;
    QString                                       mPreferredAudioOutputName;
    bool                                          mAudioOutputSelectionInitialized=false;
    QAudioDevice                                  mLockedInputDevice;
    bool                                          mLockedInputDeviceMissing=false;
    int                                           mNumberOfAudioDeviceRates=0;
    int                                           mAvalableSimRates[5];
    int                                           mNumberOfSimRates=0;
    double                                        mLiftAngle;
    unsigned int                                  mLocalWriteIndex;
    uint64_t                                      mLocalTotalSamplesWritten;
    uint64_t                                      mLocalGraphTicks;
    uint64_t                                      mEventScopeLocalSyncTick;
    double                                        mEventScopeScaleSpan;
    bool                                          mEventScopeHaveSyncData;
    uint64_t                                      mLocal_A_Event_Count;
    bool                                          mProcessSamplesPrevSync=false;
    QDir                                          mCurrentDir;
    int                                           mCurrentSamplesPerSecond;
    tg_config_t                                   mCfg;
    std::unique_ptr<tg_context_t, TimegrapherContextDeleter> mCtx;
    std::unique_ptr<float[]>                       mInputBlock;
    SoundScopeRenderer                            mSoundScopeRenderer;
    ElectricalNoiseFilter                         mElectricalNoiseFilter;
    // mHaveLastA is the validity flag; the explicit initialization also keeps
    // the storage safe if this value is inspected while no A event is valid.
    double                                        mLastA=0.0;
    bool                                          mHaveLastA=false;
    double                                        mBackgroundLastFPS=0.0;
    double                                        mBackgroundLastSPF=0.0;
    double                                        mBackgroundLastSPS=0.0;
    double                                        mForegroundFPS=0.0;
    double                                        mForegroundSPF=0.0;
    double                                        mForegroundSPS=0.0;
    double                                        mForegroundLastFPS=0.0;
    double                                        mForegroundLastSPF=0.0;
    double                                        mForegroundLastSPS=0.0;
    bool                                          mForegroundTimerStarted=false;
    QElapsedTimer                                 mForegroundTimer;
    double                                        mForegroundLastTime=0.0;
    uint64_t                                      mForegroundFrameCount=0;
    uint64_t                                      mForegroundSampleCount=0;
    QSharedPointer<EventScopeTicker>              mEventScopeTicker;
    bool                                          mEventScopeRateSet;
    BeatScopeTimegrapherAdapter                   mBeatScopeAdapter;
    BeatScopeDisplayData                          mBeatScopeDisplay;
    AdvancedEventScope::TimegrapherAdapter        mAdvancedEventScopeAdapter;
    AdvancedEventScope::DisplayData               mAdvancedEventScopeDisplay;
    SignalScopeTimegrapherFourQImageAdapter       mSignalScopeAdapter;

    // Beat LED timing is reconstructed from accepted A-event sample indexes.
    // A fixed visual delay absorbs analysis/GUI buffering while preserving the
    // true spacing between beats.
    QElapsedTimer                                 mBeatLedClock;
    QTimer                                        mBeatLedSchedulerTimer;
    QTimer                                        mBeatLedOffTimer;
    std::deque<qint64>                            mPendingBeatLedTimesNs;
    double                                        mBeatLedAnchorSample=0.0;
    qint64                                        mBeatLedAnchorTimeNs=0;
    bool                                          mBeatLedHaveAnchor=false;
    BeatIndicatorState                            mBeatIndicatorState=BeatIndicatorState::Stopped;
    bool                                          mBeatLedBright=false;
};
#endif
