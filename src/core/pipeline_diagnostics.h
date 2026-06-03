#pragma once

#include <QJsonObject>
#include <QString>

class PipelineDiagnostics
{
public:
    static bool enabled();
    static bool latencyMarkersEnabled();
    static qint64 monotonicMs();
    static QString runId();
    static QString auditDirectory();
    static bool continuousSpeechAuditBundleEnabled();
    static QString continuousSpeechAuditDirectory();
    static bool duplicateTextAuditEnabled();
    static QString duplicateTextAuditDirectory();
    static QString normalizeDuplicateAuditText(const QString &text);
    static QString duplicateAuditTextHash(const QString &text);
    static void addDuplicateAuditTextFields(QJsonObject *fields,
                                            const QString &fieldPrefix,
                                            const QString &text);
    static QString logDuplicateTextEvent(const QString &eventName, QJsonObject fields = {});
    static bool rememberDuplicateTextKey(const QString &bucket,
                                         const QString &key,
                                         QString *previousEventId = nullptr);
    static QString logPath();
    static QString markerInputPath();
    static void logEvent(const QString &eventName, QJsonObject fields = {});
    static void recordCinematicDiagnosticEvent(const QString &eventName, QJsonObject fields = {});
    static void recordCinematicLatency(const QString &eventName, qint64 latencyMs, QJsonObject fields = {});
    static void logCinematicDiagnosticSummary(const QString &reason = QString());
};
