#include "core/logging.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringList>

namespace
{

constexpr qint64 kNormalLogRotationBytes = 1'500'000;
constexpr qint64 kAuditLogRotationBytes = 64LL * 1024LL * 1024LL;
constexpr int kAuditRetentionFiles = 4;

bool auditLoggingEnabledInternal()
{
    static const bool enabled = qEnvironmentVariableIsSet("LIVEGAME_AUDIT_LOGS");
    return enabled;
}

bool debugLoggingEnabledInternal()
{
    static const bool enabled = qEnvironmentVariableIsSet("LIVEGAME_DEBUG_LOGS")
        || qEnvironmentVariableIsSet("LIVEGAME_CHAMELEON_TRACE")
        || auditLoggingEnabledInternal();
    return enabled;
}

bool diagnosticsLoggingEnabledInternal()
{
    static const bool enabled = qEnvironmentVariableIsSet("LIVEGAME_DIAGNOSTICS")
        || debugLoggingEnabledInternal()
        || auditLoggingEnabledInternal();
    return enabled;
}

bool shouldWriteInfoLog(const QString &category, const QString &message)
{
    if (!qEnvironmentVariableIsSet("LIVEGAME_VERBOSE_TELEMETRY"))
    {
        static QHash<QString, qint64> lastNoisyLogAtMs;
        static bool rateLimitMarkerWritten = false;
        const bool noisyHighFrequency =
            message.startsWith(QStringLiteral("[AUDIO_FLOW]"))
            || message.startsWith(QStringLiteral("AUDIO_FLOW"))
            || message.startsWith(QStringLiteral("ROLLING_WINDOW_SKIP"))
            || message.contains(QStringLiteral("reason=rolling_insufficient_voice"))
            || message.startsWith(QStringLiteral("SEGMENTER_IDLE_BELOW_THRESHOLD"))
            || message.startsWith(QStringLiteral("SEGMENTER_THRESHOLD_APPROACH"));
        if (noisyHighFrequency)
        {
            const QString key = QStringLiteral("%1:%2").arg(category, message.section(QLatin1Char(' '), 0, 0));
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            const qint64 last = lastNoisyLogAtMs.value(key, 0);
            if (last > 0 && (now - last) < 2000)
            {
                if (!rateLimitMarkerWritten)
                {
                    rateLimitMarkerWritten = true;
                    AppLogger::instance().log(LogSeverity::Info,
                                              QStringLiteral("Logging"),
                                              QStringLiteral("LOG_RATE_LIMIT_APPLIED telemetry=high_frequency_audio"));
                }
                return false;
            }
            lastNoisyLogAtMs.insert(key, now);
        }
    }

    if (diagnosticsLoggingEnabledInternal())
    {
        return true;
    }

    if (category != QStringLiteral("SubtitleTiming"))
    {
        return true;
    }

    static const QStringList noisyPrefixes{
        QStringLiteral("TRANSLATION_"),
        QStringLiteral("[TRANSLATION_"),
        QStringLiteral("OVERLAY_"),
        QStringLiteral("[OVERLAY"),
        QStringLiteral("AR_LATENCY_TRACE"),
        QStringLiteral("TAIL_FIRST_TRACE"),
        QStringLiteral("NON_SPEECH_TRACE"),
        QStringLiteral("OUTPUT_REJECTED"),
        QStringLiteral("NARRATIVE_ENHANCER_STARTED"),
        QStringLiteral("SUBTITLE_"),
        QStringLiteral("[SOURCE_"),
        QStringLiteral("SOURCE_"),
        QStringLiteral("STABILIZER_"),
        QStringLiteral("CONTROLLER_"),
        QStringLiteral("PREVIEW_"),
        QStringLiteral("[PREVIEW_"),
        QStringLiteral("FINAL_"),
        QStringLiteral("[FINAL_"),
        QStringLiteral("REFINEMENT_"),
        QStringLiteral("[ARABIC_QUALITY_WARNING]"),
        QStringLiteral("[CHECK]"),
        QStringLiteral("[POST]"),
        QStringLiteral("[TRACE]")
    };
    for (const QString &prefix : noisyPrefixes)
    {
        if (message.startsWith(prefix))
        {
            return false;
        }
    }

    return true;
}

QString auditRunId()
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

QString severityLabel(const LogSeverity severity)
{
    switch (severity)
    {
    case LogSeverity::Debug:
        return QStringLiteral("DEBUG");
    case LogSeverity::Info:
        return QStringLiteral("INFO");
    case LogSeverity::Warning:
        return QStringLiteral("WARN");
    case LogSeverity::Error:
        return QStringLiteral("ERROR");
    case LogSeverity::Critical:
        return QStringLiteral("CRITICAL");
    }

    return QStringLiteral("INFO");
}

void qtMessageHandler(QtMsgType type, const QMessageLogContext &, const QString &message)
{
    switch (type)
    {
    case QtDebugMsg:
        AppLogger::instance().log(LogSeverity::Debug, QStringLiteral("Qt"), message);
        break;
    case QtInfoMsg:
        AppLogger::instance().log(LogSeverity::Info, QStringLiteral("Qt"), message);
        break;
    case QtWarningMsg:
        AppLogger::instance().log(LogSeverity::Warning, QStringLiteral("Qt"), message);
        break;
    case QtCriticalMsg:
        AppLogger::instance().log(LogSeverity::Error, QStringLiteral("Qt"), message);
        break;
    case QtFatalMsg:
        AppLogger::instance().log(LogSeverity::Critical, QStringLiteral("Qt"), message);
        abort();
    }
}

}

QString LogEntry::formatted() const
{
    return QStringLiteral("%1 [%2] [%3] %4")
        .arg(timestamp.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz")),
             severityLabel(severity),
             category,
             message);
}

