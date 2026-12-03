#include "ElectricalNoiseFilter.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
constexpr double Pi = 3.141592653589793238462643383279502884;
constexpr double SubsonicCutoffHz = 25.0;
constexpr double AdaptationTimeSeconds = 0.05;

// These are the persistent components common to both supplied recordings.
// The lower entries are 60 Hz mains harmonics; 3, 4 and 6 kHz are stable
// electronic tones.  Omitting the weaker intervening harmonics avoids turning
// this targeted canceller into a broad 60 Hz comb filter.
constexpr std::array<double, 16> TargetFrequenciesHz =
{
    60.0, 120.0, 180.0, 360.0, 420.0, 600.0, 660.0, 780.0,
    900.0, 1020.0, 1140.0, 1380.0, 1500.0, 3000.0, 4000.0, 6000.0
};

bool validSampleRate(double sampleRateHz)
{
    return std::isfinite(sampleRateHz) && sampleRateHz >= 8000.0;
}
} // namespace

void ElectricalNoiseFilter::setEnabled(bool enabled) noexcept
{
    if (mEnabled == enabled)
        return;

    mEnabled = enabled;
    reset();
}

void ElectricalNoiseFilter::reset() noexcept
{
    mSampleRateHz = 0.0;
    mAdaptationStep = 0.0;
    mHighPass = HighPassState{};
    mSamplesUntilRenormalization = 4096;
    for (ToneState& tone : mTones)
        tone = ToneState{};
}

void ElectricalNoiseFilter::configure(double sampleRateHz) noexcept
{
    mSampleRateHz = sampleRateHz;
    mAdaptationStep = 2.0 / (sampleRateHz * AdaptationTimeSeconds);
    mSamplesUntilRenormalization = 4096;

    // Second-order Butterworth high-pass.  This removes the measured 7-12 Hz
    // drift before the adaptive line estimator sees the signal.
    const double omega = 2.0 * Pi * SubsonicCutoffHz / sampleRateHz;
    const double cosine = std::cos(omega);
    const double sine = std::sin(omega);
    const double alpha = sine / std::sqrt(2.0);
    const double a0 = 1.0 + alpha;

    mHighPass.b0 = ((1.0 + cosine) * 0.5) / a0;
    mHighPass.b1 = (-(1.0 + cosine)) / a0;
    mHighPass.b2 = mHighPass.b0;
    mHighPass.a1 = (-2.0 * cosine) / a0;
    mHighPass.a2 = (1.0 - alpha) / a0;
    mHighPass.z1 = 0.0;
    mHighPass.z2 = 0.0;

    const double maximumTargetHz = sampleRateHz * 0.45;
    for (std::size_t i = 0; i < mTones.size(); ++i)
    {
        ToneState& tone = mTones[i];
        tone = ToneState{};
        tone.active = TargetFrequenciesHz[i] < maximumTargetHz;
        if (!tone.active)
            continue;

        const double phaseStep =
            2.0 * Pi * TargetFrequenciesHz[i] / sampleRateHz;
        tone.cosineStep = std::cos(phaseStep);
        tone.sineStep = std::sin(phaseStep);
    }
}

double ElectricalNoiseFilter::highPass(double sample) noexcept
{
    const double output = mHighPass.b0 * sample + mHighPass.z1;
    mHighPass.z1 = mHighPass.b1 * sample
        - mHighPass.a1 * output + mHighPass.z2;
    mHighPass.z2 = mHighPass.b2 * sample - mHighPass.a2 * output;
    return output;
}

void ElectricalNoiseFilter::renormalizeOscillators() noexcept
{
    for (ToneState& tone : mTones)
    {
        if (!tone.active)
            continue;

        const double magnitude = std::hypot(tone.cosine, tone.sine);
        if (std::isfinite(magnitude)
            && magnitude > std::numeric_limits<double>::epsilon())
        {
            tone.cosine /= magnitude;
            tone.sine /= magnitude;
        }
        else
        {
            tone.cosine = 1.0;
            tone.sine = 0.0;
        }
    }
}

void ElectricalNoiseFilter::processInPlace(float* samples,
                                           std::size_t sampleCount,
                                           double sampleRateHz) noexcept
{
    if (!mEnabled || !samples || sampleCount == 0
        || !validSampleRate(sampleRateHz))
    {
        return;
    }

    const double sampleRateDifference = std::fabs(sampleRateHz - mSampleRateHz);
    if (mSampleRateHz <= 0.0
        || sampleRateDifference > std::max(0.01, mSampleRateHz * 1.0e-7))
    {
        configure(sampleRateHz);
    }

    for (std::size_t sampleIndex = 0; sampleIndex < sampleCount; ++sampleIndex)
    {
        const double input = std::isfinite(samples[sampleIndex])
            ? static_cast<double>(samples[sampleIndex]) : 0.0;
        const double conditioned = highPass(input);

        double estimatedInterference = 0.0;
        for (const ToneState& tone : mTones)
        {
            if (tone.active)
            {
                estimatedInterference +=
                    tone.cosineWeight * tone.cosine
                    + tone.sineWeight * tone.sine;
            }
        }

        const double cleaned = conditioned - estimatedInterference;
        samples[sampleIndex] = static_cast<float>(
            std::clamp(cleaned, -1.0, 1.0));

        for (ToneState& tone : mTones)
        {
            if (!tone.active)
                continue;

            tone.cosineWeight +=
                mAdaptationStep * cleaned * tone.cosine;
            tone.sineWeight +=
                mAdaptationStep * cleaned * tone.sine;

            const double nextCosine =
                tone.cosine * tone.cosineStep
                - tone.sine * tone.sineStep;
            const double nextSine =
                tone.sine * tone.cosineStep
                + tone.cosine * tone.sineStep;
            tone.cosine = nextCosine;
            tone.sine = nextSine;
        }

        if (--mSamplesUntilRenormalization == 0)
        {
            renormalizeOscillators();
            mSamplesUntilRenormalization = 4096;
        }
    }
}
