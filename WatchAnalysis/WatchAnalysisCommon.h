#ifndef WATCHANALYSISCOMMON_H
#define WATCHANALYSISCOMMON_H

#include <QColor>
#include <QString>
#include <QStringList>
#include <QVector>

#include "PositionPresentation.h"

class QComboBox;
class QCustomPlot;

namespace WatchAnalysis
{
struct PositionStyle
{
    QString position;
    QColor color;
};

QStringList corePositions();
QStringList allPositions();
QVector<PositionStyle> positionStyles();
QColor colorForPosition(const QString& position);
QString displayNameForPosition(
    const QString& position,
    PositionNomenclature nomenclature = PositionNomenclature::Crown);

// Append the shared range choices to a new trace selector. Item data is in
// seconds; -1 retains the existing Full Record behavior.
void addTraceTimeRangeOptions(QComboBox* comboBox);

// Configure Dial Trace/Total Trace axes and rendering: fast solid lines with
// data-curve antialiasing disabled, including graphs added after this call.
// Each widget controls measurement smoothing independently of these settings.
void configureTracePlot(QCustomPlot* plot,
                        const QString& yAxisLabel,
                        bool showXAxisLabel = true);
void setElapsedTimeTicker(QCustomPlot* plot);

// QCustomPlot uses an internal pixmap paint buffer. Replotting a hidden or
// not-yet-laid-out plot can create a zero-sized pixmap and trigger QPainter
// warnings. This helper queues a replot only after the widget has a valid
// visible viewport.
void replotWhenReady(QCustomPlot* plot);
QVector<double> movingAverage(const QVector<double>& values, int windowSize);
void decimatePaired(QVector<double>* x, QVector<double>* y, int maximumPoints);
void setUsefulYRange(QCustomPlot* plot,
                     const QVector<double>& values,
                     double minimumSpan,
                     double paddingFraction = 0.10);
QString formatElapsedSeconds(double seconds);
}

#endif // WATCHANALYSISCOMMON_H
