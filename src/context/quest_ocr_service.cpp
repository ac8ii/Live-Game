#include "context/quest_ocr_service.h"

#include <QDateTime>
#include <QUuid>

#include "core/logging.h"

namespace
{

const QString kQuestHelpCategory = QStringLiteral("QuestHelp");

QString ocrPriorityName(const QuestOcrRequestPriority priority)
{
    return priority == QuestOcrRequestPriority::UserInitiated
        ? QStringLiteral("user")
        : QStringLiteral("background");
}

QuestOcrRequestPriority priorityForPurpose(const QuestOcrScanPurpose purpose)
{
    return purpose == QuestOcrScanPurpose::MonitorProbe
        ? QuestOcrRequestPriority::Background
        : QuestOcrRequestPriority::UserInitiated;
}

} // namespace

QuestOcrService::QuestOcrService(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<QuestOcrRequest>();
    qRegisterMetaType<QuestOcrEvidence>();
    qRegisterMetaType<QuestOcrRequestPriority>();
    qRegisterMetaType<QuestOcrLifecycleState>();
}

QuestOcrService::~QuestOcrService()
{
    stop();
}

QString QuestOcrService::requestFreshScan(const QString &gameId,
                                          const QString &gameTitle,
                                          const quintptr windowHandle,
                                          const QRect &windowRect,
                                          const QString &requestId,
                                          const QuestOcrScanPurpose purpose,
                                          const QString &previousVisualFingerprint,
                                          const QString &targetExecutablePath)
{
    QuestOcrRequest request;
    request.requestId = requestId.trimmed().isEmpty()
        ? QUuid::createUuid().toString(QUuid::WithoutBraces)
        : requestId.trimmed();
    request.gameId = gameId.trimmed();
    request.gameTitle = gameTitle.trimmed();
    request.windowHandle = windowHandle;
    request.windowRect = windowRect;
    request.targetExecutablePath = targetExecutablePath.trimmed();
    request.generation = ++m_generationCounter;
    request.purpose = purpose;
    request.priority = priorityForPurpose(purpose);
    request.previousVisualFingerprint = previousVisualFingerprint.trimmed();
    request.enqueuedAtMs = QDateTime::currentMSecsSinceEpoch();

    ensureWorkerStarted();

    if (m_busy)
    {
        queueRequest(request);
        return request.requestId;
    }

    dispatchRequest(request);
    return request.requestId;
}

void QuestOcrService::stop()
{
    m_busy = false;
    m_hasQueuedRequest = false;
    m_activeRequestId.clear();
    m_activePriority = QuestOcrRequestPriority::Background;
    m_generationCounter = 0;

    if (m_workerThread.isRunning())
    {
        m_workerThread.quit();
        m_workerThread.wait();
    }

    m_reader = nullptr;
}

void QuestOcrService::handleEvidence(const QuestOcrEvidence &evidence)
{
    m_busy = false;
    m_activeRequestId.clear();
    m_activePriority = QuestOcrRequestPriority::Background;
    emit freshEvidenceReady(evidence);

    if (!m_hasQueuedRequest)
    {
        return;
    }

    const QuestOcrRequest next = m_queuedRequest;
    m_hasQueuedRequest = false;
    m_queuedRequest = QuestOcrRequest{};
    dispatchRequest(next);
}

void QuestOcrService::ensureWorkerStarted()
{
    if (m_reader != nullptr)
    {
        return;
    }

    m_reader = new QuestOcrReader();
    m_reader->moveToThread(&m_workerThread);

    connect(&m_workerThread, &QThread::finished, m_reader, &QObject::deleteLater);
    connect(m_reader, &QObject::destroyed, this, [this]() {
        m_reader = nullptr;
    });

    connect(this,
            &QuestOcrService::scanRequested,
            m_reader,
            &QuestOcrReader::scan,
            Qt::QueuedConnection);
    connect(m_reader,
            &QuestOcrReader::evidenceReady,
            this,
            &QuestOcrService::handleEvidence,
            Qt::QueuedConnection);

    m_workerThread.setObjectName(QStringLiteral("QuestOcrWorker"));
    m_workerThread.start();
}

