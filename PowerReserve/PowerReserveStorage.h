#ifndef POWERRESERVESTORAGE_H
#define POWERRESERVESTORAGE_H
#include "PowerReserveData.h"
#include <QSqlDatabase>
#include <QStringList>

namespace PowerReserve
{
// These helpers run on the owning SQL connection's thread. WatchDatabase
// owns schema/history operations; PowerReserveIo owns asynchronous checkpoints.
QStringList schemaStatements();
bool saveCheckpoint(QSqlDatabase &database, const Checkpoint &checkpoint, QString *error);
} // namespace PowerReserve
#endif
