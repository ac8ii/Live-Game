#include "context/guide_service.h"

#include <QDateTime>
#include <QMetaObject>
#include <QTimer>
#include <QUuid>

#include "core/logging.h"

namespace
{

const QString kUiGuideCategory = QStringLiteral("UiGuide");

UiGuideAnalysisResult captureFailureAnalysisResult(const UiGuideCaptureResult &capture)
{
    UiGuideAnalysisResult result;
    result.requestId = capture.requestId;
    result.gameId = capture.gameId;
    result.gameTitle = capture.gameTitle;
    result.success = false;
    result.error = capture.failureReason.trimmed().isEmpty()
        ? QStringLiteral("capture_failed")
        : QStringLiteral("capture_failed:%1").arg(capture.failureReason.trimmed());
    result.completedAt = QDateTime::currentDateTimeUtc();
    return result;
}

} // namespace

UiGuideService::UiGuideService(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<UiGuideCaptureRequest>();
    qRegisterMetaType<UiGuideCaptureResult>();
    qRegisterMetaType<UiGuideAnalysisRequest>();
    qRegisterMetaType<UiGuideAnalysisResult>();
    qRegisterMetaType<UiGuidePresentationElement>();
    qRegisterMetaType<UiGuidePresentationAction>();
    qRegisterMetaType<UiGuidePresentationModel>();

    m_captureService = new GameWindowCaptureService(this);
    m_requestGuardTimer = new QTimer(this);
    m_requestGuardTimer->setSingleShot(true);
    connect(m_requestGuardTimer, &QTimer::timeout, this, &UiGuideService::handleRequestTimedOut);
    connect(m_captureService,
            &GameWindowCaptureService::captureReady,
            this,
            &UiGuideService::handleCaptureReady);
}

UiGuideService::~UiGuideService()
{
    stop();
}

QString UiGuideService::requestGuide(const UiGuideCaptureRequest &request)
{
    UiGuideCaptureRequest normalized = request;
    normalized.requestId = normalized.requestId.trimmed().isEmpty()
        ? QStringLiteral("ui_guide_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces))
        : normalized.requestId.trimmed();
    m_activeRequestId = normalized.requestId;
    m_activeGameId = normalized.gameId;
    m_activeGameTitle = normalized.gameTitle;
    startRequestGuard(normalized.requestId, 30000);
    emit captureStarted(normalized.requestId);

    if (m_captureService == nullptr)
    {
        UiGuideCaptureResult failed;
        failed.requestId = normalized.requestId;
        failed.gameId = normalized.gameId;
        failed.gameTitle = normalized.gameTitle;
        failed.failureReason = QStringLiteral("capture_service_unavailable");
        emit captureReady(failed);
        emit analysisReady(captureFailureAnalysisResult(failed));
        return normalized.requestId;
    }

    return m_captureService->requestCapture(normalized);
}

bool UiGuideService::isAvailable() const
{
    return !m_apiKey.trimmed().isEmpty();
}

void UiGuideService::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    if (m_client != nullptr)
    {
        emit setApiKeyRequested(m_apiKey);
    }
}

void UiGuideService::setModel(const QString &model)
{
    m_model = model.trimmed().isEmpty() ? activeOpenAiTextModelOrDesired() : model.trimmed();
    if (m_client != nullptr)
    {
        emit setModelRequested(m_model);
    }
}

void UiGuideService::stop()
{
    m_activeRequestId.clear();
    if (m_captureService != nullptr)
    {
        m_captureService->stop();
    }
    if (m_client != nullptr && m_analysisThread.isRunning())
    {
        emit abortAllRequested();
        QMetaObject::invokeMethod(m_client, &UiGuideClient::abortAll, Qt::BlockingQueuedConnection);
    }
    if (m_analysisThread.isRunning())
    {
        m_analysisThread.quit();
        m_analysisThread.wait();
    }
    m_client = nullptr;
    if (m_requestGuardTimer != nullptr)
    {
        m_requestGuardTimer->stop();
    }
}

