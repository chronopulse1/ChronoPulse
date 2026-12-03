#include "AudioCalibrationHistoryDialog.h"

#include "AudioCalibrationPresentation.h"
#include "AudioCalibrationUnits.h"
#include "./ui_AudioCalibrationHistoryDialog.h"

#include <QDateTime>
#include <QFileDialog>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QTableWidget>
#include <QTableWidgetItem>

#include <cmath>

namespace
{
constexpr int kCalibrationIdRole = Qt::UserRole + 1;

QString localDateText(const QString& utcText)
{
    QDateTime date = QDateTime::fromString(utcText, Qt::ISODateWithMs);
    if (!date.isValid())
        date = QDateTime::fromString(utcText, Qt::ISODate);
    return date.isValid()
        ? date.toLocalTime().toString(QStringLiteral("yyyy-MM-dd hh:mm"))
        : utcText;
}
}

AudioCalibrationHistoryDialog::AudioCalibrationHistoryDialog(QWidget *parent)
    : QDialog(parent),
      mUi(std::make_unique<Ui::AudioCalibrationHistoryDialog>())
{
    mUi->setupUi(this);
    mUi->HistoryTableWidget->horizontalHeader()->setStretchLastSection(true);
    mUi->HistoryTableWidget->horizontalHeader()->setSectionResizeMode(
        QHeaderView::ResizeToContents);
    mUi->HistoryTableWidget->horizontalHeader()->setSectionResizeMode(
        1, QHeaderView::Stretch);

    connect(mUi->HistoryTableWidget, &QTableWidget::itemSelectionChanged,
            this, &AudioCalibrationHistoryDialog::updateActions);
    connect(mUi->HistoryTableWidget, &QTableWidget::itemDoubleClicked,
            this, [this](QTableWidgetItem *) { showSelectedDetails(); });
    connect(mUi->MakeActiveButton, &QPushButton::clicked, this, [this]() {
        const QString id = selectedCalibrationId();
        if (!id.isEmpty())
            emit activateRequested(id);
    });
    connect(mUi->DeleteButton, &QPushButton::clicked, this, [this]() {
        const AudioCalibrationRecord *record = selectedRecord();
        if (!record)
            return;
        const QMessageBox::StandardButton answer = QMessageBox::question(
            this,
            QStringLiteral("Delete Calibration Record"),
            record->active
                ? QStringLiteral(
                      "Delete the active calibration completed %1? The "
                      "newest remaining record will become active. This "
                      "cannot be undone.")
                      .arg(localDateText(record->calibratedUtc))
                : QStringLiteral(
                      "Delete the calibration completed %1? This cannot "
                      "be undone.")
                      .arg(localDateText(record->calibratedUtc)),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);
        if (answer == QMessageBox::Yes)
            emit deleteRequested(record->calibrationId);
    });
    connect(mUi->DetailsButton, &QPushButton::clicked,
            this, &AudioCalibrationHistoryDialog::showSelectedDetails);
    connect(mUi->ExportButton, &QPushButton::clicked,
            this, &AudioCalibrationHistoryDialog::exportSelectedRecord);
    connect(mUi->CloseButton, &QPushButton::clicked,
            this, &QDialog::accept);
    updateActions();
}

AudioCalibrationHistoryDialog::~AudioCalibrationHistoryDialog() = default;

void AudioCalibrationHistoryDialog::setModificationEnabled(bool enabled)
{
    mModificationEnabled = enabled;
    mUi->HistoryExplanationLabel->setText(enabled
        ? QStringLiteral(
              "Completed calibrations are retained as immutable records. "
              "Select the active result used by Live measurements, inspect "
              "diagnostics, export a record, or remove an obsolete entry.")
        : QStringLiteral(
              "Calibration history is read-only while Live measurement or "
              "calibration owns the audio timebase. Diagnostics and export "
              "remain available."));
    updateActions();
}

void AudioCalibrationHistoryDialog::setRecords(
    const QVector<AudioCalibrationRecord>& records,
    int nominalSampleRate)
{
    const QString previousSelection = selectedCalibrationId();
    mRecords = records;
    mNominalSampleRate = nominalSampleRate;
    setWindowTitle(mNominalSampleRate > 0
        ? QStringLiteral("Sound-Card Calibration History — %1 Hz")
              .arg(mNominalSampleRate)
        : QStringLiteral("Sound-Card Calibration History"));
    rebuildTable();

    QString activeId;
    if (const AudioCalibrationRecord *active = activeRecord())
        activeId = active->calibrationId;
    int rowToSelect = -1;
    for (int row = 0; row < mUi->HistoryTableWidget->rowCount(); ++row) {
        const QString id = mUi->HistoryTableWidget->item(row, 0)
            ->data(kCalibrationIdRole).toString();
        if ((!previousSelection.isEmpty() && id == previousSelection)
            || (previousSelection.isEmpty()
                && id == activeId))
        {
            rowToSelect = row;
            break;
        }
    }
    if (rowToSelect < 0 && mUi->HistoryTableWidget->rowCount() > 0)
        rowToSelect = 0;
    if (rowToSelect >= 0)
        mUi->HistoryTableWidget->selectRow(rowToSelect);
    updateActions();
}

