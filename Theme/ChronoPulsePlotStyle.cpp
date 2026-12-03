#include "ChronoPulsePlotStyle.h"
#include "ChronoPulseTheme.h"
#include "qcustomplot.h"

#include <QBrush>
#include <QPen>

namespace ChronoPulseTheme
{
    void styleCustomPlot(QCustomPlot* plot)
    {
        if (!plot)
            return;

        const QColor background = plotBackground();
        const QColor panel = panelBackground();
        const QColor axisText = textPrimary();
        const QColor axis = axisLine();
        QColor major = gridMajor();
        QColor minor = gridMinor();
        major.setAlpha(isLight() ? 150 : 72);
        minor.setAlpha(isLight() ? 115 : 36);

        plot->setBackground(QBrush(background));
        plot->axisRect()->setBackground(QBrush(panel));

        for (QCPAxis* item : { plot->xAxis, plot->yAxis, plot->xAxis2, plot->yAxis2 })
        {
            item->setBasePen(QPen(axis, 1));
            item->setTickPen(QPen(axis, 1));
            item->setSubTickPen(QPen(axis, 1));
            item->setTickLabelColor(axisText);
            item->setLabelColor(axisText);
            item->grid()->setPen(QPen(major, 1, Qt::DashLine));
            item->grid()->setSubGridPen(QPen(minor, 1, Qt::DotLine));
            item->grid()->setSubGridVisible(true);
        }

        plot->xAxis2->setVisible(true);
        plot->yAxis2->setVisible(true);
        plot->xAxis2->setTickLabels(false);
        plot->yAxis2->setTickLabels(false);

        QColor legendBackground = panel;
        legendBackground.setAlpha(isLight() ? 235 : 210);
        QColor legendBorder = accentCyan();
        legendBorder.setAlpha(isLight() ? 150 : 90);
        plot->legend->setBrush(QBrush(legendBackground));
        plot->legend->setBorderPen(QPen(legendBorder));
        plot->legend->setTextColor(axisText);

        // Data-series pens are deliberately preserved. Their semantic colors
        // (tic/toc, position, acceptable/out-of-range) are owned by each plot.
    }
}
