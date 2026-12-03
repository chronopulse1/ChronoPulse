#include "EventScopeTicker.h"
#include <cmath>
#include <vector>
#include <QString>
#include <QLocale>


EventScopeTicker::EventScopeTicker(): QCPAxisTicker()
{

}
// Setter function to change sample rate dynamically
void EventScopeTicker::SetSampleRate(double sampleRate)
{
    if (std::isfinite(sampleRate) && sampleRate > 0.0)
        mCurrentSamplesPerSecond = sampleRate;
}

void EventScopeTicker::SetTickOriginInMs(double OriginInMs)
{
    double sampleOrigin2 = (OriginInMs / 1000.0) * mCurrentSamplesPerSecond; // (450 / 1000) * 2000 = 900 samples
    QCPAxisTicker::setTickOrigin(sampleOrigin2);
}
void EventScopeTicker::SetTickGoal(double TickGoal)
{
    mTickGoal=TickGoal;
}

double EventScopeTicker::getTickStep(const QCPRange &range)
{
    // 1. Calculate the raw numerical width of the currently visible plot window
    double rangeSizeInSamples = range.size();

    // 2. Convert that sample-width into millisecond width
    double rangeInMs = (rangeSizeInSamples / mCurrentSamplesPerSecond) * 1000.0;

    // 3. Aim for approximately 5 readable ticks across the screen
    double roughMsStep = rangeInMs / mTickGoal;

    // 4. Predefined human-readable time-steps in milliseconds
    static const std::vector<double> cleanStepsMs = {
        1.0, 2.0, 2.5, 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0, // Millisecond scales
        1000.0, 2000.0, 5000.0, 10000.0, 30000.0, 60000.0,    // Second scales
        300000.0, 600000.0, 1800000.0, 3600000.0              // Up to Hour scales
    };

    // 5. Select the first clean step large enough to prevent visual overlap
    double selectedMsStep = cleanStepsMs.back();
    for (double step : cleanStepsMs) {
        if (step >= roughMsStep) {
            selectedMsStep = step;
            break;
        }
    }

    // 6. Convert the selected millisecond step back into raw sample count units
    double samplesPerMs = mCurrentSamplesPerSecond / 1000.0;
    return selectedMsStep * samplesPerMs;
}

QString EventScopeTicker::getTickLabel(double tick, const QLocale &locale, QChar formatChar, int precision)
{
    Q_UNUSED(locale) Q_UNUSED(formatChar) Q_UNUSED(precision)

    double totalSeconds = tick / mCurrentSamplesPerSecond;
    long long seconds = static_cast<long long>(totalSeconds);

    double totalMs = (totalSeconds - seconds) * 1000.0;
    int ms = static_cast<int>(totalMs);

    int fracMs = static_cast<int>(std::round((totalMs - ms) * 100.0));

    if (fracMs >= 100) { fracMs = 0; ms += 1; }
    if (ms >= 1000) { ms = 0; seconds += 1; }

    return QString("%1:%2.%3")
        .arg(seconds, 2, 10, QChar('0'))
        .arg(ms, 3, 10, QChar('0'))
        .arg(fracMs, 2, 10, QChar('0'));
}