#pragma once

/**
 * @file BeatScopeBuilder.h
 * @brief Converts rectified signal + A/C events into BeatScopeDisplayData.
 *
 * The builder is pure data processing. It does not draw and it does not own any
 * persistent state. It is safe to create no object at all; use the static
 * build() function.
 */

#include "BeatScopeTypes.h"
#include <QString>

class BeatScopeBuilder {
public:
    /**
     * @brief Build all BeatScope panels from a rectified/envelope signal.
     *
     * Preconditions:
     *   - out != nullptr.
     *   - config.sampleRateHz > 0.
     *   - rectifiedSignal contains contiguous samples at config.sampleRateHz.
     *   - rectifiedSignal values should be non-negative. The code tolerates
     *     arbitrary floats, but the intended input is rectified/envelope data.
     *   - events are sorted by time and expressed as local indices into
     *     rectifiedSignal.
     *   - events contain enough alternating tic/toc A/C pairs to build both
     *     zoom panels and the period panel.
     *
     * Postconditions on success:
     *   - returns true.
     *   - *out is fully replaced with a valid display payload.
     *   - out->tickZoom.samples, out->tockZoom.samples, and
     *     out->fullPeriod.samples are non-empty.
     *   - errorMessage is not modified except implementation-specific details.
     *
     * Postconditions on failure:
     *   - returns false.
     *   - if errorMessage != nullptr, it contains a human-readable reason.
     *   - *out must be treated as unspecified; do not draw it unless success.
     *
     * Semantics:
     *   - Tick/tock are separated by event index parity using
     *     config.firstEventIsTick.
     *   - Zoom panels are averaged windows around A or C, depending on
     *     config.alignmentMode.
     *   - The full-period panel averages tick->tock windows.
     *   - BPH is copied from config.bphOverride when > 0, otherwise inferred
     *     from median A-to-A spacing.
     */
    static bool build(const QVector<float>& rectifiedSignal,
                      const QVector<BeatScopeEventPair>& events,
                      const BeatScopeBuildConfig& config,
                      BeatScopeDisplayData* out,
                      QString* errorMessage = nullptr);

private:
    static int msToSamples(double ms, double sampleRateHz);
    static int medianBeatInterval(const QVector<BeatScopeEventPair>& events);
    static bool isTickIndex(int index, const BeatScopeBuildConfig& cfg);

    /** Build the averaged tick or toc zoom panel. */
    static bool buildZoom(const QVector<float>& signal,
                          const QVector<BeatScopeEventPair>& events,
                          bool tick,
                          const BeatScopeBuildConfig& cfg,
                          BeatScopePanelData* out,
                          int* avgA,
                          int* avgC);

    /** Build the averaged full-period panel from tick->tock pairs. */
    static bool buildPeriod(const QVector<float>& signal,
                            const QVector<BeatScopeEventPair>& events,
                            const BeatScopeBuildConfig& cfg,
                            int tickA,
                            int tickC,
                            int tockA,
                            int tockC,
                            BeatScopePeriodData* out,
                            int* refIndex);
};
