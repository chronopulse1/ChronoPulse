#include "WatchRecordsWidget.h"
#include "WatchToleranceProfile.h"
#include "WatchRecordsPdfReportExporter.h"
#include "WatchRecordsSpreadsheetExporter.h"
#include "WatchCustomParametersDialog.h"
#include "Isochronism/IsochronismTestHistoryDialog.h"
#include "TourbillonPolar/TourbillonRunHistoryDialog.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCalendarWidget>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDate>
#include <QDateTime>
#include <QDateEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QStandardPaths>
#include <QStringList>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QTabWidget>
#include <QTextCharFormat>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>

#include <initializer_list>

namespace
{
QLabel* makeSectionTitle(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("WatchRecordsSectionTitle"));
    label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    return label;
}

QLabel* makeSectionSubtitle(const QString& text, QWidget* parent)
{
    QLabel* label = new QLabel(text, parent);
    label->setObjectName(QStringLiteral("WatchRecordsSectionSubtitle"));
    label->setWordWrap(true);
    label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    return label;
}

QFrame* makePanel(QWidget* parent)
{
    QFrame* frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("WatchRecordsPanel"));
    frame->setFrameShape(QFrame::NoFrame);
    return frame;
}

void configureTable(QTableWidget* table)
{
    table->setObjectName(QStringLiteral("WatchRecordsTable"));
    table->setAlternatingRowColors(true);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setShowGrid(true);
    table->setWordWrap(false);
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setHighlightSections(false);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    table->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
}

QTableWidgetItem* item(const QString& text)
{
    QTableWidgetItem* result = new QTableWidgetItem(text);
    result->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);

    // Keep the complete value accessible when a deliberately compact column
    // elides it.  This is especially useful for long watch types, identifiers,
    // and full Last Test timestamps in the fixed-width Watch Records tab.
    if (!text.isEmpty())
        result->setToolTip(text);

    return result;
}

struct ReportHistoryChoice
{
    QString label;
    int value;
};

QComboBox* addReportHistoryChoice(bool available, const QString& label,
                                 std::initializer_list<ReportHistoryChoice> choices,
                                 const QString& toolTip, QFormLayout* layout, QWidget* parent)
{
    if (!available)
        return nullptr;
    auto* combo = new QComboBox(parent);
    for (const auto& choice : choices)
        combo->addItem(choice.label, choice.value);
    combo->setToolTip(toolTip);
    layout->addRow(label, combo);
    return combo;
}

