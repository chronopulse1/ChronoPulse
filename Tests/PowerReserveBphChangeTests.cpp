// Qt-independent tests of BPH continuation, including real PCM through the
// unchanged detector. Model/analytics tests exercise exact boundary conditions.
#include "PowerReserve/PowerReserveModel.h"
#include "ChronoAnalytics.h"
#include "TimeGrapher/Timegrapher.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace
{
using PowerReserve::Model;
using PowerReserve::State;
constexpr double sampleRate = 48000.0;
constexpr double pi = 3.14159265358979323846;
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}
void establish(Model& model, std::int64_t first = 0, int period = 125)
{
    for (int i = 0; i < 4; ++i) model.acceptedBeat(first + i * period, period);
}

void qualificationAndConfirmation()
{
    Model model;
    establish(model);
    const auto last = model.lastBeat();
    model.audioAdvanced(last + 4027);
    model.nominalBphChanged();
    require(model.state() == State::NoBeats && model.lastBeat() == last
            && model.observed() == last + 4027, "BPH change ended/re-timed the run");
    // Three new beats must not inherit the old rate's qualified streak.
    for (int i = 0; i < 3; ++i) model.acceptedBeat(5000 + i * 200, 200);
    require(model.lastBeat() == last, "fewer than four fresh beats renewed countdown");
    model.acceptedBeat(5600, 200);
    require(model.lastBeat() == 5600 && model.state() == State::Ticking,
            "four credible new-rate beats did not resume ticking");

    Model noise;
    establish(noise);
    // Repeated estimates + incomplete event groups must never postpone stop.
    for (int ms = 1000; ms < 180000; ms += 1000)
    {
        noise.nominalBphChanged();
        for (int i = 0; i < 3; ++i) noise.acceptedBeat(ms + i * 100, 100);
        noise.audioAdvanced(ms + 200);
    }
    require(noise.lastBeat() == 375, "repeated BPH estimates manufactured credible ticking");
    noise.audioAdvanced(180374);
    require(PowerReserve::isActive(noise.state()), "confirmation ended one millisecond early");
    noise.nominalBphChanged();
    noise.audioAdvanced(180375);
    require(noise.state() == State::Completed && noise.lastBeat() == 375,
            "BPH changes reset the three-minute no-beat interval");
    noise.nominalBphChanged();
    require(noise.state() == State::Completed, "late BPH notification reopened a terminal run");

    Model empty;
    empty.acceptedBeat(0, 125);
    empty.nominalBphChanged();
    empty.audioAdvanced(24LL * 3600000);
    require(empty.state() == State::WaitingForBeats, "BPH-only acquisition certified exhaustion");
    Model late;
    establish(late);
    late.nominalBphChanged();
    establish(late, 180500, 100); // Late events in a batch cannot erase prior silence.
    require(late.state() == State::Completed && late.lastBeat() == 375, "late new-rate beats erased a stop");

    Model longRun;
    constexpr std::int64_t end = 47LL * 3600000 + 29 * 60000;
    establish(longRun, end - 375);
    longRun.audioAdvanced(end + 4027);
    longRun.nominalBphChanged();
    longRun.audioAdvanced(end + 180000);
    require(longRun.state() == State::Completed && longRun.lastBeat() == end, "long-run origin moved");
    Model failure;
    establish(failure);
    failure.nominalBphChanged();
    failure.stop(true);
    failure.audioAdvanced(200000);
    require(failure.state() == State::Interrupted, "genuine audio interruption became a confirmed stop");
}

void measurementContinuity()
{
    Model model;
    model.measurement(1000, 864, 280);
    model.measurement(2000, 864, 275);
    model.audioAdvanced(2000);
    model.nominalBphChanged();
    require(model.covered() == 1000 && std::abs(model.accumulatedSeconds() - 0.01) < 1e-12,
            "BPH change discarded earlier integration/history");
    // Even a sub-2-second interval must be a gap across the changed fit.
    model.measurement(2100, -864, 270);
    require(model.covered() == 1000 && model.gapCount() == 2 && model.gapMilliseconds() == 1100,
            "changed-rate interval was integrated instead of marked as a gap");
    model.measurement(2200, -864, 265);
    require(model.covered() == 1100 && std::abs(model.accumulatedSeconds() - 0.009) < 1e-12,
            "new-rate measurements failed to resume integration");
    const auto prior = model.takePoints();
    require(!prior.empty() && prior.front().milliseconds == 1000, "prior trend points disappeared");
}

