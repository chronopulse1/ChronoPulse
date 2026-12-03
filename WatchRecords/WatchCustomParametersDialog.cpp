#include "WatchCustomParametersDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace
{
QDoubleSpinBox* makeSpinBox(double minimum,
                            double maximum,
                            int decimals,
                            double step,
                            const QString& suffix,
                            QWidget* parent)
{
    QDoubleSpinBox* edit = new QDoubleSpinBox(parent);
    edit->setRange(minimum, maximum);
    edit->setDecimals(decimals);
    edit->setSingleStep(step);
    edit->setSuffix(suffix);
    edit->setKeyboardTracking(false);
    edit->setAccelerated(true);
    edit->setMinimumWidth(130);
    return edit;
}

QWidget* makeRangeEditor(QDoubleSpinBox* minimumEdit,
                         QDoubleSpinBox* maximumEdit,
                         QWidget* parent)
{
    QWidget* container = new QWidget(parent);
    QHBoxLayout* layout = new QHBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    layout->addWidget(minimumEdit);
    layout->addWidget(new QLabel(QStringLiteral("to"), container));
    layout->addWidget(maximumEdit);
    layout->addStretch(1);
    return container;
}
}

WatchCustomParametersDialog::WatchCustomParametersDialog(
    const WatchToleranceProfile& initialProfile,
    QWidget* parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("WatchCustomParametersDialog"));
    setWindowTitle(QStringLiteral("Custom Watch Parameters"));
    setModal(true);
    setMinimumWidth(540);
    buildUi();

    QString error;
    if (WatchTolerances::validateCustomProfile(initialProfile, &error))
    {
        loadProfile(initialProfile);
    }
    else
    {
        // A built-in profile is a practical starting point, not an implicit
        // saved choice. The user must still confirm the dialog and save the
        // containing watch record before these values reach the database.
        loadProfile(WatchTolerances::profileForWatchType(
            WatchTolerances::standardWatchTypes().value(1)));
    }
}

WatchToleranceProfile WatchCustomParametersDialog::profile() const
{
    WatchToleranceProfile result;
    result.watchType = WatchTolerances::customWatchType();
    result.minimumRateSecondsPerDay = mMinimumRateEdit->value();
    result.maximumRateSecondsPerDay = mMaximumRateEdit->value();
    result.maximumBeatErrorMilliseconds = mMaximumBeatErrorEdit->value();
    result.minimumHorizontalAmplitudeDegrees =
        mMinimumHorizontalAmplitudeEdit->value();
    result.maximumHorizontalAmplitudeDegrees =
        mMaximumHorizontalAmplitudeEdit->value();
    result.minimumVerticalAmplitudeDegrees = mMinimumVerticalAmplitudeEdit->value();
    result.maximumVerticalAmplitudeDegrees = mMaximumVerticalAmplitudeEdit->value();
    result.beatErrorMaximumIsExclusive = false;
    result.valid = true;
    return result;
}

bool WatchCustomParametersDialog::editProfile(QWidget* parent,
                                              WatchToleranceProfile* profile)
{
    if (!profile)
        return false;

    WatchCustomParametersDialog dialog(*profile, parent);
    if (dialog.exec() != QDialog::Accepted)
        return false;

    *profile = dialog.profile();
    return true;
}

void WatchCustomParametersDialog::accept()
{
    QString error;
    const WatchToleranceProfile candidate = profile();
    if (!WatchTolerances::validateCustomProfile(candidate, &error))
    {
        QMessageBox::warning(this,
                             QStringLiteral("Invalid Watch Parameters"),
                             error);
        return;
    }
    QDialog::accept();
}