QTableWidget* createPowerReserveReportTable(const QVector<PowerReserve::Run>& runs,
                                            WatchAnalysis::PositionNomenclature nomenclature,
                                            QWidget* parent)
{
    auto* table = new QTableWidget(static_cast<int>(runs.size()), 5, parent);
    configureTable(table);
    table->setHorizontalHeaderLabels({QStringLiteral("Include / Test"), QStringLiteral("Started"),
        QStringLiteral("Position"), QStringLiteral("Expected (h)"), QStringLiteral("Status")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setStretchLastSection(true);
    for (int row = 0; row < runs.size(); ++row)
    {
        const auto& run = runs.at(row);
        auto* check = item(QStringLiteral("#%1").arg(run.id));
        check->setFlags(check->flags() | Qt::ItemIsUserCheckable);
        check->setCheckState(Qt::Unchecked);
        check->setData(Qt::UserRole, run.id);
        table->setItem(row, 0, check);
        table->setItem(row, 1, item(run.startedUtc.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
        table->setItem(row, 2, item(WatchAnalysis::shortPositionName(run.position, nomenclature)));
        table->setItem(row, 3, item(QString::number(run.expectedMilliseconds / 3600000.0, 'f', 3)));
        table->setItem(row, 4, item(PowerReserve::stateText(run.state)));
    }
    return table;
}

QVector<qint64> checkedPowerReserveTestIds(const QTableWidget* table)
{
    QVector<qint64> selected;
    for (int row = 0; row < table->rowCount(); ++row)
    {
        const auto* check = table->item(row, 0);
        if (check->checkState() == Qt::Checked)
            selected.push_back(check->data(Qt::UserRole).toLongLong());
    }
    return selected;
}

QVector<qint64> choosePowerReserveReportTests(
    const QVector<PowerReserve::Run>& runs,
    WatchAnalysis::PositionNomenclature nomenclature, QWidget* parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle(QStringLiteral("Select Power Reserve Tests for Report"));
    dialog.resize(900, 420);
    auto* layout = new QVBoxLayout(&dialog);
    auto* explanation = new QLabel(QStringLiteral(
        "Check the tests to include. Partial and interrupted observations retain their saved status."), &dialog);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    auto* table = createPowerReserveReportTable(runs, nomenclature, &dialog);
    layout->addWidget(table);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
    QObject::connect(table, &QTableWidget::itemChanged, &dialog, [table, buttons] {
        buttons->button(QDialogButtonBox::Ok)->setEnabled(!checkedPowerReserveTestIds(table).isEmpty());
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted)
        return {};
    return checkedPowerReserveTestIds(table);
}

bool isMeaningfulValue(const QString& value)
{
    // Values such as "Unknown", "N/A", and "?" are intentional user data.
    // Only a truly blank field is considered missing.
    return !value.trimmed().isEmpty();
}

QString safeExportFileComponent(const QString& value)
{
    QString result = value.simplified();
    const QString invalidCharacters = QStringLiteral("<>:\"/\\|?*");
    for (const QChar character : invalidCharacters)
        result.replace(character, QLatin1Char('_'));
    for (qsizetype index = 0; index < result.size(); ++index)
    {
        if (result.at(index).unicode() < 0x20)
            result[index] = QLatin1Char('_');
    }
    result.replace(QLatin1Char(' '), QLatin1Char('_'));
    while (result.contains(QStringLiteral("__")))
        result.replace(QStringLiteral("__"), QStringLiteral("_"));
    result = result.trimmed();
    while (result.endsWith(QLatin1Char('.')))
        result.chop(1);
    if (result.isEmpty())
        result = QStringLiteral("Watch");
    return result.left(60);
}

QString suggestedActiveWatchExportName(const WatchRecord& record,
                                       const QString& extension)
{
    QStringList identityParts;
    identityParts << record.ownerName << record.brand;
    if (!record.reference.trimmed().isEmpty())
        identityParts << record.reference;
    else if (!record.serialNumber.trimmed().isEmpty())
        identityParts << record.serialNumber;
    identityParts << QStringLiteral("WATCH-%1")
        .arg(record.id, 6, 10, QLatin1Char('0'));
    identityParts << QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd"));

    QStringList cleanedParts;
    for (const QString& part : identityParts)
    {
        if (!part.trimmed().isEmpty())
            cleanedParts << safeExportFileComponent(part);
    }
    return cleanedParts.join(QLatin1Char('_')).left(180) + extension;
}

// Watch Records has two vertical regions: the owner/watch search region and
// the primary edit/summary region.  At the 1280x750 baseline, the search panel
// is tall enough to show several complete owner/watch rows without sacrificing
// the protected Notes and stored-position area below.  Only one third of any
// additional page height is assigned to search; the lower work area receives
// the rest.
struct WatchRecordsSizing final
{
    static constexpr int BaselinePageHeight = 570;
    static constexpr int BaselineSearchPanelHeight = 204;
    static constexpr int MinimumSearchPanelHeight = 194;
    static constexpr int MinimumSearchTableHeight = 96;
    static constexpr int MinimumLowerWorkAreaHeight = 330;
    static constexpr int OuterTopMargin = 6;
    static constexpr int OuterBottomMargin = 6;
    static constexpr int RegionSpacing = 6;
    static constexpr int SearchGrowthDivisor = 3;
};
}

WatchRecordsWidget::WatchRecordsWidget(WatchDatabase* database, QWidget* parent)
    : QWidget(parent)
    , mDatabase(database)
{
    setObjectName(QStringLiteral("WatchRecordsTab"));
    buildUi();

    // Column widths are a user-interface preference, not watch data.  Restore
    // them only after both tables have their documented factory widths so an
    // absent or invalid preference cleanly falls back to those defaults.
    restorePersistentColumnWidths();

    mColumnWidthSaveTimer = new QTimer(this);
    mColumnWidthSaveTimer->setSingleShot(true);
    mColumnWidthSaveTimer->setInterval(300);
    connect(mColumnWidthSaveTimer, &QTimer::timeout,
            this, &WatchRecordsWidget::savePersistentColumnWidths);

    connectUi();
    refreshFilters();
    refreshSearchResults();
    clearForm(true);
}

WatchRecordsWidget::~WatchRecordsWidget()
{
    // Flush a pending drag operation during application shutdown instead of
    // relying on the debounce timer to fire before the widget is destroyed.
    if (mColumnWidthSaveTimer && mColumnWidthSaveTimer->isActive())
        savePersistentColumnWidths();
}

qint64 WatchRecordsWidget::activeWatchId() const
{
    return mActiveWatchId;
}

bool WatchRecordsWidget::hasActiveWatchRecord() const
{
    if (mActiveWatchId <= 0 || !mDatabase || !mDatabase->isOpen())
        return false;

    WatchRecord record;
    return mDatabase->watchById(mActiveWatchId, &record, nullptr);
}

QString WatchRecordsWidget::activeWatchDescription() const
{
    return mActiveRecordDescriptionLabel ? mActiveRecordDescriptionLabel->text() : QString();
}

ChronoPulse::MovementType WatchRecordsWidget::activeMovementType() const
{
    // This is the persisted Movement Type of the active record. Unsaved edits
    // in the form deliberately do not change application capabilities until
    // Save Changes succeeds and the record is reloaded.
    return mActiveWatchId > 0
        ? mActiveMovementType
        : ChronoPulse::MovementType::Standard;
}

void WatchRecordsWidget::buildUi()
{
    QVBoxLayout* outerLayout = new QVBoxLayout(this);
    // Keep fixed control rows compact. The search panel receives a bounded,
    // resize-responsive height; the remaining space belongs to the lower work
    // area, where Notes and the stored-position table can expand.
    outerLayout->setContentsMargins(8, 6, 8, 6);
    outerLayout->setSpacing(6);

    mSearchPanel = makePanel(this);
    QVBoxLayout* searchPanelLayout = new QVBoxLayout(mSearchPanel);
    searchPanelLayout->setContentsMargins(10, 7, 10, 7);
    searchPanelLayout->setSpacing(4);
    // Keep all file actions in one predictable row.  They share the existing
    // heading row so the lower form and stored-position table retain their
    // vertical space at the minimum supported window size.
    QHBoxLayout* searchHeadingLayout = new QHBoxLayout();
    searchHeadingLayout->setContentsMargins(0, 0, 0, 0);
    searchHeadingLayout->setSpacing(10);

    QVBoxLayout* searchHeadingTextLayout = new QVBoxLayout();
    searchHeadingTextLayout->setContentsMargins(0, 0, 0, 0);
    searchHeadingTextLayout->setSpacing(1);
    searchHeadingTextLayout->addWidget(
        makeSectionTitle(QStringLiteral("Find Existing Watch"), mSearchPanel));
    searchHeadingTextLayout->addWidget(makeSectionSubtitle(
        QStringLiteral("Search, select, and open a previous watch record."), mSearchPanel));
    searchHeadingLayout->addLayout(searchHeadingTextLayout, 1);

    mExportDatabaseButton = new QPushButton(QStringLiteral("Export Database"), mSearchPanel);
    mExportDatabaseButton->setObjectName(QStringLiteral("WatchRecordsPrimaryButton"));
    mExportDatabaseButton->setToolTip(QStringLiteral(
        "Create a complete, portable backup of the ChronoPulse watch database."));
    mImportDatabaseButton = new QPushButton(QStringLiteral("Import Database"), mSearchPanel);
    mImportDatabaseButton->setObjectName(QStringLiteral("WatchRecordsPrimaryButton"));
    mImportDatabaseButton->setToolTip(QStringLiteral(
        "Replace the current watch database with a validated ChronoPulse database from another backup or machine."));
    mExportSpreadsheetButton = new QPushButton(
        QStringLiteral("Export Spreadsheet"), mSearchPanel);
    mExportSpreadsheetButton->setObjectName(
        QStringLiteral("WatchRecordsPrimaryButton"));
    mExportSpreadsheetButton->setToolTip(QStringLiteral(
        "Export the active watch record or all watch records to an Excel-compatible .xlsx workbook."));
    mExportPdfReportButton = new QPushButton(
        QStringLiteral("Export PDF Report"), mSearchPanel);
    mExportPdfReportButton->setObjectName(
        QStringLiteral("WatchRecordsPrimaryButton"));
    mExportPdfReportButton->setToolTip(QStringLiteral(
        "Create a printable report with stored positions and selected Tourbillon, Power Reserve, and ISO tests."));
    searchHeadingLayout->addWidget(mExportDatabaseButton, 0, Qt::AlignBottom);
    searchHeadingLayout->addWidget(mImportDatabaseButton, 0, Qt::AlignBottom);
    searchHeadingLayout->addWidget(mExportSpreadsheetButton, 0, Qt::AlignBottom);
    searchHeadingLayout->addWidget(mExportPdfReportButton, 0, Qt::AlignBottom);
    searchPanelLayout->addLayout(searchHeadingLayout);

    // Give the file-action controls a little more breathing room above
    // the record-action row.  The corresponding search-panel height constants
    // include this extra spacing so the watch table does not lose usable rows.
    searchPanelLayout->addSpacing(4);

    QHBoxLayout* searchControls = new QHBoxLayout();
    searchControls->setSpacing(8);
    mSearchEdit = new QLineEdit(mSearchPanel);
    mSearchEdit->setPlaceholderText(QStringLiteral("Owner, brand, watch type, serial, reference, series or caliber"));
    mSearchEdit->setClearButtonEnabled(true);
    searchControls->addWidget(mSearchEdit, 3);

    mOwnerFilterCombo = new QComboBox(mSearchPanel);
    mOwnerFilterCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    mOwnerFilterCombo->setMinimumContentsLength(12);
    mBrandFilterCombo = new QComboBox(mSearchPanel);
    searchControls->addWidget(mOwnerFilterCombo, 1);
    searchControls->addWidget(mBrandFilterCombo, 1);

    mSearchButton = new QPushButton(QStringLiteral("Search"), mSearchPanel);
    mSearchButton->setObjectName(QStringLiteral("WatchRecordsPrimaryButton"));
    mClearSearchButton = new QPushButton(QStringLiteral("Clear"), mSearchPanel);
    mManageListsButton = new QPushButton(QStringLiteral("Manage Lists..."), mSearchPanel);
    mManageListsButton->setToolTip(
        QStringLiteral("Rename owners, delete unused owners, and rename or clear brands."));
    mOpenSelectedButton = new QPushButton(QStringLiteral("Open Selected"), mSearchPanel);
    mOpenSelectedButton->setObjectName(QStringLiteral("WatchRecordsPrimaryButton"));

    // Closing a record only clears the active selection; it never deletes data.
    mCloseRecordButton = new QPushButton(QStringLiteral("Close Record"), mSearchPanel);
    mCloseRecordButton->setToolTip(
        QStringLiteral("Close the active watch record without deleting it."));
    mCloseRecordButton->setEnabled(false);

    mNewRecordButton = new QPushButton(QStringLiteral("New Record"), mSearchPanel);
    mNewRecordButton->setObjectName(QStringLiteral("WatchRecordsSaveButton"));
    searchControls->addWidget(mSearchButton);
    searchControls->addWidget(mClearSearchButton);
    searchControls->addWidget(mManageListsButton);
    searchControls->addStretch(1);
    searchControls->addWidget(mOpenSelectedButton);
    searchControls->addWidget(mCloseRecordButton);
    searchControls->addWidget(mNewRecordButton);
    searchPanelLayout->addLayout(searchControls);

    mSearchTable = new QTableWidget(mSearchPanel);
    mSearchTable->setColumnCount(9);
    mSearchTable->setHorizontalHeaderLabels(
        {QStringLiteral("Owner"), QStringLiteral("Brand"), QStringLiteral("Series"),
         QStringLiteral("Watch Type"), QStringLiteral("Caliber"), QStringLiteral("Reference"),
         QStringLiteral("Serial Number"), QStringLiteral("Last Test"), QStringLiteral("Record ID")});
    configureTable(mSearchTable);

    // All watch-result columns are intentionally Interactive: users can drag
    // any divider to match the data they care about.  Column order remains
    // fixed so the table retains a predictable layout.  These widths are the
    // factory defaults and are replaced by the saved user widths, when valid.
    if (QHeaderView* header = mSearchTable->horizontalHeader())
    {
        header->setSectionResizeMode(QHeaderView::Interactive);
        header->setSectionsMovable(false);
        header->setStretchLastSection(false);
    }
    mSearchTable->setColumnWidth(0, 140);
    mSearchTable->setColumnWidth(1, 95);
    mSearchTable->setColumnWidth(2, 90);
    mSearchTable->setColumnWidth(3, 180);
    mSearchTable->setColumnWidth(4, 80);
    mSearchTable->setColumnWidth(5, 90);
    mSearchTable->setColumnWidth(6, 105);
    mSearchTable->setColumnWidth(7, 175);
    mSearchTable->setColumnWidth(8, 105);
    // Keep the column header plus at least about three complete watch rows
    // visible at the minimum window size.  The panel can still grow normally
    // when additional vertical space is available.
    mSearchTable->setMinimumHeight(WatchRecordsSizing::MinimumSearchTableHeight);
    searchPanelLayout->addWidget(mSearchTable, 1);

    // The search region has a deterministic height. updateVerticalAllocation()
    // changes that height as the tab grows, but always reserves enough room for
    // the Notes editor and stored-position table below.
    mSearchPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    mSearchPanel->setFixedHeight(WatchRecordsSizing::BaselineSearchPanelHeight);
    outerLayout->addWidget(mSearchPanel, 0);

    mLowerWorkArea = new QWidget(this);
    mLowerWorkArea->setObjectName(QStringLiteral("WatchRecordsLowerWorkArea"));
    mLowerWorkArea->setMinimumHeight(WatchRecordsSizing::MinimumLowerWorkAreaHeight);
    mLowerWorkArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    QHBoxLayout* lowerLayout = new QHBoxLayout(mLowerWorkArea);
    lowerLayout->setContentsMargins(0, 0, 0, 0);
    lowerLayout->setSpacing(6);

    mFormPanel = makePanel(this);
    QVBoxLayout* formPanelLayout = new QVBoxLayout(mFormPanel);
    formPanelLayout->setContentsMargins(10, 7, 10, 7);
    formPanelLayout->setSpacing(4);

    // The heading and mode indicator share one row so create/edit state is
    // always obvious without consuming additional vertical screen space.
    QHBoxLayout* formHeadingLayout = new QHBoxLayout();
    formHeadingLayout->setContentsMargins(0, 0, 0, 0);
    formHeadingLayout->setSpacing(10);
    mFormTitleLabel = makeSectionTitle(QStringLiteral("Create New Watch Record"), mFormPanel);
    mFormStatusLabel = new QLabel(QStringLiteral("New record — not yet saved"), mFormPanel);
    mFormStatusLabel->setObjectName(QStringLiteral("WatchRecordsModeStatus"));
    mFormStatusLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    formHeadingLayout->addWidget(mFormTitleLabel);
    formHeadingLayout->addWidget(mFormStatusLabel);
    formHeadingLayout->addStretch(1);
    formPanelLayout->addLayout(formHeadingLayout);

    mFormSubtitleLabel = makeSectionSubtitle(
        QStringLiteral("Owner, Record Date, and Watch Type are required. Custom watches also require Watch Parameters."),
        mFormPanel);
    formPanelLayout->addWidget(mFormSubtitleLabel);

    // Keep the form compact enough for the fixed-height main window.  Labels and
    // editors share each row instead of consuming separate grid rows.  The old
    // eight-row arrangement could be compressed below its size hints by Qt,
    // causing labels and controls to paint over one another.
    QGridLayout* fields = new QGridLayout();
    fields->setHorizontalSpacing(8);
    fields->setVerticalSpacing(4);
    fields->setSizeConstraint(QLayout::SetMinimumSize);

    QWidget* ownerEditor = new QWidget(mFormPanel);
    QHBoxLayout* ownerEditorLayout = new QHBoxLayout(ownerEditor);
    ownerEditorLayout->setContentsMargins(0, 0, 0, 0);
    ownerEditorLayout->setSpacing(6);
    mOwnerEdit = new QComboBox(ownerEditor);
    mOwnerEdit->setEditable(false);
    mOwnerEdit->setInsertPolicy(QComboBox::NoInsert);
    mOwnerEdit->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    mOwnerEdit->setMinimumContentsLength(16);
    mNewOwnerButton = new QPushButton(QStringLiteral("New Owner"), ownerEditor);
    mNewOwnerButton->setObjectName(QStringLiteral("WatchRecordsPrimaryButton"));
    mNewOwnerButton->setToolTip(
        QStringLiteral("Enter a new owner name. The owner is created only when the watch record is saved."));
    mNewOwnerButton->setMinimumHeight(27);
    mNewOwnerButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    ownerEditorLayout->addWidget(mOwnerEdit, 1);
    ownerEditorLayout->addWidget(mNewOwnerButton);

    mDateEdit = new QDateEdit(mFormPanel);
    mDateEdit->setCalendarPopup(true);
    mDateEdit->setDisplayFormat(QStringLiteral("yyyy-MM-dd"));

    // Give the popup calendar its own explicit dark-theme formatting.  The
    // application-wide light text color previously combined with the native
    // light weekday-header background, making the day names appear blank.
    if (QCalendarWidget* calendar = mDateEdit->calendarWidget())
    {
        calendar->setObjectName(QStringLiteral("WatchRecordsCalendar"));
        calendar->setHorizontalHeaderFormat(QCalendarWidget::ShortDayNames);
        calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);

        QTextCharFormat headerFormat;
        headerFormat.setForeground(QColor(QStringLiteral("#F1F7FF")));
        headerFormat.setBackground(QColor(QStringLiteral("#102235")));
        calendar->setHeaderTextFormat(headerFormat);

        for (int day = Qt::Monday; day <= Qt::Sunday; ++day)
        {
            QTextCharFormat dayFormat = calendar->weekdayTextFormat(
                static_cast<Qt::DayOfWeek>(day));
            dayFormat.setForeground(QColor(QStringLiteral("#F1F7FF")));
            calendar->setWeekdayTextFormat(static_cast<Qt::DayOfWeek>(day), dayFormat);
        }
    }
    mBrandEdit = new QComboBox(mFormPanel);
    mBrandEdit->setEditable(true);
    mSeriesEdit = new QLineEdit(mFormPanel);
    mTypeEdit = new QComboBox(mFormPanel);
    mTypeEdit->setEditable(false);
    mTypeEdit->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    mTypeEdit->setMinimumContentsLength(24);
    populateWatchTypeOptions();
    mCaliberEdit = new QLineEdit(mFormPanel);
    mReferenceEdit = new QLineEdit(mFormPanel);
    mSerialEdit = new QLineEdit(mFormPanel);

    const auto addField = [fields, this](int row, int labelColumn,
                                         const QString& labelText, QWidget* editor)
    {
        QLabel* label = new QLabel(labelText, mFormPanel);
        label->setObjectName(QStringLiteral("WatchRecordsFieldLabel"));
        label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

        editor->setMinimumHeight(26);
        editor->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        fields->addWidget(label, row, labelColumn,
                          Qt::AlignRight | Qt::AlignVCenter);
        fields->addWidget(editor, row, labelColumn + 1);
    };

    addField(0, 0, QStringLiteral("Owner *"), ownerEditor);
    addField(0, 2, QStringLiteral("Record Date *"), mDateEdit);
    addField(1, 0, QStringLiteral("Brand"), mBrandEdit);
    addField(1, 2, QStringLiteral("Series"), mSeriesEdit);
    addField(2, 0, QStringLiteral("Watch Type *"), mTypeEdit);
    addField(2, 2, QStringLiteral("Caliber"), mCaliberEdit);
    addField(3, 0, QStringLiteral("Reference"), mReferenceEdit);
    addField(3, 2, QStringLiteral("Serial Number"), mSerialEdit);

    fields->setColumnMinimumWidth(0, 70);
    fields->setColumnMinimumWidth(2, 92);
    fields->setColumnStretch(1, 1);
    fields->setColumnStretch(3, 1);
    for (int row = 0; row < 4; ++row)
        fields->setRowMinimumHeight(row, 26);

    formPanelLayout->addLayout(fields);

    // Keep the record actions directly below the required fields.  They must
    // remain visible even when the application has less vertical space than
    // the standard desktop layout.  Optional Notes is placed after the action
    // row and is the first control allowed to shrink.
    QHBoxLayout* formButtons = new QHBoxLayout();
    formButtons->setSpacing(8);
    mSaveButton = new QPushButton(QStringLiteral("Create Record"), mFormPanel);
    mSaveButton->setObjectName(QStringLiteral("WatchRecordsSaveButton"));
    mSaveButton->setMinimumHeight(28);
    mClearFormButton = new QPushButton(QStringLiteral("Clear Form"), mFormPanel);
    mClearFormButton->setMinimumHeight(28);
    mWatchParametersButton = new QPushButton(
        QStringLiteral("Watch Parameters..."), mFormPanel);
    mWatchParametersButton->setObjectName(
        QStringLiteral("WatchRecordsParametersButton"));
    mWatchParametersButton->setMinimumHeight(28);
    mWatchParametersButton->setToolTip(
        QStringLiteral("Define the Custom watch tolerances used by the Radar Display."));
    mWatchParametersButton->setVisible(false);
    mDeleteButton = new QPushButton(QStringLiteral("Delete Record"), mFormPanel);
    mDeleteButton->setObjectName(QStringLiteral("WatchRecordsDeleteButton"));
    mDeleteButton->setMinimumHeight(28);
    formButtons->addWidget(mSaveButton);
    formButtons->addWidget(mClearFormButton);
    formButtons->addWidget(mWatchParametersButton);
    formButtons->addWidget(mDeleteButton);

    // Movement Type belongs to the watch record, not to global Watch Settings.
    // Keep it beside the record actions so its ownership is visually explicit.
    // The active application's capabilities change only after Save succeeds;
    // merely changing this unsaved field cannot add/remove the Polar tab.
    QLabel* movementTypeLabel = new QLabel(QStringLiteral("Movement Type"), mFormPanel);
    movementTypeLabel->setObjectName(QStringLiteral("WatchRecordsFieldLabel"));
    movementTypeLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    movementTypeLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    mMovementTypeEdit = new QComboBox(mFormPanel);
    mMovementTypeEdit->setObjectName(QStringLiteral("WatchRecordsMovementTypeCombo"));
    mMovementTypeEdit->setMinimumHeight(28);
    mMovementTypeEdit->setMinimumWidth(138);
    mMovementTypeEdit->setToolTip(QStringLiteral(
        "Movement Type is stored with this watch record. Tourbillon enables the Polar Display after the record is saved."));
    mMovementTypeEdit->addItem(
        QStringLiteral("Standard"),
        ChronoPulse::movementTypeStorageValue(ChronoPulse::MovementType::Standard));
    mMovementTypeEdit->addItem(
        QStringLiteral("Tourbillon"),
        ChronoPulse::movementTypeStorageValue(ChronoPulse::MovementType::Tourbillon));
    formButtons->addSpacing(8);
    formButtons->addWidget(movementTypeLabel);
    formButtons->addWidget(mMovementTypeEdit);
    formButtons->addStretch(1);
    formPanelLayout->addLayout(formButtons);

    QLabel* notesLabel = new QLabel(QStringLiteral("Notes"), mFormPanel);
    notesLabel->setObjectName(QStringLiteral("WatchRecordsFieldLabel"));
    notesLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    formPanelLayout->addWidget(notesLabel);
    mNotesEdit = new QPlainTextEdit(mFormPanel);
    mNotesEdit->setObjectName(QStringLiteral("WatchRecordsNotesEdit"));
    mNotesEdit->setPlaceholderText(
        QStringLiteral("Optional watch-specific notes or service information."));
    mNotesEdit->setToolTip(
        QStringLiteral("Enter optional watch-specific notes or service information."));
    mNotesEdit->setMaximumBlockCount(1000);

    // Notes is the only vertically expanding control in the form panel. This
    // keeps the title, instruction, fields, and action buttons grouped at the
    // top while giving useful extra height to editable content. The minimum
    // protects the compact 1280x750 layout from collapsing the editor.
    mNotesEdit->setMinimumHeight(42);
    mNotesEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    mNotesEdit->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    formPanelLayout->addWidget(mNotesEdit, 1);

    // Do not impose the former 340-pixel panel minimum.  On shorter screens it
    // forced the lower edge of the panel outside the visible tab.  The fixed
    // field, action, and compact Notes rows now determine the useful minimum.
    // Protect enough height for all four field rows, the action buttons, and
    // the Notes editor.  The search panel above now yields space first.
    mFormPanel->setMinimumHeight(300);
    lowerLayout->addWidget(mFormPanel, 3);

    QFrame* summaryPanel = makePanel(this);
    QVBoxLayout* summaryLayout = new QVBoxLayout(summaryPanel);
    summaryLayout->setContentsMargins(10, 7, 10, 7);
    summaryLayout->setSpacing(4);

    QHBoxLayout* summaryHeadingLayout = new QHBoxLayout();
    summaryHeadingLayout->setContentsMargins(0, 0, 0, 0);
    summaryHeadingLayout->setSpacing(8);
    summaryHeadingLayout->addWidget(makeSectionTitle(
        QStringLiteral("Stored Test Data by Position"), summaryPanel));
    summaryHeadingLayout->addStretch(1);
    summaryLayout->addLayout(summaryHeadingLayout);

    summaryLayout->addWidget(makeSectionSubtitle(
        QStringLiteral("Summary only; full timestamped samples remain stored for later displays."),
        summaryPanel));

    QFrame* activeRecordCard = new QFrame(summaryPanel);
    activeRecordCard->setObjectName(QStringLiteral("WatchRecordsActiveCard"));
    QVBoxLayout* activeCardLayout = new QVBoxLayout(activeRecordCard);
    activeCardLayout->setContentsMargins(8, 5, 8, 5);
    activeCardLayout->setSpacing(1);
    mActiveRecordIdLabel = new QLabel(activeRecordCard);
    mActiveRecordIdLabel->setObjectName(QStringLiteral("WatchRecordsActiveId"));
    mActiveRecordDescriptionLabel = new QLabel(activeRecordCard);
    mActiveRecordDescriptionLabel->setObjectName(QStringLiteral("WatchRecordsActiveDescription"));
    mActiveRecordDescriptionLabel->setWordWrap(true);
    activeCardLayout->addWidget(mActiveRecordIdLabel);
    activeCardLayout->addWidget(mActiveRecordDescriptionLabel);
    summaryLayout->addWidget(activeRecordCard);

    mPositionRuleLabel = new QLabel(
        QStringLiteral("Saving replaces existing data for that position."),
        summaryPanel);
    mPositionRuleLabel->setObjectName(QStringLiteral("WatchRecordsRuleLabel"));
    mPositionRuleLabel->setWordWrap(true);
    summaryLayout->addWidget(mPositionRuleLabel);

    mPositionSummaryTable = new QTableWidget(summaryPanel);
    mPositionSummaryTable->setColumnCount(4);
    mPositionSummaryTable->setHorizontalHeaderLabels(
        {QStringLiteral("Position"), QStringLiteral("Duration"),
         QStringLiteral("Samples"), QStringLiteral("Last Test")});
    configureTable(mPositionSummaryTable);

    // Keep every summary column user-resizable as well.  The defaults favor
    // the timestamp, while persistence lets each user keep a preferred balance
    // between Position, Duration, Samples, and Last Test across launches.
    if (QHeaderView* header = mPositionSummaryTable->horizontalHeader())
    {
        header->setSectionResizeMode(QHeaderView::Interactive);
        header->setSectionsMovable(false);
        header->setStretchLastSection(false);
    }
    mPositionSummaryTable->setColumnWidth(0, 72);
    mPositionSummaryTable->setColumnWidth(1, 88);
    mPositionSummaryTable->setColumnWidth(2, 76);
    mPositionSummaryTable->setColumnWidth(3, 175);
    mPositionSummaryTable->setSelectionMode(QAbstractItemView::NoSelection);
    mPositionSummaryTable->setMinimumHeight(110);
    summaryLayout->addWidget(mPositionSummaryTable, 1);
    summaryPanel->setMinimumHeight(300);
    lowerLayout->addWidget(summaryPanel, 2);

    // The lower work area receives all space not explicitly allocated to the
    // search panel. Within it, only Notes and the stored-position table expand;
    // labels and form rows remain top-aligned at their natural heights.
    outerLayout->addWidget(mLowerWorkArea, 1);
}

void WatchRecordsWidget::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateVerticalAllocation();
}

void WatchRecordsWidget::updateVerticalAllocation()
{
    if (!mSearchPanel || !mLowerWorkArea)
        return;

    const int verticalChrome = WatchRecordsSizing::OuterTopMargin
        + WatchRecordsSizing::OuterBottomMargin
        + WatchRecordsSizing::RegionSpacing;
    const int usableHeight = qMax(0, height() - verticalChrome);

    // Preserve enough baseline height for several complete owner/watch rows.
    // As the page grows, the list receives one third of the additional height;
    // two thirds remains available to Notes and stored-position data.
    const int pageGrowth = qMax(0, height() - WatchRecordsSizing::BaselinePageHeight);
    const int preferredSearchHeight = WatchRecordsSizing::BaselineSearchPanelHeight
        + pageGrowth / WatchRecordsSizing::SearchGrowthDivisor;

    // Never allow search growth to push the lower work area off-screen. The
    // maximum is derived from the current page height, so the allocation also
    // remains correct with platform-specific tab bars and display scaling.
    const int maximumSearchHeight = qMax(
        WatchRecordsSizing::MinimumSearchPanelHeight,
        usableHeight - WatchRecordsSizing::MinimumLowerWorkAreaHeight);
    const int searchHeight = qBound(
        WatchRecordsSizing::MinimumSearchPanelHeight,
        preferredSearchHeight,
        maximumSearchHeight);

    mSearchPanel->setFixedHeight(searchHeight);
}

void WatchRecordsWidget::connectUi()
{
    connect(mSearchButton, &QPushButton::clicked, this,
            [this]() { refreshSearchResults(); });
    connect(mSearchEdit, &QLineEdit::returnPressed, mSearchButton, &QPushButton::click);
    connect(mClearSearchButton, &QPushButton::clicked, this,
            [this]()
            {
                mSearchEdit->clear();
                mOwnerFilterCombo->setCurrentIndex(0);
                mBrandFilterCombo->setCurrentIndex(0);
                refreshSearchResults();
            });
    connect(mManageListsButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::manageOwnersAndBrands);
    connect(mOpenSelectedButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::loadSelectedSearchResult);
    connect(mCloseRecordButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::closeActiveWatch);
    connect(mSearchTable, &QTableWidget::cellDoubleClicked, this,
            [this](int, int) { loadSelectedSearchResult(); });
    connect(mNewRecordButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::startNewRecord);
    connect(mExportDatabaseButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::exportDatabase);
    connect(mImportDatabaseButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::importDatabase);
    connect(mSaveButton, &QPushButton::clicked, this, &WatchRecordsWidget::saveForm);
    connect(mClearFormButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::clearOrReloadForm);
    connect(mWatchParametersButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::editCustomWatchParameters);
    connect(mTypeEdit, qOverload<int>(&QComboBox::currentIndexChanged),
            this, [this](int) { updateWatchParametersUi(); });
    connect(mDeleteButton, &QPushButton::clicked, this, &WatchRecordsWidget::deleteCurrentWatch);
    connect(mExportSpreadsheetButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::exportSpreadsheet);
    connect(mExportPdfReportButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::exportPdfReport);
    connect(mNewOwnerButton, &QPushButton::clicked,
            this, &WatchRecordsWidget::toggleOwnerCreationMode);

    // sectionResized can fire many times during one mouse drag.  Queue one
    // short delayed save rather than writing a database preference per pixel.
    if (mSearchTable && mSearchTable->horizontalHeader())
    {
        connect(mSearchTable->horizontalHeader(), &QHeaderView::sectionResized,
                this, [this](int, int, int) { scheduleColumnWidthSave(); });
    }
    if (mPositionSummaryTable && mPositionSummaryTable->horizontalHeader())
    {
        connect(mPositionSummaryTable->horizontalHeader(), &QHeaderView::sectionResized,
                this, [this](int, int, int) { scheduleColumnWidthSave(); });
    }
}

void WatchRecordsWidget::restorePersistentColumnWidths()
{
    // Use versioned keys so a future table-column redesign can introduce new
    // defaults without trying to interpret an incompatible saved layout.
    restoreTableColumnWidths(
        mSearchTable, QStringLiteral("watch_records/watch_table_column_widths_v1"));
    restoreTableColumnWidths(
        mPositionSummaryTable, QStringLiteral("watch_records/test_table_column_widths_v1"));
}

void WatchRecordsWidget::scheduleColumnWidthSave()
{
    if (mColumnWidthSaveTimer)
        mColumnWidthSaveTimer->start();
}

void WatchRecordsWidget::savePersistentColumnWidths()
{
    saveTableColumnWidths(
        mSearchTable, QStringLiteral("watch_records/watch_table_column_widths_v1"));
    saveTableColumnWidths(
        mPositionSummaryTable, QStringLiteral("watch_records/test_table_column_widths_v1"));
}

void WatchRecordsWidget::restoreTableColumnWidths(QTableWidget* table,
                                                   const QString& settingKey)
{
    if (!table || !mDatabase || !mDatabase->isOpen())
        return;

    const QString stored = mDatabase->applicationSetting(settingKey);
    if (stored.isEmpty())
        return;

    const QStringList widthStrings = stored.split(QLatin1Char(','), Qt::KeepEmptyParts);
    if (widthStrings.size() != table->columnCount())
        return;

    QVector<int> widths;
    widths.reserve(widthStrings.size());
    for (const QString& widthString : widthStrings)
    {
        bool ok = false;
        const int width = widthString.toInt(&ok);

        // Reject the entire preference if any entry is corrupt.  This prevents
        // a partial restore from producing a confusing mixture of old and
        // factory widths.  The upper bound also guards against malformed data.
        if (!ok || width < 24 || width > 4000)
            return;

        widths.append(width);
    }

    for (int column = 0; column < widths.size(); ++column)
        table->setColumnWidth(column, widths.at(column));
}

void WatchRecordsWidget::saveTableColumnWidths(QTableWidget* table,
                                                const QString& settingKey)
{
    if (!table || !mDatabase || !mDatabase->isOpen())
        return;

    QStringList widths;
    widths.reserve(table->columnCount());
    for (int column = 0; column < table->columnCount(); ++column)
        widths.append(QString::number(table->columnWidth(column)));

    // A failure to save a UI preference must never interrupt watch-record
    // work.  The database API still receives the request, but preference-save
    // errors are intentionally non-modal and the defaults remain usable.
    mDatabase->setApplicationSetting(settingKey, widths.join(QLatin1Char(',')));
}

void WatchRecordsWidget::refreshFilters()
{
    if (!mDatabase || !mDatabase->isOpen())
        return;

    const qint64 previousOwnerFilterId = mOwnerFilterCombo->currentData().toLongLong();
    const QString previousBrand = mBrandFilterCombo->currentData().toString();
    const qint64 editOwnerId = mCreatingNewOwner
        ? -1
        : mOwnerEdit->currentData().toLongLong();
    const bool creatingNewOwner = mCreatingNewOwner;
    const QString newOwnerName = creatingNewOwner ? mOwnerEdit->currentText() : QString();
    const QString editBrand = mBrandEdit->currentText();

    QString error;
    const QVector<WatchOwner> ownerRecords = mDatabase->owners(&error);
    if (!error.isEmpty())
    {
        showDatabaseError(QStringLiteral("Watch Database"), error);
        return;
    }
    const QStringList brands = mDatabase->distinctBrands(&error);
    if (!error.isEmpty())
    {
        showDatabaseError(QStringLiteral("Watch Database"), error);
        return;
    }

    {
        const QSignalBlocker ownerFilterBlocker(mOwnerFilterCombo);
        mOwnerFilterCombo->clear();
        mOwnerFilterCombo->addItem(QStringLiteral("All owners"), qint64(-1));
        for (const WatchOwner& owner : ownerRecords)
            mOwnerFilterCombo->addItem(ownerDisplayText(owner), owner.id);
        const int ownerIndex = mOwnerFilterCombo->findData(previousOwnerFilterId);
        mOwnerFilterCombo->setCurrentIndex(ownerIndex >= 0 ? ownerIndex : 0);
    }
    {
        const QSignalBlocker ownerEditBlocker(mOwnerEdit);
        mOwnerEdit->setEditable(false);
        mOwnerEdit->clear();
        mOwnerEdit->addItem(QStringLiteral("Select owner..."), qint64(-1));
        for (const WatchOwner& owner : ownerRecords)
            mOwnerEdit->addItem(ownerDisplayText(owner), owner.id);

        if (creatingNewOwner)
        {
            mOwnerEdit->setEditable(true);
            mOwnerEdit->setCurrentIndex(-1);
            mOwnerEdit->setEditText(newOwnerName);
            if (mOwnerEdit->lineEdit())
                mOwnerEdit->lineEdit()->setPlaceholderText(QStringLiteral("Enter new owner name"));
        }
        else
        {
            if (mOwnerEdit->lineEdit())
                mOwnerEdit->lineEdit()->setPlaceholderText(QString());
            const int editOwnerIndex = mOwnerEdit->findData(editOwnerId);
            mOwnerEdit->setCurrentIndex(editOwnerIndex >= 0 ? editOwnerIndex : 0);
        }
    }
    {
        const QSignalBlocker brandFilterBlocker(mBrandFilterCombo);
        mBrandFilterCombo->clear();
        mBrandFilterCombo->addItem(QStringLiteral("All brands"), QString());
        for (const QString& brand : brands)
            mBrandFilterCombo->addItem(brand, brand);
        const int brandIndex = mBrandFilterCombo->findData(previousBrand);
        mBrandFilterCombo->setCurrentIndex(brandIndex >= 0 ? brandIndex : 0);
    }
    {
        const QSignalBlocker brandEditBlocker(mBrandEdit);
        mBrandEdit->clear();
        mBrandEdit->addItems(brands);
        mBrandEdit->setCurrentText(editBrand);
    }
}

void WatchRecordsWidget::refreshSearchResults(qint64 preferredWatchId)
{
    if (!mDatabase || !mDatabase->isOpen())
        return;

    QString error;
    mSearchRecords = mDatabase->searchWatches(
        mSearchEdit->text(),
        mOwnerFilterCombo->currentData().toLongLong(),
        mBrandFilterCombo->currentData().toString(),
        &error);
    if (!error.isEmpty())
    {
        showDatabaseError(QStringLiteral("Watch Search Failed"), error);
        return;
    }

    mSearchTable->setRowCount(static_cast<int>(mSearchRecords.size()));
    int rowToSelect = -1;
    for (int row = 0; row < static_cast<int>(mSearchRecords.size()); ++row)
    {
        const WatchRecord& record = mSearchRecords.at(row);
        QTableWidgetItem* ownerItem = item(
            QStringLiteral("%1  •  OWNER-%2")
                .arg(record.ownerName)
                .arg(record.ownerId, 6, 10, QLatin1Char('0')));
        ownerItem->setData(Qt::UserRole, record.id);
        mSearchTable->setItem(row, 0, ownerItem);
        mSearchTable->setItem(row, 1, item(record.brand));
        mSearchTable->setItem(row, 2, item(record.series));
        mSearchTable->setItem(row, 3, item(record.type));
        mSearchTable->setItem(row, 4, item(record.caliber));
        mSearchTable->setItem(row, 5, item(record.reference));
        mSearchTable->setItem(row, 6, item(record.serialNumber));
        mSearchTable->setItem(row, 7, item(formatLocalDateTime(record.lastTestUtc)));
        mSearchTable->setItem(row, 8, item(QStringLiteral("WATCH-%1").arg(record.id, 6, 10, QLatin1Char('0'))));
        if (record.id == preferredWatchId)
            rowToSelect = row;
    }

    if (rowToSelect >= 0)
        mSearchTable->selectRow(rowToSelect);
    else if (!mSearchRecords.isEmpty())
        mSearchTable->selectRow(0);
}

qint64 WatchRecordsWidget::selectedSearchWatchId() const
{
    // currentRow() can remain valid after clearSelection().  Use the actual
    // row selection so Open Selected never reopens an invisible stale item.
    const QModelIndexList selectedRows = mSearchTable->selectionModel()->selectedRows();
    if (selectedRows.size() != 1)
        return -1;

    QTableWidgetItem* ownerItem = mSearchTable->item(selectedRows.constFirst().row(), 0);
    return ownerItem ? ownerItem->data(Qt::UserRole).toLongLong() : -1;
}

void WatchRecordsWidget::loadSelectedSearchResult()
{
    const qint64 watchId = selectedSearchWatchId();
    if (watchId <= 0)
    {
        QMessageBox::information(this,
                                 QStringLiteral("No Watch Selected"),
                                 QStringLiteral("Select a watch record from the search results first."));
        return;
    }
    if (!confirmDiscardUnsavedChanges(QStringLiteral("open another watch record")))
        return;

    loadWatch(watchId);
}

void WatchRecordsWidget::startNewRecord()
{
    if (!confirmDiscardUnsavedChanges(QStringLiteral("start a new watch record")))
        return;

    clearForm(true);
    mSearchTable->clearSelection();
    mSearchTable->setCurrentItem(nullptr);
}

void WatchRecordsWidget::loadWatch(qint64 watchId)
{
    WatchRecord record;
    QString error;
    if (!mDatabase->watchById(watchId, &record, &error))
    {
        showDatabaseError(QStringLiteral("Unable to Open Watch"), error);
        return;
    }

    populateForm(record);
    setActiveWatch(record.id, &record);
    refreshPositionSummary();
}

void WatchRecordsWidget::closeActiveWatch()
{
    if (mActiveWatchId <= 0)
        return;

    if (!confirmDiscardUnsavedChanges(QStringLiteral("close the active watch record")))
        return;

    // Closing is deliberately non-destructive: the database row and all stored
    // measurements remain unchanged.  Only the active/form state is cleared.
    clearForm(true);
    mSearchTable->clearSelection();
    mSearchTable->setCurrentItem(nullptr);
}

WatchRecord WatchRecordsWidget::recordFromForm() const
{
    WatchRecord record;
    record.id = mEditingWatchId;
    record.ownerId = mCreatingNewOwner
        ? -1
        : mOwnerEdit->currentData().toLongLong();
    record.ownerName = mOwnerEdit->currentText();
    record.recordDate = mDateEdit->date();
    record.brand = mBrandEdit->currentText();
    record.series = mSeriesEdit->text();
    record.type = mTypeEdit->currentData().toString();
    if (WatchTolerances::isCustomWatchType(record.type))
        record.customToleranceProfile = mCustomToleranceDraft;
    record.caliber = mCaliberEdit->text();
    record.reference = mReferenceEdit->text();
    record.serialNumber = mSerialEdit->text();
    record.notes = mNotesEdit->toPlainText();

    // Movement Type is ordinary per-watch metadata. The combo stores stable
    // enum values rather than display text so future label changes cannot alter
    // the database contract. New records default to Standard.
    record.movementType = mMovementTypeEdit
        ? ChronoPulse::movementTypeFromStorageValue(
              mMovementTypeEdit->currentData().toInt())
        : ChronoPulse::MovementType::Standard;
    return record;
}

void WatchRecordsWidget::populateWatchTypeOptions(const QString& selectedType)
{
    if (!mTypeEdit)
        return;

    const QSignalBlocker blocker(mTypeEdit);
    mTypeEdit->clear();
    mTypeEdit->addItem(QStringLiteral("Select watch type..."), QString());
    for (const QString& watchType : WatchTolerances::supportedWatchTypes())
        mTypeEdit->addItem(watchType, watchType);

    const QString cleaned = selectedType.trimmed();
    int selectedIndex = cleaned.isEmpty() ? 0 : -1;
    for (int index = 1; index < mTypeEdit->count() && selectedIndex < 0; ++index)
    {
        if (mTypeEdit->itemData(index).toString().compare(
                cleaned, Qt::CaseInsensitive) == 0)
        {
            selectedIndex = index;
        }
    }
    if (selectedIndex < 0)
    {
        // Preserve visibility of records created by earlier versions without
        // pretending that their old free-form value has a tolerance profile.
        mTypeEdit->addItem(
            QStringLiteral("%1 (legacy - select a supported type)").arg(cleaned),
            cleaned);
        selectedIndex = mTypeEdit->count() - 1;
    }
    mTypeEdit->setCurrentIndex(selectedIndex);
}

void WatchRecordsWidget::populateForm(const WatchRecord& record)
{
    mEditingWatchId = record.id;
    setOwnerCreationMode(false);
    const int ownerIndex = mOwnerEdit->findData(record.ownerId);
    mOwnerEdit->setCurrentIndex(ownerIndex >= 0 ? ownerIndex : 0);
    mDateEdit->setDate(record.recordDate.isValid() ? record.recordDate : QDate::currentDate());
    mBrandEdit->setCurrentText(record.brand);
    mSeriesEdit->setText(record.series);
    mCustomToleranceDraft = record.customToleranceProfile;
    populateWatchTypeOptions(record.type);
    mCaliberEdit->setText(record.caliber);
    mReferenceEdit->setText(record.reference);
    mSerialEdit->setText(record.serialNumber);
    if (mMovementTypeEdit)
    {
        const int movementIndex = mMovementTypeEdit->findData(
            ChronoPulse::movementTypeStorageValue(record.movementType));
        mMovementTypeEdit->setCurrentIndex(movementIndex >= 0 ? movementIndex : 0);
    }
    mNotesEdit->setPlainText(record.notes);
    updateFormModeUi();
    captureFormBaseline();
}

void WatchRecordsWidget::clearForm(bool clearActiveRecord)
{
    mEditingWatchId = -1;
    setOwnerCreationMode(false);
    mOwnerEdit->setCurrentIndex(0);
    mDateEdit->setDate(QDate::currentDate());
    mBrandEdit->setCurrentIndex(-1);
    mBrandEdit->setEditText(QString());
    mSeriesEdit->clear();
    mCustomToleranceDraft = {};
    populateWatchTypeOptions();
    mCaliberEdit->clear();
    mReferenceEdit->clear();
    mSerialEdit->clear();
    if (mMovementTypeEdit)
        mMovementTypeEdit->setCurrentIndex(0);
    mNotesEdit->clear();

    if (clearActiveRecord)
        setActiveWatch(-1, nullptr);

    updateFormModeUi();
    captureFormBaseline();
}

void WatchRecordsWidget::clearOrReloadForm()
{
    if (mEditingWatchId > 0)
    {
        // In edit mode, "Clear Changes" means discard unsaved edits and reload
        // the persisted record rather than accidentally starting a new record.
        loadWatch(mEditingWatchId);
        return;
    }

    clearForm(true);
}

void WatchRecordsWidget::saveForm()
{
    WatchRecord record = recordFromForm();
    if (mCreatingNewOwner)
    {
        if (!isMeaningfulValue(record.ownerName))
        {
            QMessageBox::information(this,
                                     QStringLiteral("New Owner Name Required"),
                                     QStringLiteral("Enter a name for the new owner before saving the watch record."));
            mOwnerEdit->setFocus();
            return;
        }

        // A same-name owner may be the same person or a genuinely different
        // person.  Never guess: let the user select the existing owner or
        // deliberately confirm that a separate same-name owner is intended.
        if (!confirmSeparateSameNameOwner(record.ownerName))
            return;
    }
    else if (record.ownerId <= 0)
    {
        QMessageBox::information(this,
                                 QStringLiteral("Owner Required"),
                                 QStringLiteral("Select an existing owner or click New Owner and enter a name."));
        mOwnerEdit->setFocus();
        return;
    }

    if (!record.recordDate.isValid())
    {
        QMessageBox::information(this,
                                 QStringLiteral("Record Date Required"),
                                 QStringLiteral("Select a valid Record Date before saving."));
        mDateEdit->setFocus();
        return;
    }

    if (!WatchTolerances::isSupportedWatchType(record.type))
    {
        QMessageBox::information(
            this,
            QStringLiteral("Watch Type Required"),
            QStringLiteral("Select a standard Watch Type, or select Custom and define its Watch Parameters."));
        mTypeEdit->setFocus();
        return;
    }

    if (WatchTolerances::isCustomWatchType(record.type))
    {
        QString parameterError;
        if (!WatchTolerances::validateCustomProfile(
                record.customToleranceProfile, &parameterError))
        {
            QMessageBox::information(
                this,
                QStringLiteral("Watch Parameters Required"),
                parameterError.isEmpty()
                    ? QStringLiteral("Define valid Watch Parameters before saving this Custom watch record.")
                    : parameterError);
            mWatchParametersButton->setFocus();
            return;
        }
    }

    if (!isMeaningfulValue(record.brand)
        && !isMeaningfulValue(record.series)
        && !isMeaningfulValue(record.type)
        && !isMeaningfulValue(record.caliber)
        && !isMeaningfulValue(record.reference)
        && !isMeaningfulValue(record.serialNumber))
    {
        QMessageBox::information(
            this,
            QStringLiteral("Watch Identification Required"),
            QStringLiteral("Enter at least one of Brand, Series, Watch Type, Caliber, Reference, or Serial Number."));
        mBrandEdit->setFocus();
        return;
    }

    // Changing applicability must never destroy historical Polar data. If a
    // Tourbillon record with stored runs is being changed to Standard, make the
    // non-destructive consequence explicit before committing the metadata edit.
    if (record.id > 0
        && mHasFormBaseline
        && mFormBaseline.movementType == ChronoPulse::MovementType::Tourbillon
        && record.movementType == ChronoPulse::MovementType::Standard)
    {
        QString historyError;
        const bool hasTourbillonHistory =
            mDatabase->hasTourbillonData(record.id, &historyError);
        if (!historyError.isEmpty())
        {
            showDatabaseError(QStringLiteral("Unable to Check Tourbillon History"),
                              historyError);
            return;
        }
        if (hasTourbillonHistory)
        {
            const QMessageBox::StandardButton answer = QMessageBox::question(
                this,
                QStringLiteral("Change Movement Type to Standard?"),
                QStringLiteral(
                    "This watch has stored Tourbillon Polar measurements. "
                    "Changing Movement Type to Standard will hide the Polar Display, "
                    "but it will not delete those measurements. They will be available "
                    "again if this record is later changed back to Tourbillon.\n\n"
                    "Save this change?"),
                QMessageBox::Save | QMessageBox::Cancel,
                QMessageBox::Cancel);
            if (answer != QMessageBox::Save)
                return;
        }
    }

    QString error;
    const qint64 watchId = mDatabase->saveWatch(record, &error);
    if (watchId <= 0)
    {
        showDatabaseError(QStringLiteral("Unable to Save Watch"), error);
        return;
    }

    refreshFilters();
    refreshSearchResults(watchId);
    loadWatch(watchId);
}

void WatchRecordsWidget::deleteCurrentWatch()
{
    if (mEditingWatchId <= 0)
        return;

    const QMessageBox::StandardButton answer = QMessageBox::question(
        this,
        QStringLiteral("Delete Watch Record"),
        QStringLiteral("Delete this watch record and all of its stored measurement data, including Tourbillon runs?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (answer != QMessageBox::Yes)
        return;

    QString error;
    if (!mDatabase->deleteWatch(mEditingWatchId, &error))
    {
        showDatabaseError(QStringLiteral("Unable to Delete Watch"), error);
        return;
    }

    clearForm(true);
    refreshFilters();
    refreshSearchResults();
}

void WatchRecordsWidget::editCustomWatchParameters()
{
    if (!WatchTolerances::isCustomWatchType(
            mTypeEdit->currentData().toString()))
    {
        return;
    }

    WatchToleranceProfile editedProfile = mCustomToleranceDraft;
    if (!WatchCustomParametersDialog::editProfile(this, &editedProfile))
        return;

    mCustomToleranceDraft = editedProfile;
    updateWatchParametersUi();
}

void WatchRecordsWidget::updateWatchParametersUi()
{
    if (!mWatchParametersButton || !mTypeEdit)
        return;

    const bool customSelected = WatchTolerances::isCustomWatchType(
        mTypeEdit->currentData().toString());
    mWatchParametersButton->setVisible(customSelected);
    mWatchParametersButton->setEnabled(customSelected && !mTestRunning);

    if (!customSelected)
        return;

    QString profileError;
    const bool defined = WatchTolerances::validateCustomProfile(
        mCustomToleranceDraft, &profileError);
    mWatchParametersButton->setText(
        defined ? QStringLiteral("Watch Parameters...")
                : QStringLiteral("Watch Parameters... *"));
    mWatchParametersButton->setAccessibleDescription(
        defined
            ? QStringLiteral("Custom watch parameters are defined.")
            : QStringLiteral("Custom watch parameters are required before this record can be saved."));

    if (!defined)
    {
        mWatchParametersButton->setToolTip(
            QStringLiteral("Define the acceptable Rate Error, Beat Error, and horizontal/vertical Amplitude limits required for this Custom watch."));
        return;
    }

    mWatchParametersButton->setToolTip(
        QStringLiteral("Rate %1 to %2 s/day; Beat Error <= %3 ms; "
                       "Horizontal Amplitude %4 to %5 degrees; "
                       "Vertical Amplitude %6 to %7 degrees.")
            .arg(mCustomToleranceDraft.minimumRateSecondsPerDay, 0, 'f', 2)
            .arg(mCustomToleranceDraft.maximumRateSecondsPerDay, 0, 'f', 2)
            .arg(mCustomToleranceDraft.maximumBeatErrorMilliseconds, 0, 'f', 3)
            .arg(mCustomToleranceDraft.minimumHorizontalAmplitudeDegrees, 0, 'f', 1)
            .arg(mCustomToleranceDraft.maximumHorizontalAmplitudeDegrees, 0, 'f', 1)
            .arg(mCustomToleranceDraft.minimumVerticalAmplitudeDegrees, 0, 'f', 1)
            .arg(mCustomToleranceDraft.maximumVerticalAmplitudeDegrees, 0, 'f', 1));
}

void WatchRecordsWidget::toggleOwnerCreationMode()
{
    setOwnerCreationMode(!mCreatingNewOwner);
}

void WatchRecordsWidget::setOwnerCreationMode(bool createNewOwner)
{
    if (createNewOwner)
    {
        const qint64 selectedOwnerId = mOwnerEdit->currentData().toLongLong();
        if (selectedOwnerId > 0)
            mPreviousExistingOwnerId = selectedOwnerId;
    }

    mCreatingNewOwner = createNewOwner;
    mOwnerEdit->setEditable(createNewOwner);

    if (createNewOwner)
    {
        mOwnerEdit->setCurrentIndex(-1);
        mOwnerEdit->setEditText(QString());
        if (mOwnerEdit->lineEdit())
            mOwnerEdit->lineEdit()->setPlaceholderText(QStringLiteral("Enter new owner name"));
        mNewOwnerButton->setText(QStringLiteral("Use Existing"));
        mNewOwnerButton->setToolTip(
            QStringLiteral("Cancel new-owner entry and return to the existing-owner list."));
        mOwnerEdit->setFocus();
    }
    else
    {
        if (mOwnerEdit->lineEdit())
            mOwnerEdit->lineEdit()->setPlaceholderText(QString());
        const int restoreIndex = mOwnerEdit->findData(mPreviousExistingOwnerId);
        mOwnerEdit->setCurrentIndex(restoreIndex >= 0 ? restoreIndex : 0);
        mNewOwnerButton->setText(QStringLiteral("New Owner"));
        mNewOwnerButton->setToolTip(
            QStringLiteral("Enter a new owner name. The owner is created only when the watch record is saved."));
    }
}

void WatchRecordsWidget::updateFormModeUi()
{
    const bool editingExistingRecord = mEditingWatchId > 0;

    if (editingExistingRecord)
    {
        mFormTitleLabel->setText(QStringLiteral("Watch Information"));
        mFormStatusLabel->setText(
            QStringLiteral("Editing WATCH-%1").arg(mEditingWatchId, 6, 10, QLatin1Char('0')));
        mFormSubtitleLabel->setText(
            QStringLiteral("Change the watch information below, including Movement Type, then click Save Changes. Custom records require Watch Parameters."));
        mSaveButton->setText(QStringLiteral("Save Changes"));
        mClearFormButton->setText(QStringLiteral("Clear Changes"));
    }
    else
    {
        mFormTitleLabel->setText(QStringLiteral("Create New Watch Record"));
        mFormStatusLabel->setText(QStringLiteral("New record — not yet saved"));
        mFormSubtitleLabel->setText(
            QStringLiteral("Choose an owner, Record Date, Watch Type, and Movement Type. Custom records also require Watch Parameters."));
        mSaveButton->setText(QStringLiteral("Create Record"));
        mClearFormButton->setText(QStringLiteral("Clear Form"));
    }

    // Delete is irrelevant while creating a record, so remove it from the row
    // instead of showing a disabled destructive action.
    mDeleteButton->setVisible(editingExistingRecord);
    mDeleteButton->setEnabled(editingExistingRecord && !mTestRunning);
    updateWatchParametersUi();
}

void WatchRecordsWidget::updateCloseRecordButtonState()
{
    mCloseRecordButton->setEnabled(mActiveWatchId > 0 && !mTestRunning);
}

void WatchRecordsWidget::captureFormBaseline()
{
    mFormBaseline = recordFromForm();
    mBaselineCreatingNewOwner = mCreatingNewOwner;
    mHasFormBaseline = true;
}

bool WatchRecordsWidget::hasUnsavedFormChanges() const
{
    if (!mHasFormBaseline)
        return false;

    const WatchRecord current = recordFromForm();
    if (current.id != mFormBaseline.id
        || mCreatingNewOwner != mBaselineCreatingNewOwner)
    {
        return true;
    }

    // Existing owners are identified by OwnerID.  A newly entered owner has no
    // ID yet, so its typed name is part of the unsaved form state instead.
    if (mCreatingNewOwner)
    {
        if (current.ownerName != mFormBaseline.ownerName)
            return true;
    }
    else if (current.ownerId != mFormBaseline.ownerId)
    {
        return true;
    }

    return current.recordDate != mFormBaseline.recordDate
        || current.brand != mFormBaseline.brand
        || current.series != mFormBaseline.series
        || current.type != mFormBaseline.type
        || !WatchTolerances::profilesEqual(current.customToleranceProfile,
                                            mFormBaseline.customToleranceProfile)
        || current.caliber != mFormBaseline.caliber
        || current.reference != mFormBaseline.reference
        || current.serialNumber != mFormBaseline.serialNumber
        || current.movementType != mFormBaseline.movementType
        || current.notes != mFormBaseline.notes;
}

bool WatchRecordsWidget::confirmDiscardUnsavedChanges(const QString& actionDescription)
{
    if (!hasUnsavedFormChanges())
        return true;

    const QMessageBox::StandardButton answer = QMessageBox::warning(
        this,
        QStringLiteral("Discard Unsaved Changes?"),
        QStringLiteral("Discard the unsaved form changes and %1?").arg(actionDescription),
        QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Cancel);
    return answer == QMessageBox::Discard;
}

bool WatchRecordsWidget::confirmReadyForPositionTest()
{
    if (!hasUnsavedFormChanges())
        return true;

    QMessageBox::warning(
        this,
        QStringLiteral("Unsaved Watch Record Changes"),
        QStringLiteral("Save the watch-record changes or use Clear Changes before starting a positioned test. "
                       "The measurement cannot be recorded while the displayed form differs from the active database record."));
    return false;
}

bool WatchRecordsWidget::confirmSeparateSameNameOwner(const QString& ownerName)
{
    QString error;
    const QVector<WatchOwner> ownerRecords = mDatabase->owners(&error);
    if (!error.isEmpty())
    {
        showDatabaseError(QStringLiteral("Unable to Check Owner Name"), error);
        return false;
    }

    const QString ownerKey = ownerName.simplified().toCaseFolded();
    QVector<WatchOwner> matchingOwners;
    for (const WatchOwner& owner : ownerRecords)
    {
        if (owner.name.simplified().toCaseFolded() == ownerKey)
            matchingOwners.push_back(owner);
    }

    if (matchingOwners.isEmpty())
        return true;

    QMessageBox messageBox(this);
    messageBox.setIcon(QMessageBox::Warning);
    messageBox.setWindowTitle(QStringLiteral("Owner Name Already Exists"));
    messageBox.setText(
        matchingOwners.size() == 1
            ? QStringLiteral("An owner named \"%1\" already exists.").arg(ownerName.simplified())
            : QStringLiteral("%1 owners named \"%2\" already exist.")
                  .arg(matchingOwners.size())
                  .arg(ownerName.simplified()));
    messageBox.setInformativeText(
        QStringLiteral("Choose Select Existing Owner to use an existing owner record, or "
                       "Create Separate Owner if this is a different person with the same name."));

    QPushButton* selectExistingButton = messageBox.addButton(
        QStringLiteral("Select Existing Owner"), QMessageBox::AcceptRole);
    QPushButton* createSeparateButton = messageBox.addButton(
        QStringLiteral("Create Separate Owner"), QMessageBox::ActionRole);
    messageBox.addButton(QMessageBox::Cancel);
    messageBox.setDefaultButton(selectExistingButton);
    messageBox.exec();

    if (messageBox.clickedButton() == createSeparateButton)
        return true;

    if (messageBox.clickedButton() == selectExistingButton)
    {
        qint64 selectedOwnerId = matchingOwners.first().id;
        if (matchingOwners.size() > 1)
        {
            QStringList choices;
            choices.reserve(matchingOwners.size());
            for (const WatchOwner& owner : matchingOwners)
                choices.push_back(ownerDisplayText(owner));

            bool accepted = false;
            const QString selectedText = QInputDialog::getItem(
                this,
                QStringLiteral("Select Existing Owner"),
                QStringLiteral("Choose the correct owner record:"),
                choices,
                0,
                false,
                &accepted);
            if (!accepted)
                return false;

            const int selectedIndex = choices.indexOf(selectedText);
            if (selectedIndex < 0)
                return false;
            selectedOwnerId = matchingOwners.at(selectedIndex).id;
        }

        setOwnerCreationMode(false);
        const int ownerIndex = mOwnerEdit->findData(selectedOwnerId);
        mOwnerEdit->setCurrentIndex(ownerIndex >= 0 ? ownerIndex : 0);
        mOwnerEdit->setFocus();
    }

    return false;
}

void WatchRecordsWidget::setActiveWatch(qint64 watchId, const WatchRecord* record)
{
    const bool changed = mActiveWatchId != watchId;
    mActiveWatchId = watchId;

    // Capabilities are derived from the persisted active record, never from an
    // unsaved edit. This keeps Polar-tab visibility and run eligibility atomic
    // with successful Watch Record saves.
    mActiveMovementType = ChronoPulse::MovementType::Standard;
    if (mActiveWatchId > 0)
    {
        if (record)
        {
            mActiveMovementType = record->movementType;
        }
        else if (mDatabase && mDatabase->isOpen())
        {
            WatchRecord loaded;
            if (mDatabase->watchById(mActiveWatchId, &loaded, nullptr))
                mActiveMovementType = loaded.movementType;
        }
    }

    updateCloseRecordButtonState();
    updateActiveRecordPanel(record);
    // Re-emit when a loaded record is supplied even if the ID is unchanged.
    // This keeps database-backed analysis tabs synchronized after edits to
    // the active record's descriptive fields.
    if (changed || record)
        emit activeWatchChanged(mActiveWatchId);
}

void WatchRecordsWidget::updateActiveRecordPanel(const WatchRecord* record)
{
    WatchRecord loadedRecord;
    const WatchRecord* displayRecord = record;
    if (!displayRecord && mActiveWatchId > 0)
    {
        QString error;
        if (mDatabase->watchById(mActiveWatchId, &loadedRecord, &error))
            displayRecord = &loadedRecord;
    }

    if (!displayRecord || mActiveWatchId <= 0)
    {
        mActiveRecordIdLabel->setText(QStringLiteral("No active watch record"));
        mActiveRecordDescriptionLabel->setText(
            QStringLiteral("Select or create a record before running a test with a watch position selected."));
        mPositionSummaryTable->setRowCount(0);
        mHasStoredPositionData = false;
        mHasStoredTourbillonData = false;
        mHasStoredIsoData = false;
        mHasStoredPowerReserveData = false;
        updateExportActionStates();
        return;
    }

    mActiveRecordIdLabel->setText(
        QStringLiteral("WATCH-%1").arg(displayRecord->id, 6, 10, QLatin1Char('0')));
    mActiveRecordDescriptionLabel->setText(
        QStringLiteral("Owner: %1 (OWNER-%2)  •  %3 %4  •  %5  •  Reference %6  •  Serial %7")
            .arg(displayRecord->ownerName)
            .arg(displayRecord->ownerId, 6, 10, QLatin1Char('0'))
            .arg(displayRecord->brand)
            .arg(displayRecord->series)
            .arg(displayRecord->type)
            .arg(displayRecord->reference)
            .arg(displayRecord->serialNumber));
}

void WatchRecordsWidget::setPositionNomenclature(
    WatchAnalysis::PositionNomenclature nomenclature)
{
    if (mPositionNomenclature == nomenclature)
        return;
    mPositionNomenclature = nomenclature;
    refreshPositionSummary();
}

void WatchRecordsWidget::refreshStoredData()
{
    refreshPositionSummary();
}

void WatchRecordsWidget::refreshPositionSummary()
{
    mPositionSummaryTable->setRowCount(0);
    mHasStoredPositionData = false;
    mHasStoredTourbillonData = false;
    mHasStoredIsoData = false;
    mHasStoredPowerReserveData = false;
    if (!mDatabase || !mDatabase->isOpen() || mActiveWatchId <= 0)
    {
        updateExportActionStates();
        return;
    }

    QString error;
    const QVector<WatchPositionSummary> summaries =
        mDatabase->positionSummaries(mActiveWatchId, &error);
    if (!error.isEmpty())
    {
        updateExportActionStates();
        showDatabaseError(QStringLiteral("Unable to Load Position Data"), error);
        return;
    }

    mHasStoredTourbillonData = mDatabase->hasTourbillonData(mActiveWatchId, &error);
    if (!error.isEmpty())
    {
        updateExportActionStates();
        showDatabaseError(QStringLiteral("Unable to Load Tourbillon Data"), error);
        return;
    }

    mHasStoredIsoData = mDatabase->hasIsoData(mActiveWatchId, &error);
    if (!error.isEmpty())
    {
        updateExportActionStates();
        showDatabaseError(QStringLiteral("Unable to Load ISO Data"), error);
        return;
    }

    mHasStoredPowerReserveData = !mDatabase->powerReserveRuns(mActiveWatchId, &error).isEmpty();
    if (!error.isEmpty())
    {
        updateExportActionStates();
        showDatabaseError(QStringLiteral("Unable to Load Power Reserve Data"), error);
        return;
    }

    mPositionSummaryTable->setRowCount(static_cast<int>(summaries.size()));
    for (int row = 0; row < static_cast<int>(summaries.size()); ++row)
    {
        const WatchPositionSummary& summary = summaries.at(row);
        QTableWidgetItem* positionItem = item(
            WatchAnalysis::shortPositionName(
                summary.position, mPositionNomenclature));
        positionItem->setToolTip(WatchAnalysis::longPositionName(
            summary.position, mPositionNomenclature));
        mPositionSummaryTable->setItem(row, 0, positionItem);
        mPositionSummaryTable->setItem(row, 1, item(formatDuration(summary.durationMilliseconds)));
        mPositionSummaryTable->setItem(row, 2, item(QString::number(summary.sampleCount)));
        mPositionSummaryTable->setItem(row, 3, item(formatLocalDateTime(summary.lastTestUtc)));
        if (summary.sampleCount > 0)
            mHasStoredPositionData = true;
    }
    updateExportActionStates();
}

void WatchRecordsWidget::updateExportActionStates()
{
    const bool databaseReady = mDatabase && mDatabase->isOpen();
    const bool fileActionsAvailable = databaseReady
        && !mTestRunning && !mExportActionInProgress;
    if (mExportDatabaseButton)
        mExportDatabaseButton->setEnabled(fileActionsAvailable);
    if (mImportDatabaseButton)
        mImportDatabaseButton->setEnabled(fileActionsAvailable);
    if (mExportSpreadsheetButton)
        mExportSpreadsheetButton->setEnabled(fileActionsAvailable);
    if (mExportPdfReportButton)
    {
        mExportPdfReportButton->setEnabled(
            fileActionsAvailable && mActiveWatchId > 0
            && (mHasStoredPositionData || mHasStoredTourbillonData
                || mHasStoredIsoData || mHasStoredPowerReserveData));
    }
}

void WatchRecordsWidget::exportSpreadsheet()
{
    if (!mDatabase || !mDatabase->isOpen())
    {
        QMessageBox::warning(this,
                             QStringLiteral("Watch Database"),
                             QStringLiteral("The watch database is not open."));
        return;
    }

    bool exportAll = mActiveWatchId <= 0;
    if (mActiveWatchId > 0)
    {
        const QStringList choices =
        {
            QStringLiteral("Active Watch Record"),
            QStringLiteral("All Watch Records")
        };
        bool accepted = false;
        const QString selected = QInputDialog::getItem(
            this,
            QStringLiteral("Export Watch Records"),
            QStringLiteral("Choose what to export:"),
            choices,
            0,
            false,
            &accepted);
        if (!accepted)
            return;
        exportAll = selected == choices.at(1);
    }

    QString suggestedName;
    if (exportAll)
    {
        suggestedName = QStringLiteral("ChronoPulse_Watch_Records_%1.xlsx")
            .arg(QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")));
    }
    else
    {
        WatchRecord activeRecord;
        QString error;
        if (!mDatabase->watchById(mActiveWatchId, &activeRecord, &error))
        {
            showDatabaseError(QStringLiteral("Unable to Export Watch"), error);
            return;
        }

        suggestedName = suggestedActiveWatchExportName(
            activeRecord, QStringLiteral(".xlsx"));
    }

    QString documentsDirectory = QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation);
    if (documentsDirectory.isEmpty())
        documentsDirectory = QDir::homePath();
    const QString initialPath = QDir(documentsDirectory).filePath(suggestedName);

    QString filePath = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Watch Records Spreadsheet"),
        initialPath,
        QStringLiteral("Excel Workbook (*.xlsx)"));
    if (filePath.isEmpty())
        return;
    if (!filePath.endsWith(QStringLiteral(".xlsx"), Qt::CaseInsensitive))
        filePath += QStringLiteral(".xlsx");

    mExportActionInProgress = true;
    updateExportActionStates();
    QApplication::setOverrideCursor(Qt::WaitCursor);

    QString error;
    const bool exported = exportAll
        ? WatchRecordsSpreadsheetExporter::exportAllWatches(
              mDatabase, filePath, &error)
        : WatchRecordsSpreadsheetExporter::exportActiveWatch(
              mDatabase, mActiveWatchId, filePath, &error);

    QApplication::restoreOverrideCursor();
    mExportActionInProgress = false;
    updateExportActionStates();

    if (!exported)
    {
        QMessageBox::critical(
            this,
            QStringLiteral("Spreadsheet Export Failed"),
            error.isEmpty()
                ? QStringLiteral("ChronoPulse could not create the spreadsheet.")
                : error);
        return;
    }

    QMessageBox::information(
        this,
        QStringLiteral("Spreadsheet Exported"),
        QStringLiteral("The watch-record spreadsheet was saved to:\n%1")
            .arg(QDir::toNativeSeparators(filePath)));
}

bool WatchRecordsWidget::choosePdfReportOptions(WatchRecordsPdfReportOptions& reportOptions)
{
    // Keep report choices in one compact dialog. Specialized test histories
    // can grow indefinitely, so each defaults to its latest measurement rather
    // than silently generating a section for every historical run/test.
    QDialog detailDialog(this);
    detailDialog.setWindowTitle(QStringLiteral("PDF Report Detail"));
    auto* detailLayout = new QVBoxLayout(&detailDialog);
    detailLayout->setContentsMargins(14, 12, 14, 12);
    detailLayout->setSpacing(10);

    auto* detailText = new QLabel(QStringLiteral(
        "Choose the optional detail to include in the ChronoPulse report."),
        &detailDialog);
    detailText->setWordWrap(true);
    detailLayout->addWidget(detailText);

    auto* tracesCheck = new QCheckBox(
        QStringLiteral("Include a separate detailed trace page for every recorded standard position"),
        &detailDialog);
    tracesCheck->setChecked(false);
    tracesCheck->setEnabled(mHasStoredPositionData);
    detailLayout->addWidget(tracesCheck);

    auto* historyLayout = new QFormLayout;
    detailLayout->addLayout(historyLayout);
    auto* tourbillonChoice = addReportHistoryChoice(mHasStoredTourbillonData,
        QStringLiteral("Tourbillon Polar"), {
            {QStringLiteral("Latest Run"), static_cast<int>(WatchRecordsTourbillonRunSelection::LatestRun)},
            {QStringLiteral("All Runs"), static_cast<int>(WatchRecordsTourbillonRunSelection::AllRuns)},
            {QStringLiteral("Selected Runs…"), static_cast<int>(WatchRecordsTourbillonRunSelection::SelectedRuns)}},
        QStringLiteral("Latest Run keeps routine reports concise. All Runs includes the complete "
                       "Tourbillon history. Selected Runs lets you choose an explicit subset."),
        historyLayout, &detailDialog);
    auto* isoChoice = addReportHistoryChoice(mHasStoredIsoData,
        QStringLiteral("Isochronism"), {
            {QStringLiteral("Latest Test"), static_cast<int>(WatchRecordsIsoTestSelection::LatestTest)},
            {QStringLiteral("All Tests"), static_cast<int>(WatchRecordsIsoTestSelection::AllTests)},
            {QStringLiteral("Selected Tests…"), static_cast<int>(WatchRecordsIsoTestSelection::SelectedTests)}},
        QStringLiteral("Latest Test keeps routine reports concise. All Tests includes the "
                       "complete ISO history. Selected Tests lets you choose an explicit subset."),
        historyLayout, &detailDialog);
    auto* powerReserveChoice = addReportHistoryChoice(mHasStoredPowerReserveData,
        QStringLiteral("Power Reserve"), {
            {QStringLiteral("Latest Test"), static_cast<int>(WatchRecordsPowerReserveTestSelection::LatestTest)},
            {QStringLiteral("All Tests"), static_cast<int>(WatchRecordsPowerReserveTestSelection::AllTests)},
            {QStringLiteral("Selected Tests..."), static_cast<int>(WatchRecordsPowerReserveTestSelection::SelectedTests)}},
        QStringLiteral("Include the latest Power Reserve test by default, the complete history, or a selected subset. "
                       "Partial observations remain labeled partial."),
        historyLayout, &detailDialog);

    auto* detailButtons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &detailDialog);
    connect(detailButtons, &QDialogButtonBox::accepted,
            &detailDialog, &QDialog::accept);
    connect(detailButtons, &QDialogButtonBox::rejected,
            &detailDialog, &QDialog::reject);
    detailLayout->addWidget(detailButtons);

    if (detailDialog.exec() != QDialog::Accepted)
        return false;

    reportOptions.includeIndividualPositionTraces = tracesCheck->isChecked();
    if (tourbillonChoice)
        reportOptions.tourbillonRunSelection = static_cast<WatchRecordsTourbillonRunSelection>(
            tourbillonChoice->currentData().toInt());
    if (isoChoice)
        reportOptions.isoTestSelection = static_cast<WatchRecordsIsoTestSelection>(
            isoChoice->currentData().toInt());
    if (powerReserveChoice)
        reportOptions.powerReserveTestSelection = static_cast<WatchRecordsPowerReserveTestSelection>(
            powerReserveChoice->currentData().toInt());

    // Short-circuit on cancellation/error before asking for a destination.
    return selectPdfTourbillonRuns(reportOptions)
        && selectPdfIsoTests(reportOptions)
        && selectPdfPowerReserveTests(reportOptions);
}

bool WatchRecordsWidget::selectPdfTourbillonRuns(WatchRecordsPdfReportOptions& reportOptions)
{
    if (reportOptions.tourbillonRunSelection != WatchRecordsTourbillonRunSelection::SelectedRuns)
        return true;

    QString error;
    const QVector<WatchTourbillonRunSummary> runs =
        mDatabase->tourbillonRunSummaries(mActiveWatchId, &error);
    if (!error.isEmpty())
    {
        showDatabaseError(QStringLiteral("Unable to Select Tourbillon Runs"), error);
        return false;
    }

    TourbillonRunHistoryDialog selector(
        runs, mPositionNomenclature,
        TourbillonRunHistoryDialog::Mode::SelectForReport, this);
    if (selector.exec() != QDialog::Accepted)
        return false;
    reportOptions.selectedTourbillonRunIds = selector.selectedRunIds();
    if (reportOptions.selectedTourbillonRunIds.isEmpty())
        return false;
    return true;
}

bool WatchRecordsWidget::selectPdfIsoTests(WatchRecordsPdfReportOptions& reportOptions)
{
    if (reportOptions.isoTestSelection != WatchRecordsIsoTestSelection::SelectedTests)
        return true;

    QString error;
    const QVector<WatchIsoTestSummary> summaries =
        mDatabase->isoTestSummaries(mActiveWatchId, &error);
    if (!error.isEmpty())
    {
        showDatabaseError(
            QStringLiteral("Unable to Select ISO Tests"), error);
        return false;
    }

    QVector<WatchIsoTestSummary> reportable;
    for (const WatchIsoTestSummary& summary : summaries)
    {
        if (summary.zeroHourPositionCount > 0
            || summary.elapsedPositionCount > 0)
        {
            reportable.push_back(summary);
        }
    }
    if (reportable.isEmpty())
        return false;

    IsochronismTestHistoryDialog selector(
        reportable, -1,
        IsochronismTestHistoryDialog::Mode::SelectForReport, this);
    if (selector.exec() != QDialog::Accepted)
        return false;
    reportOptions.selectedIsoTestIds = selector.selectedTestIds();
    if (reportOptions.selectedIsoTestIds.isEmpty())
        return false;
    return true;
}

bool WatchRecordsWidget::selectPdfPowerReserveTests(WatchRecordsPdfReportOptions& reportOptions)
{
    if (reportOptions.powerReserveTestSelection != WatchRecordsPowerReserveTestSelection::SelectedTests)
        return true;

    QString error;
    const auto runs = mDatabase->powerReserveRuns(mActiveWatchId, &error);
    if (!error.isEmpty())
    {
        showDatabaseError(QStringLiteral("Unable to Select Power Reserve Tests"), error);
        return false;
    }
    reportOptions.selectedPowerReserveTestIds =
        choosePowerReserveReportTests(runs, mPositionNomenclature, this);
    if (reportOptions.selectedPowerReserveTestIds.isEmpty())
        return false;
    return true;
}

void WatchRecordsWidget::exportPdfReport()
{
    if (!mDatabase || !mDatabase->isOpen())
    {
        QMessageBox::warning(this,
                             QStringLiteral("Watch Database"),
                             QStringLiteral("The watch database is not open."));
        return;
    }
    if (mActiveWatchId <= 0
        || (!mHasStoredPositionData && !mHasStoredTourbillonData
            && !mHasStoredIsoData && !mHasStoredPowerReserveData))
    {
        QMessageBox::information(
            this,
            QStringLiteral("No Measurement Data"),
            QStringLiteral(
                "Open a watch with stored position, Tourbillon, Power Reserve, or ISO data "
                "before exporting a PDF report."));
        return;
    }

    WatchRecord activeRecord;
    QString error;
    if (!mDatabase->watchById(mActiveWatchId, &activeRecord, &error))
    {
        showDatabaseError(QStringLiteral("Unable to Export PDF Report"), error);
        return;
    }

    WatchRecordsPdfReportOptions reportOptions;

    if (!choosePdfReportOptions(reportOptions))
        return;

    QString documentsDirectory = QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation);
    if (documentsDirectory.isEmpty())
        documentsDirectory = QDir::homePath();
    const QString initialPath = QDir(documentsDirectory).filePath(
        suggestedActiveWatchExportName(activeRecord, QStringLiteral(".pdf")));

    QString filePath = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export ChronoPulse PDF Report"),
        initialPath,
        QStringLiteral("PDF Document (*.pdf)"));
    if (filePath.isEmpty())
        return;
    if (!filePath.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        filePath += QStringLiteral(".pdf");

    mExportActionInProgress = true;
    updateExportActionStates();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool exported = WatchRecordsPdfReportExporter::exportActiveWatch(
        mDatabase, mActiveWatchId, mPositionNomenclature, filePath,
        reportOptions, &error);
    QApplication::restoreOverrideCursor();
    mExportActionInProgress = false;
    updateExportActionStates();

    if (!exported)
    {
        QMessageBox::critical(
            this,
            QStringLiteral("PDF Report Export Failed"),
            error.isEmpty()
                ? QStringLiteral("ChronoPulse could not create the PDF report.")
                : error);
        return;
    }

    QMessageBox::information(
        this,
        QStringLiteral("PDF Report Exported"),
        QStringLiteral("The ChronoPulse watch report was saved to:\n%1")
            .arg(QDir::toNativeSeparators(filePath)));
}

void WatchRecordsWidget::exportDatabase()
{
    if (!mDatabase || !mDatabase->isOpen())
    {
        QMessageBox::warning(this,
                             QStringLiteral("Watch Database"),
                             QStringLiteral("The watch database is not open."));
        return;
    }
    if (mTestRunning)
        return;

    // Persist any just-finished column resize before creating the snapshot so
    // a transferred database carries the user's current Watch Records layout.
    // Stop the debounce timer first so it cannot fire later against a newly
    // imported database.
    if (mColumnWidthSaveTimer)
        mColumnWidthSaveTimer->stop();
    savePersistentColumnWidths();

    QString documentsDirectory = QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation);
    if (documentsDirectory.isEmpty())
        documentsDirectory = QDir::homePath();

    const QString suggestedName = QStringLiteral("ChronoPulse_Database_%1.sqlite")
        .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HHmmss")));
    QString filePath = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export ChronoPulse Database"),
        QDir(documentsDirectory).filePath(suggestedName),
        QStringLiteral("SQLite Database (*.sqlite);;All Files (*)"));
    if (filePath.isEmpty())
        return;
    if (!filePath.endsWith(QStringLiteral(".sqlite"), Qt::CaseInsensitive))
        filePath += QStringLiteral(".sqlite");

    mExportActionInProgress = true;
    updateExportActionStates();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString error;
    const bool exported = mDatabase->exportSnapshot(filePath, &error);
    QApplication::restoreOverrideCursor();
    mExportActionInProgress = false;
    updateExportActionStates();

    if (!exported)
    {
        showDatabaseError(QStringLiteral("Database Export Failed"), error);
        return;
    }

    QMessageBox::information(
        this,
        QStringLiteral("Database Exported"),
        QStringLiteral("A complete ChronoPulse database backup was saved to:\n%1")
            .arg(QDir::toNativeSeparators(filePath)));
}

