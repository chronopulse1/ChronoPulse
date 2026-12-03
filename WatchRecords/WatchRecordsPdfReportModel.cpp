#include "WatchRecordsPdfReportModel.h"

#include "WatchAnalysis/PositionSetDefinition.h"

#include <QMap>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace WatchRecordsPdf
{
namespace
{
QString canonicalPosition(const QString& value)
{
    return value.trimmed().toUpper();
}

bool isHorizontal(const QString& position)
{
    const QString canonical = canonicalPosition(position);
    return canonical == QStringLiteral("DU") || canonical == QStringLiteral("DD");
}

struct BasicStatistics
{
    bool valid = false;
    int count = 0;
    double average = 0.0;
    double standardDeviation = 0.0;
    double range = 0.0;
};

BasicStatistics summarize(const QVector<double>& values)
{
    QVector<double> finite;
    finite.reserve(values.size());
    for (double value : values)
    {
        if (std::isfinite(value))
            finite.push_back(value);
    }

    BasicStatistics result;
    if (finite.isEmpty())
        return result;

    result.valid = true;
    result.count = finite.size();
    for (double value : finite)
        result.average += value;
    result.average /= static_cast<double>(result.count);

    double squaredDifferenceSum = 0.0;
    for (double value : finite)
    {
        const double difference = value - result.average;
        squaredDifferenceSum += difference * difference;
    }
    result.standardDeviation = std::sqrt(
        squaredDifferenceSum / static_cast<double>(result.count));
    const auto bounds = std::minmax_element(finite.cbegin(), finite.cend());
    result.range = *bounds.second - *bounds.first;
    return result;
}

MetricStatistics summarizeMetric(const QVector<PositionResult>& positions,
                                 double PositionResult::*member)
{
    QVector<double> all;
    QVector<double> horizontal;
    QVector<double> vertical;
    for (const PositionResult& position : positions)
    {
        const double value = position.*member;
        if (!std::isfinite(value))
            continue;
        all.push_back(value);
        (isHorizontal(position.position) ? horizontal : vertical).push_back(value);
    }

    const BasicStatistics total = summarize(all);
    const BasicStatistics h = summarize(horizontal);
    const BasicStatistics v = summarize(vertical);
    MetricStatistics result;
    result.valid = total.valid;
    result.positionCount = total.count;
    result.average = total.average;
    result.standardDeviation = total.standardDeviation;
    result.deltaPeak = total.range;
    result.deltaPeakValid = total.count >= 2;
    result.averageHorizontal = h.average;
    result.horizontalValid = h.valid;
    result.deltaHorizontal = h.range;
    result.deltaHorizontalValid = h.count >= 2;
    result.averageVertical = v.average;
    result.verticalValid = v.valid;
    result.deltaVertical = v.range;
    result.deltaVerticalValid = v.count >= 2;
    result.verticalMinusHorizontalValid = h.valid && v.valid;
    result.averageVerticalMinusHorizontal = v.average - h.average;
    return result;
}

QString contextSignature(const WatchPositionTestContext& context)
{
    return QStringList{
        QString::number(context.positionMode), context.inputMode,
        context.inputDevice, context.bphMode, QString::number(context.resolvedBph),
        QString::number(context.liftAngleDegrees), context.integrationSetting,
        QString::number(context.sampleRateHz),
        QString::number(context.highPassCutoffHz, 'f', 3),
        QString::number(context.electricalNoiseFilterEnabled), context.cEventTimingMode,
        QString::number(context.agcAvailable), QString::number(context.agcEnabled),
        QString::number(context.enhancementsAvailable),
        QString::number(context.enhancementsEnabled),
        QString::number(context.stabilizationMilliseconds),
        QString::number(context.plannedMeasurementMilliseconds)
    }.join(QLatin1Char('|'));
}

const PositionResult* findPosition(const QVector<PositionResult>& positions,
                                   const QString& wanted)
{
    const QString canonical = canonicalPosition(wanted);
    const auto found = std::find_if(
        positions.cbegin(), positions.cend(),
        [&canonical](const PositionResult& position)
        {
            return canonicalPosition(position.position) == canonical;
        });
    return found == positions.cend() ? nullptr : &(*found);
}
} // namespace

ReportModel buildReportModel(
    const QVector<WatchPositionSummary>& summaries,
    const QVector<WatchPositionStatistics>& statistics,
    const QVector<WatchPositionTestContext>& contexts)
{
    struct Accumulator
    {
        PositionResult result;
        qint64 statisticSamples = 0;
        double rateWeightedSum = 0.0;
        double beatWeightedSum = 0.0;
        double amplitudeWeightedSum = 0.0;
    };

    QMap<QString, Accumulator> byPosition;
    for (const WatchPositionSummary& summary : summaries)
    {
        const QString key = canonicalPosition(summary.position);
        Accumulator& value = byPosition[key];
        value.result.position = key;
        value.result.durationMilliseconds += qMax<qint64>(0, summary.durationMilliseconds);
        value.result.sampleCount += qMax<qint64>(0, summary.sampleCount);
        if (!value.result.lastTestUtc.isValid() || summary.lastTestUtc > value.result.lastTestUtc)
            value.result.lastTestUtc = summary.lastTestUtc;
    }
    for (const WatchPositionStatistics& statistic : statistics)
    {
        const qint64 weight = qMax<qint64>(0, statistic.sampleCount);
        if (weight <= 0)
            continue;
        Accumulator& value = byPosition[canonicalPosition(statistic.position)];
        value.result.position = canonicalPosition(statistic.position);
        value.statisticSamples += weight;
        value.rateWeightedSum += statistic.averageRateSecondsPerDay * weight;
        value.beatWeightedSum += statistic.averageBeatErrorMilliseconds * weight;
        value.amplitudeWeightedSum += statistic.averageAmplitudeDegrees * weight;
    }

    ReportModel model;
    model.contexts = contexts;
    QSet<QString> emitted;
    static const QStringList order = {
        QStringLiteral("DU"), QStringLiteral("DD"), QStringLiteral("CL"),
        QStringLiteral("CD-"), QStringLiteral("CD"), QStringLiteral("CD+"),
        QStringLiteral("CR"), QStringLiteral("CU+"), QStringLiteral("CU"),
        QStringLiteral("CU-")
    };
    auto append = [&byPosition, &model, &emitted](const QString& key)
    {
        const auto found = byPosition.constFind(key);
        if (found == byPosition.cend())
            return;
        PositionResult result = found->result;
        const qint64 weight = found->statisticSamples;
        const double unavailable = std::numeric_limits<double>::quiet_NaN();
        result.averageRateSecondsPerDay = weight > 0
            ? found->rateWeightedSum / static_cast<double>(weight) : unavailable;
        result.averageBeatErrorMilliseconds = weight > 0
            ? found->beatWeightedSum / static_cast<double>(weight) : unavailable;
        result.averageAmplitudeDegrees = weight > 0
            ? found->amplitudeWeightedSum / static_cast<double>(weight) : unavailable;
        if (result.sampleCount <= 0)
            result.sampleCount = weight;
        model.totalDurationMilliseconds += result.durationMilliseconds;
        model.totalSampleCount += result.sampleCount;
        model.positions.push_back(result);
        emitted.insert(key);
    };
    for (const QString& key : order)
        append(key);
    for (auto it = byPosition.cbegin(); it != byPosition.cend(); ++it)
    {
        if (!emitted.contains(it.key()))
            append(it.key());
    }

    model.rate = summarizeMetric(model.positions, &PositionResult::averageRateSecondsPerDay);
    model.beatError = summarizeMetric(
        model.positions, &PositionResult::averageBeatErrorMilliseconds);
    model.amplitude = summarizeMetric(
        model.positions, &PositionResult::averageAmplitudeDegrees);

    const PositionResult* cl = findPosition(model.positions, QStringLiteral("CL"));
    const PositionResult* cu = findPosition(model.positions, QStringLiteral("CU"));
    model.deltaRateValid = cl && cu
        && std::isfinite(cl->averageRateSecondsPerDay)
        && std::isfinite(cu->averageRateSecondsPerDay);
    if (model.deltaRateValid)
    {
        model.deltaRateSecondsPerDay =
            cl->averageRateSecondsPerDay - cu->averageRateSecondsPerDay;
    }

    QVector<WatchPositionStatistics> dvmInput;
    for (const PositionResult& position : model.positions)
    {
        WatchPositionStatistics statistic;
        statistic.position = position.position;
        statistic.sampleCount = position.sampleCount;
        statistic.averageRateSecondsPerDay = position.averageRateSecondsPerDay;
        statistic.averageBeatErrorMilliseconds = position.averageBeatErrorMilliseconds;
        statistic.averageAmplitudeDegrees = position.averageAmplitudeDegrees;
        dvmInput.push_back(statistic);
    }
    model.dvmPhi = WatchAnalysis::calculateDvmPhi(dvmInput);

    QSet<int> positionModes;
    QSet<QString> signatures;
    bool hasLegacyMetadata = false;
    for (const WatchPositionTestContext& context : contexts)
    {
        if (!context.metadataAvailable)
        {
            hasLegacyMetadata = true;
            continue;
        }
        positionModes.insert(context.positionMode);
        signatures.insert(contextSignature(context));
        if (context.inputMode.compare(QStringLiteral("Live"), Qt::CaseInsensitive) == 0
            && context.stabilizationMilliseconds == 0)
        {
            model.warnings.push_back(QStringLiteral(
                "%1 used Live input with no stabilization delay.")
                    .arg(canonicalPosition(context.position)));
        }
        if (context.plannedMeasurementMilliseconds > 0)
        {
            const PositionResult* result = findPosition(model.positions, context.position);
            if (result && result->durationMilliseconds * 10
                              < context.plannedMeasurementMilliseconds * 9)
            {
                model.warnings.push_back(QStringLiteral(
                    "%1 is incomplete: stored duration is shorter than 90% of the planned run.")
                        .arg(canonicalPosition(context.position)));
            }
        }
        if (context.maximumRateSigmaSecondsPerDay > 3.0)
        {
            model.warnings.push_back(QStringLiteral(
                "%1 reached rate uncertainty %2 s/day (warning threshold 3.0).")
                    .arg(canonicalPosition(context.position))
                    .arg(context.maximumRateSigmaSecondsPerDay, 0, 'f', 2));
        }
        if (context.maximumAmplitudeSigmaDegrees > 20.0)
        {
            model.warnings.push_back(QStringLiteral(
                "%1 reached amplitude scatter %2° (warning threshold 20°).")
                    .arg(canonicalPosition(context.position))
                    .arg(context.maximumAmplitudeSigmaDegrees, 0, 'f', 1));
        }
        // maximumNoiseEventCount and maximumRejectedEventCount are peak values
        // from one rolling integration window, not totals for the completed
        // run. Occasional outliers are expected and demonstrate that the
        // detector and robust rate fit rejected unsuitable events. An absolute
        // peak count also becomes increasingly likely as a run gets longer, so
        // it is not a sound report-level warning criterion without a matching
        // denominator and persistence measure. The PDF quality table continues
        // to report both maxima as diagnostics; rate uncertainty and amplitude
        // scatter remain the warning criteria that describe measurement impact.
    }

    if (hasLegacyMetadata)
    {
        model.warnings.push_back(QStringLiteral(
            "One or more legacy position tests predate run-metadata storage; their settings and quality diagnostics are unavailable."));
    }
    if (positionModes.size() == 1)
        model.expectedPositionMode = *positionModes.cbegin();
    else if (positionModes.size() > 1)
        model.warnings.push_back(QStringLiteral("Position tests use more than one position-set definition."));
    if (signatures.size() > 1)
        model.warnings.push_back(QStringLiteral("Run settings differ between recorded positions; see the per-position settings table."));

    if (WatchAnalysis::isSupportedPositionMode(model.expectedPositionMode))
    {
        model.expectedPositions = WatchAnalysis::positionSetDefinition(
            model.expectedPositionMode).positions;
        for (const QString& expected : model.expectedPositions)
        {
            if (!findPosition(model.positions, expected))
                model.missingPositions.push_back(expected);
        }
        if (!model.missingPositions.isEmpty())
        {
            model.warnings.push_back(QStringLiteral("Missing expected positions: %1.")
                                         .arg(model.missingPositions.join(QStringLiteral(", "))));
        }
    }
    else
    {
        model.warnings.push_back(QStringLiteral(
            "The expected position set is unavailable for these legacy or mixed records."));
    }
    model.warnings.removeDuplicates();
    return model;
}

} // namespace WatchRecordsPdf
