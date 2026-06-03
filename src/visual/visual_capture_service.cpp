#include "visual/visual_capture_service.h"

#include <QDateTime>
#include <QUuid>

#include "core/logging.h"

namespace
{
const QString kCorCategory = QStringLiteral("COR");
constexpr int kCaptureIntervalMs = 650;
constexpr int kCaptureRetryMs = 900;
}

VisualCaptureService::VisualCaptureService(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<VisualFrame>();
    m_timer.setSingleShot(true);
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &VisualCaptureService::captureTick);
    connect(&m_captureService,
            &GameWindowCaptureService::captureReady,
            this,
            &VisualCaptureService::handleCaptureReady);
}

VisualCaptureService::~VisualCaptureService()
{
    stop();
}

void VisualCaptureService::setTarget(const GameContextSnapshot &snapshot)
{
    const quintptr previousHandle = m_target.targetWindowHandle;
    m_target = snapshot;
    if (previousHandle != m_target.targetWindowHandle)
    {
        m_revision = 0;
        logInfo(kCorCategory,
                QStringLiteral("COR_CAPTURE_WINDOW_CHANGED hwnd=0x%1 game='%2'")
                    .arg(QString::number(m_target.targetWindowHandle, 16), m_target.activeGameDisplayName));
    }
}

bool VisualCaptureService::isRunning() const
{
    return m_running;
}

void VisualCaptureService::start()
{
    if (m_running)
    {
        return;
    }
    m_running = true;
    logInfo(kCorCategory, QStringLiteral("COR_CAPTURE_START"));
    scheduleNextCapture(0);
}

void VisualCaptureService::stop()
{
    if (m_running)
    {
        logInfo(kCorCategory, QStringLiteral("COR_CAPTURE_STOP"));
    }
    m_running = false;
    m_timer.stop();
    m_inFlightRequestId.clear();
    m_captureService.stop();
}

bool VisualCaptureService::hasValidTarget() const
{
    return m_target.targetWindowHandle != 0 && m_target.targetWindowRect.isValid();
}

void VisualCaptureService::scheduleNextCapture(const int delayMs)
{
    if (!m_running)
    {
        return;
    }
    m_timer.start(qMax(0, delayMs));
}

void VisualCaptureService::captureTick()
{
    if (!m_running)
    {
        return;
    }
    if (!hasValidTarget())
    {
        logInfo(kCorCategory, QStringLiteral("COR_CAPTURE_NO_GAME_WINDOW"));
        scheduleNextCapture(kCaptureRetryMs);
        return;
    }
    if (!m_inFlightRequestId.isEmpty())
    {
        scheduleNextCapture(kCaptureIntervalMs);
        return;
    }

    UiGuideCaptureRequest request;
    request.requestId = QStringLiteral("cor_capture_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    request.gameId = m_target.activeGameId;
    request.gameTitle = m_target.activeGameDisplayName;
    request.windowHandle = m_target.targetWindowHandle;
    request.windowRect = m_target.targetWindowRect;
    request.targetExecutablePath = m_target.targetExecutablePath;
    m_inFlightRequestId = m_captureService.requestCapture(request);
}

void VisualCaptureService::handleCaptureReady(const UiGuideCaptureResult &result)
{
    if (result.requestId != m_inFlightRequestId)
    {
        return;
    }
    m_inFlightRequestId.clear();
    if (!m_running)
    {
        return;
    }
    if (!result.success)
    {
        logWarning(kCorCategory,
                   QStringLiteral("COR_CAPTURE_ERROR request=%1 reason=%2")
                       .arg(result.requestId, result.failureReason.trimmed().isEmpty()
                                                ? QStringLiteral("capture_failed")
                                                : result.failureReason));
        scheduleNextCapture(kCaptureRetryMs);
        return;
    }

    VisualFrame frame;
    frame.frameId = result.requestId;
    frame.gameId = result.gameId;
    frame.gameTitle = result.gameTitle;
    frame.windowHandle = m_target.targetWindowHandle;
    frame.windowRect = m_target.targetWindowRect;
    frame.captureRect = result.captureRect;
    frame.image = result.image;
    frame.imageHash = result.imageHash;
    frame.visualFingerprint = result.visualFingerprint;
    frame.capturedAt = result.capturedAt;
    ++m_revision;
    logInfo(kCorCategory,
            QStringLiteral("COR_CAPTURE_FRAME request=%1 frame=%2x%3 hash=%4")
                .arg(frame.frameId,
                     QString::number(frame.image.width()),
                     QString::number(frame.image.height()),
                     frame.imageHash.left(16)));
    emit frameReady(frame);
    scheduleNextCapture(kCaptureIntervalMs);
}