void WatchRecordsWidget::importDatabase()
{
    if (!mDatabase || !mDatabase->isOpen())
    {
        QMessageBox::warning(this,
                             QStringLiteral("Watch Database"),
                             QStringLiteral("The watch database is not open."));
        return;
    }
    if (mTestRunning)
        return;

    // Database replacement is intentionally unavailable while form edits are
    // pending.  This prevents a destructive operation from silently discarding
    // values that have not yet reached SQLite.
    if (hasUnsavedFormChanges())
    {
        QMessageBox::information(
            this,
            QStringLiteral("Unsaved Watch Record Changes"),
            QStringLiteral("Save or clear the current watch-record changes before importing a database."));
        return;
    }

    QString documentsDirectory = QStandardPaths::writableLocation(
        QStandardPaths::DocumentsLocation);
    if (documentsDirectory.isEmpty())
        documentsDirectory = QDir::homePath();

    const QString sourcePath = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("Import ChronoPulse Database"),
        documentsDirectory,
        QStringLiteral("SQLite Database (*.sqlite *.sqlite3 *.db);;All Files (*)"));
    if (sourcePath.isEmpty())
        return;

    const QString activePath = QFileInfo(mDatabase->databaseFilePath()).absoluteFilePath();
    if (QFileInfo(sourcePath).absoluteFilePath() == activePath)
    {
        QMessageBox::information(
            this,
            QStringLiteral("Database Already Active"),
            QStringLiteral("The selected file is already the active ChronoPulse database."));
        return;
    }

    QTemporaryDir stagingDirectory;
    QString stagedPath;
    QString error;
    int sourceSchemaVersion = 0;
    int importedWatchCount = 0;

    mExportActionInProgress = true;
    updateExportActionStates();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool prepared = prepareImportDatabase(sourcePath,
                                                &stagingDirectory,
                                                &stagedPath,
                                                &sourceSchemaVersion,
                                                &importedWatchCount,
                                                &error);
    QApplication::restoreOverrideCursor();
    mExportActionInProgress = false;
    updateExportActionStates();

    if (!prepared)
    {
        showDatabaseError(QStringLiteral("Invalid ChronoPulse Database"), error);
        return;
    }

    const QMessageBox::StandardButton confirmation = QMessageBox::warning(
        this,
        QStringLiteral("Replace Watch Database?"),
        QStringLiteral(
            "The selected database is valid.\n\n"
            "Schema version: %1\n"
            "Watch records: %2\n\n"
            "Importing it will replace the current ChronoPulse watch database. "
            "ChronoPulse will automatically create a timestamped backup of the current database first.\n\n"
            "Continue with the import?")
            .arg(sourceSchemaVersion)
            .arg(importedWatchCount),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (confirmation != QMessageBox::Yes)
        return;

    mExportActionInProgress = true;
    updateExportActionStates();
    QApplication::setOverrideCursor(Qt::WaitCursor);

    // Persist UI settings before snapshotting the current database.  Stopping
    // the debounce timer prevents a queued column-width write from firing after
    // the database file has been replaced.
    if (mColumnWidthSaveTimer)
        mColumnWidthSaveTimer->stop();
    savePersistentColumnWidths();

    QString backupPath;
    if (!createPreImportBackup(activePath, &backupPath, &error))
    {
        QApplication::restoreOverrideCursor();
        mExportActionInProgress = false;
        updateExportActionStates();
        showDatabaseError(QStringLiteral("Database Import Failed"), error);
        return;
    }

    bool originalDatabaseRestored = false;
    if (!installStagedDatabase(stagedPath,
                               activePath,
                               &originalDatabaseRestored,
                               &error))
    {
        QApplication::restoreOverrideCursor();
        mExportActionInProgress = false;
        updateExportActionStates();

        if (originalDatabaseRestored)
        {
            showDatabaseError(
                QStringLiteral("Database Import Failed"),
                QStringLiteral("The import could not be completed. The original database was restored automatically.\n\n%1")
                    .arg(error));
        }
        else
        {
            showDatabaseError(
                QStringLiteral("Database Recovery Required"),
                QStringLiteral(
                    "The import could not be completed and ChronoPulse could not reopen the original database automatically. "
                    "Your pre-import backup is safe at:\n%1\n\n%2")
                    .arg(QDir::toNativeSeparators(backupPath), error));
        }
        return;
    }

    refreshAfterDatabaseImport();

    QApplication::restoreOverrideCursor();
    mExportActionInProgress = false;
    updateExportActionStates();

    QMessageBox::information(
        this,
        QStringLiteral("Database Imported"),
        QStringLiteral(
            "The ChronoPulse database was imported successfully.\n\n"
            "Imported watch records: %1\n"
            "Automatic backup of the previous database:\n%2\n\n"
            "Watch data is available immediately. Restart ChronoPulse before relying on any imported application-wide preferences.")
            .arg(importedWatchCount)
            .arg(QDir::toNativeSeparators(backupPath)));
}

