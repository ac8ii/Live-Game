#include "stt/openai_speech_provider.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHttpMultiPart>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QIODevice>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/logging.h"
#include "core/openai_model_config.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"

namespace
{

QString defaultSttModel()
{
    return openAiTranscriptionModel();
}

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

struct ParsedPcmWav
{
    bool valid = false;
    int sampleRate = 0;
    int channels = 0;
    int bitsPerSample = 0;
    qint64 durationMs = 0;
    QVector<float> monoSamples;
    QString error;
};

struct PreparedSttAudio
{
    bool valid = false;
    QByteArray wavData;
    int sampleRate = 0;
    int channels = 1;
    qint64 durationMs = 0;
    double rms = 0.0;
    double peak = 0.0;
    QString error;
    QString conditioning;
};

struct SttProviderDiagnostics
{
    double averageTokenLogprob = 0.0;
    double minTokenLogprob = 0.0;
    int tokenLogprobCount = 0;
    double noSpeechProbability = -1.0;
    double avgLogprob = 0.0;
    double compressionRatio = 0.0;
};

quint16 readLe16(const QByteArray &data, const int offset)
{
    if (offset < 0 || offset + 2 > data.size())
    {
        return 0;
    }
    return static_cast<quint16>(static_cast<unsigned char>(data.at(offset)))
        | static_cast<quint16>(static_cast<unsigned char>(data.at(offset + 1)) << 8);
}

quint32 readLe32(const QByteArray &data, const int offset)
{
    if (offset < 0 || offset + 4 > data.size())
    {
        return 0;
    }
    return static_cast<quint32>(static_cast<unsigned char>(data.at(offset)))
        | (static_cast<quint32>(static_cast<unsigned char>(data.at(offset + 1))) << 8)
        | (static_cast<quint32>(static_cast<unsigned char>(data.at(offset + 2))) << 16)
        | (static_cast<quint32>(static_cast<unsigned char>(data.at(offset + 3))) << 24);
}

void appendLe16(QByteArray &data, const quint16 value)
{
    data.append(static_cast<char>(value & 0xff));
    data.append(static_cast<char>((value >> 8) & 0xff));
}

void appendLe32(QByteArray &data, const quint32 value)
{
    data.append(static_cast<char>(value & 0xff));
    data.append(static_cast<char>((value >> 8) & 0xff));
    data.append(static_cast<char>((value >> 16) & 0xff));
    data.append(static_cast<char>((value >> 24) & 0xff));
}

double samplesRms(const QVector<float> &samples)
{
    if (samples.isEmpty())
    {
        return 0.0;
    }
    double sum = 0.0;
    for (const float sample : samples)
    {
        sum += static_cast<double>(sample) * static_cast<double>(sample);
    }
    return std::sqrt(sum / static_cast<double>(samples.size()));
}

double samplesPeak(const QVector<float> &samples)
{
    double peak = 0.0;
    for (const float sample : samples)
    {
        peak = qMax(peak, std::fabs(static_cast<double>(sample)));
    }
    return peak;
}

QByteArray encodeMonoPcm16Wav(const QVector<float> &samples, const int sampleRate)
{
    constexpr quint16 audioFormat = 1;
    constexpr quint16 channels = 1;
    constexpr quint16 bitsPerSample = 16;
    const quint32 dataSize = static_cast<quint32>(samples.size() * sizeof(qint16));
    const quint32 byteRate = static_cast<quint32>(sampleRate * channels * bitsPerSample / 8);
    const quint16 blockAlign = static_cast<quint16>(channels * bitsPerSample / 8);

    QByteArray wav;
    wav.reserve(static_cast<int>(44 + dataSize));
    wav.append("RIFF", 4);
    appendLe32(wav, 36u + dataSize);
    wav.append("WAVE", 4);
    wav.append("fmt ", 4);
    appendLe32(wav, 16u);
    appendLe16(wav, audioFormat);
    appendLe16(wav, channels);
    appendLe32(wav, static_cast<quint32>(sampleRate));
    appendLe32(wav, byteRate);
    appendLe16(wav, blockAlign);
    appendLe16(wav, bitsPerSample);
    wav.append("data", 4);
    appendLe32(wav, dataSize);
    for (const float sample : samples)
    {
        const float clamped = std::clamp(sample, -1.0f, 1.0f);
        const auto value = static_cast<qint16>(clamped * 32767.0f);
        appendLe16(wav, static_cast<quint16>(value));
    }
    return wav;
}

ParsedPcmWav parsePcm16Wav(const QByteArray &payload)
{
    ParsedPcmWav parsed;
    if (payload.size() < 44)
    {
        parsed.error = QStringLiteral("wav_too_small");
        return parsed;
    }
    if (payload.mid(0, 4) != "RIFF" || payload.mid(8, 4) != "WAVE")
    {
        parsed.error = QStringLiteral("missing_riff_wave_header");
        return parsed;
    }

    int fmtOffset = -1;
    quint32 fmtSize = 0;
    int dataOffset = -1;
    quint32 dataSize = 0;
    for (int offset = 12; offset + 8 <= payload.size();)
    {
        const QByteArray chunkId = payload.mid(offset, 4);
        const quint32 chunkSize = readLe32(payload, offset + 4);
        const int chunkDataOffset = offset + 8;
        if (chunkDataOffset < 0 || chunkDataOffset > payload.size())
        {
            break;
        }
        if (chunkId == "fmt ")
        {
            fmtOffset = chunkDataOffset;
            fmtSize = chunkSize;
        }
        else if (chunkId == "data")
        {
            dataOffset = chunkDataOffset;
            dataSize = chunkSize;
        }

        const qint64 nextOffset = static_cast<qint64>(chunkDataOffset) + chunkSize + (chunkSize % 2);
        if (nextOffset <= offset || nextOffset > payload.size() + 1LL)
        {
            break;
        }
        offset = static_cast<int>(nextOffset);
    }

    if (fmtOffset < 0 || fmtSize < 16 || dataOffset < 0 || dataSize == 0)
    {
        parsed.error = QStringLiteral("missing_fmt_or_data_chunk");
        return parsed;
    }
    if (dataOffset + static_cast<int>(dataSize) > payload.size())
    {
        parsed.error = QStringLiteral("data_chunk_out_of_bounds");
        return parsed;
    }

    const quint16 format = readLe16(payload, fmtOffset);
    parsed.channels = static_cast<int>(readLe16(payload, fmtOffset + 2));
    parsed.sampleRate = static_cast<int>(readLe32(payload, fmtOffset + 4));
    parsed.bitsPerSample = static_cast<int>(readLe16(payload, fmtOffset + 14));
    if (format != 1 || parsed.bitsPerSample != 16)
    {
        parsed.error = QStringLiteral("unsupported_wav_format");
        return parsed;
    }
    if (parsed.channels <= 0 || parsed.channels > 8 || parsed.sampleRate < 8000 || parsed.sampleRate > 96000)
    {
        parsed.error = QStringLiteral("invalid_sample_rate_or_channels");
        return parsed;
    }

    const int bytesPerSample = 2;
    const int bytesPerFrame = parsed.channels * bytesPerSample;
    const int frames = static_cast<int>(dataSize / static_cast<quint32>(bytesPerFrame));
    if (frames <= 0)
    {
        parsed.error = QStringLiteral("empty_pcm_frames");
        return parsed;
    }

    int dominantChannel = 0;
    if (parsed.channels > 1)
    {
        QVector<double> channelEnergy(parsed.channels, 0.0);
        for (int frame = 0; frame < frames; ++frame)
        {
            const int frameOffset = dataOffset + (frame * bytesPerFrame);
            for (int channel = 0; channel < parsed.channels; ++channel)
            {
                const qint16 value = static_cast<qint16>(readLe16(payload, frameOffset + (channel * bytesPerSample)));
                const double sample = static_cast<double>(value) / 32768.0;
                channelEnergy[channel] += sample * sample;
            }
        }
        for (int channel = 1; channel < channelEnergy.size(); ++channel)
        {
            if (channelEnergy.at(channel) > channelEnergy.at(dominantChannel))
            {
                dominantChannel = channel;
            }
        }
    }

    parsed.monoSamples.reserve(frames);
    for (int frame = 0; frame < frames; ++frame)
    {
        const int offset = dataOffset + (frame * bytesPerFrame) + (dominantChannel * bytesPerSample);
        const qint16 value = static_cast<qint16>(readLe16(payload, offset));
        parsed.monoSamples.append(static_cast<float>(static_cast<double>(value) / 32768.0));
    }
    parsed.durationMs = (static_cast<qint64>(frames) * 1000LL) / parsed.sampleRate;
    parsed.valid = true;
    return parsed;
}

void removeDcOffset(QVector<float> *samples)
{
    if (samples == nullptr || samples->isEmpty())
    {
        return;
    }
    double mean = 0.0;
    for (const float sample : *samples)
    {
        mean += sample;
    }
    mean /= static_cast<double>(samples->size());
    if (std::fabs(mean) < 0.00001)
    {
        return;
    }
    for (float &sample : *samples)
    {
        sample = static_cast<float>(qBound(-1.0, static_cast<double>(sample) - mean, 1.0));
    }
}

void highPassInPlace(QVector<float> *samples, const int sampleRate)
{
    if (samples == nullptr || samples->size() < 2 || sampleRate <= 0)
    {
        return;
    }
    constexpr double cutoffHz = 80.0;
    const double dt = 1.0 / static_cast<double>(sampleRate);
    constexpr double kPi = 3.14159265358979323846;
    const double rc = 1.0 / (2.0 * kPi * cutoffHz);
    const double alpha = rc / (rc + dt);
    double previousInput = samples->first();
    double previousOutput = samples->first();
    for (int i = 1; i < samples->size(); ++i)
    {
        const double input = samples->at(i);
        const double output = alpha * (previousOutput + input - previousInput);
        (*samples)[i] = static_cast<float>(qBound(-1.0, output, 1.0));
        previousInput = input;
        previousOutput = output;
    }
}

QString safeFileToken(QString text)
{
    text = text.trimmed();
    if (text.isEmpty())
    {
        text = QStringLiteral("unknown");
    }
    text.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.-]+")), QStringLiteral("_"));
    return text.left(64);
}

