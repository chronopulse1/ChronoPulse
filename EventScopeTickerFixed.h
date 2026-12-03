#ifndef EVENTSCOPETICKERFIXED_H
#define EVENTSCOPETICKERFIXED_H

#include "qcustomplot.h"

class EventScopeTickerFixed : public QCPAxisTickerFixed
{
protected:
    double mCurrentSamplesPerSecond=1.0; // Default fallback to avoid division by zero
    double mDesiredMsStep = 2.5;

    void UpdateFixedTickStep(void);

    QString getTickLabel(double tick, const QLocale &locale, QChar formatChar, int precision) override;

public:
    EventScopeTickerFixed();
    void SetSampleRate(double sampleRate);
    void SetTickStepInMs(double msStep);
    void SetTickOriginInMs(double OriginInMs);

};

#endif // EVENTSCOPETICKERFIXED_H
