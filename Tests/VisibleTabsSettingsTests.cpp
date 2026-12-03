#include "VisibleTabsSettingsWidget.h"

#include <QApplication>
#include <QCheckBox>
#include <QPushButton>

#include <iostream>

namespace
{
bool expect(bool condition, const char* message)
{
    if (!condition)
        std::cerr << "FAIL: " << message << '\n';
    return condition;
}
}

int main(int argc, char* argv[])
{
    QApplication application(argc, argv);
    bool ok = true;

    VisibleTabsSettingsWidget widget;
    const QVector<VisibleTabOption> options = {
        {QStringLiteral("rate_event"), QStringLiteral("Rate/Event"), true},
        {QStringLiteral("sound_scope"), QStringLiteral("Sound Scope"), true},
        {QStringLiteral("iso_display"), QStringLiteral("ISO Display"), true}
    };
    widget.setOptions(options);

    ok &= expect(widget.optionKeys()
                     == QStringList({QStringLiteral("rate_event"),
                                     QStringLiteral("sound_scope"),
                                     QStringLiteral("iso_display")}),
                 "options retain their declared order");
    ok &= expect(widget.optionChecked(QStringLiteral("rate_event")),
                 "options use their visible-by-default value");

    int visibilitySignalCount = 0;
    QString changedKey;
    bool changedValue = true;
    QObject::connect(&widget,
                     &VisibleTabsSettingsWidget::visibilityChanged,
                     [&visibilitySignalCount, &changedKey, &changedValue](
                         const QString& key, bool visible)
                     {
                         ++visibilitySignalCount;
                         changedKey = key;
                         changedValue = visible;
                     });

    widget.setOptionChecked(QStringLiteral("rate_event"), false);
    ok &= expect(!widget.optionChecked(QStringLiteral("rate_event")),
                 "programmatic preference restoration updates the checkbox");
    ok &= expect(visibilitySignalCount == 0,
                 "programmatic restoration does not emit a user edit");

    QCheckBox* const rateEventCheckBox =
        widget.findChild<QCheckBox*>(
            QStringLiteral("VisibleTabCheckBox_rate_event"));
    ok &= expect(rateEventCheckBox != nullptr,
                 "checkbox has a stable testable object name");
    if (rateEventCheckBox)
        rateEventCheckBox->setChecked(true);
    ok &= expect(visibilitySignalCount == 1,
                 "a user checkbox change emits exactly once");
    ok &= expect(changedKey == QStringLiteral("rate_event") && changedValue,
                 "the edit signal includes the stable key and new state");

    int showAllSignalCount = 0;
    QObject::connect(&widget,
                     &VisibleTabsSettingsWidget::showAllRequested,
                     [&showAllSignalCount]() { ++showAllSignalCount; });
    QPushButton* const showAllButton =
        widget.findChild<QPushButton*>(
            QStringLiteral("VisibleTabsShowAllButton"));
    ok &= expect(showAllButton != nullptr,
                 "Show All has a stable testable object name");
    if (showAllButton)
        showAllButton->click();
    ok &= expect(showAllSignalCount == 1,
                 "Show All delegates policy to MainWindow");

    widget.setEditingEnabled(false);
    ok &= expect(rateEventCheckBox && !rateEventCheckBox->isEnabled(),
                 "checkbox editing is locked during a measurement");
    ok &= expect(showAllButton && !showAllButton->isEnabled(),
                 "bulk editing is locked during a measurement");

    widget.setEditingEnabled(true);
    ok &= expect(rateEventCheckBox && rateEventCheckBox->isEnabled(),
                 "checkbox editing is restored while idle");

    return ok ? 0 : 1;
}
