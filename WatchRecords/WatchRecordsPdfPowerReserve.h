#ifndef WATCHRECORDSPDFPOWERRESERVE_H
#define WATCHRECORDSPDFPOWERRESERVE_H

#include "PowerReserve/PowerReserveData.h"
#include "PowerReserve/PowerReserveReportPolicy.h"
#include "WatchAnalysis/PositionPresentation.h"
#include "WatchRecordsPdfReportExporter.h"

namespace WatchRecordsPdf
{
inline bool powerReserveStopConfirmed(const PowerReserve::Run& run)
{
    return PowerReserve::ReportPolicy::confirmedStop(
        run.state, run.lastBeatMilliseconds, run.observedMilliseconds);
}

QString powerReserveImageUrl(int testIndex);
// Input is the database's newest-first, watch-scoped history. Output is
// chronological; missing explicit selections fail rather than being replaced.
bool selectPowerReserveTests(const QVector<PowerReserve::Run>& history,
                            const WatchRecordsPdfReportOptions& options,
                            QVector<PowerReserve::Run>* selected, QString* error);
QString powerReserveTestsHtml(const QVector<PowerReserve::Run>& runs,
                             WatchAnalysis::PositionNomenclature nomenclature);
} // namespace WatchRecordsPdf
#endif
