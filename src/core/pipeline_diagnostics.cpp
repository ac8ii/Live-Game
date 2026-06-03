#include "core/pipeline_diagnostics.h"

#include "core/logging.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QMutex>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>

namespace
{
QMutex &diagnosticMutex()
{
    static QMutex mutex;
    return mutex;
}

QHash<QString, QString> &duplicateTextAuditKeys()
{
    static QHash<QString, QString> keys;
    return keys;
}

struct CinematicDiagnosticsCounters
{
    qint64 overlayUnexpectedInitialForExistingUtteranceCount = 0;
    qint64 overlayProgressiveClearLabelBlockedCount = 0;
    qint64 duplicatePreviewFinalSubtitleUnitCount = 0;
    qint64 overlayFullReplacementFallbackCount = 0;
    qint64 subtitleUnitRevisionCount = 0;
    qint64 translationDoneToOverlayShowLatencyCount = 0;
    qint64 translationDoneToOverlayShowLatencyMin = -1;
    qint64 translationDoneToOverlayShowLatencyMax = -1;
    qint64 translationDoneToOverlayShowLatencyLast = -1;
    qint64 translationDoneToOverlayShowLatencyTotal = 0;
    qint64 progressiveAppendStartCount = 0;
    qint64 progressiveReplaceTailStartCount = 0;
    qint64 progressiveSuffixAppendedCount = 0;
    qint64 progressiveTailReplacedCount = 0;
};

CinematicDiagnosticsCounters &cinematicDiagnosticsCounters()
{
    static CinematicDiagnosticsCounters counters;
    return counters;
}

QElapsedTimer &diagnosticClock()
{
    static QElapsedTimer timer = [] {
        QElapsedTimer value;
        value.start();
        return value;
    }();
    return timer;
}

bool continuousSpeechDiagnosticsEnabled()
{
    static const bool enabled = qEnvironmentVariableIsSet("LIVEGAME_CONTINUOUS_SPEECH_DIAG")
        || liveGameAuditLoggingEnabled();
    return enabled;
}

QString diagnosticRunId()
{
    static const QString runId = [] {
        const QString fromEnv = QString::fromUtf8(qgetenv("LIVEGAME_AUDIT_RUN_ID")).trimmed();
        if (!fromEnv.isEmpty())
        {
            QString sanitized = fromEnv;
            sanitized.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.-]+")), QStringLiteral("_"));
            return sanitized.left(96);
        }
        return QStringLiteral("%1_%2")
            .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz")),
                 QString::number(QCoreApplication::applicationPid()));
    }();
    return runId;
}

QString auditDirectoryPath()
{
    static const QString path = [] {
        const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir directory(appDataPath);
        directory.mkpath(QStringLiteral("logs/audit/%1").arg(diagnosticRunId()));
        return directory.filePath(QStringLiteral("logs/audit/%1").arg(diagnosticRunId()));
    }();
    return path;
}

bool continuousSpeechAuditBundleEnabled()
{
    static const bool enabled = qEnvironmentVariableIntValue("LIVEGAME_CONTINUOUS_SPEECH_AUDIT") == 1
        || qEnvironmentVariableIsSet("LIVEGAME_CONTINUOUS_SPEECH_AUDIT");
    return enabled;
}

