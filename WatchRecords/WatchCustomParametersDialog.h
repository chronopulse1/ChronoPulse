#ifndef WATCHCUSTOMPARAMETERSDIALOG_H
#define WATCHCUSTOMPARAMETERSDIALOG_H

#include <QDialog>

#include "WatchToleranceProfile.h"

class QComboBox;
class QDoubleSpinBox;

class WatchCustomParametersDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit WatchCustomParametersDialog(const WatchToleranceProfile& initialProfile,
                                         QWidget* parent = nullptr);

    WatchToleranceProfile profile() const;

    static bool editProfile(QWidget* parent, WatchToleranceProfile* profile);

protected:
    void accept() override;

private:
    void buildUi();
    void loadProfile(const WatchToleranceProfile& profile);
    void copySelectedStandardProfile();

    QComboBox* mStandardProfileCombo = nullptr;
    QDoubleSpinBox* mMinimumRateEdit = nullptr;
    QDoubleSpinBox* mMaximumRateEdit = nullptr;
    QDoubleSpinBox* mMaximumBeatErrorEdit = nullptr;
    QDoubleSpinBox* mMinimumHorizontalAmplitudeEdit = nullptr;
    QDoubleSpinBox* mMaximumHorizontalAmplitudeEdit = nullptr;
    QDoubleSpinBox* mMinimumVerticalAmplitudeEdit = nullptr;
    QDoubleSpinBox* mMaximumVerticalAmplitudeEdit = nullptr;
};

#endif // WATCHCUSTOMPARAMETERSDIALOG_H
