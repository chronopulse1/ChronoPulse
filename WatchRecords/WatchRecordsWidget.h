#ifndef WATCHRECORDSWIDGET_H
#define WATCHRECORDSWIDGET_H

#include <QWidget>
#include <QVector>

#include "WatchDatabase.h"
#include "PositionPresentation.h"

class QComboBox;
class QDateEdit;
class QFrame;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QResizeEvent;
class QPushButton;
class QTableWidget;
class QTimer;
class QTemporaryDir;
struct WatchRecordsPdfReportOptions;

class WatchRecordsWidget : public QWidget
{
    Q_OBJECT

public:
    explicit WatchRecordsWidget(WatchDatabase* database, QWidget* parent = nullptr);
    ~WatchRecordsWidget() override;

    qint64 activeWatchId() const;
    bool hasActiveWatchRecord() const;
    QString activeWatchDescription() const;
    ChronoPulse::MovementType activeMovementType() const;
    void refreshStoredData();
    void refreshPositionSummary();
    void setPositionNomenclature(WatchAnalysis::PositionNomenclature nomenclature);
    void refreshAfterPositionSave();
    void setTestRunning(bool running);
    bool confirmReadyForPositionTest();

protected:
    void resizeEvent(QResizeEvent* event) override;

signals:
    void activeWatchChanged(qint64 watchId);

private:
    void buildUi();
    void updateVerticalAllocation();
    void connectUi();
    void restorePersistentColumnWidths();
    void scheduleColumnWidthSave();
    void savePersistentColumnWidths();
    void restoreTableColumnWidths(QTableWidget* table, const QString& settingKey);
    void saveTableColumnWidths(QTableWidget* table, const QString& settingKey);
    void refreshFilters();
    void refreshSearchResults(qint64 preferredWatchId = -1);
    void loadSelectedSearchResult();
    void startNewRecord();
    void loadWatch(qint64 watchId);
    void closeActiveWatch();
    void clearForm(bool clearActiveRecord);
    void saveForm();
    void deleteCurrentWatch();
    void editCustomWatchParameters();
    void updateWatchParametersUi();
    void exportSpreadsheet();
    void exportPdfReport();
    // Keep modal choices and per-family history reads out of the export action.
    bool choosePdfReportOptions(WatchRecordsPdfReportOptions& reportOptions);
    bool selectPdfTourbillonRuns(WatchRecordsPdfReportOptions& reportOptions);
    bool selectPdfIsoTests(WatchRecordsPdfReportOptions& reportOptions);
    bool selectPdfPowerReserveTests(WatchRecordsPdfReportOptions& reportOptions);
    void exportDatabase();
    void importDatabase();
    void updateExportActionStates();

    // Database transfer helpers keep the destructive import path small enough
    // to audit.  Validation/migration occurs only on a private staging copy,
    // and installation retains a rollback copy until the replacement reopens.
    bool prepareImportDatabase(const QString& sourcePath,
                               QTemporaryDir* stagingDirectory,
                               QString* stagedPath,
                               int* schemaVersion,
                               int* watchCount,
                               QString* errorMessage);
    bool createPreImportBackup(const QString& activePath,
                               QString* backupPath,
                               QString* errorMessage);
    bool installStagedDatabase(const QString& stagedPath,
                               const QString& activePath,
                               bool* originalDatabaseRestored,
                               QString* errorMessage);
    void refreshAfterDatabaseImport();