void WatchCustomParametersDialog::buildUi()
{
    QVBoxLayout* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(14, 14, 14, 14);
    rootLayout->setSpacing(10);

    QLabel* explanation = new QLabel(
        QStringLiteral("These limits control tolerance evaluation and highlighting in the Radar Display. "
                       "They do not change the measured Rate Error, Beat Error, or Amplitude values."),
        this);
    explanation->setWordWrap(true);
    rootLayout->addWidget(explanation);

    QGroupBox* templateGroup = new QGroupBox(
        QStringLiteral("Start from a standard profile"), this);
    QHBoxLayout* templateLayout = new QHBoxLayout(templateGroup);
    mStandardProfileCombo = new QComboBox(templateGroup);
    mStandardProfileCombo->setObjectName(QStringLiteral("WatchCustomTemplateCombo"));
    for (const QString& watchType : WatchTolerances::standardWatchTypes())
        mStandardProfileCombo->addItem(watchType, watchType);
    QPushButton* copyButton = new QPushButton(
        QStringLiteral("Copy Profile"), templateGroup);
    copyButton->setObjectName(QStringLiteral("WatchCustomCopyProfileButton"));
    copyButton->setToolTip(
        QStringLiteral("Replace the fields below with the selected standard profile. "
                       "You can then edit any value."));
    templateLayout->addWidget(mStandardProfileCombo, 1);
    templateLayout->addWidget(copyButton);
    rootLayout->addWidget(templateGroup);

    QGroupBox* parametersGroup = new QGroupBox(
        QStringLiteral("Acceptable ranges"), this);
    QFormLayout* form = new QFormLayout(parametersGroup);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);

    mMinimumRateEdit = makeSpinBox(-999.0, 999.0, 2, 0.1,
                                   QStringLiteral(" s/day"), parametersGroup);
    mMaximumRateEdit = makeSpinBox(-999.0, 999.0, 2, 0.1,
                                   QStringLiteral(" s/day"), parametersGroup);
    mMaximumBeatErrorEdit = makeSpinBox(0.0, 99.0, 3, 0.1,
                                        QStringLiteral(" ms"), parametersGroup);
    mMinimumHorizontalAmplitudeEdit = makeSpinBox(
        0.0, 360.0, 1, 1.0, QStringLiteral("°"), parametersGroup);
    mMaximumHorizontalAmplitudeEdit = makeSpinBox(
        0.0, 360.0, 1, 1.0, QStringLiteral("°"), parametersGroup);
    mMinimumVerticalAmplitudeEdit = makeSpinBox(
        0.0, 360.0, 1, 1.0, QStringLiteral("°"), parametersGroup);
    mMaximumVerticalAmplitudeEdit = makeSpinBox(
        0.0, 360.0, 1, 1.0, QStringLiteral("°"), parametersGroup);

    mMinimumRateEdit->setObjectName(QStringLiteral("WatchCustomMinimumRate"));
    mMaximumRateEdit->setObjectName(QStringLiteral("WatchCustomMaximumRate"));
    mMaximumBeatErrorEdit->setObjectName(QStringLiteral("WatchCustomMaximumBeatError"));
    mMinimumHorizontalAmplitudeEdit->setObjectName(
        QStringLiteral("WatchCustomMinimumHorizontalAmplitude"));
    mMaximumHorizontalAmplitudeEdit->setObjectName(
        QStringLiteral("WatchCustomMaximumHorizontalAmplitude"));
    mMinimumVerticalAmplitudeEdit->setObjectName(
        QStringLiteral("WatchCustomMinimumVerticalAmplitude"));
    mMaximumVerticalAmplitudeEdit->setObjectName(
        QStringLiteral("WatchCustomMaximumVerticalAmplitude"));

    form->addRow(QStringLiteral("Rate Error"),
                 makeRangeEditor(mMinimumRateEdit, mMaximumRateEdit, parametersGroup));
    form->addRow(QStringLiteral("Maximum Beat Error"), mMaximumBeatErrorEdit);
    form->addRow(QStringLiteral("Horizontal Amplitude"),
                 makeRangeEditor(mMinimumHorizontalAmplitudeEdit,
                                 mMaximumHorizontalAmplitudeEdit,
                                 parametersGroup));
    form->addRow(QStringLiteral("Vertical Amplitude"),
                 makeRangeEditor(mMinimumVerticalAmplitudeEdit,
                                 mMaximumVerticalAmplitudeEdit,
                                 parametersGroup));
    rootLayout->addWidget(parametersGroup);

    QLabel* beatNote = new QLabel(
        QStringLiteral("Beat Error uses an inclusive maximum because lower values are always acceptable."),
        this);
    beatNote->setWordWrap(true);
    rootLayout->addWidget(beatNote);

    QDialogButtonBox* buttonBox = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    rootLayout->addWidget(buttonBox);

    connect(copyButton, &QPushButton::clicked,
            this, &WatchCustomParametersDialog::copySelectedStandardProfile);
    connect(buttonBox, &QDialogButtonBox::accepted,
            this, &WatchCustomParametersDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected,
            this, &WatchCustomParametersDialog::reject);
}

void WatchCustomParametersDialog::loadProfile(
    const WatchToleranceProfile& profile)
{
    if (!profile.valid)
        return;

    mMinimumRateEdit->setValue(profile.minimumRateSecondsPerDay);
    mMaximumRateEdit->setValue(profile.maximumRateSecondsPerDay);
    mMaximumBeatErrorEdit->setValue(profile.maximumBeatErrorMilliseconds);
    mMinimumHorizontalAmplitudeEdit->setValue(
        profile.minimumHorizontalAmplitudeDegrees);
    mMaximumHorizontalAmplitudeEdit->setValue(
        profile.maximumHorizontalAmplitudeDegrees);
    mMinimumVerticalAmplitudeEdit->setValue(
        profile.minimumVerticalAmplitudeDegrees);
    mMaximumVerticalAmplitudeEdit->setValue(
        profile.maximumVerticalAmplitudeDegrees);
}

void WatchCustomParametersDialog::copySelectedStandardProfile()
{
    const WatchToleranceProfile selected = WatchTolerances::profileForWatchType(
        mStandardProfileCombo->currentData().toString());
    loadProfile(selected);
}