QString AudioCalibrationHistoryDialog::selectedCalibrationId() const
{
    const QList<QTableWidgetItem*> selected =
        mUi->HistoryTableWidget->selectedItems();
    if (selected.isEmpty())
        return QString();
    return mUi->HistoryTableWidget->item(selected.constFirst()->row(), 0)
        ->data(kCalibrationIdRole).toString();
}

const AudioCalibrationRecord *AudioCalibrationHistoryDialog::selectedRecord() const
{
    const QString id = selectedCalibrationId();
    for (const AudioCalibrationRecord& record : mRecords) {
        if (record.calibrationId == id)
            return &record;
    }
    return nullptr;
}

const AudioCalibrationRecord *AudioCalibrationHistoryDialog::activeRecord() const
{
    for (const AudioCalibrationRecord& record : mRecords) {
        if (record.active)
            return &record;
    }
    return nullptr;
}

void AudioCalibrationHistoryDialog::rebuildTable()
{
    QTableWidget *table = mUi->HistoryTableWidget;
    table->setRowCount(0);
    const AudioCalibrationRecord *active = activeRecord();

    for (const AudioCalibrationRecord& record : mRecords) {
        const int row = table->rowCount();
        table->insertRow(row);
        const double differencePpm = active && mNominalSampleRate > 0
            ? (record.measuredSampleRate - active->measuredSampleRate)
                / static_cast<double>(mNominalSampleRate)
                * AudioCalibrationUnits::kPartsPerMillion
            : 0.0;

        const QString values[] = {
            record.active ? QStringLiteral("Yes") : QString(),
            localDateText(record.calibratedUtc),
            QStringLiteral("%1 Hz").arg(record.measuredSampleRate, 0, 'f', 6),
            record.active || !active
                ? QStringLiteral("—")
                : QStringLiteral("%1 ppm (%2 s/day)")
                      .arg(differencePpm, 0, 'f', 3)
                      .arg(AudioCalibrationUnits::ppmToSecondsPerDay(
                               differencePpm),
                           0, 'f', 3),
            AudioCalibrationPresentation::gradeName(record.qualityGrade)
                + (record.legacyWithoutStabilityAnalysis
                       ? QStringLiteral(" (legacy)") : QString()),
            QStringLiteral("±%1 ppm").arg(record.uncertaintyPpm, 0, 'f', 3),
            record.applicationVersion.isEmpty()
                ? QStringLiteral("Legacy")
                : record.applicationVersion
        };
        for (int column = 0; column < 7; ++column) {
            auto *item = new QTableWidgetItem(values[column]);
            item->setData(kCalibrationIdRole, record.calibrationId);
            if (column == 0)
                item->setTextAlignment(Qt::AlignCenter);
            table->setItem(row, column, item);
        }
    }
}

void AudioCalibrationHistoryDialog::updateActions()
{
    const AudioCalibrationRecord *record = selectedRecord();
    const bool haveRecord = record != nullptr;
    const bool canActivate = mModificationEnabled
        && haveRecord && !record->active;
    mUi->MakeActiveButton->setEnabled(canActivate);
    mUi->DetailsButton->setEnabled(haveRecord);
    mUi->ExportButton->setEnabled(haveRecord);
    mUi->DeleteButton->setEnabled(mModificationEnabled && haveRecord);
    const QString modificationToolTip = mModificationEnabled
        ? QString()
        : QStringLiteral(
              "Stop the current Live measurement or calibration before changing history.");
    mUi->MakeActiveButton->setToolTip(modificationToolTip);
    mUi->DeleteButton->setToolTip(modificationToolTip);
}

QString AudioCalibrationHistoryDialog::formatElapsed(qint64 seconds)
{
    const qint64 hours = seconds / 3600;
    const qint64 minutes = (seconds % 3600) / 60;
    const qint64 remainingSeconds = seconds % 60;
    return QStringLiteral("%1:%2:%3")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg(minutes, 2, 10, QLatin1Char('0'))
        .arg(remainingSeconds, 2, 10, QLatin1Char('0'));
}

