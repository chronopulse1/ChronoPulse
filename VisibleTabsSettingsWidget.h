#ifndef VISIBLETABSSETTINGSWIDGET_H
#define VISIBLETABSSETTINGSWIDGET_H

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QGridLayout;
class QGroupBox;
class QPushButton;

// One stable application preference and its user-facing label. The key is
// deliberately independent of translated text and main-tab ordering.
struct VisibleTabOption
{
    QString key;
    QString label;
    bool visible = true;
};

// Presentation-only editor for optional main-display tabs. MainWindow owns
// policy, persistence, and QTabWidget changes; this class only displays and
// reports checkbox choices. Keeping those responsibilities separate makes
// the preference UI independently testable and prevents it from acquiring
// watch-record or measurement-session dependencies.
class VisibleTabsSettingsWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit VisibleTabsSettingsWidget(QWidget* parent = nullptr);

    void setOptions(const QVector<VisibleTabOption>& options);
    void setOptionChecked(const QString& key, bool checked);
    bool optionChecked(const QString& key) const;
    QStringList optionKeys() const;
    void setEditingEnabled(bool enabled);

signals:
    void visibilityChanged(const QString& key, bool visible);
    void showAllRequested();

private:
    void clearOptions();
    static QString checkBoxObjectName(const QString& key);

    QGroupBox* mOptionsGroup = nullptr;
    QGridLayout* mOptionsLayout = nullptr;
    QPushButton* mShowAllButton = nullptr;
    QHash<QString, QCheckBox*> mCheckBoxes;
    QStringList mOptionOrder;
};

#endif // VISIBLETABSSETTINGSWIDGET_H
