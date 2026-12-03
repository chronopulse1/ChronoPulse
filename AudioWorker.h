#ifndef AUDIOWORKER_H
#define AUDIOWORKER_H

#include <QObject>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QAudioSource>
#include <QIODevice>
#include <QPointer>
#include <QByteArray>
#include <QDebug>
#include <QMutex>
#include <QElapsedTimer>
#include "SharedAudio.h"
#include "AudioOutputEngine.h"


class TAudioWorker : public QObject
{
    Q_OBJECT

public:
    TAudioWorker(TMasterAudioDataRaw *RawAudio,QObject *parent = nullptr);
    ~TAudioWorker();
public slots:
    void StartAudioRecording(QAudioDevice InputDevice,int SampleRate,float gain);
    void SetAudioInputGain(float gain);
    void SetAudioOutputMode(AudioOutputMode mode);
    void SetAudioOutputGain(float gain);
    void SetAudioOutputDevice(const QAudioDevice &device);
    void ScheduleBeatTone(double absoluteSampleIndex, double sourceSampleRate);
    void StopAudioRecording();

private slots:
    void stateChangeAudioInput(QAudio::State s);
    void ProcessAudioInput();
    void HandleAudioInputFailure();

signals:
    // Signal to send captured audio data to the main thread (e.g., for processing/visualization)
    void AudioDataReady();
    void finished();
    void AudioInputDoneInternalError();

private:
    void QueueAudioInputFailure(const char *reason);
    void Finish(void);
    TMasterAudioDataRaw * const mRawAudio;
    QAudioSource *mAudioInput = nullptr;
    QPointer<QIODevice> mAudioInputDevice;
    QAudioFormat mInputFormat;
    AudioOutputEngine *mAudioOutput = nullptr;
    bool          TimerStarted=false;
    double        LastTime=0.0;
    uint64_t      FrameCount=0;
    uint64_t      SampleCount=0;
    QElapsedTimer Timer;
    bool          UserRequestedStop=false;
    bool          mFailureHandlingQueued=false;
    bool          mFinished=false;
};

#endif // AUDIOWORKER_H