QDir diagnosticsRoot()
{
    QDir root(QDir::currentPath());
    while (!root.exists(QStringLiteral("CMakeLists.txt")) && root.cdUp())
    {
    }
    return root;
}

void pruneOldSttPayloadDumps(const QDir &directory)
{
    QFileInfoList entries = directory.entryInfoList({QStringLiteral("*.wav")},
                                                    QDir::Files,
                                                    QDir::Time);
    for (int index = 5; index < entries.size(); ++index)
    {
        QFile::remove(entries.at(index).absoluteFilePath());
    }
}

void maybeDumpSttWav(const SttRequest &request, const PreparedSttAudio &prepared)
{
    const bool continuousSpeechAudit = PipelineDiagnostics::continuousSpeechAuditBundleEnabled();
    if (qEnvironmentVariableIntValue("LIVEGAME_DUMP_STT_WAV") != 1 && !continuousSpeechAudit)
    {
        return;
    }

    QDir root = diagnosticsRoot();
    const QString dumpPath = continuousSpeechAudit
        ? QDir(PipelineDiagnostics::continuousSpeechAuditDirectory()).filePath(QStringLiteral("stt_payloads"))
        : root.filePath(QStringLiteral("diagnostics/stt_payloads"));
    if (!QDir().mkpath(dumpPath))
    {
        logWarning(QStringLiteral("STT"), QStringLiteral("STT_WAV_DUMP_FAILED reason=mkdir path=%1").arg(dumpPath));
        return;
    }

    QDir dumpDir(dumpPath);
    const QString timestamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"));
    const QString segmentId = safeFileToken(request.segment.logicalSegmentId.trimmed().isEmpty()
                                               ? request.requestId
                                               : request.segment.logicalSegmentId);
    static std::atomic<int> ordinalCounter{0};
    const int ordinal = ordinalCounter.fetch_add(1) + 1;
    const QString fileName = continuousSpeechAudit
        ? QStringLiteral("%1__req-%2__seg-%3__src-%4__utt-%5__rev-%6__duration-%7ms.wav")
              .arg(QString::number(ordinal).rightJustified(4, QLatin1Char('0')),
                   safeFileToken(request.requestId),
                   segmentId,
                   segmentId,
                   segmentId,
                   QString::number(request.segment.segmentRevision),
                   QString::number(prepared.durationMs))
        : QStringLiteral("%1_seg-%2_duration-%3ms_rms-%4_peak-%5_voice-%6ms.wav")
              .arg(timestamp,
                   segmentId,
                   QString::number(prepared.durationMs),
                   QString::number(prepared.rms, 'f', 5),
                   QString::number(prepared.peak, 'f', 5),
                   QString::number(request.segment.voiceMs));
    const QString absolutePath = dumpDir.filePath(fileName);
    QFile file(absolutePath);
    if (!file.open(QIODevice::WriteOnly))
    {
        logWarning(QStringLiteral("STT"), QStringLiteral("STT_WAV_DUMP_FAILED reason=open path=%1").arg(absolutePath));
        return;
    }
    file.write(prepared.wavData);
    file.close();
    if (!continuousSpeechAudit)
    {
        pruneOldSttPayloadDumps(dumpDir);
    }
    PipelineDiagnostics::logEvent(QStringLiteral("STT_REQUEST_START"),
                                  QJsonObject{
                                      {QStringLiteral("run_id"), PipelineDiagnostics::runId()},
                                      {QStringLiteral("request_id"), request.requestId},
                                      {QStringLiteral("segment_id"), request.segment.logicalSegmentId},
                                      {QStringLiteral("source_revision"), request.segment.segmentRevision},
                                      {QStringLiteral("wav_path"), QDir::toNativeSeparators(absolutePath)},
                                      {QStringLiteral("duration_ms"), prepared.durationMs},
                                      {QStringLiteral("rms"), prepared.rms},
                                      {QStringLiteral("peak"), prepared.peak}
                                  });
    logInfo(QStringLiteral("STT"), QStringLiteral("STT_WAV_DUMPED path=%1").arg(QDir::toNativeSeparators(absolutePath)));
}