void QuestOcrService::dispatchRequest(const QuestOcrRequest &request)
{
    QuestOcrRequest dispatched = request;
    dispatched.dispatchedAtMs = QDateTime::currentMSecsSinceEpoch();
    dispatched.queueWaitMs = dispatched.enqueuedAtMs > 0
        ? qMax<qint64>(0, dispatched.dispatchedAtMs - dispatched.enqueuedAtMs)
        : 0;
    const QString previousActiveRequestId = m_activeRequestId;
    m_busy = true;
    m_activeRequestId = dispatched.requestId;
    m_activePriority = dispatched.priority;
    logInfo(kQuestHelpCategory,
            QStringLiteral("ocr_dispatch component='QuestOcrService' requestId='%1' priority='%2' purpose='%3' queued_ms=%4 active_previous='%5'")
                .arg(dispatched.requestId,
                     ocrPriorityName(dispatched.priority),
                     QString::number(static_cast<int>(dispatched.purpose)),
                     QString::number(dispatched.queueWaitMs),
                     previousActiveRequestId));
    emit scanDispatched(dispatched.requestId,
                        dispatched.priority,
                        dispatched.enqueuedAtMs,
                        dispatched.dispatchedAtMs,
                        dispatched.queueWaitMs);
    emit scanRequested(dispatched);
}

void QuestOcrService::queueRequest(const QuestOcrRequest &request)
{
    if (request.priority == QuestOcrRequestPriority::UserInitiated)
    {
        if (m_hasQueuedRequest)
        {
            logInfo(kQuestHelpCategory,
                    QStringLiteral("ocr_queue_drop component='QuestOcrService' requestId='%1' priority='%2' reason='superseded_by_user_request' replacementRequestId='%3'")
                        .arg(m_queuedRequest.requestId,
                             ocrPriorityName(m_queuedRequest.priority),
                             request.requestId));
            emit scanDropped(m_queuedRequest.requestId,
                             m_queuedRequest.priority,
                             QStringLiteral("superseded_by_user_request"));
        }
        m_queuedRequest = request;
        m_hasQueuedRequest = true;
        logInfo(kQuestHelpCategory,
                QStringLiteral("ocr_queue_high_priority component='QuestOcrService' requestId='%1' activeRequestId='%2' activePriority='%3' queued_ms=0")
                    .arg(request.requestId,
                         m_activeRequestId,
                         ocrPriorityName(m_activePriority)));
        emit scanQueued(request.requestId, request.priority, request.enqueuedAtMs);
        return;
    }

    if (m_hasQueuedRequest && m_queuedRequest.priority == QuestOcrRequestPriority::UserInitiated)
    {
        logInfo(kQuestHelpCategory,
                QStringLiteral("ocr_queue_drop component='QuestOcrService' requestId='%1' priority='background' reason='user_request_waiting' activeRequestId='%2'")
                    .arg(request.requestId, m_queuedRequest.requestId));
        emit scanDropped(request.requestId,
                         request.priority,
                         QStringLiteral("user_request_waiting"));
        return;
    }

    if (m_activePriority == QuestOcrRequestPriority::UserInitiated)
    {
        logInfo(kQuestHelpCategory,
                QStringLiteral("ocr_queue_drop component='QuestOcrService' requestId='%1' priority='background' reason='user_request_running' activeRequestId='%2'")
                    .arg(request.requestId, m_activeRequestId));
        emit scanDropped(request.requestId,
                         request.priority,
                         QStringLiteral("user_request_running"));
        return;
    }

    if (m_hasQueuedRequest)
    {
        logInfo(kQuestHelpCategory,
                QStringLiteral("ocr_queue_drop component='QuestOcrService' requestId='%1' priority='background' reason='background_replaced' replacementRequestId='%2'")
                    .arg(m_queuedRequest.requestId, request.requestId));
        emit scanDropped(m_queuedRequest.requestId,
                         m_queuedRequest.priority,
                         QStringLiteral("background_replaced"));
    }
    m_queuedRequest = request;
    m_hasQueuedRequest = true;
    logInfo(kQuestHelpCategory,
            QStringLiteral("ocr_queue_background component='QuestOcrService' requestId='%1' activeRequestId='%2' activePriority='%3'")
                .arg(request.requestId,
                     m_activeRequestId,
                     ocrPriorityName(m_activePriority)));
    emit scanQueued(request.requestId, request.priority, request.enqueuedAtMs);
}
