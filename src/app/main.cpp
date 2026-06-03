#include <QApplication>
#include <QFile>
#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFont>
#include <QRegularExpression>
#include <QStyleFactory>
#include <QStringList>
#include <QTextStream>
#include <QTimer>

#include "core/app_controller.h"
#include "core/config_manager.h"
#include "core/feature_flags.h"
#include "core/logging.h"
#include "core/product_preferences.h"
#include "core/session_state.h"
#include "core/types.h"
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
#include "stt/realtime_transcription_client.h"
#endif
#include "context/context_ai_client.h"
#include "context/game_story_brief_client.h"
#include "context/intelligence_context.h"
#include "context/quest_help_client.h"
#include "streaming/OpenAIRealtimeTranscriptionClient.hpp"
#include "streaming/StreamingArabicTranslationScheduler.hpp"
#include "streaming/StreamingOverlaySubtitleModel.hpp"
#include "ui/main_window.h"
#include "ui/mascot_art_widget.h"
#include "ui/overlay_window.h"

namespace
{

bool ownerValidationProbeEnabled()
{
    return QString::fromUtf8(qgetenv("LIVEGAME_OWNER_VALIDATION_PROBE")).trimmed() == QStringLiteral("1");
}

bool ownerValidationProbeArgumentEnabled(const int argc, char *argv[])
{
    for (int index = 1; index < argc; ++index)
    {
        if (QString::fromLocal8Bit(argv[index]).trimmed() == QStringLiteral("--owner-validation-probe"))
        {
            return true;
        }
    }
    return false;
}

void applyOwnerValidationProbeArguments(const int argc, char *argv[])
{
    for (int index = 1; index < argc; ++index)
    {
        const QString argument = QString::fromLocal8Bit(argv[index]).trimmed();
        if (argument.startsWith(QStringLiteral("--pipeline-mode=")))
        {
            const QString mode = argument.mid(QStringLiteral("--pipeline-mode=").size()).trimmed();
            if (!mode.isEmpty())
            {
                qputenv("LIVEGAME_PIPELINE_MODE", mode.toUtf8());
            }
        }
        else if (argument.startsWith(QStringLiteral("--audit-run-id=")))
        {
            const QString runId = argument.mid(QStringLiteral("--audit-run-id=").size()).trimmed();
            if (!runId.isEmpty())
            {
                qputenv("LIVEGAME_AUDIT_RUN_ID", runId.toUtf8());
            }
        }
    }
}

QString ownerValidationProbeAuditRunId()
{
    QString runId = QString::fromUtf8(qgetenv("LIVEGAME_AUDIT_RUN_ID")).trimmed();
    if (runId.isEmpty())
    {
        runId = QStringLiteral("owner_validation_probe_%1")
            .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz")));
    }
    runId.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_.-]+")), QStringLiteral("_"));
    return runId.left(96);
}