QByteArray selectedAudioPayload(const SttRequest &request)
{
    if (request.audioProcessingMode == AudioProcessingMode::VoiceFocused
        && !request.segment.voiceFocusedWavData.isEmpty())
    {
        return request.segment.voiceFocusedWavData;
    }
    if (request.audioProcessingMode == AudioProcessingMode::VoiceFocusedLight
        && !request.segment.voiceFocusedLightWavData.isEmpty())
    {
        return request.segment.voiceFocusedLightWavData;
    }
    return request.segment.wavData;
}

PreparedSttAudio prepareSttAudioPayload(const SttRequest &request)
{
    PreparedSttAudio prepared;
    const QByteArray payload = selectedAudioPayload(request);
    if (payload.isEmpty())
    {
        prepared.error = QStringLiteral("empty_wav_payload");
        return prepared;
    }

    ParsedPcmWav parsed = parsePcm16Wav(payload);
    if (!parsed.valid)
    {
        prepared.error = parsed.error;
        return prepared;
    }
    if (parsed.durationMs < 250 || parsed.durationMs > 60000)
    {
        prepared.error = QStringLiteral("unreasonable_wav_duration");
        return prepared;
    }

    QVector<float> samples = parsed.monoSamples;
    removeDcOffset(&samples);
    highPassInPlace(&samples, parsed.sampleRate);
    double rms = samplesRms(samples);
    double peak = samplesPeak(samples);
    QStringList conditioning{QStringLiteral("dc_removed"), QStringLiteral("high_pass_80hz")};
    if (rms > 0.0 && rms < 0.012 && peak > 0.001)
    {
        constexpr double targetRms = 0.030;
        constexpr double safeCeiling = 0.82;
        const double rmsGain = targetRms / rms;
        const double peakGain = peak > 0.0 ? safeCeiling / peak : 1.0;
        const double gain = qMin(3.0, qMin(rmsGain, peakGain));
        if (gain > 1.05)
        {
            for (float &sample : samples)
            {
                sample = static_cast<float>(qBound(-safeCeiling, static_cast<double>(sample) * gain, safeCeiling));
            }
            conditioning.append(QStringLiteral("light_gain_%1x").arg(gain, 0, 'f', 2));
            rms = samplesRms(samples);
            peak = samplesPeak(samples);
        }
    }

    prepared.valid = true;
    prepared.sampleRate = parsed.sampleRate;
    prepared.channels = 1;
    prepared.durationMs = parsed.durationMs;
    prepared.rms = rms;
    prepared.peak = peak;
    prepared.conditioning = conditioning.join(QLatin1Char('+'));
    prepared.wavData = encodeMonoPcm16Wav(samples, parsed.sampleRate);
    return prepared;
}

