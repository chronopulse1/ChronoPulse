#include "WatchAnalysis/TraceViewport.h"
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace
{
void require(bool ok, const char* message)
{
    if (!ok)
        throw std::runtime_error(message);
}
void range(const WatchAnalysis::TraceViewport& view, double lower, double upper)
{
    require(std::abs(view.lower() - lower) < 1e-7, "incorrect left viewport boundary");
    require(std::abs(view.upper() - upper) < 1e-7, "incorrect right viewport boundary");
}
void verifyEveryPresetCanBrowseAllHistory()
{
    const double durations[] = {60, 300, 600, 1800, 3600, 7200, 14400,
                               28800, 43200, 86400, 172800};
    for (const double duration : durations)
    {
        WatchAnalysis::TraceViewport view;
        view.setExtent(259200.0);
        view.selectDuration(duration);
        range(view, 259200.0 - duration, 259200.0);
        view.navigate(0.0, duration);
        range(view, 0.0, duration);
        require(!view.followsLatest(), "scrolling into history must stop following");
        view.setExtent(259230.0);
        range(view, 0.0, duration);
        view.navigate(50000.0, 50000.0 + duration);
        view.setExtent(259250.0);
        range(view, 50000.0, 50000.0 + duration);
        view.latest();
        range(view, 259250.0 - duration, 259250.0);
        view.setExtent(259251.125);
        range(view, 259251.125 - duration, 259251.125);
    }
}
void verifyShortCaptureGrowsToRequestedDuration()
{
    WatchAnalysis::TraceViewport view;
    view.selectDuration(3600);
    view.setExtent(30);
    range(view, 0, 30);
    view.setExtent(3600);
    range(view, 0, 3600);
    view.setExtent(4000);
    range(view, 400, 4000);
    view.navigate(100, 700);
    view.setExtent(4000); // Stop/save refresh of the same timeline.
    range(view, 100, 700);
}
void verifyFullRecordZoomResetAndLimits()
{
    WatchAnalysis::TraceViewport view;
    view.setExtent(86377.782);
    range(view, 0, 86377.782);
    view.navigate(10000, 13600);
    view.setExtent(86400);
    range(view, 10000, 13600);
    view.selectDuration(-1);
    range(view, 0, 86400);
    view.setExtent(86401);
    range(view, 0, 86401);
    view.navigate(-50, 50);
    range(view, 0, 100);
    view.navigate(86400, 86500);
    range(view, 86301, 86401);
    require(view.followsLatest(), "right edge resumes following");
    view.selectDuration(60);
    view.reset();
    view.setExtent(1000);
    range(view, 940, 1000);
    view.navigate(std::numeric_limits<double>::quiet_NaN(), 0);
    range(view, 940, 1000);
    view.setExtent(0);
    range(view, 0, 1);
}
}
int main()
{
    try
    {
        verifyEveryPresetCanBrowseAllHistory();
        verifyShortCaptureGrowsToRequestedDuration();
        verifyFullRecordZoomResetAndLimits();
        std::cout << "Trace viewport navigation: PASS\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
