#include "PowerReserve/PowerReserveReportPolicy.h"
#include "WatchAnalysis/TraceDecimator.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
using namespace PowerReserve;
using namespace PowerReserve::ReportPolicy;
void require(bool condition, const char* message)
{
    if (!condition)
        throw std::runtime_error(message);
}

void confirmationAndCoverage()
{
    constexpr std::int64_t reserve = 80LL * 3600000;
    for (State state : {State::WaitingForBeats, State::Ticking, State::NoBeats,
                       State::Stopped, State::Interrupted})
        require(!confirmedStop(state, reserve, reserve + confirmationMilliseconds),
                "partial observation certified a stopping time");
    require(!confirmedStop(State::Completed, -1, reserve), "no initial beats certified a stop");
    require(!confirmedStop(State::Completed, reserve, reserve - 1), "negative confirmation accepted");
    require(!confirmedStop(State::Completed, reserve, reserve + confirmationMilliseconds - 1),
            "confirmation accepted one millisecond early");
    require(confirmedStop(State::Completed, reserve, reserve + confirmationMilliseconds),
            "exact confirmation boundary rejected");
    require(measurementSpan(State::Completed, reserve, reserve + confirmationMilliseconds,
                            reserve + confirmationMilliseconds + 5000) == reserve,
            "confirmation delay included in measured reserve/coverage");
    require(measurementSpan(State::Interrupted, reserve, reserve + 3000, reserve + 5000)
                == reserve + 5000, "partial observation duration replaced by last beat");
    require(coveragePercent(500, 1000) == 50, "coverage calculation incorrect");
    require(coveragePercent(500, 0) == 0, "empty span has coverage");
    require(coveragePercent(-10, 1000) == 0, "negative coverage escaped guard");
    require(coveragePercent(1001, 1000) == 100, "coverage exceeds 100 percent");
}

void gapsAndLongHistory()
{
    const std::vector<Point> points{{10, 5, 280, 0}, {100, 6, 279, 0.1},
                                   {200, 7, 278, 0.1}, {300, 8, 277, 0.2}};
    const std::vector<Gap> gaps{{0, 10}, {100, 140}, {150, 200}};
    std::size_t index = 0;
    const auto result = withGapBreaks(points, [&](Gap* gap) {
        if (index == gaps.size()) return false;
        *gap = gaps[index++];
        return true;
    });
    require(result.size() == 5, "collapsed gaps need exactly one line separator");
    require(std::isnan(result[2].rate) && std::isnan(result[2].amplitude)
                && std::isnan(result[2].accumulatedSeconds), "gap did not break all three curves");
    require(result[2].milliseconds == 150 && result[3].milliseconds == 200,
            "gap timestamps or original representative timestamps changed");
    require(result[1].accumulatedSeconds == 0.1 && result[3].accumulatedSeconds == 0.1,
            "printing reintegrated error across a gap");
    require(withGapBreaks(std::vector<Point>{}, [](Gap*) { return false; }).empty(),
            "empty trend fabricated a point");

    constexpr std::int64_t last = 80LL * 3600000;
    std::int64_t next = 0;
    const auto reduced = WatchAnalysis::TraceDecimation::collectExtremaPreservingSamples<3, Point>(
        0, last, 2500,
        [&](Point* point) {
            if (next > last) return false;
            *point = {next, next == 1234500 ? 100.0 : 5.0,
                      next == 2468100 ? 100.0 : 280.0, -next / 86400000.0};
            next += 100;
            return true;
        },
        [](const Point& point) { return point.milliseconds; },
        [](const Point& point, std::size_t metric) {
            return metric == 0 ? point.rate
                : (metric == 1 ? point.amplitude : point.accumulatedSeconds);
        });
    require(reduced.size() <= 2500, "long report exceeds representative budget");
    require(reduced.front().milliseconds == 0 && reduced.back().milliseconds == last,
            "long report lost endpoints");
    bool spike = false, dip = false;
    for (const auto& point : reduced)
    {
        spike = spike || (point.milliseconds == 1234500 && point.rate == 100);
        dip = dip || (point.milliseconds == 2468100 && point.amplitude == 100);
        require(point.accumulatedSeconds == -point.milliseconds / 86400000.0,
                "stored negative accumulated error was changed");
    }
    require(spike && dip, "long report discarded real extrema");
}
} // namespace

int main()
{
    try
    {
        confirmationAndCoverage();
        gapsAndLongHistory();
        std::cout << "Power Reserve report policy tests passed\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