QString extractApiError(const QJsonObject &root)
{
    return root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
}

qint64 timestampValueToMs(const QJsonValue &value)
{
    if (value.isDouble())
    {
        const double raw = value.toDouble(-1.0);
        if (raw < 0.0)
        {
            return -1;
        }

        return raw < 1000.0
            ? static_cast<qint64>(raw * 1000.0)
            : static_cast<qint64>(raw);
    }

    bool ok = false;
    const double raw = value.toString().trimmed().toDouble(&ok);
    if (!ok || raw < 0.0)
    {
        return -1;
    }

    return raw < 1000.0
        ? static_cast<qint64>(raw * 1000.0)
        : static_cast<qint64>(raw);
}

QString speakerIdFromObject(const QJsonObject &object)
{
    const QStringList keys{
        QStringLiteral("speaker"),
        QStringLiteral("speaker_id"),
        QStringLiteral("speakerId"),
        QStringLiteral("speaker_label"),
        QStringLiteral("speakerLabel")
    };
    for (const QString &key : keys)
    {
        const QString speakerId = Utility::normalizeDisplayText(object.value(key).toVariant().toString());
        if (!speakerId.isEmpty())
        {
            return speakerId;
        }
    }

    return QString();
}

QVector<SttSpeakerSegment> speakerSegmentsFromArray(const QJsonArray &array)
{
    QVector<SttSpeakerSegment> segments;
    for (const QJsonValue &value : array)
    {
        const QJsonObject object = value.toObject();
        if (object.isEmpty())
        {
            continue;
        }

        SttSpeakerSegment segment;
        segment.speakerId = speakerIdFromObject(object);
        segment.text = Utility::normalizeDisplayText(object.value(QStringLiteral("text")).toString());
        if (segment.text.isEmpty())
        {
            segment.text = Utility::normalizeDisplayText(object.value(QStringLiteral("transcript")).toString());
        }
        segment.startMs = timestampValueToMs(object.value(QStringLiteral("start")));
        if (segment.startMs < 0)
        {
            segment.startMs = timestampValueToMs(object.value(QStringLiteral("start_ms")));
        }
        segment.endMs = timestampValueToMs(object.value(QStringLiteral("end")));
        if (segment.endMs < 0)
        {
            segment.endMs = timestampValueToMs(object.value(QStringLiteral("end_ms")));
        }
        segment.confidence = object.value(QStringLiteral("confidence")).toDouble(0.0);

        if (!segment.text.isEmpty() || !segment.speakerId.isEmpty())
        {
            segments.append(segment);
        }
    }

    return segments;
}

QVector<SttSpeakerSegment> speakerSegmentsFromWords(const QJsonArray &array)
{
    QVector<SttSpeakerSegment> segments;
    for (const QJsonValue &value : array)
    {
        const QJsonObject object = value.toObject();
        if (object.isEmpty())
        {
            continue;
        }

        const QString speakerId = speakerIdFromObject(object);
        const QString word = Utility::normalizeDisplayText(
            object.value(QStringLiteral("word")).toString(
                object.value(QStringLiteral("text")).toString()));
        if (speakerId.isEmpty() && word.isEmpty())
        {
            continue;
        }

        if (!segments.isEmpty()
            && segments.last().speakerId.compare(speakerId, Qt::CaseInsensitive) == 0)
        {
            if (!word.isEmpty())
            {
                segments.last().text = Utility::normalizeDisplayText(
                    QStringLiteral("%1 %2").arg(segments.last().text, word));
            }
            const qint64 endMs = timestampValueToMs(object.value(QStringLiteral("end")));
            if (endMs >= 0)
            {
                segments.last().endMs = endMs;
            }
            continue;
        }

        SttSpeakerSegment segment;
        segment.speakerId = speakerId;
        segment.text = word;
        segment.startMs = timestampValueToMs(object.value(QStringLiteral("start")));
        segment.endMs = timestampValueToMs(object.value(QStringLiteral("end")));
        segment.confidence = object.value(QStringLiteral("confidence")).toDouble(0.0);
        segments.append(segment);
    }

    return segments;
}

