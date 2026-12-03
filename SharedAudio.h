#ifndef SHAREDAUDIO_H
#define SHAREDAUDIO_H

#include <QAudioFormat>
#include <QMutex>
#include <cstdint>
#include <stdint.h>

#define CHANNELS      1
#define SAMPLE_FORMAT QAudioFormat::Float
#define SAMPLE_SIZE   sizeof(float)
#define SECONDS_OF_BUFFER 30

struct TMasterAudioDataRaw
{
    TMasterAudioDataRaw() = default;
    ~TMasterAudioDataRaw()
    {
        delete[] Samples;
    }

    TMasterAudioDataRaw(const TMasterAudioDataRaw&) = delete;
    TMasterAudioDataRaw& operator=(const TMasterAudioDataRaw&) = delete;

    // Protects Samples plus all producer/consumer indices, counters, and
    // diagnostic statistics below.  Writers publish one complete ring update
    // while holding this mutex; the GUI copies detector slices under it.
    QMutex         Mutex;
    float         *Samples = nullptr;
    int            NumberOfAudioSamples = 0;
    unsigned int   WriteIndex = 0;
    std::uint64_t  TotalSamplesWritten = 0;
    std::uint64_t  MainThrd_LastTotalSamplesWritten = 0;
    // Capture continuity provenance, protected by Mutex. Power Reserve must
    // distinguish silent PCM from a source that stopped delivering packets.
    // These are steady-clock milliseconds, not an audio-level threshold.
    std::int64_t   CaptureStartedSteadyMs = -1;
    std::int64_t   LastPacketSteadyMs = -1;
    std::int64_t   MaximumPacketGapMs = 0;
    unsigned int   MainThrd_LastWriteIndex = 0;
    double         FPS = 0.0;
    double         SPF = 0.0;
    double         SPS = 0.0;
};

#endif // SHAREDAUDIO_H
