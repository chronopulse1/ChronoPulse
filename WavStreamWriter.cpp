#include "WavStreamWriter.h"

#include <QDebug>

#include <limits>

namespace
{
constexpr quint16 kFormatIeeeFloat = 3;
constexpr quint16 kBitsPerSample = 32;
constexpr quint64 kBytesPerSample = sizeof(float);
}

WavStreamWriter::WavStreamWriter() = default;

WavStreamWriter::~WavStreamWriter()
{
    if (m_file.isOpen())
        close();
}

bool WavStreamWriter::open(const QString& filePath, int sampleRate, int channels)
{
    m_lastError.clear();
    m_sizeLimitReached = false;

    if (m_file.isOpen())
    {
        setError(QStringLiteral("The WAV writer is already open. Close it before opening another file."));
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }
    if (sampleRate <= 0 || channels <= 0)
    {
        setError(QStringLiteral("The WAV sample rate and channel count must be positive."));
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }

    const quint64 blockAlign64 = static_cast<quint64>(channels) * kBytesPerSample;
    const quint64 byteRate64 = static_cast<quint64>(sampleRate) * blockAlign64;
    if (blockAlign64 > std::numeric_limits<quint16>::max()
        || byteRate64 > std::numeric_limits<quint32>::max())
    {
        setError(QStringLiteral("The requested WAV format exceeds classic RIFF header limits."));
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }

    m_sampleRate = sampleRate;
    m_channels = channels;
    m_bytesWritten = 0;

    m_file.setFileName(filePath);
    if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        setError(QStringLiteral("Unable to open WAV file: %1").arg(m_file.errorString()));
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }

    m_stream.setDevice(&m_file);
    m_stream.setByteOrder(QDataStream::LittleEndian);
    m_stream.setFloatingPointPrecision(QDataStream::SinglePrecision);

    if (!writeHeader())
    {
        m_file.close();
        return false;
    }
    return true;
}

bool WavStreamWriter::write(const float* samples, qsizetype count)
{
    m_lastError.clear();
    m_sizeLimitReached = false;

    if (!m_file.isOpen())
    {
        setError(QStringLiteral("The WAV file is not open."));
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }
    if (!samples || count <= 0)
        return true;

    const quint64 count64 = static_cast<quint64>(count);
    if (m_bytesWritten > maximumAudioBytes())
    {
        setError(QStringLiteral("The WAV payload already exceeds the classic RIFF limit."), true);
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }
    const quint64 remainingBytes = maximumAudioBytes() - m_bytesWritten;

    // Divide before multiplying so an untrusted count cannot overflow.
    if (count64 > remainingBytes / kBytesPerSample)
    {
        setError(
            QStringLiteral("The recording reached the classic RIFF/WAV 4 GB size limit."),
            true);
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }

    for (qsizetype i = 0; i < count; ++i)
        m_stream << samples[i];

    if (m_stream.status() != QDataStream::Ok)
    {
        setError(QStringLiteral("An error occurred while writing WAV audio data."));
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }

    m_bytesWritten += count64 * kBytesPerSample;
    return true;
}

bool WavStreamWriter::write(const QVector<float>& samples)
{
    return write(samples.constData(), samples.size());
}

bool WavStreamWriter::close()
{
    if (!m_file.isOpen())
        return true;

    const bool headerPatched = patchHeader();
    if (!headerPatched)
        qWarning() << "WavStreamWriter:" << m_lastError;

    m_file.close();
    return headerPatched;
}

bool WavStreamWriter::isOpen() const
{
    return m_file.isOpen();
}

quint64 WavStreamWriter::framesWritten() const
{
    if (m_channels <= 0)
        return 0;
    return m_bytesWritten /
           (kBytesPerSample * static_cast<quint64>(m_channels));
}

quint64 WavStreamWriter::bytesWritten() const
{
    return m_bytesWritten;
}

int WavStreamWriter::sampleRate() const
{
    return m_sampleRate;
}

int WavStreamWriter::channels() const
{
    return m_channels;
}

QString WavStreamWriter::lastError() const
{
    return m_lastError;
}

bool WavStreamWriter::sizeLimitReached() const
{
    return m_sizeLimitReached;
}

bool WavStreamWriter::writeHeader()
{
    const quint16 blockAlign = static_cast<quint16>(
        static_cast<quint64>(m_channels) * kBytesPerSample);
    const quint32 byteRate = static_cast<quint32>(
        static_cast<quint64>(m_sampleRate) * blockAlign);
    constexpr quint32 placeholder = 0;

    m_stream.writeRawData("RIFF", 4);
    m_stream << placeholder;
    m_stream.writeRawData("WAVE", 4);

    m_stream.writeRawData("fmt ", 4);
    m_stream << quint32(16);
    m_stream << kFormatIeeeFloat;
    m_stream << static_cast<quint16>(m_channels);
    m_stream << static_cast<quint32>(m_sampleRate);
    m_stream << byteRate;
    m_stream << blockAlign;
    m_stream << kBitsPerSample;

    m_stream.writeRawData("data", 4);
    m_stream << placeholder;

    if (m_stream.status() != QDataStream::Ok)
    {
        setError(QStringLiteral("Unable to write the WAV header."));
        qWarning() << "WavStreamWriter:" << m_lastError;
        return false;
    }

    Q_ASSERT(m_file.pos() == kHeaderSize);
    return true;
}

bool WavStreamWriter::patchHeader()
{
    if (m_bytesWritten > maximumAudioBytes())
    {
        setError(QStringLiteral("The WAV payload is too large for a classic RIFF header."), true);
        return false;
    }

    const quint64 chunkSize64 =
        static_cast<quint64>(kHeaderSize - 8) + m_bytesWritten;
    if (chunkSize64 > std::numeric_limits<quint32>::max())
    {
        setError(QStringLiteral("The WAV RIFF chunk size exceeds 32 bits."), true);
        return false;
    }

    const quint32 dataSize = static_cast<quint32>(m_bytesWritten);
    const quint32 chunkSize = static_cast<quint32>(chunkSize64);

    if (!m_file.seek(4))
    {
        setError(QStringLiteral("Unable to seek to the WAV RIFF size field."));
        return false;
    }
    m_stream << chunkSize;

    if (!m_file.seek(40))
    {
        setError(QStringLiteral("Unable to seek to the WAV data size field."));
        return false;
    }
    m_stream << dataSize;

    if (m_stream.status() != QDataStream::Ok)
    {
        setError(QStringLiteral("Unable to update the WAV header sizes."));
        return false;
    }
    return true;
}

void WavStreamWriter::setError(const QString& message, bool sizeLimitReached)
{
    m_lastError = message;
    m_sizeLimitReached = sizeLimitReached;
}