QVector<SttSpeakerSegment> extractSpeakerSegments(const QJsonObject &root)
{
    const QStringList arrayKeys{
        QStringLiteral("speaker_segments"),
        QStringLiteral("utterances"),
        QStringLiteral("segments")
    };
    for (const QString &key : arrayKeys)
    {
        const QVector<SttSpeakerSegment> segments = speakerSegmentsFromArray(root.value(key).toArray());
        bool hasSpeakerData = false;
        for (const SttSpeakerSegment &segment : segments)
        {
            if (!segment.speakerId.trimmed().isEmpty())
            {
                hasSpeakerData = true;
                break;
            }
        }
        if (hasSpeakerData)
        {
            return segments;
        }
    }

    const QVector<SttSpeakerSegment> wordSegments =
        speakerSegmentsFromWords(root.value(QStringLiteral("words")).toArray());
    bool hasWordSpeakerData = false;
    for (const SttSpeakerSegment &segment : wordSegments)
    {
        if (!segment.speakerId.trimmed().isEmpty())
        {
            hasWordSpeakerData = true;
            break;
        }
    }
    if (hasWordSpeakerData)
    {
        return wordSegments;
    }

    return {};
}

QString joinSpeakerSegmentText(const QVector<SttSpeakerSegment> &segments)
{
    QStringList parts;
    for (const SttSpeakerSegment &segment : segments)
    {
        const QString text = Utility::normalizeDisplayText(segment.text);
        if (!text.isEmpty())
        {
            parts.append(text);
        }
    }

    return Utility::normalizeDisplayText(parts.join(QLatin1Char(' ')));
}

bool supportsJsonLogprobs(const QString &model)
{
    const QString normalized = model.trimmed().toLower();
    return (normalized.startsWith(QStringLiteral("gpt-4o-transcribe"))
            || normalized.startsWith(QStringLiteral("gpt-4o-mini-transcribe")))
        && !normalized.contains(QStringLiteral("diarize"));
}

double numericValue(const QJsonObject &object, const QString &key, const double fallback)
{
    const QJsonValue value = object.value(key);
    if (value.isDouble())
    {
        return value.toDouble(fallback);
    }
    bool ok = false;
    const double parsed = value.toString().trimmed().toDouble(&ok);
    return ok ? parsed : fallback;
}

SttProviderDiagnostics extractProviderDiagnostics(const QJsonObject &root)
{
    SttProviderDiagnostics diagnostics;

    const QJsonArray logprobs = root.value(QStringLiteral("logprobs")).toArray();
    double tokenLogprobTotal = 0.0;
    bool firstTokenLogprob = true;
    for (const QJsonValue &value : logprobs)
    {
        double logprob = 0.0;
        bool ok = false;
        if (value.isObject())
        {
            const QJsonValue logprobValue = value.toObject().value(QStringLiteral("logprob"));
            logprob = logprobValue.isDouble()
                ? logprobValue.toDouble()
                : logprobValue.toString().trimmed().toDouble(&ok);
            ok = logprobValue.isDouble() || ok;
        }
        else if (value.isDouble())
        {
            logprob = value.toDouble();
            ok = true;
        }
        if (!ok)
        {
            continue;
        }

        tokenLogprobTotal += logprob;
        diagnostics.minTokenLogprob = firstTokenLogprob ? logprob : qMin(diagnostics.minTokenLogprob, logprob);
        firstTokenLogprob = false;
        ++diagnostics.tokenLogprobCount;
    }
    if (diagnostics.tokenLogprobCount > 0)
    {
        diagnostics.averageTokenLogprob =
            tokenLogprobTotal / static_cast<double>(diagnostics.tokenLogprobCount);
    }

    const QJsonArray segments = root.value(QStringLiteral("segments")).toArray();
    double avgLogprobTotal = 0.0;
    int avgLogprobCount = 0;
    double maxNoSpeechProbability = -1.0;
    double maxCompressionRatio = 0.0;
    for (const QJsonValue &value : segments)
    {
        const QJsonObject segment = value.toObject();
        if (segment.isEmpty())
        {
            continue;
        }
        const double avgLogprob = numericValue(segment, QStringLiteral("avg_logprob"), 0.0);
        if (avgLogprob != 0.0)
        {
            avgLogprobTotal += avgLogprob;
            ++avgLogprobCount;
        }
        const double noSpeech = numericValue(segment, QStringLiteral("no_speech_prob"), -1.0);
        if (noSpeech >= 0.0)
        {
            maxNoSpeechProbability = qMax(maxNoSpeechProbability, noSpeech);
        }
        const double compression = numericValue(segment, QStringLiteral("compression_ratio"), 0.0);
        if (compression > 0.0)
        {
            maxCompressionRatio = qMax(maxCompressionRatio, compression);
        }
    }
    if (avgLogprobCount > 0)
    {
        diagnostics.avgLogprob = avgLogprobTotal / static_cast<double>(avgLogprobCount);
    }
    diagnostics.noSpeechProbability = maxNoSpeechProbability;
    diagnostics.compressionRatio = maxCompressionRatio;
    return diagnostics;
}

