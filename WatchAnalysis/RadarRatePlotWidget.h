#ifndef RADARRATEPLOTWIDGET_H
#define RADARRATEPLOTWIDGET_H

#include <QWidget>
#include <QVector>
#include <QPointF>
#include <QString>

struct RadarRateValue
{
    QString position;      // Canonical database key.
    QString displayLabel;  // Current user-facing nomenclature.
    double rateSecondsPerDay = 0.0;
    bool valid = false;
};

class RadarRatePlotWidget : public QWidget
{
public:
    explicit RadarRatePlotWidget(QWidget* parent = nullptr);

    void setValues(const QVector<RadarRateValue>& values,
                   double minimumAcceptableRate,
                   double maximumAcceptableRate);

protected:
    void paintEvent(QPaintEvent* event) override;
    QSize minimumSizeHint() const override;

private:
    QVector<QPointF> dataPoints(const QPointF& center, double plotRadius) const;

    QVector<RadarRateValue> mValues;
    double mMinimumAcceptableRate = -20.0;
    double mMaximumAcceptableRate = 20.0;
};

#endif // RADARRATEPLOTWIDGET_H