QString continuousSpeechAuditDirectoryPath()
{
    static const QString path = [] {
        QDir directory(QDir::currentPath());
        directory.mkpath(QStringLiteral("diagnostics/continuous_speech/%1/stt_payloads").arg(diagnosticRunId()));
        directory.mkpath(QStringLiteral("diagnostics/continuous_speech/%1/segment_audio").arg(diagnosticRunId()));
        directory.mkpath(QStringLiteral("diagnostics/continuous_speech/%1/translation_inputs").arg(diagnosticRunId()));
        directory.mkpath(QStringLiteral("diagnostics/continuous_speech/%1/translation_outputs").arg(diagnosticRunId()));
        directory.mkpath(QStringLiteral("diagnostics/continuous_speech/%1/scheduler_state").arg(diagnosticRunId()));
        const QString root = directory.filePath(QStringLiteral("diagnostics/continuous_speech/%1").arg(diagnosticRunId()));
        QFile manifest(QDir(root).filePath(QStringLiteral("manifest.json")));
        if (!manifest.exists() && manifest.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            QJsonObject object;
            object.insert(QStringLiteral("run_id"), diagnosticRunId());
            object.insert(QStringLiteral("created_utc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
            object.insert(QStringLiteral("audit_mode"), QStringLiteral("LIVEGAME_CONTINUOUS_SPEECH_AUDIT"));
            object.insert(QStringLiteral("events_path"), QStringLiteral("events.jsonl"));
            object.insert(QStringLiteral("stt_payloads_path"), QStringLiteral("stt_payloads"));
            object.insert(QStringLiteral("translation_inputs_path"), QStringLiteral("translation_inputs"));
            object.insert(QStringLiteral("translation_outputs_path"), QStringLiteral("translation_outputs"));
            manifest.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
        }
        return root;
    }();
    return path;
}

bool duplicateTextAuditEnabledInternal()
{
    static const bool enabled = qEnvironmentVariableIntValue("LIVEGAME_DUPLICATE_TEXT_AUDIT") == 1
        || qEnvironmentVariableIsSet("LIVEGAME_DUPLICATE_TEXT_AUDIT");
    return enabled;
}

QString duplicateTextAuditDirectoryPath()
{
    static const QString path = [] {
        QDir directory(QDir::currentPath());
        directory.mkpath(QStringLiteral("diagnostics/duplicate_text/%1").arg(diagnosticRunId()));
        const QString root = directory.filePath(QStringLiteral("diagnostics/duplicate_text/%1").arg(diagnosticRunId()));
        QFile manifest(QDir(root).filePath(QStringLiteral("manifest.json")));
        if (!manifest.exists() && manifest.open(QIODevice::WriteOnly | QIODevice::Text))
        {
            QJsonObject object;
            object.insert(QStringLiteral("run_id"), diagnosticRunId());
            object.insert(QStringLiteral("created_utc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
            object.insert(QStringLiteral("audit_mode"), QStringLiteral("LIVEGAME_DUPLICATE_TEXT_AUDIT"));
            object.insert(QStringLiteral("events_path"), QStringLiteral("events.jsonl"));
            object.insert(QStringLiteral("notes"), QStringLiteral("Diagnostic-only duplicate text audit. No runtime behavior is changed by this logger."));
            manifest.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
        }
        return root;
    }();
    return path;
}

QString diagnosticPath()
{
    static const QString path = [] {
        const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir directory(appDataPath);
        directory.mkpath(QStringLiteral("logs"));
        if (liveGameAuditLoggingEnabled())
        {
            directory.mkpath(QStringLiteral("logs/audit/%1").arg(diagnosticRunId()));
            return QDir(auditDirectoryPath()).filePath(QStringLiteral("continuous_speech_pipeline.jsonl"));
        }
        return directory.filePath(QStringLiteral("logs/continuous_speech_pipeline.jsonl"));
    }();
    return path;
}

QJsonObject cinematicSummaryFields(const CinematicDiagnosticsCounters &counters, const QString &reason)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("reason"), reason.trimmed().isEmpty() ? QStringLiteral("snapshot") : reason.trimmed());
    fields.insert(QStringLiteral("overlayUnexpectedInitialForExistingUtteranceCount"),
                  counters.overlayUnexpectedInitialForExistingUtteranceCount);
    fields.insert(QStringLiteral("overlayProgressiveClearLabelBlockedCount"),
                  counters.overlayProgressiveClearLabelBlockedCount);
    fields.insert(QStringLiteral("duplicatePreviewFinalSubtitleUnitCount"),
                  counters.duplicatePreviewFinalSubtitleUnitCount);
    fields.insert(QStringLiteral("overlayFullReplacementFallbackCount"),
                  counters.overlayFullReplacementFallbackCount);
    fields.insert(QStringLiteral("subtitleUnitRevisionCount"),
                  counters.subtitleUnitRevisionCount);
    fields.insert(QStringLiteral("translationDoneToOverlayShowLatencyCount"),
                  counters.translationDoneToOverlayShowLatencyCount);
    fields.insert(QStringLiteral("translationDoneToOverlayShowLatencyMin"),
                  counters.translationDoneToOverlayShowLatencyMin);
    fields.insert(QStringLiteral("translationDoneToOverlayShowLatencyMax"),
                  counters.translationDoneToOverlayShowLatencyMax);
    fields.insert(QStringLiteral("translationDoneToOverlayShowLatencyLast"),
                  counters.translationDoneToOverlayShowLatencyLast);
    fields.insert(QStringLiteral("translationDoneToOverlayShowLatencyAverage"),
                  counters.translationDoneToOverlayShowLatencyCount > 0
                      ? counters.translationDoneToOverlayShowLatencyTotal / counters.translationDoneToOverlayShowLatencyCount
                      : -1);
    fields.insert(QStringLiteral("progressiveAppendStartCount"), counters.progressiveAppendStartCount);
    fields.insert(QStringLiteral("progressiveReplaceTailStartCount"), counters.progressiveReplaceTailStartCount);
    fields.insert(QStringLiteral("progressiveSuffixAppendedCount"), counters.progressiveSuffixAppendedCount);
    fields.insert(QStringLiteral("progressiveTailReplacedCount"), counters.progressiveTailReplacedCount);
    fields.insert(QStringLiteral("percentiles"), QStringLiteral("deferred"));
    return fields;
}

void incrementCinematicCounter(const QString &eventName)
{
    CinematicDiagnosticsCounters &counters = cinematicDiagnosticsCounters();
    if (eventName == QStringLiteral("OVERLAY_UNEXPECTED_INITIAL_FOR_EXISTING_UTTERANCE"))
    {
        ++counters.overlayUnexpectedInitialForExistingUtteranceCount;
    }
    else if (eventName == QStringLiteral("OVERLAY_PROGRESSIVE_CLEAR_LABEL_BLOCKED"))
    {
        ++counters.overlayProgressiveClearLabelBlockedCount;
    }
    else if (eventName == QStringLiteral("LIVEGAME_PHASE1B_DUPLICATE_PREVIEW_FINAL_SUBTITLE_UNIT"))
    {
        ++counters.duplicatePreviewFinalSubtitleUnitCount;
    }
    else if (eventName == QStringLiteral("LIVEGAME_PHASE1B_OVERLAY_FULL_REPLACEMENT_FALLBACK"))
    {
        ++counters.overlayFullReplacementFallbackCount;
    }
    else if (eventName == QStringLiteral("LIVEGAME_PHASE1B_SUBTITLE_UNIT_REVISION"))
    {
        ++counters.subtitleUnitRevisionCount;
    }
    else if (eventName == QStringLiteral("OVERLAY_PROGRESSIVE_APPEND_SUFFIX_START"))
    {
        ++counters.progressiveAppendStartCount;
    }
    else if (eventName == QStringLiteral("OVERLAY_PROGRESSIVE_REPLACE_TAIL_START"))
    {
        ++counters.progressiveReplaceTailStartCount;
    }
    else if (eventName == QStringLiteral("OVERLAY_PROGRESSIVE_SUFFIX_APPENDED"))
    {
        ++counters.progressiveSuffixAppendedCount;
    }
    else if (eventName == QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_REPLACED"))
    {
        ++counters.progressiveTailReplacedCount;
    }
}

void addCinematicLatency(qint64 latencyMs)
{
    if (latencyMs < 0)
    {
        return;
    }

    CinematicDiagnosticsCounters &counters = cinematicDiagnosticsCounters();
    ++counters.translationDoneToOverlayShowLatencyCount;
    counters.translationDoneToOverlayShowLatencyLast = latencyMs;
    counters.translationDoneToOverlayShowLatencyTotal += latencyMs;
    counters.translationDoneToOverlayShowLatencyMin =
        counters.translationDoneToOverlayShowLatencyMin < 0 ? latencyMs : qMin(counters.translationDoneToOverlayShowLatencyMin, latencyMs);
    counters.translationDoneToOverlayShowLatencyMax =
        counters.translationDoneToOverlayShowLatencyMax < 0 ? latencyMs : qMax(counters.translationDoneToOverlayShowLatencyMax, latencyMs);
}
}

bool PipelineDiagnostics::enabled()
{
    return continuousSpeechDiagnosticsEnabled();
}

bool PipelineDiagnostics::latencyMarkersEnabled()
{
    return enabled() && qEnvironmentVariableIsSet("LIVEGAME_LATENCY_MARKERS");
}

qint64 PipelineDiagnostics::monotonicMs()
{
    return diagnosticClock().elapsed();
}

QString PipelineDiagnostics::runId()
{
    return diagnosticRunId();
}

QString PipelineDiagnostics::auditDirectory()
{
    return auditDirectoryPath();
}

bool PipelineDiagnostics::continuousSpeechAuditBundleEnabled()
{
    return ::continuousSpeechAuditBundleEnabled();
}

QString PipelineDiagnostics::continuousSpeechAuditDirectory()
{
    return continuousSpeechAuditDirectoryPath();
}

bool PipelineDiagnostics::duplicateTextAuditEnabled()
{
    return duplicateTextAuditEnabledInternal();
}

QString PipelineDiagnostics::duplicateTextAuditDirectory()
{
    return duplicateTextAuditDirectoryPath();
}

QString PipelineDiagnostics::normalizeDuplicateAuditText(const QString &text)
{
    QString normalized = text;
    normalized.replace(QChar(0x00A0), QLatin1Char(' '));
    normalized = normalized.simplified().trimmed();
    normalized.replace(QRegularExpression(QStringLiteral("\\s+([,.;:!?؟،؛])")), QStringLiteral("\\1"));
    normalized.replace(QRegularExpression(QStringLiteral("([,.;:!?؟،؛])(?=\\S)")), QStringLiteral("\\1 "));
    return normalized.simplified().trimmed();
}

QString PipelineDiagnostics::duplicateAuditTextHash(const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha1).toHex());
}

