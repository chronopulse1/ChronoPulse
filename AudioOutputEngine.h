#ifndef AUDIOOUTPUTENGINE_H
#define AUDIOOUTPUTENGINE_H

#include <QObject>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QByteArray>
#include <QIODevice>
#include <QMetaType>
#include <QPointer>

// The audible output choices are intentionally exclusive. Monitor sends the
// analyzed source audio to the output device; BeatTone emits only a short tone
// for accepted A events; None keeps the output path closed.
enum class AudioOutputMode : int
{
    None = 0,
    Monitor = 1,
    BeatTone = 2
};
Q_DECLARE_METATYPE(AudioOutputMode)

class BeatToneStream;

class AudioOutputEngine final : public QObject
{
public:
    explicit AudioOutputEngine(QObject *parent = nullptr);
    ~AudioOutputEngine() override;

    void SetMode(AudioOutputMode mode);
    void SetGain(float gain);
    void SetOutputDevice(const QAudioDevice &device);
    void SetFormat(const QAudioFormat &format);

    void WriteMonitorSamples(const char *data, qint64 bytes);

    // Queue a tone by source-sample position. The stream maps the source
    // timeline onto its continuously clocked output timeline, so buffers and
    // queued signal delivery may add latency but cannot compress or stretch
    // the spacing between accepted A events.
    void ScheduleBeatTone(double absoluteSampleIndex, double sourceSampleRate);

    void Stop();

private:
    void RestartIfActive();
    void StartIfPossible();
    void RebuildBeatTone();

    AudioOutputMode     mMode = AudioOutputMode::None;
    float               mGain = 0.20f;
    QAudioDevice        mOutputDevice;
    QAudioFormat        mFormat;
    QAudioSink         *mSink = nullptr;
    QPointer<QIODevice> mIoDevice;
    BeatToneStream     *mBeatToneStream = nullptr;
    QByteArray          mBeatTone;
};

#endif // AUDIOOUTPUTENGINE_H