void analyticsContinuity()
{
    chrono::ChronoAnalytics analytics;
    analytics.setSampleRate(sampleRate);
    analytics.setLiftAngle(52);
    chrono::Integration integration;
    integration.value = 8.0;
    analytics.setIntegration(integration);
    analytics.setBph(28800);
    auto feed = [&](double first, int bph, double rate)
    {
        const double period = 3600.0 / bph / (1.0 + rate / 86400.0);
        for (int i = 0; i < 100; ++i)
        {
            const double t = first + i * period;
            require(analytics.onA(t * sampleRate), "synthetic analytics beat rejected");
            analytics.onC((t + 0.01) * sampleRate);
        }
    };
    feed(1.0, 28800, 0.0);
    require(analytics.result().valid && analytics.result().full_window, "initial fit failed to warm up");
    analytics.recordSample(analytics.result());
    const auto count = analytics.deviationRate().n;
    const auto mean = analytics.deviationRate().mean;
    require(count > 0, "statistics fixture empty");
    analytics.setBphPreservingStatistics(0);
    require(analytics.result().valid, "no-sync hint reset the fit");
    analytics.setBphPreservingStatistics(28800);
    require(analytics.result().valid, "same BPH reset the fit");
    analytics.setTrackedPeriod(0.125);
    analytics.setBphPreservingStatistics(21600);
    require(!analytics.result().valid && analytics.deviationRate().n == count
            && analytics.deviationRate().mean == mean, "continuous BPH update lost stats or reused old fit");
    require(!analytics.requiresResetForBph(21600), "new BPH was not adopted");
    feed(20.0, 21600, 60.0); // No new tracked-period hint: stale 0.125 must be gone.
    const auto result = analytics.result();
    require(result.valid && result.full_window && std::abs(result.rate - 60.0) < 0.01,
            "new nominal BPH/variable rate calculation incorrect");
    analytics.recordSample(result);
    require(analytics.deviationRate().n == count + 1, "cumulative statistics did not continue");
    analytics.setBph(28800); // Existing API used by ordinary/ISO/Tourbillon callers.
    require(analytics.deviationRate().n == 0 && !analytics.result().valid,
            "ordinary material-BPH reset semantics changed");
}