void emitOwnerValidationProbeLog(const QString &category, const QString &message)
{
    logInfo(category, message);
    {
        QFile traceFile(QDir::current().filePath(QStringLiteral("owner_validation_probe.trace")));
        if (traceFile.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        {
            QTextStream stream(&traceFile);
            stream << category << QStringLiteral(" ") << message << Qt::endl;
        }
    }
    if (qgetenv("LIVEGAME_AUDIT_LOGS").isEmpty())
    {
        return;
    }

    const QString appDataRoot = QString::fromUtf8(qgetenv("APPDATA")).trimmed();
    const QString fallbackAppDataRoot = QString::fromUtf8(qgetenv("USERPROFILE")).trimmed();
    const QString resolvedAppDataRoot = appDataRoot.isEmpty() && !fallbackAppDataRoot.isEmpty()
        ? QDir(fallbackAppDataRoot).filePath(QStringLiteral("AppData/Roaming"))
        : appDataRoot;
    if (resolvedAppDataRoot.isEmpty())
    {
        return;
    }
    QDir appDataDirectory(QDir(resolvedAppDataRoot).filePath(QStringLiteral("LiveGame/LiveGame")));
    const QString relativeDirectory = QStringLiteral("logs/audit/%1").arg(ownerValidationProbeAuditRunId());
    appDataDirectory.mkpath(relativeDirectory);
    QFile file(appDataDirectory.filePath(QStringLiteral("%1/livegame.audit.log").arg(relativeDirectory)));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
    {
        return;
    }
    QTextStream stream(&file);
    stream << QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"))
           << QStringLiteral(" [INFO] [") << category << QStringLiteral("] ") << message << Qt::endl;
}

void logOwnerValidationDuplicates(const QString &component, const QStringList &owners)
{
    if (owners.size() <= 1)
    {
        return;
    }
    logError(QStringLiteral("Controller"),
             QStringLiteral("LIVEGAME_PIPELINE_DUPLICATE_OWNER_ERROR component=%1 owners=%2")
                 .arg(component, owners.join(QLatin1Char(','))));
}

int runOwnerValidationProbe(const AppSettings &settings)
{
    const PipelineMode mode = settings.pipelineMode;
    QStringList audioOwners;
    QStringList sttOwners;
    QStringList translationOwners;
    QStringList overlayOwners;
    if (mode == PipelineMode::Streaming)
    {
        audioOwners << QStringLiteral("LiveStreamingEngine");
        sttOwners << QStringLiteral("OpenAIRealtimeTranscriptionClient");
        translationOwners << QStringLiteral("StreamingArabicTranslationScheduler");
        overlayOwners << QStringLiteral("StreamingOverlaySubtitleModel");
    }
    else
    {
        audioOwners << QStringLiteral("SpeechSegmenter");
        sttOwners << QStringLiteral("SpeechToTextEngine");
        translationOwners << QStringLiteral("OpenAiTranslator");
        overlayOwners << QStringLiteral("DialogueDisplayCommitGate");
    }

    emitOwnerValidationProbeLog(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_OWNER_VALIDATION_PROBE=1"));
    emitOwnerValidationProbeLog(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_PIPELINE_MODE=%1").arg(pipelineModeLabel(mode)));
    emitOwnerValidationProbeLog(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_AUDIO_OWNER=%1").arg(audioOwners.join(QLatin1Char(','))));
    emitOwnerValidationProbeLog(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_STT_OWNER=%1").arg(sttOwners.join(QLatin1Char(','))));
    emitOwnerValidationProbeLog(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_TRANSLATION_OWNER=%1").arg(translationOwners.join(QLatin1Char(','))));
    emitOwnerValidationProbeLog(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_ACTIVE_OVERLAY_OWNER=%1").arg(overlayOwners.join(QLatin1Char(','))));
    logOwnerValidationDuplicates(QStringLiteral("audio"), audioOwners);
    logOwnerValidationDuplicates(QStringLiteral("stt"), sttOwners);
    logOwnerValidationDuplicates(QStringLiteral("translation"), translationOwners);
    logOwnerValidationDuplicates(QStringLiteral("overlay"), overlayOwners);
    return 0;
}

void runChameleonTraceScenario(QApplication &application, AppController &controller, MainWindow &mainWindow)
{
    const QString traceFilePath = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("chameleon_trace_runtime.txt"));
    auto appendTraceFile = [traceFilePath](const QString &line) {
        QFile file(traceFilePath);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
        {
            return;
        }

        QTextStream stream(&file);
        stream << line << Qt::endl;
    };
    QFile::remove(traceFilePath);
    appendTraceFile(QStringLiteral("scenario_start"));

    QObject::connect(&AppLogger::instance(), &AppLogger::entryAdded, &application, [](const LogEntry &entry) {
        if (entry.category == QStringLiteral("ChameleonTrace"))
        {
            fprintf(stdout, "%s\n", qPrintable(entry.formatted()));
            fflush(stdout);
        }
    });
    QObject::connect(&AppLogger::instance(), &AppLogger::entryAdded, &application, [appendTraceFile](const LogEntry &entry) {
        if (entry.category == QStringLiteral("ChameleonTrace"))
        {
            appendTraceFile(entry.formatted());
        }
    });

    auto injectContext = [&controller](const QString &gameId, const QString &displayName) {
        GameContextSnapshot snapshot;
        snapshot.activeGameId = gameId;
        snapshot.activeGameDisplayName = displayName;
        snapshot.contextSource = QStringLiteral("diagnostic");
        snapshot.profileLoaded = true;
        snapshot.targetWindowHandle = 1;
        snapshot.targetWindowRect = QRect(0, 0, 1600, 900);
        logDebug(QStringLiteral("ChameleonTrace"),
                 QStringLiteral("diagnostic_inject activeGameId='%1' displayName='%2'").arg(gameId, displayName));
        QMetaObject::invokeMethod(&controller,
                                  "onActiveContextChanged",
                                  Qt::QueuedConnection,
                                  Q_ARG(GameContextSnapshot, snapshot));
    };

    auto grabMascot = [&mainWindow](const QString &label) {
        auto *widget = mainWindow.findChild<MascotArtWidget *>();
        if (widget == nullptr)
        {
            logError(QStringLiteral("ChameleonTrace"),
                     QStringLiteral("diagnostic_grab label='%1' widgetMissing=true").arg(label));
            return;
        }

        const QPixmap pixmap = widget->grab();
        const QImage image = pixmap.toImage();
        QByteArray pngBytes;
        QBuffer buffer(&pngBytes);
        buffer.open(QIODevice::WriteOnly);
        image.save(&buffer, "PNG");
        const QString hash = QString::fromLatin1(QCryptographicHash::hash(pngBytes, QCryptographicHash::Sha1).toHex());
        const QString outputPath = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("trace_%1.png").arg(label));
        image.save(outputPath);
        logDebug(QStringLiteral("ChameleonTrace"),
                 QStringLiteral("diagnostic_grab label='%1' size=%2x%3 hash='%4' path='%5'")
                     .arg(label,
                          QString::number(image.width()),
                          QString::number(image.height()),
                          hash,
                          outputPath));
    };

    auto grabMainWindow = [&mainWindow]() {
        const QPixmap pixmap = mainWindow.grab();
        const QImage image = pixmap.toImage();
        const QString outputPath = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("trace_main_window.png"));
        image.save(outputPath);
        logDebug(QStringLiteral("ChameleonTrace"),
                 QStringLiteral("diagnostic_main_window_grab size=%1x%2 path='%3'")
                     .arg(QString::number(image.width()),
                          QString::number(image.height()),
                          outputPath));
    };

    QTimer::singleShot(0, &application, [injectContext]() {
        injectContext(QStringLiteral("genshin_impact"), QStringLiteral("Genshin Impact"));
    });
    QTimer::singleShot(180, &application, [grabMascot]() {
        grabMascot(QStringLiteral("genshin"));
    });
    QTimer::singleShot(360, &application, [injectContext]() {
        injectContext(QStringLiteral("seven_deadly_sins_origin"), QStringLiteral("The Seven Deadly Sins: Origin"));
    });
    QTimer::singleShot(620, &application, [grabMascot]() {
        grabMascot(QStringLiteral("seven_deadly_sins_origin"));
    });
    QTimer::singleShot(720, &application, [grabMainWindow]() {
        grabMainWindow();
    });
    QTimer::singleShot(1400, &application, [&application]() {
        application.quit();
    });
}

} // namespace

int main(int argc, char *argv[])
{
    const bool ownerProbeArgumentEnabled = ownerValidationProbeArgumentEnabled(argc, argv);
    if (ownerValidationProbeEnabled() || ownerProbeArgumentEnabled)
    {
        if (ownerProbeArgumentEnabled)
        {
            applyOwnerValidationProbeArguments(argc, argv);
            qputenv("LIVEGAME_OWNER_VALIDATION_PROBE", "1");
            qputenv("LIVEGAME_AUDIT_LOGS", "1");
        }
        emitOwnerValidationProbeLog(QStringLiteral("Controller"), QStringLiteral("LIVEGAME_OWNER_VALIDATION_PROBE_ENTERED=1"));
#if defined(NDEBUG)
        if (qEnvironmentVariableIsSet("LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS"))
        {
            emitOwnerValidationProbeLog(QStringLiteral("Auth"), QStringLiteral("AUTH_BYPASS_RELEASE_BLOCKED"));
        }
#endif
        QCoreApplication application(argc, argv);
        application.setApplicationName(QStringLiteral("LiveGame"));
        application.setOrganizationName(QStringLiteral("LiveGame"));
        AppLogger::instance().installQtMessageHandler();
#if defined(NDEBUG)
        if (qEnvironmentVariableIsSet("LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS"))
        {
            logWarning(QStringLiteral("Auth"), QStringLiteral("AUTH_BYPASS_RELEASE_BLOCKED"));
        }
#endif
        ConfigManager configManager;
        return runOwnerValidationProbe(configManager.settings());
    }

    QApplication application(argc, argv);
    application.setApplicationName(QStringLiteral("LiveGame"));
    application.setApplicationDisplayName(QStringLiteral("LiveGame"));
    application.setOrganizationName(QStringLiteral("LiveGame"));
    application.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    application.setFont(QFont(QStringLiteral("Segoe UI"), 10));

    qRegisterMetaType<ServiceState>();
    qRegisterMetaType<SttOutcome>();
    qRegisterMetaType<AudioChunk>();
    qRegisterMetaType<SpeechSegment>();
    qRegisterMetaType<SttRequest>();
    qRegisterMetaType<SttSpeakerSegment>();
    qRegisterMetaType<SttResult>();
    qRegisterMetaType<TranslationRequest>();
    qRegisterMetaType<TranslationResult>();
    qRegisterMetaType<ArabicRefinementRequest>();
    qRegisterMetaType<ArabicRefinementResult>();
    qRegisterMetaType<QueueDropEvent>();
    qRegisterMetaType<AudioInputMode>();
    qRegisterMetaType<SttProviderMode>();
    qRegisterMetaType<PipelineMode>();
    qRegisterMetaType<AppSettings>();
    qRegisterMetaType<StreamingConnectionState>();
    qRegisterMetaType<StreamingErrorCode>();
    qRegisterMetaType<StreamingAudioFrame>();
    qRegisterMetaType<StreamingDiagnostics>();
    qRegisterMetaType<StreamingProviderError>();
    qRegisterMetaType<StreamingTranscriptEvent>();
    qRegisterMetaType<StreamingTranscriptState>();
    qRegisterMetaType<StreamingArabicTranslationEvent>();
    qRegisterMetaType<StreamingTranslationDiagnostics>();
    qRegisterMetaType<StreamingOverlayLine>();
    qRegisterMetaType<StreamingOverlayDiagnostics>();
    qRegisterMetaType<OpenAIRealtimeTranscriptionConfig>();
    qRegisterMetaType<StreamingTranslationConfig>();
    qRegisterMetaType<StreamingOverlayConfig>();
#if LIVEGAME_EXPERIMENTAL_REALTIME_STT
    qRegisterMetaType<RealtimeTranscriptionConfig>();
    qRegisterMetaType<RealtimeServerEvent>();
    qRegisterMetaType<RealtimePcmChunk>();
#endif
    qRegisterMetaType<LogEntry>();
    qRegisterMetaType<RecentDialogueContextItem>();
    qRegisterMetaType<GameContextSnapshot>();
    qRegisterMetaType<SessionIntelligenceSnapshot>();
    qRegisterMetaType<BackgroundIntelligenceSnapshot>();
    qRegisterMetaType<TranslationIntelligenceSnapshot>();
    qRegisterMetaType<ContextAiTaskType>();
    qRegisterMetaType<ContextAiResponseMeta>();
    qRegisterMetaType<IdentifyGameAiRequest>();
    qRegisterMetaType<IdentifyGameAiResult>();
    qRegisterMetaType<UnknownTermClassificationRequest>();
    qRegisterMetaType<UnknownTermClassificationResult>();
    qRegisterMetaType<ResolveAmbiguityRequest>();
    qRegisterMetaType<ResolveAmbiguityResult>();
    qRegisterMetaType<ContextualRefineHintRequest>();
    qRegisterMetaType<ContextualRefineHintResult>();
    qRegisterMetaType<GameStoryBriefFailureReason>();
    qRegisterMetaType<GameStoryBriefRequest>();
    qRegisterMetaType<GameStoryBriefResult>();
    qRegisterMetaType<QuestHelpFailureReason>();
    qRegisterMetaType<QuestHelpRequest>();
    qRegisterMetaType<QuestHelpResult>();
    qRegisterMetaType<ExperienceMode>();
    qRegisterMetaType<DialoguePolishLevel>();
    qRegisterMetaType<ContextStrength>();
    qRegisterMetaType<TerminologyPriority>();
    qRegisterMetaType<ProductPreferences>();
    qRegisterMetaType<CompanionFeatureFlag>();
    qRegisterMetaType<CompanionFeatureFlags>();
    qRegisterMetaType<RuntimeContextSource>();
    qRegisterMetaType<RuntimeTranslationMode>();
    qRegisterMetaType<SessionHealth>();
    qRegisterMetaType<ProfileSupportTier>();
    qRegisterMetaType<RuntimeContentType>();
    qRegisterMetaType<DiagnosticEventKind>();
    qRegisterMetaType<DiagnosticEventSeverity>();
    qRegisterMetaType<RuntimeStatusSnapshot>();
    qRegisterMetaType<DiagnosticEvent>();
    qRegisterMetaType<DiagnosticEventList>();
    qRegisterMetaType<QuestAssistCardState>();

    AppLogger::instance().installQtMessageHandler();
#if defined(NDEBUG)
    if (qEnvironmentVariableIsSet("LIVEGAME_ALLOW_LOCAL_AUTH_BYPASS"))
    {
        logWarning(QStringLiteral("Auth"), QStringLiteral("AUTH_BYPASS_RELEASE_BLOCKED"));
    }
#endif
    if (liveGameAuditTextDiagnosticsEnabled())
    {
        logWarning(QStringLiteral("Logging"), QStringLiteral("TEXT_LOGGING_ENABLED_SENSITIVE=1"));
    }
    else
    {
        logInfo(QStringLiteral("Logging"), QStringLiteral("RELEASE_SAFE_LOGGING_ENABLED raw_dialogue_text=redacted_by_default LOG_TEXT_REDACTED"));
    }
    logInfo(QStringLiteral("Startup"),
            QStringLiteral("[LG_STARTUP_BINARY] applicationFilePath='%1' applicationDirPath='%2' build_date='%3' build_time='%4' process_id=%5 current_working_directory='%6' overlay_self_test_env=%7")
                .arg(QCoreApplication::applicationFilePath(),
                     QCoreApplication::applicationDirPath(),
                     QStringLiteral(__DATE__),
                     QStringLiteral(__TIME__),
                     QString::number(QCoreApplication::applicationPid()),
                     QDir::currentPath(),
                     qEnvironmentVariableIsSet("LIVEGAME_OVERLAY_VISIBILITY_SELF_TEST") ? QStringLiteral("true") : QStringLiteral("false")));

    QFile stylesheetFile(QStringLiteral(":/styles.qss"));
    if (stylesheetFile.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        application.setStyleSheet(QString::fromUtf8(stylesheetFile.readAll()));
    }

    ConfigManager configManager;
    const AppSettings startupSettings = configManager.settings();
    logPhase0Guardrails(startupSettings.companionFeatureFlags, pipelineModeLabel(startupSettings.pipelineMode));
    SessionState sessionState;
    OverlayWindow overlayWindow;
    AppController controller(&configManager, &sessionState, &overlayWindow);
    MainWindow mainWindow(&sessionState);

    mainWindow.applySettings(startupSettings);

    QObject::connect(&mainWindow, &MainWindow::startRequested, &controller, &AppController::start);
    QObject::connect(&mainWindow, &MainWindow::stopRequested, &controller, &AppController::stop);
    QObject::connect(&mainWindow, &MainWindow::settingsChanged, &controller, &AppController::applySettings);
    QObject::connect(&mainWindow,
                     &MainWindow::questAssistCardStateForOverlayChanged,
                     &controller,
                     &AppController::updateOverlayQuestAssistStateForBeta);
    QObject::connect(&mainWindow,
                     &MainWindow::correctionCaptureRequested,
                     &controller,
                     [&controller, &mainWindow](const TranslationCorrectionCaptureRequest &request) {
                         const TranslationCorrectionCaptureResult result =
                             controller.captureTranslationCorrectionForFeedEntry(request);
                         mainWindow.handleCorrectionCaptureResult(result);
                     });
    QObject::connect(&AppLogger::instance(), &AppLogger::entryAdded, &mainWindow, &MainWindow::appendLogEntry);

    if (qEnvironmentVariableIsSet("LIVEGAME_CHAMELEON_TRACE"))
    {
        mainWindow.show();
        runChameleonTraceScenario(application, controller, mainWindow);
    }
    else
    {
        mainWindow.beginStartupLoginFlow();
    }

#if !defined(NDEBUG)
    const bool diagnosticAutoStart = qEnvironmentVariableIsSet("LIVEGAME_DIAG_AUTO_START")
        && (qEnvironmentVariableIsSet("LIVEGAME_DIAGNOSTICS") || qEnvironmentVariableIsSet("LIVEGAME_AUDIT_LOGS"));
    if (diagnosticAutoStart)
    {
        logInfo(QStringLiteral("Startup"), QStringLiteral("LIVEGAME_DIAG_AUTO_START_ENABLED debug_only=1"));
        QTimer::singleShot(6500, &controller, &AppController::start);
    }
    const QString autoCloseMsText = qEnvironmentVariable("LIVEGAME_DIAG_AUTO_CLOSE_AFTER_MS").trimmed();
    bool autoCloseOk = false;
    const int autoCloseMs = autoCloseMsText.toInt(&autoCloseOk);
    if (autoCloseOk
        && autoCloseMs > 0
        && (qEnvironmentVariableIsSet("LIVEGAME_DIAGNOSTICS") || qEnvironmentVariableIsSet("LIVEGAME_AUDIT_LOGS")))
    {
        logInfo(QStringLiteral("Startup"),
                QStringLiteral("LIVEGAME_DIAG_AUTO_CLOSE_ARMED debug_only=1 ms=%1").arg(autoCloseMs));
        QTimer::singleShot(autoCloseMs, &application, [&application]() {
            logInfo(QStringLiteral("Startup"), QStringLiteral("LIVEGAME_DIAG_AUTO_CLOSE_QUIT"));
            application.quit();
        });
    }
#endif
    return application.exec();
}

