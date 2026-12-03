#pragma once
#include <QtGlobal>
#if defined(Q_OS_WIN)
#include <QObject>
#include <QString>
#include <QList>
#include "WindowsAudioTypes.h"
#include "MicrophoneControl.h"

struct AudioDeviceInfoQt
{
    QString endpointId;
    QString endpointFriendlyName;
    QString deviceName;
    QString adapterInterfaceName;
    bool isCapture = false;
    bool isDefault = false;
};

Q_DECLARE_METATYPE(WindowsAudio::AudioBoolStatus)
Q_DECLARE_METATYPE(AudioDeviceInfoQt)

class WindowsAudioQtController : public QObject
{
    Q_OBJECT

public:
    explicit WindowsAudioQtController(QObject* parent = nullptr);
    ~WindowsAudioQtController() override;

    QList<AudioDeviceInfoQt> listAudioDevices(bool captureOnly = false) const;

    bool selectMicByEndpointId(const QString& endpointId);
    bool selectMicByExactEndpointFriendlyName(const QString& endpointFriendlyName);
    QList<AudioDeviceInfoQt> findMicBySubstring(const QString& micSubstring,
                                                const QString& deviceSubstring = QString()) const;

    QString selectedEndpointId() const;

    float micGainPercent() const;
    WindowsAudio::AudioBoolStatus agcStatus() const;
    bool hasAudioEnhancements() const;
    WindowsAudio::AudioBoolStatus audioEnhancementsStatus() const;
    QString audioEnhancementsDebugString() const;

    // Composite diagnostic snapshot: raw property-store values plus the
    // controller-side cached capability and write-authority flags.  Unlike
    // hasAudioEnhancements(), this never sets the confirmed-capability flag,
    // so reading it cannot mask the condition being diagnosed.
    QString audioEnhancementsDiagnostics() const;

public slots:
    bool setMicGainPercent(float percent);
    bool setAgcEnabled(bool enabled);
    bool setAudioEnhancementsEnabled(bool enabled);

    // Re-reads gain, AGC, and audio-enhancements state.
    // The COM callbacks call this via queued Qt invocation.
    void refreshStatuses();

signals:
    void selectedMicChanged(QString endpointId);

    void micGainChanged(QString endpointId, float gainPercent);
    void agcStatusChanged(QString endpointId, WindowsAudio::AudioBoolStatus status);
    void audioEnhancementsChanged(QString endpointId, WindowsAudio::AudioBoolStatus status);

    void audioDeviceListChanged();
    void errorOccurred(QString message);

private:
    struct Private;
    Private* d = nullptr;
};
#endif
