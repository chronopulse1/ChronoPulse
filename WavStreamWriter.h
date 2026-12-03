#pragma once

#include <QDataStream>
#include <QFile>
#include <QString>
#include <QVector>

/**
 * Streams interleaved 32-bit IEEE-float PCM into a classic RIFF/WAV file.
 *
 * Classic RIFF stores both the RIFF chunk size and data chunk size as unsigned
 * 32-bit values.  This class therefore rejects a write before it would exceed
 * that format limit, leaving the existing file small enough to close with a
 * valid header.  RF64/Wave64 is intentionally not emitted by this writer.
 */
class WavStreamWriter
{
public:
    WavStreamWriter();
    ~WavStreamWriter();

    bool open(const QString& filePath, int sampleRate, int channels);
    bool write(const float* samples, qsizetype count);
    bool write(const QVector<float>& samples);
    bool close();

    bool isOpen() const;
    quint64 framesWritten() const;
    quint64 bytesWritten() const;
    int sampleRate() const;
    int channels() const;

    /** Human-readable reason for the most recent failure. */
    QString lastError() const;

    /** True when the most recent write was rejected at the RIFF size limit. */
    bool sizeLimitReached() const;

    /** Maximum audio payload supported by a 44-byte classic RIFF/WAV header. */
    static constexpr quint64 maximumAudioBytes()
    {
        return static_cast<quint64>(0xFFFFFFFFu) -
               static_cast<quint64>(kHeaderSize - 8);
    }

private:
    bool writeHeader();
    bool patchHeader();
    void setError(const QString& message, bool sizeLimitReached = false);

    QFile m_file;
    QDataStream m_stream;

    int m_sampleRate = 0;
    int m_channels = 0;
    quint64 m_bytesWritten = 0; // Audio payload only; excludes the header.
    QString m_lastError;
    bool m_sizeLimitReached = false;

    static constexpr int kHeaderSize = 44;
};
