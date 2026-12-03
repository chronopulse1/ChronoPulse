#ifndef EVENTSCOPETICKER_H
#define EVENTSCOPETICKER_H

#include "qcustomplot.h"


class EventScopeTicker : public QCPAxisTicker
{
protected:
    double mCurrentSamplesPerSecond=1.0; // Default fallback to avoid division by zero
    double mDesiredMsStep = 2.5;
    double mTickGoal=5.0;

    void UpdateFixedTickStep(void);

    QString getTickLabel(double tick, const QLocale &locale, QChar formatChar, int precision) override;
    double getTickStep(const QCPRange &range) override;

public:
    EventScopeTicker();
    void SetSampleRate(double sampleRate);
    void SetTickGoal(double TickGoal);
    void SetTickOriginInMs(double OriginInMs);
};

#endif // EVENTSCOPETICKER_H