void AudioCalibrationHistoryDialog::showSelectedDetails()
{
    const AudioCalibrationRecord *record = selectedRecord();
    if (!record)
        return;

    const QString configuredProviderText = record->configuredServers.isEmpty()
        ? QStringLiteral("\n  Not recorded for this legacy result")
        : QStringLiteral("\n  • ")
              + record->configuredServers.join(QStringLiteral("\n  • "));

    QString providerText;
    for (const AudioCalibrationReferenceStatistics& reference
         : record->referenceStatistics)
    {
        providerText += QStringLiteral(
            "\n  • %1: %2 observations, %3 h span, %4 ppm, "
            "±%5 ppm fit, %6 endpoint%7%8")
            .arg(reference.providerIdentity)
            .arg(reference.acceptedObservations)
            .arg(reference.observationSpanSeconds / 3600.0, 0, 'f', 2)
            .arg(reference.errorPpm, 0, 'f', 3)
            .arg(reference.statistical95Ppm, 0, 'f', 3)
            .arg(reference.endpointIdentities.size())
            .arg(reference.endpointIdentities.size() == 1
                     ? QString() : QStringLiteral("s"))
            .arg(reference.qualifiedForAgreement
                     ? QStringLiteral(" (qualified for agreement)")
                     : (reference.coversEarlyAndLate
                            ? QStringLiteral(" (diagnostic only)")
                            : QStringLiteral(" (insufficient early/late coverage)")));
    }
    if (providerText.isEmpty()) {
        providerText = QStringLiteral(
            "\n  Not recorded for this legacy result");
    }

    QString blockText;
    for (const AudioCalibrationTemporalSegmentStatistics& segment
         : record->temporalSegments)
    {
        blockText += QStringLiteral("\n  • %1: %2 ppm, ±%3 ppm%4")
            .arg(segment.label)
            .arg(segment.errorPpm, 0, 'f', 3)
            .arg(segment.statistical95Ppm, 0, 'f', 3)
            .arg(segment.qualifiedForStability
                     ? QStringLiteral(" (qualified)")
                     : QStringLiteral(" (diagnostic only)"));
    }
    if (blockText.isEmpty()) {
        blockText = QStringLiteral(
            "\n  Not recorded for this legacy result");
    }

    const QString temporal = record->hasTemporalStability
        ? QStringLiteral("±%1 ppm; resolution ±%2 ppm; halves %3 / %4 ppm")
              .arg(record->temporalStabilityPpm, 0, 'f', 3)
              .arg(record->temporalStabilityResolutionPpm, 0, 'f', 3)
              .arg(record->firstHalfErrorPpm, 0, 'f', 3)
              .arg(record->secondHalfErrorPpm, 0, 'f', 3)
        : QStringLiteral("Not evaluated (legacy record)");
    const QString agreement = record->hasEndpointAgreement
        ? QStringLiteral("±%1 ppm; resolution ±%2 ppm across %3 qualified providers")
              .arg(record->endpointAgreementPpm, 0, 'f', 3)
              .arg(record->endpointAgreementResolutionPpm, 0, 'f', 3)
              .arg(record->qualifiedIndependentProviders)
        : QStringLiteral("Not available");

    QMessageBox::information(
        this,
        QStringLiteral("Calibration Details"),
        QStringLiteral(
            "Completed: %1\n"
            "Calibration ID: %2\n"
            "Measured rate: %3 Hz (%4 ppm)\n"
            "Grade: %5\n"
            "Authoritative allowance: ±%6 ppm (±%7 s/day)\n"
            "Statistical fit: %8\n"
            "Internet path: ±%9 ppm (%10 qualified endpoints)\n"
            "Audio timeline diagnostic: %11\n"
            "Provider slope diagnostic: %12\n"
            "Endpoint replacements: %13\n"
            "Duration: %14; observation span: %15 h\n"
            "Accepted/effective/rejected: %16 / %17 / %18\n"
            "Application version: %19\n"
            "Configured provider order:%20\n"
            "Temporal segments:%21\n"
            "Providers used:%22")
            .arg(localDateText(record->calibratedUtc),
                 record->calibrationId)
            .arg(record->measuredSampleRate, 0, 'f', 6)
            .arg(AudioCalibrationUnits::sampleRateErrorPpm(
                     record->measuredSampleRate,
                     static_cast<double>(record->nominalSampleRate)),
                 0, 'f', 3)
            .arg(AudioCalibrationPresentation::gradeName(
                     record->qualityGrade)
                 + (record->legacyWithoutStabilityAnalysis
                        ? QStringLiteral(" (legacy evidence)") : QString()))
            .arg(record->uncertaintyPpm, 0, 'f', 3)
            .arg(AudioCalibrationUnits::ppmToSecondsPerDay(
                     record->uncertaintyPpm),
                 0, 'f', 4)
            .arg(record->hasStatistical95Interval
                     ? QStringLiteral("±%1 ppm (df=%2)")
                           .arg(record->statistical95Ppm, 0, 'f', 3)
                           .arg(record->statisticalDegreesOfFreedom)
                     : QStringLiteral("Not available"))
            .arg(record->networkUncertaintyFloorPpm, 0, 'f', 3)
            .arg(record->qualifiedNetworkEndpointCount)
            .arg(temporal,
                 agreement)
            .arg(record->endpointReplacementCount)
            .arg(formatElapsed(record->durationSeconds))
            .arg(record->observationSpanSeconds / 3600.0, 0, 'f', 2)
            .arg(record->acceptedObservations)
            .arg(record->effectiveObservations, 0, 'f', 1)
            .arg(record->rejectedObservations)
            .arg(record->applicationVersion.isEmpty()
                     ? QStringLiteral("Legacy")
                     : record->applicationVersion)
            .arg(configuredProviderText)
            .arg(blockText)
            .arg(providerText));
}