bool WatchRecordsWidget::prepareImportDatabase(const QString& sourcePath,
                                               QTemporaryDir* stagingDirectory,
                                               QString* stagedPath,
                                               int* schemaVersion,
                                               int* watchCount,
                                               QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (stagedPath)
        stagedPath->clear();

    if (!stagingDirectory || !stagingDirectory->isValid())
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("Unable to create a temporary staging directory.");
        return false;
    }

    // First inspect the user's selected file read-only.  This is deliberately
    // done before WatchDatabase::open(), because normal open() is allowed to
    // create a fresh schema for a new ChronoPulse database.  Import must never
    // turn an empty/unrelated SQLite file into a valid candidate by accident.
    if (!WatchDatabase::inspectImportCandidate(sourcePath,
                                               schemaVersion,
                                               watchCount,
                                               errorMessage))
    {
        return false;
    }

    const QString privateStagedPath = QDir(stagingDirectory->path()).filePath(
        QStringLiteral("ChronoPulseImport.sqlite"));
    if (!QFile::copy(sourcePath, privateStagedPath))
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("Unable to create a private copy of the selected database.");
        return false;
    }

    // Any supported schema migration is performed only on this private copy.
    // The source file chosen by the user remains byte-for-byte untouched.
    WatchDatabase stagedDatabase;
    if (!stagedDatabase.open(privateStagedPath, errorMessage)
        || !stagedDatabase.validateIntegrity(errorMessage))
    {
        return false;
    }
    stagedDatabase.close();

    if (stagedPath)
        *stagedPath = privateStagedPath;
    return true;
}

