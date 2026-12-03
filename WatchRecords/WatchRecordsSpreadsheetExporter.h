#ifndef WATCHRECORDSSPREADSHEETEXPORTER_H
#define WATCHRECORDSSPREADSHEETEXPORTER_H

#include <QtGlobal>

class QString;
class WatchDatabase;

class WatchRecordsSpreadsheetExporter
{
public:
    static bool exportActiveWatch(const WatchDatabase* database,
                                  qint64 watchId,
                                  const QString& filePath,
                                  QString* errorMessage = nullptr);

    static bool exportAllWatches(const WatchDatabase* database,
                                 const QString& filePath,
                                 QString* errorMessage = nullptr);
};

#endif // WATCHRECORDSSPREADSHEETEXPORTER_H
