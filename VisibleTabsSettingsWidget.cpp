#include "VisibleTabsSettingsWidget.h"

#include <QCheckBox>
#include <QFont>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

VisibleTabsSettingsWidget::VisibleTabsSettingsWidget(QWidget* parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("VisibleTabsSettingsPage"));

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(24, 22, 24, 22);
    rootLayout->setSpacing(12);

    auto* titleLabel = new QLabel(tr("Visible Main Display Tabs"), this);
    titleLabel->setObjectName(QStringLiteral("VisibleTabsTitleLabel"));
    QFont titleFont = titleLabel->font();
    titleFont.setPointSize(11);
    titleFont.setBold(true);
    titleLabel->setFont(titleFont);
    rootLayout->addWidget(titleLabel);

    auto* descriptionLabel = new QLabel(
        tr("Choose which optional analysis tabs appear in the main display. "
           "These application preferences are not stored with a Watch Record. "
           "Polar Display remains controlled by the active watch's Movement Type."),
        this);
    descriptionLabel->setObjectName(QStringLiteral("VisibleTabsDescriptionLabel"));
    descriptionLabel->setWordWrap(true);
    rootLayout->addWidget(descriptionLabel);

    mOptionsGroup = new QGroupBox(tr("Optional tabs"), this);
    mOptionsGroup->setObjectName(QStringLiteral("VisibleTabsOptionsGroup"));
    mOptionsLayout = new QGridLayout(mOptionsGroup);
    mOptionsLayout->setContentsMargins(18, 18, 18, 18);
    mOptionsLayout->setHorizontalSpacing(42);
    mOptionsLayout->setVerticalSpacing(10);
    mOptionsLayout->setColumnStretch(0, 1);
    mOptionsLayout->setColumnStretch(1, 1);
    rootLayout->addWidget(mOptionsGroup);

    auto* buttonLayout = new QHBoxLayout();
    buttonLayout->addStretch(1);
    mShowAllButton = new QPushButton(tr("Show All"), this);
    mShowAllButton->setObjectName(QStringLiteral("VisibleTabsShowAllButton"));
    mShowAllButton->setToolTip(
        tr("Restore the default configuration in which every optional tab is visible."));
    buttonLayout->addWidget(mShowAllButton);
    rootLayout->addLayout(buttonLayout);
    rootLayout->addStretch(1);

    connect(mShowAllButton, &QPushButton::clicked,
            this, &VisibleTabsSettingsWidget::showAllRequested);
}

void VisibleTabsSettingsWidget::setOptions(
    const QVector<VisibleTabOption>& options)
{
    clearOptions();

    // Two balanced columns keep the page compact at ChronoPulse's 1280x750
    // baseline while preserving the caller's intentional reading order.
    const int rowCount = (options.size() + 1) / 2;
    for (int index = 0; index < options.size(); ++index)
    {
        const VisibleTabOption& option = options.at(index);
        if (option.key.trimmed().isEmpty() || mCheckBoxes.contains(option.key))
            continue;

        auto* checkBox = new QCheckBox(option.label, mOptionsGroup);
        checkBox->setObjectName(checkBoxObjectName(option.key));
        checkBox->setChecked(option.visible);

        const int column = rowCount > 0 ? index / rowCount : 0;
        const int row = rowCount > 0 ? index % rowCount : index;
        mOptionsLayout->addWidget(checkBox, row, column);
        mCheckBoxes.insert(option.key, checkBox);
        mOptionOrder.append(option.key);

        connect(checkBox, &QCheckBox::toggled, this,
                [this, key = option.key](bool checked)
                {
                    emit visibilityChanged(key, checked);
                });
    }
}

void VisibleTabsSettingsWidget::setOptionChecked(const QString& key,
                                                  bool checked)
{
    QCheckBox* const checkBox = mCheckBoxes.value(key, nullptr);
    if (!checkBox || checkBox->isChecked() == checked)
        return;

    // Restoring preferences and rejecting a run-time edit must update the UI
    // without re-entering MainWindow's persistence handler.
    const QSignalBlocker blocker(checkBox);
    checkBox->setChecked(checked);
}

bool VisibleTabsSettingsWidget::optionChecked(const QString& key) const
{
    const QCheckBox* const checkBox = mCheckBoxes.value(key, nullptr);
    return checkBox && checkBox->isChecked();
}

QStringList VisibleTabsSettingsWidget::optionKeys() const
{
    return mOptionOrder;
}

void VisibleTabsSettingsWidget::setEditingEnabled(bool enabled)
{
    if (mOptionsGroup)
        mOptionsGroup->setEnabled(enabled);
    if (mShowAllButton)
        mShowAllButton->setEnabled(enabled);
}

void VisibleTabsSettingsWidget::clearOptions()
{
    if (!mOptionsLayout)
        return;

    while (QLayoutItem* item = mOptionsLayout->takeAt(0))
    {
        delete item->widget();
        delete item;
    }
    mCheckBoxes.clear();
    mOptionOrder.clear();
}

QString VisibleTabsSettingsWidget::checkBoxObjectName(const QString& key)
{
    QString safeKey = key;
    for (int index = 0; index < safeKey.size(); ++index)
    {
        const QChar character = safeKey.at(index);
        if (!character.isLetterOrNumber() && character != QLatin1Char('_'))
            safeKey[index] = QLatin1Char('_');
    }
    return QStringLiteral("VisibleTabCheckBox_%1").arg(safeKey);
}