void UiGuideService::handleCaptureReady(const UiGuideCaptureResult &result)
{
    if (result.requestId != m_activeRequestId)
    {
        logInfo(kUiGuideCategory,
                QStringLiteral("stale_capture_dropped component='UiGuideService' requestId='%1' activeRequestId='%2'")
                    .arg(result.requestId, m_activeRequestId));
        return;
    }

    emit captureReady(result);
    if (!result.success)
    {
        stopRequestGuard(result.requestId);
        emit analysisReady(captureFailureAnalysisResult(result));
        return;
    }

    UiGuideAnalysisRequest analysis;
    analysis.requestId = result.requestId;
    analysis.gameId = result.gameId;
    analysis.gameTitle = result.gameTitle;
    analysis.screenshotPng = result.imagePng;
    analysis.screenshotHash = result.imageHash;
    analysis.visualFingerprint = result.visualFingerprint;
    analysis.model = m_model;

    emit analysisStarted(result.requestId);
    ensureAnalysisWorkerStarted();
    if (m_client == nullptr)
    {
        stopRequestGuard(result.requestId);
        emit analysisReady(captureFailureAnalysisResult(result));
        return;
    }
    emit analysisRequested(analysis);
}

void UiGuideService::handleAnalysisReady(const UiGuideAnalysisResult &result)
{
    if (result.requestId != m_activeRequestId)
    {
        logInfo(kUiGuideCategory,
                QStringLiteral("stale_analysis_dropped component='UiGuideService' requestId='%1' activeRequestId='%2'")
                    .arg(result.requestId, m_activeRequestId));
        return;
    }
    stopRequestGuard(result.requestId);
    emit analysisReady(result);
}

void UiGuideService::handleRequestTimedOut()
{
    const QString requestId = m_activeRequestId.trimmed();
    if (requestId.isEmpty())
    {
        return;
    }
    if (m_client != nullptr)
    {
        emit abortAllRequested();
    }
    emitTerminalFailure(requestId,
                        m_activeGameId,
                        m_activeGameTitle,
                        QStringLiteral("ui_guide_request_timed_out"),
                        true);
}

void UiGuideService::ensureAnalysisWorkerStarted()
{
    if (m_client != nullptr)
    {
        return;
    }

    m_client = new UiGuideClient();
    m_client->moveToThread(&m_analysisThread);
    connect(&m_analysisThread, &QThread::finished, m_client, &QObject::deleteLater);
    connect(m_client, &QObject::destroyed, this, [this]() {
        m_client = nullptr;
    });
    connect(m_client,
            &UiGuideClient::analysisReady,
            this,
            &UiGuideService::handleAnalysisReady,
            Qt::QueuedConnection);
    connect(this,
            &UiGuideService::setApiKeyRequested,
            m_client,
            &UiGuideClient::setApiKey,
            Qt::QueuedConnection);
    connect(this,
            &UiGuideService::setModelRequested,
            m_client,
            &UiGuideClient::setModel,
            Qt::QueuedConnection);
    connect(this,
            &UiGuideService::analysisRequested,
            m_client,
            &UiGuideClient::requestAnalysis,
            Qt::QueuedConnection);
    connect(this,
            &UiGuideService::abortAllRequested,
            m_client,
            &UiGuideClient::abortAll,
            Qt::QueuedConnection);
    m_analysisThread.setObjectName(QStringLiteral("UiGuideAiWorker"));
    m_analysisThread.start();
    emit setApiKeyRequested(m_apiKey);
    emit setModelRequested(m_model);
}

void UiGuideService::startRequestGuard(const QString &requestId, const int timeoutMs)
{
    if (m_requestGuardTimer == nullptr || requestId.trimmed().isEmpty())
    {
        return;
    }
    m_requestGuardTimer->start(qMax(1000, timeoutMs));
}

void UiGuideService::stopRequestGuard(const QString &requestId)
{
    if (requestId.trimmed() != m_activeRequestId || m_requestGuardTimer == nullptr)
    {
        return;
    }
    m_requestGuardTimer->stop();
}

void UiGuideService::emitTerminalFailure(const QString &requestId,
                                         const QString &gameId,
                                         const QString &gameTitle,
                                         const QString &reason,
                                         const bool timedOut)
{
    if (requestId.trimmed() != m_activeRequestId)
    {
        return;
    }
    if (m_requestGuardTimer != nullptr)
    {
        m_requestGuardTimer->stop();
    }
    UiGuideAnalysisResult result;
    result.requestId = requestId.trimmed();
    result.gameId = gameId.trimmed();
    result.gameTitle = gameTitle.trimmed();
    result.success = false;
    result.timedOut = timedOut;
    result.error = reason.trimmed();
    result.completedAt = QDateTime::currentDateTimeUtc();
    emit analysisReady(result);
    m_activeRequestId.clear();
}
