#pragma once

#include <QDateTime>
#include <QFile>
#include <QMutex>
#include <QObject>
#include <QString>

enum class LogSeverity
{
    Debug,
    Info,
    Warning,
    Error,
    Critical
};
Q_DECLARE_METATYPE(LogSeverity)

struct LogEntry
{
    QDateTime timestamp;
    LogSeverity severity = LogSeverity::Info;
    QString category;
    QString message;

    QString formatted() const;
};
Q_DECLARE_METATYPE(LogEntry)

class AppLogger final : public QObject
{
    Q_OBJECT

public:
    static AppLogger &instance();
    ~AppLogger() override;

    void installQtMessageHandler();
    void log(LogSeverity severity, const QString &category, const QString &message);

signals:
    void entryAdded(const LogEntry &entry);

private:
    AppLogger();

    void ensureLogFileReady();
    void writeEntry(const QString &formattedEntry);

    QMutex m_mutex;
    bool m_qtHandlerInstalled = false;
    bool m_auditStartupLogged = false;
    qint64 m_bytesWritten = 0;
    QFile m_logFile;
    QString m_logFilePath;
};

bool liveGameAuditLoggingEnabled();
bool liveGameAuditTextDiagnosticsEnabled();
bool liveGameDebugLoggingEnabled();
bool liveGameDiagnosticsEnabled();
void logDebug(const QString &category, const QString &message);
void logInfo(const QString &category, const QString &message);
void logWarning(const QString &category, const QString &message);
void logError(const QString &category, const QString &message);
void logCritical(const QString &category, const QString &message);
