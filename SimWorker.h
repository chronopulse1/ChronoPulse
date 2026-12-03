// SimWorker.h
#ifndef SIMWORKER_H
#define SIMWORKER_H
#include <QObject>
#include <QMutex>
#include <QElapsedTimer>
#include <QAudioDevice>
#include <QAudioFormat>
#include "SharedAudio.h"
#include "AudioOutputEngine.h"
#include "TgwSynth.h"

class TSimWorker : public QObject
{
    Q_OBJECT

public:
    TSimWorker(TMasterAudioDataRaw *RawAudio,int SamplesPerSecond,QObject *parent = nullptr);
    ~TSimWorker();
public slots:
    void StartSim(tgw_synth_config_t cfg);
    void SetAudioOutputMode(AudioOutputMode mode);
    void SetAudioOutputGain(float gain);
    void SetAudioOutputDevice(const QAudioDevice &device);
    void ScheduleBeatTone(double absoluteSampleIndex, double sourceSampleRate);


signals:
    // Signal to send captured audio data to the main thread (e.g., for processing/visualization)
    void SimDataReady();
    void SimDone();
    void finished();
    void cancelled();

private:
    TMasterAudioDataRaw * const mRawAudio;
    bool                    mTimerStarted=false;
    double                  mLastTime=0.0;
    uint64_t                mFrameCount=0;
    uint64_t                mSampleCount=0;
    QElapsedTimer           mTimer;
    int                     mSamplesPerSecond;
    float                   *mDataIn;
    int                     mDataInSize;
    QAudioFormat            mOutputFormat;
    AudioOutputEngine       *mAudioOutput = nullptr;
};

#endif // SIMWORKER_H