    void manageOwnersAndBrands();
    void toggleOwnerCreationMode();
    void setOwnerCreationMode(bool createNewOwner);
    void clearOrReloadForm();
    void updateFormModeUi();
    void updateCloseRecordButtonState();
    void captureFormBaseline();
    bool hasUnsavedFormChanges() const;
    bool confirmDiscardUnsavedChanges(const QString& actionDescription);
    bool confirmSeparateSameNameOwner(const QString& ownerName);
    void setActiveWatch(qint64 watchId, const WatchRecord* record = nullptr);
    void updateActiveRecordPanel(const WatchRecord* record = nullptr);
    qint64 selectedSearchWatchId() const;
    WatchRecord recordFromForm() const;
    void populateForm(const WatchRecord& record);
    void populateWatchTypeOptions(const QString& selectedType = QString());
    static QString ownerDisplayText(const WatchOwner& owner);
    static QString formatDuration(qint64 milliseconds);
    static QString formatLocalDateTime(const QDateTime& utcDateTime);
    void showDatabaseError(const QString& title, const QString& errorMessage);

    WatchDatabase* mDatabase = nullptr;
    QVector<WatchRecord> mSearchRecords;
    qint64 mEditingWatchId = -1;
    qint64 mActiveWatchId = -1;
    bool mTestRunning = false;
    bool mExportActionInProgress = false;
    bool mHasStoredPositionData = false;
    bool mHasStoredTourbillonData = false;
    bool mHasStoredIsoData = false;
    bool mHasStoredPowerReserveData = false;
    bool mCreatingNewOwner = false;
    qint64 mPreviousExistingOwnerId = -1;
    WatchRecord mFormBaseline;
    WatchToleranceProfile mCustomToleranceDraft;
    bool mBaselineCreatingNewOwner = false;
    bool mHasFormBaseline = false;
    WatchAnalysis::PositionNomenclature mPositionNomenclature = WatchAnalysis::PositionNomenclature::Crown;
    ChronoPulse::MovementType mActiveMovementType = ChronoPulse::MovementType::Standard;

    QFrame* mSearchPanel = nullptr;
    QWidget* mLowerWorkArea = nullptr;
    QFrame* mFormPanel = nullptr;
    QLineEdit* mSearchEdit = nullptr;
    QComboBox* mOwnerFilterCombo = nullptr;
    QComboBox* mBrandFilterCombo = nullptr;
    QPushButton* mSearchButton = nullptr;
    QPushButton* mClearSearchButton = nullptr;
    QPushButton* mManageListsButton = nullptr;
    QPushButton* mOpenSelectedButton = nullptr;
    QPushButton* mCloseRecordButton = nullptr;
    QPushButton* mNewRecordButton = nullptr;
    QPushButton* mExportDatabaseButton = nullptr;
    QPushButton* mImportDatabaseButton = nullptr;
    QTableWidget* mSearchTable = nullptr;

    QLabel* mFormTitleLabel = nullptr;
    QLabel* mFormStatusLabel = nullptr;
    QLabel* mFormSubtitleLabel = nullptr;
    QComboBox* mOwnerEdit = nullptr;
    QPushButton* mNewOwnerButton = nullptr;
    QDateEdit* mDateEdit = nullptr;
    QComboBox* mBrandEdit = nullptr;
    QLineEdit* mSeriesEdit = nullptr;
    QComboBox* mTypeEdit = nullptr;
    QLineEdit* mCaliberEdit = nullptr;
    QLineEdit* mReferenceEdit = nullptr;
    QLineEdit* mSerialEdit = nullptr;
    QPlainTextEdit* mNotesEdit = nullptr;
    QPushButton* mSaveButton = nullptr;
    QPushButton* mClearFormButton = nullptr;
    QPushButton* mWatchParametersButton = nullptr;
    QPushButton* mDeleteButton = nullptr;
    QComboBox* mMovementTypeEdit = nullptr;
    QPushButton* mExportSpreadsheetButton = nullptr;
    QPushButton* mExportPdfReportButton = nullptr;

    QLabel* mActiveRecordIdLabel = nullptr;
    QLabel* mActiveRecordDescriptionLabel = nullptr;
    QLabel* mPositionRuleLabel = nullptr;
    QTableWidget* mPositionSummaryTable = nullptr;
    QTimer* mColumnWidthSaveTimer = nullptr;
};

#endif // WATCHRECORDSWIDGET_H
