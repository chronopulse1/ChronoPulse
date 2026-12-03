#ifndef REGPINSPLOTWIDGET_H
#define REGPINSPLOTWIDGET_H

#include <QString>
#include <QWidget>

class RegPinsPlotWidget : public QWidget
{
public:
    explicit RegPinsPlotWidget(QWidget* parent = nullptr);

    void setPositionLabels(const QString& dialPositions,
                           const QString& verticalPositions);
    void setRanges(bool haveDialRange,
                   double dialMinimum,
                   double dialMaximum,
                   bool haveVerticalRange,
                   double verticalMinimum,
                   double verticalMaximum);
    void clear();

    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    static int tickStepForSpan(double span);
    static QString formatValue(double value, int precision = 1);

    QString mDialPositionLabel = QStringLiteral("DU / DD");
    QString mVerticalPositionLabel = QStringLiteral("CL / CD / CR / CU");
    bool mHaveDialRange = false;
    bool mHaveVerticalRange = false;
    double mDialMinimum = 0.0;
    double mDialMaximum = 0.0;
    double mVerticalMinimum = 0.0;
    double mVerticalMaximum = 0.0;
};

#endif // REGPINSPLOTWIDGET_H
