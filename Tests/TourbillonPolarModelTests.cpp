#include "TourbillonPolar/TourbillonPolarModel.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

namespace {

void expect(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(EXIT_FAILURE);
    }
}

void expectNear(double actual, double expected, double tolerance,
                const char* message)
{
    if (!std::isfinite(actual) || std::fabs(actual - expected) > tolerance)
    {
        std::cerr << "FAIL: " << message << " (actual=" << actual
                  << ", expected=" << expected << ")\n";
        std::exit(EXIT_FAILURE);
    }
}

TourbillonPolar::Measurement reading(double rate,
                                     double beatError,
                                     double amplitude)
{
    TourbillonPolar::Measurement m;
    m.valid = true;
    m.rateSecondsPerDay = rate;
    m.beatErrorMilliseconds = beatError;
    m.amplitudeDegrees = amplitude;
    return m;
}

void testSupportedConfigurationContract()
{
    const auto& times = TourbillonPolar::Model::supportedRotationTimes();
    expect(times.size() == 6, "six supported rotation periods expected");
    expect(times[0] == 24 && times[1] == 30 && times[2] == 60
               && times[3] == 120 && times[4] == 180 && times[5] == 240,
           "supported rotation periods changed unexpectedly");

    expect(TourbillonPolar::Model::maximumRotationsForPeriod(24) == 150,
           "24-second cage should allow 150 rotations in one hour");
    expect(TourbillonPolar::Model::maximumRotationsForPeriod(30) == 120,
           "30-second cage should allow 120 rotations in one hour");
    expect(TourbillonPolar::Model::maximumRotationsForPeriod(60) == 60,
           "60-second cage should allow 60 rotations in one hour");
    expect(TourbillonPolar::Model::maximumRotationsForPeriod(120) == 30,
           "120-second cage should allow 30 rotations in one hour");
    expect(TourbillonPolar::Model::maximumRotationsForPeriod(180) == 20,
           "180-second cage should allow 20 rotations in one hour");
    expect(TourbillonPolar::Model::maximumRotationsForPeriod(240) == 15,
           "240-second cage should allow 15 rotations in one hour");

    TourbillonPolar::Config config;
    expect(TourbillonPolar::Model::isValidConfig(config),
           "default configuration should be valid");

    config.direction = static_cast<TourbillonPolar::RotationDirection>(99);
    expect(!TourbillonPolar::Model::isValidConfig(config),
           "invalid rotation direction should be rejected");
    config.direction = TourbillonPolar::RotationDirection::Clockwise;

    config.rotationSeconds = 45;
    expect(!TourbillonPolar::Model::isValidConfig(config),
           "unsupported cage period should be rejected");
    config.rotationSeconds = 60;
    config.rotations = 0;
    expect(!TourbillonPolar::Model::isValidConfig(config),
           "zero rotations should be rejected");

    config.rotationSeconds = 24;
    config.rotations = 150;
    expect(TourbillonPolar::Model::isValidConfig(config),
           "exactly one hour at 24 seconds should be valid");
    config.rotations = 151;
    expect(!TourbillonPolar::Model::isValidConfig(config),
           "more than one hour at 24 seconds should be rejected");

    config.rotationSeconds = 240;
    config.rotations = 15;
    expect(TourbillonPolar::Model::isValidConfig(config),
           "exactly one hour at 240 seconds should be valid");
    config.rotations = 16;
    expect(!TourbillonPolar::Model::isValidConfig(config),
           "more than one hour at 240 seconds should be rejected");

    config.rotationSeconds = 60;
    config.rotations = 5;
    config.binWidthDegrees = 7.0;
    expect(!TourbillonPolar::Model::isValidConfig(config),
           "bin width must divide the full circle exactly");
}