void applyProviderDiagnostics(const SttProviderDiagnostics &diagnostics, SttResult *result)
{
    if (result == nullptr)
    {
        return;
    }
    result->providerAverageTokenLogprob = diagnostics.averageTokenLogprob;
    result->providerMinTokenLogprob = diagnostics.minTokenLogprob;
    result->providerTokenLogprobCount = diagnostics.tokenLogprobCount;
    result->noSpeechProbability = diagnostics.noSpeechProbability;
    result->avgLogprob = diagnostics.avgLogprob;
    result->compressionRatio = diagnostics.compressionRatio;
}

void copyRequestMetadata(const SttRequest &request, SttResult *result)
{
    if (result == nullptr)
    {
        return;
    }
    result->audioAnalysis = request.segment.audioAnalysis;
    result->audioProcessingMode = request.audioProcessingMode;
    result->rescueAttempt = request.rescueAttempt;
    result->parentRequestId = request.parentRequestId;
    result->sttCandidateCount = request.sttCandidateCount;
    result->sttCandidateSelectionReason = request.sttCandidateSelectionReason;
    result->sourceConfidence = request.sourceConfidence;
    result->sourceQualityReasons = request.sourceQualityReasons;
    result->sttInputDurationMs = request.segment.durationMs;
    result->sttInputVoiceMs = request.segment.voiceMs;
    result->sttInputRms = request.segment.rms;
    result->sttInputPeak = request.segment.peak;
}

} // namespace

OpenAiSpeechProvider::OpenAiSpeechProvider(QObject *parent)
    : QObject(parent)
{
}

void OpenAiSpeechProvider::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
}

void OpenAiSpeechProvider::transcribe(const SttRequest &request)
{
    if (m_apiKey.isEmpty())
    {
        emit transcriptionFinished(buildErrorResult(request,
                                                   SttOutcome::ProviderError,
                                                   QStringLiteral("OPENAI_API_KEY is missing.")));
        return;
    }

    ensureNetwork();
    if (m_reply != nullptr)
    {
        emit transcriptionFinished(buildErrorResult(request,
                                                   SttOutcome::ProviderError,
                                                   QStringLiteral("OpenAI speech provider is busy.")));
        return;
    }

    const PreparedSttAudio preparedAudio = prepareSttAudioPayload(request);
    if (!preparedAudio.valid)
    {
        logWarning(QStringLiteral("STT"),
                   QStringLiteral("STT_AUDIO_WEAK_SKIP reason=%1 bytes=%2 sample_rate=%3 channels=%4 duration_ms=%5")
                       .arg(preparedAudio.error.trimmed().isEmpty() ? QStringLiteral("invalid_wav") : preparedAudio.error,
                            QString::number(selectedAudioPayload(request).size()),
                            QString::number(request.segment.sampleRate),
                            QString::number(request.segment.channels),
                            QString::number(request.segment.durationMs)));
        emit transcriptionFinished(buildErrorResult(request,
                                                   SttOutcome::ProviderError,
                                                   QStringLiteral("Invalid STT audio payload: %1").arg(preparedAudio.error)));
        return;
    }
    logInfo(QStringLiteral("STT"),
            QStringLiteral("STT_WAV_READY duration_ms=%1 rms=%2 peak=%3 bytes=%4 sample_rate=%5 channels=%6 conditioning=%7")
                .arg(preparedAudio.durationMs)
                .arg(preparedAudio.rms, 0, 'f', 5)
                .arg(preparedAudio.peak, 0, 'f', 5)
                .arg(preparedAudio.wavData.size())
                .arg(preparedAudio.sampleRate)
                .arg(preparedAudio.channels)
                .arg(preparedAudio.conditioning));
    maybeDumpSttWav(request, preparedAudio);

    QNetworkRequest networkRequest(QUrl(QStringLiteral("https://api.openai.com/v1/audio/transcriptions")));
    const QByteArray bearerHeader = QByteArray("Bearer ") + m_apiKey.toUtf8();
    networkRequest.setRawHeader("Authorization", bearerHeader);
    networkRequest.setRawHeader("Accept", "application/json");
    networkRequest.setTransferTimeout(request.timeoutMs);

    QHttpMultiPart *body = buildRequestBody(request, preparedAudio.wavData);
    m_reply = m_network->post(networkRequest, body);
    body->setParent(m_reply);
    m_requestTimedOut = false;

    m_timeoutTimer = new QTimer(this);
    m_timeoutTimer->setSingleShot(true);

    connect(m_timeoutTimer, &QTimer::timeout, this, [this]() {
        m_requestTimedOut = true;
        if (m_reply != nullptr)
        {
            m_reply->abort();
        }
    });

    connect(m_reply, &QNetworkReply::finished, this, [this, request]() {
        if (m_timeoutTimer != nullptr)
        {
            m_timeoutTimer->stop();
            m_timeoutTimer->deleteLater();
            m_timeoutTimer = nullptr;
        }

        const bool timedOut = m_requestTimedOut;
        SttResult result = parseReply(request, m_reply, timedOut);
        m_requestTimedOut = false;
        m_reply->deleteLater();
        m_reply = nullptr;
        emit transcriptionFinished(result);
    });

    m_timeoutTimer->start(request.timeoutMs);
}