bool WatchRecordsWidget::createPreImportBackup(const QString& activePath,
                                                QString* backupPath,
                                                QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (backupPath)
        backupPath->clear();

    const QFileInfo activeInfo(activePath);
    const QString backupDirectoryPath = QDir(activeInfo.absolutePath()).filePath(
        QStringLiteral("Database Backups"));
    QDir backupDirectory;
    if (!backupDirectory.mkpath(backupDirectoryPath))
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("Unable to create the automatic backup directory.");
        return false;
    }

    const QString generatedBackupPath = QDir(backupDirectoryPath).filePath(
        QStringLiteral("ChronoPulseWatchRecords_before_import_%1.sqlite")
            .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HHmmss_zzz"))));

    QString snapshotError;
    if (!mDatabase->exportSnapshot(generatedBackupPath, &snapshotError))
    {
        if (errorMessage)
        {
            *errorMessage = QStringLiteral(
                "The current database could not be backed up, so the import was cancelled.\n\n%1")
                .arg(snapshotError);
        }
        return false;
    }

    if (backupPath)
        *backupPath = generatedBackupPath;
    return true;
}

bool WatchRecordsWidget::installStagedDatabase(const QString& stagedPath,
                                                const QString& activePath,
                                                bool* originalDatabaseRestored,
                                                QString* errorMessage)
{
    if (errorMessage)
        errorMessage->clear();
    if (originalDatabaseRestored)
        *originalDatabaseRestored = false;

    // Prepare the validated replacement beside the active database before
    // closing SQLite.  The database is closed only for two local renames, and
    // the old file remains under rollbackPath until the replacement reopens.
    const QString incomingPath = activePath + QStringLiteral(".importing");
    const QString rollbackPath = activePath + QStringLiteral(".preimport");
    QFile::remove(incomingPath);
    QFile::remove(rollbackPath);

    if (!QFile::copy(stagedPath, incomingPath))
    {
        if (errorMessage)
            *errorMessage = QStringLiteral("Unable to stage the validated database beside the active database.");
        return false;
    }

    mDatabase->close();

    if (!QFile::rename(activePath, rollbackPath))
    {
        QFile::remove(incomingPath);
        QString reopenError;
        const bool reopened = mDatabase->open(activePath, &reopenError);
        if (originalDatabaseRestored)
            *originalDatabaseRestored = reopened;
        if (errorMessage)
        {
            *errorMessage = QStringLiteral(
                "ChronoPulse could not prepare the active database for replacement.\n\n%1")
                .arg(reopenError);
        }
        return false;
    }

    if (!QFile::rename(incomingPath, activePath))
    {
        // The replacement was not installed, so put the original database back
        // under its normal filename before reopening it.
        const bool rollbackRenamed = QFile::rename(rollbackPath, activePath);
        QString reopenError;
        const bool reopened = rollbackRenamed && mDatabase->open(activePath, &reopenError);
        if (originalDatabaseRestored)
            *originalDatabaseRestored = reopened;
        if (errorMessage)
        {
            *errorMessage = QStringLiteral(
                "ChronoPulse could not install the validated database.\n\n%1")
                .arg(reopenError);
        }
        return false;
    }

    QString importOpenError;
    if (!mDatabase->open(activePath, &importOpenError))
    {
        // A staged database has already passed validation, but keep a direct
        // rollback copy until this final reopen proves the replacement works in
        // the live WatchDatabase instance too.
        mDatabase->close();
        QFile::remove(activePath);
        const bool rollbackRenamed = QFile::rename(rollbackPath, activePath);
        QString rollbackOpenError;
        const bool rollbackOpened = rollbackRenamed
            && mDatabase->open(activePath, &rollbackOpenError);

        if (originalDatabaseRestored)
            *originalDatabaseRestored = rollbackOpened;
        if (errorMessage)
        {
            if (rollbackOpened)
            {
                *errorMessage = QStringLiteral("Imported database reopen error: %1")
                    .arg(importOpenError);
            }
            else
            {
                *errorMessage = QStringLiteral(
                    "Imported database reopen error: %1\nRollback reopen error: %2\n"
                    "Temporary rollback file: %3")
                    .arg(importOpenError,
                         rollbackOpenError,
                         QDir::toNativeSeparators(rollbackPath));
            }
        }
        return false;
    }

    QFile::remove(rollbackPath);
    return true;
}