float impulse(double seconds)
{
    if (seconds < 0.0 || seconds >= 0.002) return 0.0f;
    return static_cast<float>(std::sin(2.0 * pi * 4000.0 * seconds) * std::exp(-seconds / 0.00045));
}
struct Stream
{
    std::unique_ptr<tg_context_t, decltype(&tg_destroy)> detector{nullptr, tg_destroy};
    chrono::ChronoAnalytics analytics;
    Model reserve;
    bool synced = false;
    int lastBph = 0, changes = 0;
    std::uint64_t consumed = 0, released = 0;
    Stream()
    {
        tg_config_t config;
        tg_config_default(&config);
        config.sample_rate = sampleRate;
        config.suppress_pre_sync_events = 1;
        detector.reset(tg_init(&config));
        require(detector != nullptr, "detector init failed");
        analytics.setSampleRate(sampleRate);
        analytics.setLiftAngle(52);
    }
    template<class Signal> void feed(double seconds, Signal signal)
    {
        const auto count = static_cast<std::uint64_t>(std::llround(seconds * sampleRate));
        std::array<float, 480> pcm{};
        for (std::uint64_t offset = 0; offset < count;)
        {
            const auto size = static_cast<std::size_t>(std::min<std::uint64_t>(pcm.size(), count - offset));
            for (std::size_t i = 0; i < size; ++i) pcm[i] = signal((offset + i) / sampleRate);
            tg_result_t result{};
            require(tg_process(detector.get(), pcm.data(), size, &result) == 0, "PCM processing failed");
            require(result.processed_pcm_start_sample == released, "BPH change broke the PCM timeline");
            released += result.processed_pcm_len;
            const bool nowSynced = result.sync_status == TG_SYNC_SYNCED;
            if (nowSynced != synced) analytics.invalidateIntegrationWindow();
            synced = nowSynced;
            const int bph = synced ? result.detected_bph : 0;
            if (analytics.requiresResetForBph(bph))
            {
                ++changes;
                analytics.setBphPreservingStatistics(bph);
                reserve.nominalBphChanged();
            }
            else analytics.setBph(bph);
            if (synced)
            {
                lastBph = bph;
                analytics.setTrackedPeriod(result.measured_period_s);
            }
            for (std::size_t i = 0; i < result.num_events; ++i)
            {
                const auto& event = result.events[i];
                require(event.sample_index >= result.processed_pcm_start_sample && event.sample_index < released,
                        "event outside its released PCM window");
                const double sample = event.sample_index + event.sub_sample_offset;
                if (event.type == TG_EVENT_A && analytics.onA(sample) && synced)
                    reserve.acceptedBeat(static_cast<std::int64_t>(std::llround(sample * 1000.0 / sampleRate)),
                                         3600000.0 / bph);
                else if (event.type == TG_EVENT_C) analytics.onC(sample);
            }
            consumed += size;
            reserve.audioAdvanced(static_cast<std::int64_t>(std::llround(consumed * 1000.0 / sampleRate)));
            offset += size;
        }
    }
    void silence(double seconds) { feed(seconds, [](double) { return 0.0f; }); }
    void watch(double seconds, int bph, bool fading = false)
    {
        const double period = 3600.0 / bph;
        feed(seconds, [=](double t)
        {
            if (fading && static_cast<int>(t / period) % 5 == 0) return 0.0f;
            const double phase = std::fmod(t, period);
            const double amplitude = fading ? 0.8 * std::max(0.02, 1.0 - t / seconds) : 0.8;
            return static_cast<float>(amplitude * (impulse(phase) + 0.6 * impulse(phase - 0.008)));
        });
    }
};

void actualPcmTransitions()
{
    Stream stream;
    stream.watch(8.0, 28800);
    require(stream.lastBph == 28800 && stream.reserve.state() == State::Ticking, "initial PCM acquisition failed");
    stream.silence(5.0);
    stream.watch(10.0, 21600);
    require(stream.lastBph == 21600 && stream.changes == 1 && stream.reserve.state() == State::Ticking,
            "Auto BPH change was blocked or ended the observation");
    stream.silence(5.0);
    stream.watch(10.0, 28800);
    require(stream.lastBph == 28800 && stream.changes == 2, "returning BPH did not remain adaptive");
    stream.watch(12.0, 28800, true);
    stream.silence(4.0);
    const auto last = stream.reserve.lastBeat();
    require(stream.reserve.state() == State::NoBeats, "fading rundown ended observation early");
    stream.feed(150.0, [](double t) { return impulse(std::fmod(t, 3.713)); });
    require(stream.reserve.lastBeat() == last && PowerReserve::isActive(stream.reserve.state()),
            "isolated noise renewed ticking or confirmation ended early");
    const auto remaining = last + 180000 - stream.reserve.observed();
    require(remaining > 0, "PCM fixture crossed confirmation boundary unexpectedly");
    stream.silence((remaining - 1) / 1000.0);
    require(PowerReserve::isActive(stream.reserve.state()), "PCM confirmation one millisecond early");
    stream.silence(0.001);
    require(stream.reserve.state() == State::Completed && stream.reserve.lastBeat() == last,
            "adaptive-BPH rundown did not finish at last credible beat");
}
} // namespace

int main()
{
    try
    {
        qualificationAndConfirmation();
        measurementContinuity();
        analyticsContinuity();
        actualPcmTransitions();
        std::cout << "PowerReserveBphChangeTests passed (adaptive PCM, qualification, continuity, statistics, confirmation).\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "PowerReserveBphChangeTests failed: " << error.what() << '\n';
        return 1;
    }
}
