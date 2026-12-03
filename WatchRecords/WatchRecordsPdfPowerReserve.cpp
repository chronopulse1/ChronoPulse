#include "WatchRecordsPdfPowerReserve.h"

#include <QJsonDocument>
#include <QJsonObject>

#include <cmath>
#include <algorithm>

namespace WatchRecordsPdf
{
namespace
{
QString duration(qint64 milliseconds)
{
    return milliseconds < 0 ? QStringLiteral("Not established")
        : QStringLiteral("%1 (%2 h)")
              .arg(PowerReserve::durationText(milliseconds))
              .arg(milliseconds / 3600000.0, 0, 'f', 3);
}

QString dateTime(const QDateTime& value)
{
    return value.isValid()
        ? value.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss t"))
        : QStringLiteral("Not finished");
}

QString pairRow(const QString& firstLabel, const QString& firstValue,
                const QString& secondLabel, const QString& secondValue)
{
    // Every value, including device names, reasons and metadata, is plain
    // text at this boundary. Never let stored watch data become report HTML.
    return QStringLiteral("<tr><th>%1</th><td>%2</td><th>%3</th><td>%4</td></tr>")
        .arg(firstLabel.toHtmlEscaped(), firstValue.toHtmlEscaped(),
             secondLabel.toHtmlEscaped(), secondValue.toHtmlEscaped());
}

QString metadataValue(const QJsonObject& object, const char* key, const QString& unit = {})
{
    const auto value = object.value(QString::fromLatin1(key));
    if (value.isBool())
        return value.toBool() ? QStringLiteral("On") : QStringLiteral("Off");
    if (value.isDouble())
        return QString::number(value.toDouble(), 'g', 12) + unit;
    if (value.isString() && !value.toString().trimmed().isEmpty())
        return value.toString();
    return QStringLiteral("Unavailable");
}

QString reserveDifference(const PowerReserve::Run& run, bool confirmed)
{
    return confirmed
        ? QStringLiteral("%1%2 h")
              .arg(run.lastBeatMilliseconds >= run.expectedMilliseconds
                       ? QStringLiteral("+") : QString())
              .arg((static_cast<double>(run.lastBeatMilliseconds)
                    - run.expectedMilliseconds) / 3600000.0, 0, 'f', 3)
        : QStringLiteral("Not determined");
}

QString accumulatedEstimate(const PowerReserve::Run& run)
{
    return run.coveredMilliseconds > 0
            && std::isfinite(run.accumulatedSeconds)
        ? QStringLiteral("%1%2 s (measured intervals only)")
              .arg(run.accumulatedSeconds >= 0 ? QStringLiteral("+") : QString())
              .arg(run.accumulatedSeconds, 0, 'f', 3)
        : QStringLiteral("Unavailable - no covered measurement interval");
}

// Summary formatting consumes saved values; it never recalculates the
// measurement integral from the reduced chart representatives.
QString powerReserveSummaryHtml(const PowerReserve::Run& run,
                                WatchAnalysis::PositionNomenclature nomenclature)
{
    QString html;
    const bool confirmed = powerReserveStopConfirmed(run);
    const qint64 span = PowerReserve::ReportPolicy::measurementSpan(
        run.state, run.lastBeatMilliseconds, run.observedMilliseconds,
        run.elapsedMilliseconds);
    const QString difference = reserveDifference(run, confirmed);
    const QString estimate = accumulatedEstimate(run);
    const QString state = run.state == PowerReserve::State::Completed && !confirmed
        ? QStringLiteral("Unconfirmed - inconsistent stored completion data")
        : PowerReserve::stateText(run.state);
    html += QStringLiteral(
        "<h1 class='page-break'>Power Reserve Analysis</h1>"
        "<h2>Test #%1</h2><table class='iso-meta'>").arg(run.id);
    html += pairRow(QStringLiteral("Started"), dateTime(run.startedUtc),
                    QStringLiteral("Finished / confirmed"), dateTime(run.endedUtc));
    html += pairRow(QStringLiteral("Position"),
                    WatchAnalysis::shortPositionName(run.position, nomenclature),
                    QStringLiteral("Status"), state);
    html += pairRow(QStringLiteral("Expected reserve"), duration(run.expectedMilliseconds),
                    QStringLiteral("Detected reserve"),
                    confirmed ? duration(run.lastBeatMilliseconds)
                              : QStringLiteral("Not confirmed (partial observation)"));
    html += pairRow(QStringLiteral("Detected minus expected"), difference,
                    QStringLiteral("Elapsed observation"), duration(run.elapsedMilliseconds));
    html += pairRow(QStringLiteral("Last credible beat"), duration(run.lastBeatMilliseconds),
                    QStringLiteral("Processed audio"), duration(run.observedMilliseconds));
    html += pairRow(QStringLiteral("Covered measurement time"), duration(run.coveredMilliseconds),
                    QStringLiteral("Measurement coverage"), span > 0
                        ? QStringLiteral("%1% of %2")
                              .arg(PowerReserve::ReportPolicy::coveragePercent(
                                  run.coveredMilliseconds, span), 0, 'f', 2)
                              .arg(PowerReserve::durationText(span))
                        : QStringLiteral("Unavailable"));
    html += pairRow(QStringLiteral("Estimated gain / loss"), estimate,
                    QStringLiteral("Measurement gaps"),
                    QStringLiteral("%1; %2 total").arg(run.gapCount)
                        .arg(PowerReserve::durationText(run.gapMilliseconds)));
    html += pairRow(QStringLiteral("Last saved"), dateTime(run.updatedUtc),
                    QStringLiteral("Stop confirmation"), QStringLiteral("3 minutes without credible beats"));
    html += QStringLiteral("</table>");
    if (!run.reason.trimmed().isEmpty())
        html += QStringLiteral("<p class='notes'>%1</p>").arg(run.reason.toHtmlEscaped());
    html += QStringLiteral(
        "<p class='method'>Detected reserve ends at the last credible beat and excludes the "
        "three-minute confirmation interval. Partial tests do not establish a stopping time. "
        "Noise that hides watch beats for three minutes can produce an early detected stop. "
        "Positive estimated gain/loss means time gained; negative means time lost. The estimate "
        "uses covered measurement intervals only, excluding warmup and gaps; it is not an "
        "estimate of the missing intervals. Coverage excludes confirmation time for a confirmed stop.</p>");
    return html;
}

QString recordedAcquisitionSettingsHtml(const QString& metadataJson)
{
    QString html;
    const QJsonDocument metadata = QJsonDocument::fromJson(metadataJson.toUtf8());
    if (!metadata.isObject())
        html += QStringLiteral("<p class='warnings'>Recorded acquisition settings are unavailable.</p>");
    else
    {
        const QJsonObject object = metadata.object();
        html += QStringLiteral("<h3>Recorded acquisition settings</h3><table class='iso-meta'>");
        html += pairRow(QStringLiteral("ChronoPulse version"), metadataValue(object, "application_version"),
                        QStringLiteral("Input mode"), metadataValue(object, "input_mode"));
        html += pairRow(QStringLiteral("Input device"), metadataValue(object, "input_device"),
                        QStringLiteral("Integration Time"), metadataValue(object, "integration"));
        html += pairRow(QStringLiteral("Nominal sample rate"), metadataValue(object, "nominal_sample_rate_hz", " Hz"),
                        QStringLiteral("Effective sample rate"), metadataValue(object, "effective_sample_rate_hz", " Hz"));
        html += pairRow(QStringLiteral("Configured BPH"), metadataValue(object, "configured_bph"),
                        QStringLiteral("BPH mode"), metadataValue(object, "bph_mode"));
        html += pairRow(QStringLiteral("Lift angle"), metadataValue(object, "lift_angle_degrees", " deg"),
                        QStringLiteral("High-pass filter"), metadataValue(object, "high_pass_hz", " Hz"));
        html += pairRow(QStringLiteral("Electrical noise filter"), metadataValue(object, "electrical_noise_filter"),
                        QStringLiteral("Clock correction"), metadataValue(object, "clock_correction_applied"));
        html += pairRow(QStringLiteral("Calibration ID"), metadataValue(object, "calibration_id"),
                        QStringLiteral("Stored trend bucket"), metadataValue(object, "trend_bucket_ms", " ms"));
        html += QStringLiteral("</table>");
    }
    return html;
}

QString powerReserveTrendPageHtml(qint64 runId, int testIndex)
{
    return QStringLiteral(
        "<h2 class='page-break'>Power Reserve Trends - Test #%1</h2>"
        "<p class='graph-image'><img src='%2'></p>"
        "<p class='method'>Full recorded observation, elapsed hours from Start. Orange marks expected reserve "
        "when it falls within the recorded time range; red marks a confirmed stopping time only. "
        "Rate, amplitude and accumulated error use the saved extrema-preserving representatives. "
        "The print overview is further reduced to a bounded set of real points; missing measurement "
        "intervals remain disconnected. Dashed rate/amplitude lines are provisional warm-up estimates; "
        "they do not contribute to accumulated error or coverage. Accumulated error and coverage come from the stored test "
        "and are not recomputed from reduced chart points.</p>")
        .arg(runId).arg(powerReserveImageUrl(testIndex));
}
} // namespace

QString powerReserveImageUrl(int testIndex)
{
    return QStringLiteral("chronopulse://report/power-reserve-%1").arg(testIndex);
}

bool selectPowerReserveTests(const QVector<PowerReserve::Run>& history,
                            const WatchRecordsPdfReportOptions& options,
                            QVector<PowerReserve::Run>* selected, QString* error)
{
    if (error)
        error->clear();
    if (!selected)
    {
        if (error)
            *error = QStringLiteral("No Power Reserve selection destination was supplied.");
        return false;
    }
    selected->clear();
    for (auto it = history.crbegin(); it != history.crend(); ++it)
    {
        const bool include = options.powerReserveTestSelection == WatchRecordsPowerReserveTestSelection::AllTests
            || (options.powerReserveTestSelection == WatchRecordsPowerReserveTestSelection::LatestTest
                && it->id == history.constFirst().id)
            || (options.powerReserveTestSelection == WatchRecordsPowerReserveTestSelection::SelectedTests
                && options.selectedPowerReserveTestIds.contains(it->id));
        if (include)
            selected->push_back(*it);
    }
    if (options.powerReserveTestSelection == WatchRecordsPowerReserveTestSelection::SelectedTests)
    {
        for (qint64 id : options.selectedPowerReserveTestIds)
        {
            if (std::none_of(selected->cbegin(), selected->cend(),
                             [id](const PowerReserve::Run& run) { return run.id == id; }))
            {
                selected->clear();
                if (error)
                    *error = QStringLiteral("A selected Power Reserve test is no longer available for this watch.");
                return false;
            }
        }
    }
    return true;
}

QString powerReserveTestsHtml(const QVector<PowerReserve::Run>& runs,
                             WatchAnalysis::PositionNomenclature nomenclature)
{
    QString html;
    for (int index = 0; index < runs.size(); ++index)
    {
        const auto& run = runs.at(index);
        html += powerReserveSummaryHtml(run, nomenclature);
        html += recordedAcquisitionSettingsHtml(run.metadataJson);
        html += powerReserveTrendPageHtml(run.id, index);
    }
    return html;
}
} // namespace WatchRecordsPdf