void WatchRecordsWidget::refreshAfterDatabaseImport()
{
    // Every object ID belongs to the replacement database now.  Clearing the
    // active record emits activeWatchChanged(-1), which invalidates database-
    // backed analysis tabs before the new Watch Records data is repopulated.
    clearForm(true);
    refreshFilters();
    refreshSearchResults();
    restorePersistentColumnWidths();
}

void WatchRecordsWidget::manageOwnersAndBrands()
{
    if (!mDatabase || !mDatabase->isOpen())
    {
        QMessageBox::warning(this,
                             QStringLiteral("Watch Database"),
                             QStringLiteral("The watch database is not open."));
        return;
    }
    if (mTestRunning)
        return;
    if (hasUnsavedFormChanges())
    {
        QMessageBox::information(
            this,
            QStringLiteral("Unsaved Watch Record Changes"),
            QStringLiteral("Save or clear the current watch-record changes before managing owners and brands."));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Manage Owners and Brands"));
    dialog.setModal(true);
    dialog.resize(700, 460);

    QVBoxLayout* dialogLayout = new QVBoxLayout(&dialog);
    QLabel* explanation = new QLabel(
        QStringLiteral("Owners with watch records cannot be deleted. Renaming or clearing a brand updates every watch record that uses it."),
        &dialog);
    explanation->setWordWrap(true);
    dialogLayout->addWidget(explanation);

    QTabWidget* tabs = new QTabWidget(&dialog);
    dialogLayout->addWidget(tabs, 1);

    QWidget* ownersPage = new QWidget(tabs);
    QVBoxLayout* ownersLayout = new QVBoxLayout(ownersPage);
    QTableWidget* ownersTable = new QTableWidget(ownersPage);
    ownersTable->setColumnCount(3);
    ownersTable->setHorizontalHeaderLabels(
        {QStringLiteral("Owner"), QStringLiteral("Watch Records"), QStringLiteral("Owner ID")});
    configureTable(ownersTable);
    ownersTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    ownersTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    ownersTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    ownersLayout->addWidget(ownersTable, 1);

    QHBoxLayout* ownerButtons = new QHBoxLayout();
    QPushButton* renameOwnerButton = new QPushButton(QStringLiteral("Rename Owner..."), ownersPage);
    QPushButton* deleteOwnerButton = new QPushButton(QStringLiteral("Delete Unused Owner"), ownersPage);
    ownerButtons->addWidget(renameOwnerButton);
    ownerButtons->addWidget(deleteOwnerButton);
    ownerButtons->addStretch(1);
    ownersLayout->addLayout(ownerButtons);
    tabs->addTab(ownersPage, QStringLiteral("Owners"));

    QWidget* brandsPage = new QWidget(tabs);
    QVBoxLayout* brandsLayout = new QVBoxLayout(brandsPage);
    QTableWidget* brandsTable = new QTableWidget(brandsPage);
    brandsTable->setColumnCount(2);
    brandsTable->setHorizontalHeaderLabels(
        {QStringLiteral("Brand"), QStringLiteral("Watch Records")});
    configureTable(brandsTable);
    brandsTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    brandsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    brandsLayout->addWidget(brandsTable, 1);

    QHBoxLayout* brandButtons = new QHBoxLayout();
    QPushButton* renameBrandButton = new QPushButton(QStringLiteral("Rename Brand..."), brandsPage);
    QPushButton* clearBrandButton = new QPushButton(QStringLiteral("Clear Brand from Records"), brandsPage);
    brandButtons->addWidget(renameBrandButton);
    brandButtons->addWidget(clearBrandButton);
    brandButtons->addStretch(1);
    brandsLayout->addLayout(brandButtons);
    tabs->addTab(brandsPage, QStringLiteral("Brands"));

    QDialogButtonBox* closeButtons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    connect(closeButtons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialogLayout->addWidget(closeButtons);

    bool databaseChanged = false;

    const auto selectedOwnerId = [ownersTable]() -> qint64
    {
        const int row = ownersTable->currentRow();
        QTableWidgetItem* ownerItem = row >= 0 ? ownersTable->item(row, 0) : nullptr;
        return ownerItem ? ownerItem->data(Qt::UserRole).toLongLong() : -1;
    };
    const auto selectedOwnerCount = [ownersTable]() -> qint64
    {
        const int row = ownersTable->currentRow();
        QTableWidgetItem* ownerItem = row >= 0 ? ownersTable->item(row, 0) : nullptr;
        return ownerItem ? ownerItem->data(Qt::UserRole + 1).toLongLong() : -1;
    };
    const auto selectedOwnerName = [ownersTable]() -> QString
    {
        const int row = ownersTable->currentRow();
        QTableWidgetItem* ownerItem = row >= 0 ? ownersTable->item(row, 0) : nullptr;
        return ownerItem ? ownerItem->text() : QString();
    };
    const auto selectedBrand = [brandsTable]() -> QString
    {
        const int row = brandsTable->currentRow();
        QTableWidgetItem* brandItem = row >= 0 ? brandsTable->item(row, 0) : nullptr;
        return brandItem ? brandItem->text() : QString();
    };
    const auto selectedBrandCount = [brandsTable]() -> qint64
    {
        const int row = brandsTable->currentRow();
        QTableWidgetItem* brandItem = row >= 0 ? brandsTable->item(row, 0) : nullptr;
        return brandItem ? brandItem->data(Qt::UserRole).toLongLong() : -1;
    };

    const auto updateOwnerButtons = [&]()
    {
        const qint64 ownerId = selectedOwnerId();
        const qint64 count = selectedOwnerCount();
        renameOwnerButton->setEnabled(ownerId > 0);
        deleteOwnerButton->setEnabled(ownerId > 0 && count == 0);
        deleteOwnerButton->setToolTip(
            count > 0
                ? QStringLiteral("Delete or reassign this owner's watch records first.")
                : QStringLiteral("Permanently remove this unused owner from the pull-down lists."));
    };
    const auto updateBrandButtons = [&]()
    {
        const QString brand = selectedBrand();
        const bool selected = !brand.isEmpty();
        renameBrandButton->setEnabled(selected);

        QString blockedReason;
        QString error;
        const bool canClear = selected
            && mDatabase->canClearBrand(brand, &blockedReason, &error);
        clearBrandButton->setEnabled(canClear);
        if (!error.isEmpty())
        {
            clearBrandButton->setToolTip(
                QStringLiteral("Unable to verify whether this brand can be cleared: %1").arg(error));
        }
        else if (!canClear)
        {
            clearBrandButton->setToolTip(blockedReason);
        }
        else
        {
            clearBrandButton->setToolTip(
                QStringLiteral("Clear this Brand value from all watch records that use it."));
        }
    };

    const auto refreshOwners = [&]() -> bool
    {
        QString error;
        const QVector<WatchOwnerUsage> values = mDatabase->ownerUsage(&error);
        if (!error.isEmpty())
        {
            showDatabaseError(QStringLiteral("Unable to Load Owners"), error);
            return false;
        }
        ownersTable->setRowCount(static_cast<int>(values.size()));
        for (int row = 0; row < static_cast<int>(values.size()); ++row)
        {
            const WatchOwnerUsage& usage = values.at(row);
            QTableWidgetItem* ownerItem = item(usage.owner.name);
            ownerItem->setData(Qt::UserRole, usage.owner.id);
            ownerItem->setData(Qt::UserRole + 1, usage.watchCount);
            ownersTable->setItem(row, 0, ownerItem);
            ownersTable->setItem(row, 1, item(QString::number(usage.watchCount)));
            ownersTable->setItem(
                row, 2,
                item(QStringLiteral("OWNER-%1").arg(usage.owner.id, 6, 10, QLatin1Char('0'))));
        }
        if (!values.isEmpty())
            ownersTable->selectRow(0);
        updateOwnerButtons();
        return true;
    };

    const auto refreshBrands = [&]() -> bool
    {
        QString error;
        const QVector<WatchBrandUsage> values = mDatabase->brandUsage(&error);
        if (!error.isEmpty())
        {
            showDatabaseError(QStringLiteral("Unable to Load Brands"), error);
            return false;
        }
        brandsTable->setRowCount(static_cast<int>(values.size()));
        for (int row = 0; row < static_cast<int>(values.size()); ++row)
        {
            const WatchBrandUsage& usage = values.at(row);
            QTableWidgetItem* brandItem = item(usage.brand);
            brandItem->setData(Qt::UserRole, usage.watchCount);
            brandsTable->setItem(row, 0, brandItem);
            brandsTable->setItem(row, 1, item(QString::number(usage.watchCount)));
        }
        if (!values.isEmpty())
            brandsTable->selectRow(0);
        updateBrandButtons();
        return true;
    };

    connect(ownersTable, &QTableWidget::itemSelectionChanged,
            &dialog, updateOwnerButtons);
    connect(brandsTable, &QTableWidget::itemSelectionChanged,
            &dialog, updateBrandButtons);

    connect(renameOwnerButton, &QPushButton::clicked, &dialog, [&]()
    {
        const qint64 ownerId = selectedOwnerId();
        if (ownerId <= 0)
            return;
        bool accepted = false;
        const QString newName = QInputDialog::getText(
            &dialog,
            QStringLiteral("Rename Owner"),
            QStringLiteral("Owner name:"),
            QLineEdit::Normal,
            selectedOwnerName(),
            &accepted);
        if (!accepted)
            return;
        if (newName.trimmed().isEmpty())
        {
            QMessageBox::information(&dialog,
                                     QStringLiteral("Owner Name Required"),
                                     QStringLiteral("Owner name cannot be blank."));
            return;
        }
        QString error;
        if (!mDatabase->renameOwner(ownerId, newName, &error))
        {
            showDatabaseError(QStringLiteral("Unable to Rename Owner"), error);
            return;
        }
        databaseChanged = true;
        refreshOwners();
    });

    connect(deleteOwnerButton, &QPushButton::clicked, &dialog, [&]()
    {
        const qint64 ownerId = selectedOwnerId();
        const QString ownerName = selectedOwnerName();
        if (ownerId <= 0 || selectedOwnerCount() != 0)
            return;
        const QMessageBox::StandardButton answer = QMessageBox::warning(
            &dialog,
            QStringLiteral("Delete Unused Owner?"),
            QStringLiteral("Permanently delete owner \"%1\" from the pull-down lists?").arg(ownerName),
            QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel);
        if (answer != QMessageBox::Yes)
            return;
        QString error;
        if (!mDatabase->deleteUnusedOwner(ownerId, &error))
        {
            showDatabaseError(QStringLiteral("Unable to Delete Owner"), error);
            return;
        }
        databaseChanged = true;
        refreshOwners();
    });

    connect(renameBrandButton, &QPushButton::clicked, &dialog, [&]()
    {
        const QString brand = selectedBrand();
        if (brand.isEmpty())
            return;
        bool accepted = false;
        const QString replacement = QInputDialog::getText(
            &dialog,
            QStringLiteral("Rename Brand"),
            QStringLiteral("New brand name for %1 watch record(s):")
                .arg(selectedBrandCount()),
            QLineEdit::Normal,
            brand,
            &accepted);
        if (!accepted)
            return;
        if (replacement.trimmed().isEmpty())
        {
            QMessageBox::information(
                &dialog,
                QStringLiteral("Use Clear Brand"),
                QStringLiteral("Use Clear Brand from Records to remove the brand value."));
            return;
        }
        QString error;
        if (!mDatabase->replaceBrand(brand, replacement, &error))
        {
            showDatabaseError(QStringLiteral("Unable to Rename Brand"), error);
            return;
        }
        databaseChanged = true;
        refreshBrands();
    });

    connect(clearBrandButton, &QPushButton::clicked, &dialog, [&]()
    {
        const QString brand = selectedBrand();
        const qint64 count = selectedBrandCount();
        QString blockedReason;
        QString checkError;
        if (brand.isEmpty() || count <= 0
            || !mDatabase->canClearBrand(brand, &blockedReason, &checkError))
        {
            if (!checkError.isEmpty())
                showDatabaseError(QStringLiteral("Unable to Verify Brand"), checkError);
            return;
        }
        const QMessageBox::StandardButton answer = QMessageBox::warning(
            &dialog,
            QStringLiteral("Clear Brand from Records?"),
            QStringLiteral("Clear brand \"%1\" from %2 watch record(s)?\n\n"
                           "The watch records and measurement data will remain; only their Brand field will be cleared.")
                .arg(brand)
                .arg(count),
            QMessageBox::Yes | QMessageBox::Cancel,
            QMessageBox::Cancel);
        if (answer != QMessageBox::Yes)
            return;
        QString error;
        if (!mDatabase->replaceBrand(brand, QStringLiteral(""), &error))
        {
            showDatabaseError(QStringLiteral("Unable to Clear Brand"), error);
            return;
        }
        databaseChanged = true;
        refreshBrands();
    });

    if (!refreshOwners() || !refreshBrands())
        return;

    dialog.exec();

    if (!databaseChanged)
        return;

    const qint64 recordToReload = mEditingWatchId > 0 ? mEditingWatchId : mActiveWatchId;
    refreshFilters();
    refreshSearchResults(recordToReload);
    if (recordToReload > 0)
        loadWatch(recordToReload);
    else
        clearForm(true);
}

void WatchRecordsWidget::refreshAfterPositionSave()
{
    refreshFilters();
    refreshSearchResults(mActiveWatchId);
    updateActiveRecordPanel();
    refreshPositionSummary();
}

void WatchRecordsWidget::setTestRunning(bool running)
{
    mTestRunning = running;
    mSearchEdit->setEnabled(!running);
    mOwnerFilterCombo->setEnabled(!running);
    mBrandFilterCombo->setEnabled(!running);
    mSearchButton->setEnabled(!running);
    mClearSearchButton->setEnabled(!running);
    mManageListsButton->setEnabled(!running);
    mOpenSelectedButton->setEnabled(!running);
    updateCloseRecordButtonState();
    mNewRecordButton->setEnabled(!running);
    mSearchTable->setEnabled(!running);
    mFormPanel->setEnabled(!running);
    updateExportActionStates();

    if (!running)
        mDeleteButton->setEnabled(mEditingWatchId > 0);
    updateWatchParametersUi();
}

QString WatchRecordsWidget::ownerDisplayText(const WatchOwner& owner)
{
    return QStringLiteral("%1  •  OWNER-%2")
        .arg(owner.name)
        .arg(owner.id, 6, 10, QLatin1Char('0'));
}

QString WatchRecordsWidget::formatDuration(qint64 milliseconds)
{
    const qint64 totalSeconds = qMax<qint64>(0, milliseconds) / 1000;
    const qint64 hours = totalSeconds / 3600;
    const qint64 minutes = (totalSeconds % 3600) / 60;
    const qint64 seconds = totalSeconds % 60;
    if (hours > 0)
        return QStringLiteral("%1h %2m %3s").arg(hours).arg(minutes).arg(seconds);
    return QStringLiteral("%1m %2s").arg(minutes).arg(seconds, 2, 10, QLatin1Char('0'));
}

QString WatchRecordsWidget::formatLocalDateTime(const QDateTime& utcDateTime)
{
    if (!utcDateTime.isValid())
        return QStringLiteral("—");
    return utcDateTime.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

void WatchRecordsWidget::showDatabaseError(const QString& title, const QString& errorMessage)
{
    QMessageBox::critical(this, title,
                          errorMessage.isEmpty()
                              ? QStringLiteral("An unknown database error occurred.")
                              : errorMessage);
}
