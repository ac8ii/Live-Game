#include "core/utility.h"

#include <QRegularExpression>

#include <algorithm>
#include <cstdint>

namespace
{

template <typename T>
void appendLittleEndian(QByteArray &buffer, T value)
{
    for (size_t index = 0; index < sizeof(T); ++index)
    {
        buffer.append(static_cast<char>((static_cast<std::uint64_t>(value) >> (index * 8)) & 0xff));
    }
}

}

QByteArray Utility::encodeWavFromMonoFloat(const QVector<float> &samples, const int sampleRate)
{
    constexpr std::uint16_t audioFormat = 1;
    constexpr std::uint16_t numChannels = 1;
    constexpr std::uint16_t bitsPerSample = 16;

    const std::uint32_t dataSize = static_cast<std::uint32_t>(samples.size() * sizeof(std::int16_t));
    const std::uint32_t byteRate = static_cast<std::uint32_t>(sampleRate * numChannels * bitsPerSample / 8);
    const std::uint16_t blockAlign = static_cast<std::uint16_t>(numChannels * bitsPerSample / 8);

    QByteArray wav;
    wav.reserve(static_cast<int>(44 + dataSize));

    wav.append("RIFF", 4);
    appendLittleEndian<std::uint32_t>(wav, 36u + dataSize);
    wav.append("WAVE", 4);
    wav.append("fmt ", 4);
    appendLittleEndian<std::uint32_t>(wav, 16u);
    appendLittleEndian<std::uint16_t>(wav, audioFormat);
    appendLittleEndian<std::uint16_t>(wav, numChannels);
    appendLittleEndian<std::uint32_t>(wav, static_cast<std::uint32_t>(sampleRate));
    appendLittleEndian<std::uint32_t>(wav, byteRate);
    appendLittleEndian<std::uint16_t>(wav, blockAlign);
    appendLittleEndian<std::uint16_t>(wav, bitsPerSample);
    wav.append("data", 4);
    appendLittleEndian<std::uint32_t>(wav, dataSize);

    for (const float sample : samples)
    {
        const float clamped = std::clamp(sample, -1.0f, 1.0f);
        const auto value = static_cast<std::int16_t>(clamped * 32767.0f);
        appendLittleEndian<std::uint16_t>(wav, static_cast<std::uint16_t>(value));
    }

    return wav;
}

QString Utility::normalizeComparableText(QString text)
{
    text = text.normalized(QString::NormalizationForm_KC);
    text.remove(QChar(0x200E));
    text.remove(QChar(0x200F));
    for (char16_t codePoint = 0x202A; codePoint <= 0x202E; ++codePoint)
    {
        text.remove(QChar(codePoint));
    }
    text = text.toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}\\s]")), QStringLiteral(" "));
    text = text.simplified();
    return text;
}

QString Utility::normalizeDisplayText(QString text)
{
    text = text.normalized(QString::NormalizationForm_KC);
    text.replace(QRegularExpression(QStringLiteral("[\\r\\n\\t]+")), QStringLiteral(" "));
    text = text.simplified();
    return text;
}

QString Utility::serviceStateLabel(const ServiceState state)
{
    switch (state)
    {
    case ServiceState::Idle:
        return QStringLiteral("Idle");
    case ServiceState::Starting:
        return QStringLiteral("Starting");
    case ServiceState::Running:
        return QStringLiteral("Running");
    case ServiceState::Error:
        return QStringLiteral("Error");
    case ServiceState::Stopped:
        return QStringLiteral("Stopped");
    }

    return QStringLiteral("Unknown");
}

QRect Utility::computeOverlayRect(const QRect &screenGeometry, const int width, const int height, const QString &position)
{
    const int boundedWidth = std::min(width, screenGeometry.width() - 60);
    const int marginY = 48;
    const bool topAnchored = position.startsWith(QStringLiteral("Top"), Qt::CaseInsensitive);

    const int x = screenGeometry.left() + ((screenGeometry.width() - boundedWidth) / 2);
    const int y = topAnchored
        ? screenGeometry.top() + marginY
        : screenGeometry.bottom() - height - marginY;

    return QRect(x, y, boundedWidth, height);
}
