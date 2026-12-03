#pragma once

/*
    Optional QCustomPlot styling helper.

    Include this only in translation units where qcustomplot.h is available.
    It restyles QCustomPlot to match the ChronoPulse theme. This does not change
    widget geometry or layout; it only changes colors, grid, axes, and background.
*/

class QCustomPlot;

namespace ChronoPulseTheme
{
    void styleCustomPlot(QCustomPlot* plot);
}
