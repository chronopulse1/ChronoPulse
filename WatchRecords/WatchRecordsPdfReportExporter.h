#ifndef WATCHRECORDSPDFREPORTEXPORTER_H
#define WATCHRECORDSPDFREPORTEXPORTER_H

#include "WatchAnalysis/PositionPresentation.h"

#include <QtGlobal>
#include <QVector>

class QString;
class WatchDatabase;

enum class WatchRecordsTourbillonRunSelection
{
    LatestRun,
    AllRuns,
    SelectedRuns
};

enum class WatchRecordsIsoTestSelection
{
    LatestTest,
    AllTests,
    SelectedTests
};

enum class WatchRecordsPowerReserveTestSelection
{
    LatestTest,
    AllTests,
    SelectedTests
};

struct WatchRecordsPdfReportOptions
{
    // Detailed per-position traces can add many pages, so the export dialog
    // asks explicitly and leaves them out by default.
    bool includeIndividualPositionTraces = false;

    // Tourbillon histories can become long over the life of a watch. Reports
    // default to the latest run while still allowing all or an explicit subset.
    WatchRecordsTourbillonRunSelection tourbillonRunSelection =
        WatchRecordsTourbillonRunSelection::LatestRun;
    QVector<qint64> selectedTourbillonRunIds;

    // ISO history follows the same bounded-report policy as Tourbillon runs:
    // include the latest test by default, with explicit all/subset choices.
    WatchRecordsIsoTestSelection isoTestSelection =
        WatchRecordsIsoTestSelection::LatestTest;
    QVector<qint64> selectedIsoTestIds;

    // Include partial/no-signal observations too, explicitly labeled as such.
    WatchRecordsPowerReserveTestSelection powerReserveTestSelection =
        WatchRecordsPowerReserveTestSelection::LatestTest;
    QVector<qint64> selectedPowerReserveTestIds;
};

// Creates the printable, active-watch report used by Watch Records.  Keeping
// report assembly outside the widget makes the database reads, calculations,
// chart rendering, and atomic file write independently auditable.
class WatchRecordsPdfReportExporter final
{
public:
    static bool exportActiveWatch(
        const WatchDatabase* database,
        qint64 watchId,
        WatchAnalysis::PositionNomenclature nomenclature,
        const QString& filePath,
        const WatchRecordsPdfReportOptions& options,
        QString* errorMessage = nullptr);
};

#endif // WATCHRECORDSPDFREPORTEXPORTER_H