void testBeatDerivedPhase()
{
    TourbillonPolar::Model model;
    TourbillonPolar::Config config;
    config.rotationSeconds = 60;
    config.rotations = 5;
    expect(model.arm(config), "valid configuration should arm");
    expect(model.beginAtBeatIndex(1000, 28800), "P000 should anchor");
    expectNear(model.beatsPerRevolution(), 480.0, 1e-9,
               "28800 BPH / 60 s must be 480 beats/rev");
    expectNear(model.angleForBeatIndex(1120), 90.0, 1e-9,
               "120 beats must be P090");
    expectNear(model.angleForBeatIndex(1240), 180.0, 1e-9,
               "240 beats must be P180");
    expectNear(model.angleForBeatIndex(1360), 270.0, 1e-9,
               "360 beats must be P270");
    expectNear(model.angleForBeatIndex(1480), 0.0, 1e-9,
               "480 beats must return to P000");
}

void testCounterClockwisePhase()
{
    TourbillonPolar::Model model;
    TourbillonPolar::Config config;
    config.rotationSeconds = 60;
    config.rotations = 1;
    config.direction = TourbillonPolar::RotationDirection::CounterClockwise;
    expect(model.arm(config), "CCW configuration should arm");
    expect(model.beginAtBeatIndex(0, 21600), "CCW P000 should anchor");
    expectNear(model.angleForBeatIndex(90), 270.0, 1e-9,
               "CCW quarter turn should map to 270 degrees");
}

void testCardinalAveragesHistoryAndCompletion()
{
    TourbillonPolar::Model model;
    TourbillonPolar::Config config;
    config.rotationSeconds = 60;
    config.rotations = 1;
    expect(model.arm(config), "cardinal configuration should arm");
    expect(model.beginAtBeatIndex(0, 21600), "cardinal P000 should anchor");

    expect(model.ingest(0, 21600, reading(1.0, 0.1, 250.0))
               == TourbillonPolar::IngestStatus::Accepted,
           "P000 sample should be accepted");
    expect(model.ingest(90, 21600, reading(2.0, 0.2, 260.0))
               == TourbillonPolar::IngestStatus::Accepted,
           "P090 sample should be accepted");
    expect(model.ingest(180, 21600, reading(3.0, 0.3, 270.0))
               == TourbillonPolar::IngestStatus::Accepted,
           "P180 sample should be accepted");
    expect(model.ingest(270, 21600, reading(4.0, 0.4, 280.0))
               == TourbillonPolar::IngestStatus::Accepted,
           "P270 sample should be accepted");
    expect(model.ingest(360, 21600, reading(99.0, 9.9, 359.0))
               == TourbillonPolar::IngestStatus::Completed,
           "exact mechanical revolution should complete the run");

    const TourbillonPolar::Summary summary = model.summary();
    expectNear(summary.p000.rate.value, 1.0, 1e-9,
               "terminal 360-degree P000 must not be double-counted");
    expectNear(summary.p090.rate.value, 2.0, 1e-9, "P090 rate");
    expectNear(summary.p180.rate.value, 3.0, 1e-9, "P180 rate");
    expectNear(summary.p270.rate.value, 4.0, 1e-9, "P270 rate");
    expectNear(summary.xv.rate.value, 2.5, 1e-9, "Xv cardinal mean");
    expectNear(summary.xp.rate.value, 2.5, 1e-9, "Xp all-sample mean");
    expect(model.sampleCount() == 4,
           "terminal completion marker must not enter history or averages");
    expect(model.history().size() == 4, "history should retain accepted samples");
    expectNear(model.history()[1].angleDegrees, 90.0, 1e-9,
               "history stores mechanically derived angle");
    expect(model.history()[1].revolution == 1,
           "history stores one-based revolution number");
    expect(model.isComplete(), "model should report complete");
}

void testMultiRevolutionP000Averaging()
{
    TourbillonPolar::Model model;
    TourbillonPolar::Config config;
    config.rotationSeconds = 60;
    config.rotations = 2;
    expect(model.arm(config), "two-revolution configuration should arm");
    expect(model.beginAtBeatIndex(0, 21600), "two-revolution P000 should anchor");

    expect(model.ingest(0, 21600, reading(1.0, 0.1, 250.0))
               == TourbillonPolar::IngestStatus::Accepted,
           "first P000 should be accepted");
    expect(model.ingest(360, 21600, reading(3.0, 0.1, 250.0))
               == TourbillonPolar::IngestStatus::Accepted,
           "second-revolution P000 should be accepted");
    expect(model.ingest(720, 21600, reading(100.0, 0.1, 250.0))
               == TourbillonPolar::IngestStatus::Completed,
           "third P000 is terminal marker for a two-revolution run");

    const auto summary = model.summary();
    expectNear(summary.p000.rate.value, 2.0, 1e-9,
               "P000 should average one contribution per requested revolution");
    expect(model.history().size() == 2,
           "history should not contain terminal P000 marker");
    expect(model.history()[1].revolution == 2,
           "second P000 belongs to revolution two");
}