void PipelineDiagnostics::addDuplicateAuditTextFields(QJsonObject *fields,
                                                      const QString &fieldPrefix,
                                                      const QString &text)
{
    if (fields == nullptr)
    {
        return;
    }

    const QString normalized = normalizeDuplicateAuditText(text);
    fields->insert(QStringLiteral("%1_raw_hash").arg(fieldPrefix), duplicateAuditTextHash(text));
    fields->insert(QStringLiteral("%1_normalized_hash").arg(fieldPrefix), duplicateAuditTextHash(normalized));
    fields->insert(QStringLiteral("%1_length").arg(fieldPrefix), text.size());
    fields->insert(QStringLiteral("%1_preview").arg(fieldPrefix), text.left(120));
}

QString PipelineDiagnostics::logDuplicateTextEvent(const QString &eventName, QJsonObject fields)
{
    if (!duplicateTextAuditEnabledInternal())
    {
        return {};
    }

    static qint64 eventCounter = 0;
    const QString eventId = QStringLiteral("%1:%2").arg(diagnosticRunId(), QString::number(++eventCounter));
    fields.insert(QStringLiteral("event"), eventName);
    fields.insert(QStringLiteral("event_id"), eventId);
    fields.insert(QStringLiteral("run_id"), diagnosticRunId());
    fields.insert(QStringLiteral("event_time_ms"), monotonicMs());
    fields.insert(QStringLiteral("monotonic_ms"), monotonicMs());
    fields.insert(QStringLiteral("wall_time_utc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    fields.insert(QStringLiteral("thread_id"),
                  QStringLiteral("0x%1").arg(reinterpret_cast<quintptr>(QThread::currentThreadId()), 0, 16));

    QMutexLocker locker(&diagnosticMutex());
    QFile file(QDir(duplicateTextAuditDirectoryPath()).filePath(QStringLiteral("events.jsonl")));
    if (file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    {
        file.write(QJsonDocument(fields).toJson(QJsonDocument::Compact));
        file.write("\n");
    }
    return eventId;
}

bool PipelineDiagnostics::rememberDuplicateTextKey(const QString &bucket,
                                                   const QString &key,
                                                   QString *previousEventId)
{
    if (!duplicateTextAuditEnabledInternal() || key.trimmed().isEmpty())
    {
        if (previousEventId != nullptr)
        {
            previousEventId->clear();
        }
        return false;
    }

    QMutexLocker locker(&diagnosticMutex());
    const QString scopedKey = QStringLiteral("%1|%2").arg(bucket, key);
    const auto it = duplicateTextAuditKeys().constFind(scopedKey);
    if (it != duplicateTextAuditKeys().constEnd())
    {
        if (previousEventId != nullptr)
        {
            *previousEventId = it.value();
        }
        return true;
    }

    static qint64 keyCounter = 0;
    const QString keyEventId = QStringLiteral("%1:key:%2").arg(diagnosticRunId(), QString::number(++keyCounter));
    duplicateTextAuditKeys().insert(scopedKey, keyEventId);
    if (previousEventId != nullptr)
    {
        previousEventId->clear();
    }
    return false;
}

QString PipelineDiagnostics::logPath()
{
    return diagnosticPath();
}

QString PipelineDiagnostics::markerInputPath()
{
    return QDir(auditDirectoryPath()).filePath(QStringLiteral("latency_markers.in"));
}

void PipelineDiagnostics::logEvent(const QString &eventName, QJsonObject fields)
{
    if (!enabled())
    {
        return;
    }

    fields.insert(QStringLiteral("event"), eventName);
    fields.insert(QStringLiteral("monotonic_ms"), monotonicMs());
    fields.insert(QStringLiteral("wall_time_utc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));

    QMutexLocker locker(&diagnosticMutex());
    QFile file(diagnosticPath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    {
        return;
    }
    file.write(QJsonDocument(fields).toJson(QJsonDocument::Compact));
    file.write("\n");

    if (continuousSpeechAuditBundleEnabled())
    {
        QFile bundleFile(QDir(continuousSpeechAuditDirectoryPath()).filePath(QStringLiteral("events.jsonl")));
        if (bundleFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        {
            bundleFile.write(QJsonDocument(fields).toJson(QJsonDocument::Compact));
            bundleFile.write("\n");
        }
    }
}

void PipelineDiagnostics::recordCinematicDiagnosticEvent(const QString &eventName, QJsonObject fields)
{
    {
        QMutexLocker locker(&diagnosticMutex());
        incrementCinematicCounter(eventName);
    }

    fields.insert(QStringLiteral("run_id"), runId());
    fields.insert(QStringLiteral("monotonic_ms"), monotonicMs());
    fields.insert(QStringLiteral("wall_time_utc"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));

    QJsonObject logFields = fields;
    logFields.insert(QStringLiteral("event"), eventName);
    logInfo(QStringLiteral("Phase1BDiagnostics"),
            QStringLiteral("%1 %2")
                .arg(eventName,
                     QString::fromUtf8(QJsonDocument(logFields).toJson(QJsonDocument::Compact))));
    logEvent(eventName, fields);
}

void PipelineDiagnostics::recordCinematicLatency(const QString &eventName,
                                                 const qint64 latencyMs,
                                                 QJsonObject fields)
{
    {
        QMutexLocker locker(&diagnosticMutex());
        addCinematicLatency(latencyMs);
    }

    fields.insert(QStringLiteral("latencyMs"), latencyMs);
    recordCinematicDiagnosticEvent(eventName, fields);
}

void PipelineDiagnostics::logCinematicDiagnosticSummary(const QString &reason)
{
    QJsonObject fields;
    {
        QMutexLocker locker(&diagnosticMutex());
        fields = cinematicSummaryFields(cinematicDiagnosticsCounters(), reason);
    }
    recordCinematicDiagnosticEvent(QStringLiteral("LIVEGAME_PHASE1B_CINEMATIC_DIAGNOSTIC_SUMMARY"), fields);
}