void OpenAiSpeechProvider::abortAll()
{
    if (m_timeoutTimer != nullptr)
    {
        m_timeoutTimer->stop();
    }

    m_requestTimedOut = false;
    if (m_reply != nullptr)
    {
        m_reply->abort();
    }
}

void OpenAiSpeechProvider::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

QHttpMultiPart *OpenAiSpeechProvider::buildRequestBody(const SttRequest &request, const QByteArray &audioPayload) const
{
    auto *multiPart = new QHttpMultiPart(QHttpMultiPart::FormDataType);

    const QString model = request.model.trimmed().isEmpty() ? defaultSttModel() : request.model.trimmed();

    QHttpPart modelPart;
    modelPart.setHeader(QNetworkRequest::ContentDispositionHeader, QVariant(QStringLiteral("form-data; name=\"model\"")));
    modelPart.setBody(model.toUtf8());
    multiPart->append(modelPart);

    const bool includeLogprobs = supportsJsonLogprobs(model);
    logInfo(QStringLiteral("STT"),
            QStringLiteral("AR_LATENCY_TRACE stage=stt_request_body request=%1 model='%2' include_logprobs=%3 timeout_ms=%4 audio_bytes=%5")
                .arg(request.requestId,
                     model,
                     includeLogprobs ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(request.timeoutMs),
                     QString::number(audioPayload.size())));

    if (includeLogprobs)
    {
        QHttpPart includePart;
        includePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                              QVariant(QStringLiteral("form-data; name=\"include[]\"")));
        includePart.setBody(QByteArrayLiteral("logprobs"));
        multiPart->append(includePart);
    }

    QHttpPart filePart;
    filePart.setHeader(QNetworkRequest::ContentDispositionHeader,
                       QVariant(QStringLiteral("form-data; name=\"file\"; filename=\"segment.wav\"")));
    filePart.setHeader(QNetworkRequest::ContentTypeHeader, QVariant(QStringLiteral("audio/wav")));
    filePart.setBody(audioPayload);
    multiPart->append(filePart);

    const QString promptHint = Utility::normalizeDisplayText(request.promptHint);
    if (!promptHint.isEmpty())
    {
        QHttpPart promptPart;
        promptPart.setHeader(QNetworkRequest::ContentDispositionHeader, QVariant(QStringLiteral("form-data; name=\"prompt\"")));
        promptPart.setBody(promptHint.toUtf8());
        multiPart->append(promptPart);
    }

    const QString languageHint = request.languageHint.trimmed();
    if (!languageHint.isEmpty())
    {
        QHttpPart languagePart;
        languagePart.setHeader(QNetworkRequest::ContentDispositionHeader, QVariant(QStringLiteral("form-data; name=\"language\"")));
        languagePart.setBody(languageHint.toUtf8());
        multiPart->append(languagePart);
    }

    return multiPart;
}

SttResult OpenAiSpeechProvider::buildErrorResult(const SttRequest &request,
                                                 const SttOutcome outcome,
                                                 const QString &message,
                                                 const int httpStatus) const
{
    SttResult result;
    result.requestId = request.requestId;
    result.logicalSegmentId = request.segment.logicalSegmentId;
    result.segmentRevision = request.segment.segmentRevision;
    result.rollingWindow = request.segment.rollingWindow;
    result.finalizationWindow = request.segment.finalizationWindow;
    result.continuation = request.segment.continuation;
    result.hasOverlap = request.segment.hasOverlap;
    result.previousWindowSequenceId = request.segment.previousWindowSequenceId;
    result.overlapMs = request.segment.overlapMs;
    result.windowSequenceId = request.segment.windowSequenceId;
    result.windowStartMs = request.segment.windowStartMs;
    result.windowEndMs = request.segment.windowEndMs;
    result.finalResult = !request.segment.interim;
    result.success = false;
    result.outcome = outcome;
    result.error = message;
    result.httpStatus = httpStatus;
    result.model = request.model;
    result.segmentOpenedAtMs = request.segment.openedAtMs;
    result.segmentEmittedAtMs = request.segment.emittedAtMs;
    result.enqueuedAtMs = request.enqueuedAtMs;
    result.startedAtMs = request.startedAtMs;
    result.completedAtMs = currentWallClockMs();
    copyRequestMetadata(request, &result);
    return result;
}