void testDuplicateSkippedBeatAndBphTolerance()
{
    TourbillonPolar::Model model;
    TourbillonPolar::Config config;
    config.rotationSeconds = 60;
    config.rotations = 5;
    expect(model.arm(config), "gap test configuration should arm");
    expect(model.beginAtBeatIndex(0, 21600), "gap test P000 should anchor");

    expect(model.ingest(0, 21600, reading(1.0, 0.1, 250.0))
               == TourbillonPolar::IngestStatus::Accepted,
           "first sample should be accepted");
    expect(model.ingest(0, 21600, reading(2.0, 0.2, 260.0))
               == TourbillonPolar::IngestStatus::Ignored,
           "duplicate completed beat index must be ignored");
    expect(model.ingest(2, 21900, reading(2.0, 0.2, 260.0))
               == TourbillonPolar::IngestStatus::Accepted,
           "small BPH jitter should not lose phase");
    expectNear(model.history().back().angleDegrees, 2.0, 1e-9,
               "skipped beat ordinal must advance mechanical phase by two beats");
    expect(model.sampleCount() == 2,
           "duplicate result must not increase history/sample count");
}

void testHistoricalRunIsReadOnlyAndAnalyzable()
{
    TourbillonPolar::Config config;
    config.rotationSeconds = 60;
    config.rotations = 1;

    std::vector<TourbillonPolar::HistoryPoint> history;
    for (int quarter = 0; quarter < 4; ++quarter)
    {
        TourbillonPolar::HistoryPoint point;
        point.completedBeatIndex = quarter * 90;
        point.angleDegrees = quarter * 90.0;
        point.revolution = 1;
        point.measurement = reading(1.0 + quarter, 0.1 + quarter * 0.1,
                                    250.0 + quarter * 10.0);
        history.push_back(point);
    }

    TourbillonPolar::Model model;
    expect(model.loadHistorical(config, 21600, 0, history, true),
           "valid stored history should load");
    expect(!model.isArmed(), "historical history must never arm live ingestion");
    expect(model.hasPhaseReference(), "historical history retains P000 reference");
    expect(model.isComplete(), "historical completion state should be retained");
    expect(model.sampleCount() == 4, "historical samples should be retained");
    expectNear(model.summary().xv.rate.value, 2.5, 1e-9,
               "historical data uses the canonical analyzer");
    expect(model.ingest(300, 21600, reading(99.0, 9.9, 359.0))
               == TourbillonPolar::IngestStatus::Ignored,
           "historical display must reject accidental live ingestion");
}

void testMaterialBphChangeLosesPhase()
{
    TourbillonPolar::Model model;
    TourbillonPolar::Config config;
    config.rotationSeconds = 60;
    config.rotations = 5;
    expect(model.arm(config), "phase-loss configuration should arm");
    expect(model.beginAtBeatIndex(0, 28800), "phase-loss P000 should anchor");
    expect(model.ingest(10, 21600, reading(0.0, 0.0, 250.0))
               == TourbillonPolar::IngestStatus::PhaseLost,
           "material BPH change must fail closed");
    expect(model.phaseLost(), "phase-lost flag should latch");
}

} // namespace

int main()
{
    testSupportedConfigurationContract();
    testBeatDerivedPhase();
    testCounterClockwisePhase();
    testCardinalAveragesHistoryAndCompletion();
    testMultiRevolutionP000Averaging();
    testDuplicateSkippedBeatAndBphTolerance();
    testHistoricalRunIsReadOnlyAndAnalyzable();
    testMaterialBphChangeLosesPhase();
    std::cout << "TourbillonPolarModelTests: PASS\n";
    return EXIT_SUCCESS;
}
