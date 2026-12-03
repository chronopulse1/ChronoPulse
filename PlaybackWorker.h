// PlaybackWorker.h
#ifndef PLAYBACKWORKER_H
#define PLAYBACKWORKER_H
#include <QObject>
#include <QMutex>
#include <QElapsedTimer>
#include <QAudioDevice>
#include <QAudioFormat>
#include "SharedAudio.h"
#include "AudioOutputEngine.h"

class TPlaybackWorker : public QObject
{
    Q_OBJECT

public:
    TPlaybackWorker(TMasterAudioDataRaw *RawAudio,int SamplesPerSecond,QObject *parent = nullptr);
    ~TPlaybackWorker();
public slots:
    void StartPlayback(const QString &FileName);
    void SetAudioOutputMode(AudioOutputMode mode);
    void SetAudioOutputGain(float gain);
    void SetAudioOutputDevice(const QAudioDevice &device);
    void ScheduleBeatTone(double absoluteSampleIndex, double sourceSampleRate);


signals:
    // Signal to send captured audio data to the main thread (e.g., for processing/visualization)
    void PlaybackDataReady();
    void PlaybackDoneReadingFile();
    void finished();
    void cancelled();

private:
    TMasterAudioDataRaw * const mRawAudio;
    bool          mTimerStarted=false;
    double        mLastTime=0.0;
    uint64_t      mFrameCount=0;
    uint64_t      mSampleCount=0;
    QElapsedTimer mTimer;
    int           mSamplesPerSecond;
    char          *mDataIn;
    int           mDataInSize;
    QAudioFormat mOutputFormat;
    AudioOutputEngine *mAudioOutput = nullptr;
};

#endif // PLAYBACKWORKER_H