SttResult OpenAiSpeechProvider::parseReply(const SttRequest &request, QNetworkReply *reply, const bool timedOut) const
{
    const QByteArray payload = reply->readAll();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    const QJsonObject root = document.isObject() ? document.object() : QJsonObject{};
    const QString apiError = extractApiError(root);

    if (reply->error() != QNetworkReply::NoError)
    {
        const bool requestTimedOut = timedOut || reply->error() == QNetworkReply::TimeoutError;
        const SttOutcome outcome = requestTimedOut
            ? SttOutcome::TimedOut
            : (reply->error() == QNetworkReply::OperationCanceledError
                   ? SttOutcome::Cancelled
                   : SttOutcome::ProviderError);
        const QString errorText = requestTimedOut
            ? QStringLiteral("Speech-to-text request timed out.")
            : (apiError.isEmpty() ? reply->errorString() : apiError);
        SttResult result = buildErrorResult(request, outcome, errorText, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (!document.isObject())
    {
        SttResult result = buildErrorResult(request,
                                            SttOutcome::MalformedResponse,
                                            QStringLiteral("Malformed OpenAI transcription response: %1").arg(parseError.errorString()),
                                            httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (!apiError.isEmpty())
    {
        SttResult result = buildErrorResult(request, SttOutcome::ProviderError, apiError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    const SttProviderDiagnostics providerDiagnostics = extractProviderDiagnostics(root);
    const QVector<SttSpeakerSegment> speakerSegments = extractSpeakerSegments(root);
    QString transcript = normalizeTranscript(root.value(QStringLiteral("text")).toString());
    if (transcript.isEmpty() && !speakerSegments.isEmpty())
    {
        transcript = normalizeTranscript(joinSpeakerSegmentText(speakerSegments));
    }
    if (transcript.isEmpty())
    {
        SttResult result;
        result.requestId = request.requestId;
        result.logicalSegmentId = request.segment.logicalSegmentId;
        result.segmentRevision = request.segment.segmentRevision;
        result.rollingWindow = request.segment.rollingWindow;
        result.finalizationWindow = request.segment.finalizationWindow;
        result.continuation = request.segment.continuation;
        result.hasOverlap = request.segment.hasOverlap;
        result.previousWindowSequenceId = request.segment.previousWindowSequenceId;
        result.overlapMs = request.segment.overlapMs;
        result.windowSequenceId = request.segment.windowSequenceId;
        result.windowStartMs = request.segment.windowStartMs;
        result.windowEndMs = request.segment.windowEndMs;
        result.finalResult = !request.segment.interim;
        result.success = false;
        result.outcome = SttOutcome::NoSpeechDetected;
        result.httpStatus = httpStatus;
        result.rawResponse = QString::fromUtf8(payload);
        result.model = request.model;
        result.segmentOpenedAtMs = request.segment.openedAtMs;
        result.segmentEmittedAtMs = request.segment.emittedAtMs;
        result.enqueuedAtMs = request.enqueuedAtMs;
        result.startedAtMs = request.startedAtMs;
        result.completedAtMs = currentWallClockMs();
        copyRequestMetadata(request, &result);
        applyProviderDiagnostics(providerDiagnostics, &result);
        return result;
    }

    SttResult result;
    result.requestId = request.requestId;
    result.logicalSegmentId = request.segment.logicalSegmentId;
    result.segmentRevision = request.segment.segmentRevision;
    result.rollingWindow = request.segment.rollingWindow;
    result.finalizationWindow = request.segment.finalizationWindow;
    result.continuation = request.segment.continuation;
    result.hasOverlap = request.segment.hasOverlap;
    result.previousWindowSequenceId = request.segment.previousWindowSequenceId;
    result.overlapMs = request.segment.overlapMs;
    result.windowSequenceId = request.segment.windowSequenceId;
    result.windowStartMs = request.segment.windowStartMs;
    result.windowEndMs = request.segment.windowEndMs;
    result.finalResult = !request.segment.interim;
    result.success = true;
    result.outcome = SttOutcome::Success;
    result.text = transcript;
    result.httpStatus = httpStatus;
    result.rawResponse = QString::fromUtf8(payload);
    result.model = request.model;
    result.segmentOpenedAtMs = request.segment.openedAtMs;
    result.segmentEmittedAtMs = request.segment.emittedAtMs;
    result.enqueuedAtMs = request.enqueuedAtMs;
    result.startedAtMs = request.startedAtMs;
    result.completedAtMs = currentWallClockMs();
    result.speakerSegments = speakerSegments;
    if (speakerSegments.size() == 1)
    {
        result.providerSpeakerId = speakerSegments.first().speakerId;
    }
    copyRequestMetadata(request, &result);
    applyProviderDiagnostics(providerDiagnostics, &result);
    return result;
}

QString OpenAiSpeechProvider::normalizeTranscript(QString text) const
{
    text = text.normalized(QString::NormalizationForm_KC).trimmed();

    if (text.startsWith(QStringLiteral("```")) && text.endsWith(QStringLiteral("```")) && text.size() > 6)
    {
        text = text.mid(3, text.size() - 6).trimmed();
        const int newlineIndex = text.indexOf(QLatin1Char('\n'));
        if (newlineIndex >= 0)
        {
            text = text.mid(newlineIndex + 1).trimmed();
        }
    }

    if (text.size() >= 2)
    {
        const QChar first = text.front();
        const QChar last = text.back();
        const bool quoted = (first == QLatin1Char('"') && last == QLatin1Char('"'))
            || (first == QLatin1Char('\'') && last == QLatin1Char('\''));
        if (quoted)
        {
            text = text.mid(1, text.size() - 2).trimmed();
        }
    }

    text.remove(QRegularExpression(QStringLiteral("^Transcript\\s*:\\s*"), QRegularExpression::CaseInsensitiveOption));
    return Utility::normalizeDisplayText(text);
}
