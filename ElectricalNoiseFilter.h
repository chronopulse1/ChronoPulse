#ifndef ELECTRICALNOISEFILTER_H
#define ELECTRICALNOISEFILTER_H

#include <array>
#include <cstddef>

// Removes the persistent electrical tones measured in the supplied noise
// recordings.  Each line is estimated by a slowly adapting sine/cosine pair,
// so short watch-escapement shocks are preserved far better than they would be
// by a wide comb filter.  The class owns no audio buffer and performs no work
// while disabled.
class ElectricalNoiseFilter final
{
public:
    ElectricalNoiseFilter() = default;

    bool isEnabled() const noexcept { return mEnabled; }
    void setEnabled(bool enabled) noexcept;
    void reset() noexcept;

    void processInPlace(float* samples,
                        std::size_t sampleCount,
                        double sampleRateHz) noexcept;

private:
    struct ToneState
    {
        double cosine = 1.0;
        double sine = 0.0;
        double cosineStep = 1.0;
        double sineStep = 0.0;
        double cosineWeight = 0.0;
        double sineWeight = 0.0;
        bool active = false;
    };

    struct HighPassState
    {
        double b0 = 1.0;
        double b1 = 0.0;
        double b2 = 0.0;
        double a1 = 0.0;
        double a2 = 0.0;
        double z1 = 0.0;
        double z2 = 0.0;
    };

    static constexpr std::size_t ToneCount = 16;

    void configure(double sampleRateHz) noexcept;
    double highPass(double sample) noexcept;
    void renormalizeOscillators() noexcept;

    std::array<ToneState, ToneCount> mTones{};
    HighPassState mHighPass;
    double mSampleRateHz = 0.0;
    double mAdaptationStep = 0.0;
    unsigned int mSamplesUntilRenormalization = 4096;
    bool mEnabled = false;
};

#endif // ELECTRICALNOISEFILTER_H