AppLogger &AppLogger::instance()
{
    static AppLogger logger;
    return logger;
}

AppLogger::AppLogger()
{
    ensureLogFileReady();
}

AppLogger::~AppLogger()
{
    QMutexLocker locker(&m_mutex);
    if (m_logFile.isOpen())
    {
        m_logFile.flush();
        m_logFile.close();
    }
}

void AppLogger::installQtMessageHandler()
{
    QMutexLocker locker(&m_mutex);
    if (m_qtHandlerInstalled)
    {
        return;
    }

    qInstallMessageHandler(qtMessageHandler);
    m_qtHandlerInstalled = true;
}

void AppLogger::log(const LogSeverity severity, const QString &category, const QString &message)
{
    const LogEntry entry{QDateTime::currentDateTime(), severity, category, message};
    const QString formattedEntry = entry.formatted();

    {
        QMutexLocker locker(&m_mutex);
        ensureLogFileReady();
        writeEntry(formattedEntry);
        if (severity == LogSeverity::Warning
            || severity == LogSeverity::Error
            || severity == LogSeverity::Critical)
        {
            m_logFile.flush();
        }
    }

    emit entryAdded(entry);
}

void AppLogger::ensureLogFileReady()
{
    const QString appDataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir directory(appDataPath);
    const bool auditMode = auditLoggingEnabledInternal();
    const qint64 rotationBytes = auditMode ? kAuditLogRotationBytes : kNormalLogRotationBytes;
    const QString desiredLogFilePath = auditMode
        ? directory.filePath(QStringLiteral("logs/audit/%1/livegame.audit.log").arg(auditRunId()))
        : directory.filePath(QStringLiteral("logs/livegame.log"));

    if (m_logFile.isOpen()
        && m_logFilePath == desiredLogFilePath
        && m_bytesWritten <= rotationBytes)
    {
        return;
    }

    if (m_logFile.isOpen())
    {
        m_logFile.flush();
        m_logFile.close();
    }

    directory.mkpath(QStringLiteral("."));
    directory.mkpath(QStringLiteral("logs"));
    if (auditMode)
    {
        directory.mkpath(QStringLiteral("logs/audit/%1").arg(auditRunId()));
    }

    m_logFilePath = desiredLogFilePath;
    QFileInfo info(m_logFilePath);
    if (info.exists() && info.size() > rotationBytes)
    {
        if (auditMode)
        {
            for (int index = kAuditRetentionFiles; index >= 1; --index)
            {
                const QString from = QStringLiteral("%1.%2").arg(m_logFilePath).arg(index);
                const QString to = QStringLiteral("%1.%2").arg(m_logFilePath).arg(index + 1);
                if (index == kAuditRetentionFiles)
                {
                    QFile::remove(from);
                }
                else if (QFileInfo::exists(from))
                {
                    QFile::remove(to);
                    QFile::rename(from, to);
                }
            }
            QFile::rename(m_logFilePath, QStringLiteral("%1.1").arg(m_logFilePath));
        }
        else
        {
            const QString previousPath = directory.filePath(QStringLiteral("logs/livegame.previous.log"));
            QFile::remove(previousPath);
            QFile::rename(m_logFilePath, previousPath);
        }
    }

    m_logFile.setFileName(m_logFilePath);
    if (!m_logFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    {
        m_bytesWritten = 0;
        return;
    }
    m_bytesWritten = QFileInfo(m_logFilePath).size();

    if (auditMode && !m_auditStartupLogged)
    {
        m_auditStartupLogged = true;
        const LogEntry entry{
            QDateTime::currentDateTime(),
            LogSeverity::Info,
            QStringLiteral("Audit"),
            QStringLiteral("AUDIT_LOG_START run_id=%1 path='%2' rotation_bytes=%3 retention_files=%4 debug_text=1")
                .arg(auditRunId(),
                     m_logFilePath,
                     QString::number(kAuditLogRotationBytes),
                     QString::number(kAuditRetentionFiles))
        };
        const QByteArray bytes = entry.formatted().toUtf8() + '\n';
        m_logFile.write(bytes);
        m_logFile.flush();
        m_bytesWritten += bytes.size();
    }
}

void AppLogger::writeEntry(const QString &formattedEntry)
{
    if (!m_logFile.isOpen())
    {
        return;
    }

    const QByteArray bytes = formattedEntry.toUtf8() + '\n';
    m_logFile.write(bytes);
    m_bytesWritten += bytes.size();
}

void logDebug(const QString &category, const QString &message)
{
    if (!liveGameDebugLoggingEnabled())
    {
        return;
    }

    AppLogger::instance().log(LogSeverity::Debug, category, message);
}

bool liveGameAuditLoggingEnabled()
{
    return auditLoggingEnabledInternal();
}

bool liveGameAuditTextDiagnosticsEnabled()
{
    static const bool enabled = auditLoggingEnabledInternal()
        && qEnvironmentVariableIsSet("LIVEGAME_LOG_TEXT");
    return enabled;
}

bool liveGameDebugLoggingEnabled()
{
    return debugLoggingEnabledInternal();
}

bool liveGameDiagnosticsEnabled()
{
    return diagnosticsLoggingEnabledInternal();
}

void logInfo(const QString &category, const QString &message)
{
    if (!shouldWriteInfoLog(category, message))
    {
        return;
    }

    AppLogger::instance().log(LogSeverity::Info, category, message);
}

void logWarning(const QString &category, const QString &message)
{
    AppLogger::instance().log(LogSeverity::Warning, category, message);
}

void logError(const QString &category, const QString &message)
{
    AppLogger::instance().log(LogSeverity::Error, category, message);
}

void logCritical(const QString &category, const QString &message)
{
    AppLogger::instance().log(LogSeverity::Critical, category, message);
}
