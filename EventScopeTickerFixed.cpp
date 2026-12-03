#include "EventScopeTickerFixed.h"
#include <cmath>

EventScopeTickerFixed::EventScopeTickerFixed(): QCPAxisTickerFixed()
{
    SetTickStepInMs(2.5); // Default step size (e.g., 2.5 ms)
}

void EventScopeTickerFixed::SetSampleRate(double sampleRate)
{
    if (std::isfinite(sampleRate) && sampleRate > 0.0) {
        mCurrentSamplesPerSecond = sampleRate;
        UpdateFixedTickStep();
    }
}

void EventScopeTickerFixed::SetTickStepInMs(double msStep)
{
    mDesiredMsStep = msStep;
    UpdateFixedTickStep();
}

void EventScopeTickerFixed::SetTickOriginInMs(double OriginInMs)
{
    double sampleOrigin2 = (OriginInMs / 1000.0) * mCurrentSamplesPerSecond; // (450 / 1000) * 2000 = 900 samples
    QCPAxisTickerFixed::setTickOrigin(sampleOrigin2);
}

// Converts millisecond intervals into raw sample index steps for QCustomPlot
void EventScopeTickerFixed::UpdateFixedTickStep(void)
{
    double samplesPerMs = mCurrentSamplesPerSecond / 1000.0;
    double sampleStep = mDesiredMsStep * samplesPerMs;
    QCPAxisTickerFixed::setTickStep(sampleStep);
}

// 'tick' is the raw sample index coordinate from your plot data
QString EventScopeTickerFixed::getTickLabel(double tick, const QLocale &locale, QChar formatChar, int precision)
{
    Q_UNUSED(locale) Q_UNUSED(formatChar) Q_UNUSED(precision)

    // 1. Convert raw sample index to absolute seconds
    double totalSeconds = tick / mCurrentSamplesPerSecond;
    long long seconds = static_cast<long long>(totalSeconds);

    // 2. Isolate remaining milliseconds
    double totalMs = (totalSeconds - seconds) * 1000.0;
    int ms = static_cast<int>(totalMs);

    // 3. Extract 2-digit fractional milliseconds (0-99) with rounding
    int fracMs = static_cast<int>(std::round((totalMs - ms) * 100.0));

    // 4. Protect against cascading rounding overflows
    if (fracMs >= 100) {
        fracMs = 0;
        ms += 1;
    }
    if (ms >= 1000) {
        ms = 0;
        seconds += 1;
    }

    // Returns format: "Seconds.Milliseconds.Fraction" (e.g., 02:450.25)
    return QString("%1:%2.%3")
        .arg(seconds, 2, 10, QChar('0'))
        .arg(ms, 3, 10, QChar('0'))
        .arg(fracMs, 2, 10, QChar('0'));
}