void AudioCalibrationHistoryDialog::exportSelectedRecord()
{
    const AudioCalibrationRecord *record = selectedRecord();
    if (!record)
        return;

    const QString suggested = QStringLiteral(
        "ChronoPulse_calibration_%1.json")
        .arg(record->calibrationId.left(12));
    const QString path = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("Export Calibration Diagnostics"),
        suggested,
        QStringLiteral("JSON files (*.json);;All files (*)"));
    if (path.isEmpty())
        return;

    QJsonObject object;
    object.insert(QStringLiteral("format"),
                  QStringLiteral("ChronoPulseCalibrationDiagnostics"));
    object.insert(QStringLiteral("version"), 2);
    object.insert(QStringLiteral("calibration_id"), record->calibrationId);
    object.insert(QStringLiteral("completed_utc"), record->calibratedUtc);
    object.insert(QStringLiteral("application_version"),
                  record->applicationVersion);
    object.insert(QStringLiteral("device_description"),
                  record->deviceDescription);
    QJsonArray configuredProviders;
    for (const QString& provider : record->configuredServers)
        configuredProviders.append(provider);
    object.insert(QStringLiteral("configured_providers"),
                  configuredProviders);
    object.insert(QStringLiteral("preferred_provider"), record->server);
    object.insert(QStringLiteral("nominal_sample_rate_hz"),
                  record->nominalSampleRate);
    object.insert(QStringLiteral("measured_sample_rate_hz"),
                  record->measuredSampleRate);
    object.insert(QStringLiteral("overall_allowance_ppm"),
                  record->uncertaintyPpm);
    object.insert(QStringLiteral("statistical_95_ppm"),
                  record->hasStatistical95Interval
                      ? QJsonValue(record->statistical95Ppm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("statistical_degrees_of_freedom"),
                  record->statisticalDegreesOfFreedom);
    object.insert(QStringLiteral("network_allowance_ppm"),
                  record->networkUncertaintyFloorPpm);
    object.insert(QStringLiteral("representative_low_delay_rtt_ms"),
                  record->representativeBestEndpointRoundTripMilliseconds);
    object.insert(QStringLiteral("qualified_network_endpoints"),
                  record->qualifiedNetworkEndpointCount);
    object.insert(QStringLiteral("temporal_stability_ppm"),
                  record->hasTemporalStability
                      ? QJsonValue(record->temporalStabilityPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("temporal_resolution_ppm"),
                  record->hasTemporalStability
                      ? QJsonValue(record->temporalStabilityResolutionPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("provider_agreement_ppm"),
                  record->hasEndpointAgreement
                      ? QJsonValue(record->endpointAgreementPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("provider_agreement_resolution_ppm"),
                  record->hasEndpointAgreement
                      ? QJsonValue(record->endpointAgreementResolutionPpm)
                      : QJsonValue(QJsonValue::Null));
    object.insert(QStringLiteral("qualified_independent_providers"),
                  record->qualifiedIndependentProviders);
    object.insert(QStringLiteral("observed_independent_providers"),
                  record->observedIndependentProviders);
    object.insert(QStringLiteral("endpoint_replacements"),
                  record->endpointReplacementCount);
    object.insert(QStringLiteral("grade"),
                  AudioCalibrationPresentation::gradeName(
                      record->qualityGrade));
    object.insert(QStringLiteral("duration_seconds"),
                  static_cast<double>(record->durationSeconds));
    object.insert(QStringLiteral("observation_span_seconds"),
                  record->observationSpanSeconds);
    object.insert(QStringLiteral("accepted_observations"),
                  record->acceptedObservations);
    object.insert(QStringLiteral("effective_observations"),
                  record->effectiveObservations);
    object.insert(QStringLiteral("rejected_observations"),
                  record->rejectedObservations);
    object.insert(QStringLiteral("audio_continuity_valid"),
                  record->audioContinuityValid);
    object.insert(QStringLiteral("audio_discontinuities"),
                  record->audioDiscontinuities);
    object.insert(QStringLiteral("legacy_without_stability_analysis"),
                  record->legacyWithoutStabilityAnalysis);

    QJsonArray segments;
    for (const AudioCalibrationTemporalSegmentStatistics& segment
         : record->temporalSegments)
    {
        QJsonObject item;
        item.insert(QStringLiteral("label"), segment.label);
        item.insert(QStringLiteral("start_offset_seconds"),
                    segment.startOffsetSeconds);
        item.insert(QStringLiteral("end_offset_seconds"),
                    segment.endOffsetSeconds);
        item.insert(QStringLiteral("accepted_observations"),
                    segment.acceptedObservations);
        item.insert(QStringLiteral("effective_observations"),
                    segment.effectiveObservations);
        item.insert(QStringLiteral("measured_sample_rate_hz"),
                    segment.measuredSampleRate);
        item.insert(QStringLiteral("error_ppm"), segment.errorPpm);
        item.insert(QStringLiteral("statistical_95_ppm"),
                    segment.haveStatistical95Interval
                        ? QJsonValue(segment.statistical95Ppm)
                        : QJsonValue(QJsonValue::Null));
        item.insert(QStringLiteral("qualified_for_stability"),
                    segment.qualifiedForStability);
        segments.append(item);
    }
    object.insert(QStringLiteral("temporal_segments"), segments);

    QJsonArray providers;
    for (const AudioCalibrationReferenceStatistics& reference
         : record->referenceStatistics)
    {
        QJsonObject provider;
        provider.insert(QStringLiteral("provider_identity"),
                        reference.providerIdentity);
        QJsonArray endpoints;
        for (const QString& endpoint : reference.endpointIdentities)
            endpoints.append(endpoint);
        provider.insert(QStringLiteral("endpoint_identities"), endpoints);
        provider.insert(QStringLiteral("endpoint_replacements"),
                        reference.endpointReplacementCount);
        provider.insert(QStringLiteral("accepted_observations"),
                        reference.acceptedObservations);
        provider.insert(QStringLiteral("effective_observations"),
                        reference.effectiveObservations);
        provider.insert(QStringLiteral("span_seconds"),
                        reference.observationSpanSeconds);
        provider.insert(QStringLiteral("measured_sample_rate_hz"),
                        reference.measuredSampleRate);
        provider.insert(QStringLiteral("error_ppm"), reference.errorPpm);
        provider.insert(QStringLiteral("statistical_95_ppm"),
                        reference.haveStatistical95Interval
                            ? QJsonValue(reference.statistical95Ppm)
                            : QJsonValue(QJsonValue::Null));
        provider.insert(QStringLiteral("representative_low_delay_rtt_ms"),
                        reference.representativeLowDelayRoundTripMilliseconds);
        provider.insert(QStringLiteral("network_allowance_ppm"),
                        reference.networkAllowancePpm);
        provider.insert(QStringLiteral("slope_leverage_fraction"),
                        reference.slopeLeverageFraction);
        provider.insert(QStringLiteral("covers_early_and_late"),
                        reference.coversEarlyAndLate);
        provider.insert(QStringLiteral("qualified_for_network_allowance"),
                        reference.qualifiedForNetworkAllowance);
        provider.insert(QStringLiteral("qualified_for_agreement"),
                        reference.qualifiedForAgreement);
        providers.append(provider);
    }
    object.insert(QStringLiteral("providers"), providers);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this,
                             QStringLiteral("Export Calibration Diagnostics"),
                             file.errorString());
        return;
    }
    const QByteArray json = QJsonDocument(object).toJson(QJsonDocument::Indented);
    if (file.write(json) != json.size() || !file.commit()) {
        QMessageBox::warning(
            this,
            QStringLiteral("Export Calibration Diagnostics"),
            file.errorString().isEmpty()
                ? QStringLiteral(
                      "The diagnostics file could not be written completely.")
                : file.errorString());
    }
}
