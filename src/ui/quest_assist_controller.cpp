#include "ui/quest_assist_controller.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUuid>

#include <initializer_list>

#include "context/quest_help_service.h"
#include "context/quest_ocr_service.h"
#include "core/logging.h"
#include "core/utility.h"
#include "ui/quest_assist_overlay_window.h"

namespace
{

constexpr int kReadyDwellMs = 5600;
constexpr int kLoadingDwellMs = 2600;
constexpr int kEmptyDwellMs = 3600;
constexpr int kToggleDebounceMs = 250;
constexpr int kMissionFreshnessMs = 15 * 60 * 1000;
constexpr int kPostSuccessCooldownMs = 20 * 1000;

QString insufficientQuestInfoText()
{
    return QString::fromUtf8(u8"المعلومات الظاهرة غير كافية لتحديد الخطوة التالية بدقة.");
}

QString questAssistCategory()
{
    return QStringLiteral("QuestAssist");
}

QString triggerName(const QuestAssistController::Trigger trigger)
{
    return trigger == QuestAssistController::Trigger::Hotkey
        ? QStringLiteral("hotkey")
        : QStringLiteral("button");
}

QString reasonName(const QuestAssistController::ShowReason reason)
{
    return reason == QuestAssistController::ShowReason::Hotkey
        ? QStringLiteral("hotkey")
        : QStringLiteral("mission_changed");
}

QString cappedText(QString text, const int maxChars)
{
    text = Utility::normalizeDisplayText(text);
    if (text.size() <= maxChars)
    {
        return text;
    }
    return text.left(qMax(0, maxChars - 1)).trimmed() + QString::fromUtf8(u8"…");
}

QString normalizeSemanticMissionText(QString text)
{
    text = Utility::normalizeDisplayText(text);
    text.replace(QRegularExpression(QStringLiteral("[\\r\\n\\t]+")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("[\\-_=*•·]{2,}")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("[!?،,.;:]{2,}")), QStringLiteral(" "));
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    text = text.trimmed();

    const QStringList rawParts = text.split(QRegularExpression(QStringLiteral("\\s*(?:\\|+|/{2,})\\s*")),
                                            Qt::SkipEmptyParts);
    QStringList parts;
    QStringList seen;
    for (QString part : rawParts)
    {
        part = Utility::normalizeDisplayText(part);
        if (part.size() <= 1)
        {
            continue;
        }
        const QString comparable = Utility::normalizeComparableText(part);
        if (comparable.isEmpty()
            || comparable == QStringLiteral("quest")
            || comparable == QStringLiteral("quests")
            || comparable == QStringLiteral("mission")
            || comparable == QStringLiteral("missions")
            || comparable == QStringLiteral("details")
            || comparable == QStringLiteral("map")
            || comparable == QStringLiteral("reward")
            || comparable == QStringLiteral("rewards")
            || seen.contains(comparable))
        {
            continue;
        }
        seen.append(comparable);
        parts.append(part);
    }

    return parts.isEmpty() ? text : parts.join(QLatin1Char(' '));
}

QString firstNonEmpty(std::initializer_list<QString> values)
{
    for (const QString &value : values)
    {
        const QString normalized = Utility::normalizeDisplayText(value);
        if (!normalized.isEmpty())
        {
            return normalized;
        }
    }
    return {};
}

QString cardStatusName(const QuestAssistCardStatus status)
{
    switch (status)
    {
    case QuestAssistCardStatus::Hidden:
        return QStringLiteral("hidden");
    case QuestAssistCardStatus::Empty:
        return QStringLiteral("empty");
    case QuestAssistCardStatus::Loading:
        return QStringLiteral("loading");
    case QuestAssistCardStatus::Ready:
        return QStringLiteral("ready");
    case QuestAssistCardStatus::Error:
        return QStringLiteral("error");
    }
    return QStringLiteral("empty");
}

QString missionComparableText(const QuestAssistMission &mission)
{
    QStringList parts;
    const QString title = Utility::normalizeDisplayText(mission.translatedTitle.isEmpty()
                                                            ? mission.originalTitle
                                                            : mission.translatedTitle);
    const QString objective = Utility::normalizeDisplayText(mission.translatedObjective.isEmpty()
                                                                ? mission.originalObjective
                                                                : mission.translatedObjective);
    if (!title.isEmpty())
    {
        parts.append(title);
    }
    if (!objective.isEmpty())
    {
        parts.append(objective);
    }
    return parts.join(QLatin1Char('\n'));
}

} // namespace

QuestAssistController::QuestAssistController(QObject *parent)
    : QObject(parent),
      m_overlay(new QuestAssistOverlayWindow(nullptr)),
      m_localizer(this)
{
    m_autoHideTimer.setSingleShot(true);
    connect(&m_autoHideTimer, &QTimer::timeout, this, &QuestAssistController::handleAutoHide);
    connect(&m_localizer,
            &QuestAssistLocalizer::localizedReady,
            this,
            &QuestAssistController::handleLocalizedReady);
    connect(&m_localizer,
            &QuestAssistLocalizer::localizedFailed,
            this,
            &QuestAssistController::handleLocalizedFailed);
    loadPersistentCache();
    logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_BACKGROUND_OCR_BLOCKED reason='controller_has_no_background_ocr_path'"));
}

QuestAssistController::~QuestAssistController()
{
    beginShutdown();
    if (m_overlay != nullptr)
    {
        m_overlay->hideQuestCard(false);
        delete m_overlay;
        m_overlay = nullptr;
    }
}

void QuestAssistController::setTargetWindow(const quintptr hwnd, const QRect &rect, const QString &gameId)
{
    if (m_shuttingDown)
    {
        return;
    }
    m_targetWindowHandle = hwnd;
    m_targetWindowRect = rect;
    if (!gameId.trimmed().isEmpty())
    {
        m_targetGameId = gameId.trimmed();
    }
    refreshOverlayTarget();
}

void QuestAssistController::setServices(QuestOcrService *ocrService, QuestHelpService *helpService)
{
    if (m_ocrService == ocrService && m_helpService == helpService)
    {
        return;
    }

    if (m_ocrService != nullptr)
    {
        disconnect(m_ocrService, nullptr, this, nullptr);
    }
    if (m_helpService != nullptr)
    {
        disconnect(m_helpService, nullptr, this, nullptr);
    }

    m_ocrService = ocrService;
    m_helpService = helpService;

    if (m_ocrService != nullptr)
    {
        connect(m_ocrService,
                &QuestOcrService::freshEvidenceReady,
                this,
                &QuestAssistController::handleOcrEvidence);
    }
    if (m_helpService != nullptr)
    {
        connect(m_helpService,
                &QuestHelpService::questHelpReady,
                this,
                &QuestAssistController::handleQuestHelpResult);
    }
}

void QuestAssistController::setTargetContext(const QString &gameId,
                                             const QString &gameTitle,
                                             const quintptr hwnd,
                                             const QRect &rect,
                                             const QString &targetExecutablePath,
                                             const QStringList &contextLines,
                                             const bool liveCaptureAvailable)
{
    const QString previousGameId = m_targetGameId;
    setTargetWindow(hwnd, rect, gameId);
    m_targetGameId = gameId.trimmed();
    m_targetGameTitle = gameTitle.trimmed();
    m_targetExecutablePath = targetExecutablePath.trimmed();
    m_targetContextLines = contextLines;
    m_liveCaptureAvailable = liveCaptureAvailable;
    if (!previousGameId.isEmpty()
        && !m_targetGameId.isEmpty()
        && previousGameId.compare(m_targetGameId, Qt::CaseInsensitive) != 0)
    {
        m_currentRenderedHash.clear();
        m_currentCacheKey.clear();
        m_lastSuccessAtMs = 0;
    }
}

void QuestAssistController::setSubtitleOverlayActive(const bool active)
{
    if (m_shuttingDown || m_subtitleOverlayActive == active)
    {
        return;
    }
    m_subtitleOverlayActive = active;
    if (m_overlay != nullptr)
    {
        m_overlay->setSubtitleOverlayActive(active);
    }
    if (active)
    {
        logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_SUBTITLE_OVERLAY_ACTIVE policy='safe_top_left_geometry'"));
    }
    refreshOverlayTarget();
}

void QuestAssistController::toggleFromHotkey()
{
    toggleQuestAssist(Trigger::Hotkey);
}

void QuestAssistController::toggleQuestAssist(const Trigger trigger)
{
    if (m_shuttingDown)
    {
        return;
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - m_lastToggleAtMs < kToggleDebounceMs)
    {
        return;
    }
    m_lastToggleAtMs = now;

    if (m_visible)
    {
        hideNow(triggerName(trigger));
        return;
    }

    if (inPostSuccessCooldown() && !m_currentCacheKey.isEmpty() && showCachedCardForHash(m_currentCacheKey, QStringLiteral("post_success_cooldown")))
    {
        return;
    }

    if (!m_currentCacheKey.isEmpty() && showCachedCardForHash(m_currentCacheKey, QStringLiteral("current_cached_card")))
    {
        return;
    }

    requestQuestExplanation(trigger);
}

void QuestAssistController::requestQuestExplanation(const Trigger trigger)
{
    if (m_shuttingDown)
    {
        return;
    }

    if (!m_pendingCaptureRequestId.isEmpty() || !m_pendingAnalysisRequestId.isEmpty())
    {
        logInfo(questAssistCategory(),
                QStringLiteral("QUEST_ASSIST_REQUEST_SKIPPED_IN_FLIGHT trigger='%1' captureRequestId='%2' analysisRequestId='%3'")
                    .arg(triggerName(trigger), m_pendingCaptureRequestId, m_pendingAnalysisRequestId));
        if (!m_visible)
        {
            showLoadingForRequest(!m_pendingCaptureRequestId.isEmpty() ? m_pendingCaptureRequestId : m_pendingAnalysisRequestId,
                                  QString::fromUtf8(u8"جاري فهم المهمة..."));
        }
        return;
    }

    if (inPostSuccessCooldown() && !m_currentCacheKey.isEmpty() && showCachedCardForHash(m_currentCacheKey, QStringLiteral("post_success_cooldown")))
    {
        return;
    }

    startSingleCapture(trigger);
}

void QuestAssistController::hideNow(const QString &reason)
{
    m_autoHideTimer.stop();
    m_visible = false;
    m_runtimeState = RuntimeState::Hidden;
    QuestAssistCardState hiddenState;
    hiddenState.status = QuestAssistCardStatus::Hidden;
    hiddenState.visible = false;
    hiddenState.activeGameId = m_targetGameId;
    hiddenState.activeGameTitle = m_targetGameTitle;
    hiddenState.missionHash = m_currentRenderedHash;
    hiddenState.lastUpdatedAt = QDateTime::currentDateTimeUtc();
    emit cardStateChanged(hiddenState);
    if (m_overlay != nullptr)
    {
        m_overlay->hideQuestCard(!m_shuttingDown);
    }
    if (!m_shuttingDown)
    {
        logInfo(questAssistCategory(),
                QStringLiteral("QUEST_ASSIST_CARD_HIDE reason='%1' hash='%2'")
                    .arg(reason.trimmed(), m_currentRenderedHash.left(16)));
    }
}

void QuestAssistController::updateSafeMission(const QuestAssistMission &mission)
{
    if (m_shuttingDown)
    {
        return;
    }

    QuestAssistMission normalized = mission;
    normalized.originalTitle = Utility::normalizeDisplayText(normalized.originalTitle);
    normalized.originalObjective = Utility::normalizeDisplayText(normalized.originalObjective);
    normalized.translatedTitle = Utility::normalizeDisplayText(normalized.translatedTitle);
    normalized.translatedObjective = Utility::normalizeDisplayText(normalized.translatedObjective);
    normalized.nextStep = Utility::normalizeDisplayText(normalized.nextStep);
    normalized.hint = Utility::normalizeDisplayText(normalized.hint);
    normalized.source = normalized.source.trimmed().isEmpty()
        ? QStringLiteral("safe_source")
        : normalized.source.trimmed();
    normalized.timestamp = normalized.timestamp.isValid()
        ? normalized.timestamp
        : QDateTime::currentDateTimeUtc();
    normalized.isFresh = true;
    normalized.missionHash = normalized.missionHash.trimmed().isEmpty()
        ? normalizedMissionHash(normalized)
        : normalized.missionHash.trimmed();

    if (normalized.missionHash.isEmpty())
    {
        logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_MISSION_CHANGE_IGNORED_NO_SAFE_SOURCE reason='empty_title_objective'"));
        return;
    }
    if (normalized.isExpensiveRead)
    {
        logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_MISSION_CHANGE_IGNORED_NO_SAFE_SOURCE reason='expensive_read_source'"));
        return;
    }

    m_mission = normalized;
    updateSafeSource(sourceFromMission(m_mission));
}

void QuestAssistController::updateSafeSource(const QuestAssistSourceText &source)
{
    if (m_shuttingDown)
    {
        return;
    }

    QuestAssistSourceText normalized = source;
    normalized.missionTitle = Utility::normalizeDisplayText(normalized.missionTitle);
    normalized.objective = Utility::normalizeDisplayText(normalized.objective);
    normalized.nextStep = Utility::normalizeDisplayText(normalized.nextStep);
    normalized.hint = Utility::normalizeDisplayText(normalized.hint);
    normalized.sourceTag = normalized.sourceTag.trimmed().isEmpty()
        ? QStringLiteral("safe_source")
        : normalized.sourceTag.trimmed();
    normalized.gameId = normalized.gameId.trimmed().isEmpty() ? m_targetGameId : normalized.gameId.trimmed();
    normalized.locale = normalized.locale.trimmed().isEmpty() ? QStringLiteral("ar") : normalized.locale.trimmed();
    normalized.observedAt = normalized.observedAt.isValid()
        ? normalized.observedAt
        : QDateTime::currentDateTimeUtc();

    const QString fingerprint = m_localizer.fingerprintFor(normalized);
    if (fingerprint.isEmpty())
    {
        logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_MISSION_CHANGE_IGNORED_NO_SAFE_SOURCE reason='empty_localize_source'"));
        return;
    }

    const bool changed = fingerprint.compare(m_lastSourceFingerprint, Qt::CaseInsensitive) != 0;
    m_sourceText = normalized;
    m_hasSource = true;
    m_lastSourceFingerprint = fingerprint;
    m_mission.missionHash = fingerprint;
    m_mission.timestamp = normalized.observedAt;
    m_mission.source = normalized.sourceTag;

    logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_SAFE_CACHE_USED source='%1' hash='%2' changed=%3")
                                   .arg(normalized.sourceTag,
                                        fingerprint.left(16),
                                        changed ? QStringLiteral("true") : QStringLiteral("false")));
    if (!changed && m_hasLocalizedText)
    {
        return;
    }

    if (const std::optional<QuestAssistLocalizedText> hit = m_localizer.cached(fingerprint))
    {
        m_localizedText = *hit;
        m_hasLocalizedText = true;
        if (m_visible)
        {
            showReady(ShowReason::MissionChanged);
        }
        return;
    }

    m_hasLocalizedText = false;
    logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_MISSION_CHANGED_SAFE_SOURCE source='%1' hash='%2'")
                                   .arg(normalized.sourceTag, fingerprint.left(16)));
    m_localizer.requestSingleShot(normalized);
}

void QuestAssistController::clearMissionSource(const QString &reason)
{
    m_mission = QuestAssistMission{};
    m_sourceText = QuestAssistSourceText{};
    m_localizedText = QuestAssistLocalizedText{};
    m_lastSourceFingerprint.clear();
    m_hasSource = false;
    m_hasLocalizedText = false;
    logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_MISSION_SOURCE_CLEARED reason='%1'").arg(reason.trimmed()));
}

void QuestAssistController::beginShutdown()
{
    if (m_shuttingDown)
    {
        return;
    }
    m_shuttingDown = true;
    m_autoHideTimer.stop();
    m_localizer.beginShutdown();
    if (m_overlay != nullptr)
    {
        m_overlay->hideQuestCard(false);
    }
}

bool QuestAssistController::isVisible() const
{
    return m_visible;
}

bool QuestAssistController::inPostSuccessCooldown() const
{
    return m_lastSuccessAtMs > 0
        && QDateTime::currentMSecsSinceEpoch() - m_lastSuccessAtMs <= kPostSuccessCooldownMs;
}

bool QuestAssistController::showCachedCardForHash(const QString &cacheKey, const QString &source)
{
    const QString normalizedKey = cacheKey.trimmed();
    if (normalizedKey.isEmpty())
    {
        return false;
    }

    const auto it = m_resultCache.constFind(normalizedKey);
    if (it == m_resultCache.cend())
    {
        return false;
    }

    logInfo(questAssistCategory(),
            QStringLiteral("QUEST_ASSIST_CACHE_HIT cacheKey='%1' hash='%2' source='%3'")
                .arg(normalizedKey.left(24), it->missionHash.left(16), source));
    if (m_visible && !it->missionHash.isEmpty() && it->missionHash == m_currentRenderedHash)
    {
        return true;
    }

    QuestAssistCardState cached = it.value();
    cached.visible = true;
    cached.status = QuestAssistCardStatus::Ready;
    m_runtimeState = RuntimeState::ShowingCached;
    showState(cached, kReadyDwellMs, source);
    return true;
}

void QuestAssistController::startSingleCapture(const Trigger trigger, const bool retry, const QString &retryReason)
{
    if (m_ocrService == nullptr)
    {
        showError(QString::fromUtf8(u8"خدمة قراءة الشاشة غير متاحة حالياً."));
        return;
    }
    if (m_helpService == nullptr || !m_helpService->isAvailable())
    {
        showError(QString::fromUtf8(u8"خدمة فهم المهمة غير متاحة حالياً."));
        return;
    }
    if (!m_liveCaptureAvailable && m_targetWindowHandle == 0 && m_targetExecutablePath.isEmpty())
    {
        showError(QString::fromUtf8(u8"افتح نافذة اللعبة أو شاشة المهمة ثم اضغط F8."));
        return;
    }

    const QString requestId = QStringLiteral("quest_assist_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_pendingCaptureRequestId = requestId;
    m_pendingAnalysisRequestId.clear();
    m_pendingMissionHash.clear();
    m_pendingCacheKey.clear();
    m_captureRetryUsed = retry;
    m_runtimeState = RuntimeState::Capturing;

    logInfo(questAssistCategory(),
            QStringLiteral("QUEST_ASSIST_REQUEST_START requestId='%1' trigger='%2' retry=%3 reason='%4'")
                .arg(requestId,
                     triggerName(trigger),
                     retry ? QStringLiteral("true") : QStringLiteral("false"),
                     retryReason.trimmed()));
    logInfo(questAssistCategory(),
            QStringLiteral("QUEST_ASSIST_CAPTURE_START requestId='%1' gameId='%2' hwnd='0x%3'")
                .arg(requestId,
                     m_targetGameId,
                     QString::number(m_targetWindowHandle, 16)));
    showLoadingForRequest(requestId, QString::fromUtf8(u8"جاري قراءة المهمة..."));

    const QString startedRequestId = m_ocrService->requestFreshScan(m_targetGameId,
                                                                    m_targetGameTitle,
                                                                    m_targetWindowHandle,
                                                                    m_targetWindowRect,
                                                                    requestId,
                                                                    QuestOcrScanPurpose::InitialSemanticCapture,
                                                                    QString(),
                                                                    m_targetExecutablePath);
    if (startedRequestId.trimmed().isEmpty())
    {
        m_pendingCaptureRequestId.clear();
        m_captureRetryUsed = false;
        showError(QString::fromUtf8(u8"تعذر بدء قراءة المهمة."), requestId);
    }
}

void QuestAssistController::handleOcrEvidence(const QuestOcrEvidence &evidence)
{
    const QString requestId = evidence.requestId.trimmed();
    if (requestId.isEmpty() || requestId != m_pendingCaptureRequestId)
    {
        return;
    }

    m_pendingCaptureRequestId.clear();
    logInfo(questAssistCategory(),
            QStringLiteral("QUEST_ASSIST_CAPTURE_DONE requestId='%1' gameId='%2' valid=%3 reason='%4'")
                .arg(requestId,
                     evidence.gameId,
                     evidence.valid ? QStringLiteral("true") : QStringLiteral("false"),
                     evidence.rejectionReason));

    const bool forwardableImage = !evidence.questScreenImagePng.isEmpty()
        && !evidence.questScreenImageHash.trimmed().isEmpty()
        && evidence.captureRect.isValid();
    if (!m_visible)
    {
        m_captureRetryUsed = false;
        return;
    }
    if (!evidence.valid && !forwardableImage)
    {
        const QString reason = evidence.rejectionReason.trimmed();
        const bool captureFailure = reason.startsWith(QStringLiteral("capture"), Qt::CaseInsensitive)
            || reason.contains(QStringLiteral("frame"), Qt::CaseInsensitive);
        if (!m_captureRetryUsed && captureFailure)
        {
            startSingleCapture(Trigger::Hotkey, true, reason);
            return;
        }
        m_captureRetryUsed = false;
        showError(insufficientQuestInfoText(), requestId);
        return;
    }

    m_captureRetryUsed = false;
    const QString semanticText = semanticMissionTextFromEvidence(evidence);
    const QString missionHash = semanticMissionHash(semanticText);
    const QString cacheKey = cacheKeyForMissionHash(missionHash);
    if (!cacheKey.isEmpty() && showCachedCardForHash(cacheKey, QStringLiteral("ocr_semantic_hash")))
    {
        m_pendingMissionHash.clear();
        m_pendingCacheKey.clear();
        return;
    }

    logInfo(questAssistCategory(),
            QStringLiteral("QUEST_ASSIST_CACHE_MISS requestId='%1' gameId='%2' hash='%3'")
                .arg(requestId, evidence.gameId, missionHash.left(16)));
    if (m_helpService == nullptr)
    {
        showError(QString::fromUtf8(u8"خدمة فهم المهمة غير متاحة حالياً."), requestId, missionHash);
        return;
    }

    m_pendingMissionHash = missionHash;
    m_pendingCacheKey = cacheKey;
    m_pendingAnalysisRequestId = m_helpService->requestQuestHelp(evidence, m_targetContextLines).trimmed();
    if (m_pendingAnalysisRequestId.isEmpty())
    {
        showError(QString::fromUtf8(u8"تعذر بدء تحليل المهمة."), requestId, missionHash);
        return;
    }

    m_runtimeState = RuntimeState::Analyzing;
    showLoadingForRequest(m_pendingAnalysisRequestId, QString::fromUtf8(u8"جاري فهم المهمة..."));
    logInfo(questAssistCategory(),
            QStringLiteral("QUEST_ASSIST_TRANSLATION_START requestId='%1' gameId='%2' hash='%3'")
                .arg(m_pendingAnalysisRequestId, evidence.gameId, missionHash.left(16)));
}

void QuestAssistController::handleQuestHelpResult(const QuestHelpResult &result)
{
    if (result.requestId.trimmed().isEmpty() || result.requestId != m_pendingAnalysisRequestId)
    {
        return;
    }

    const QString requestId = m_pendingAnalysisRequestId;
    m_pendingAnalysisRequestId.clear();
    logInfo(questAssistCategory(),
            QStringLiteral("QUEST_ASSIST_TRANSLATION_DONE requestId='%1' gameId='%2' success=%3")
                .arg(requestId,
                     result.gameId,
                     result.success ? QStringLiteral("true") : QStringLiteral("false")));

    if (!result.success)
    {
        m_pendingMissionHash.clear();
        m_pendingCacheKey.clear();
        showError(result.failureReason == QuestHelpFailureReason::MissingApiKey
                      ? QString::fromUtf8(u8"أضف مفتاح OpenAI قبل استخدام مساعد المهمة.")
                      : insufficientQuestInfoText(),
                  requestId);
        return;
    }

    QString missionHash = m_pendingMissionHash;
    if (missionHash.isEmpty())
    {
        missionHash = semanticMissionHash(semanticMissionTextFromResult(result));
    }
    const QString cacheKey = m_pendingCacheKey.isEmpty()
        ? cacheKeyForMissionHash(missionHash)
        : m_pendingCacheKey;
    m_pendingMissionHash.clear();
    m_pendingCacheKey.clear();

    if (!missionHash.isEmpty() && missionHash == m_currentRenderedHash)
    {
        m_lastSuccessAtMs = QDateTime::currentMSecsSinceEpoch();
        if (!cacheKey.isEmpty() && !m_resultCache.contains(cacheKey))
        {
            rememberCachedCard(cacheKey, cardStateFromResult(result, missionHash, cacheKey));
        }
        return;
    }

    QuestAssistCardState state = cardStateFromResult(result, missionHash, cacheKey);
    rememberCachedCard(cacheKey, state);
    m_currentCacheKey = cacheKey;
    m_lastSuccessAtMs = QDateTime::currentMSecsSinceEpoch();
    if (!m_visible)
    {
        return;
    }
    m_runtimeState = RuntimeState::ShowingResult;
    showState(state, kReadyDwellMs, QStringLiteral("analysis_result"));
}

void QuestAssistController::handleAutoHide()
{
    if (m_shuttingDown)
    {
        return;
    }
    logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_AUTO_HIDE_FIRED"));
    hideNow(QStringLiteral("auto_hide"));
}

void QuestAssistController::handleLocalizedReady(const QuestAssistLocalizedText &localized)
{
    if (m_shuttingDown)
    {
        return;
    }
    if (!m_lastSourceFingerprint.isEmpty()
        && localized.fingerprint.compare(m_lastSourceFingerprint, Qt::CaseInsensitive) != 0)
    {
        logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_LOCALIZE_READY_IGNORED reason='stale_fingerprint' hash='%1'")
                                       .arg(localized.fingerprint.left(16)));
        return;
    }

    m_localizedText = localized;
    m_hasLocalizedText = true;
    if (m_visible)
    {
        showReady(ShowReason::MissionChanged);
    }
}

void QuestAssistController::handleLocalizedFailed(const QString &fingerprint,
                                                  const QuestAssistLocalizeError error,
                                                  const QString &message)
{
    if (m_shuttingDown || error == QuestAssistLocalizeError::BusyDuplicate)
    {
        return;
    }
    logWarning(questAssistCategory(),
               QStringLiteral("QUEST_ASSIST_LOCALIZE_FAILED hash='%1' error=%2 message='%3'")
                   .arg(fingerprint.left(16),
                        QString::number(static_cast<int>(error)),
                        message));
    if (m_visible)
    {
        showEmpty(ShowReason::MissionChanged);
    }
}

void QuestAssistController::showReady(const ShowReason reason)
{
    if (m_shuttingDown || !m_hasLocalizedText)
    {
        return;
    }
    QuestAssistCardState state = cardStateForMission();
    state.status = QuestAssistCardStatus::Ready;
    state.visible = true;
    state.statusText.clear();
    showState(state, kReadyDwellMs, reasonName(reason));
}

void QuestAssistController::showLoading(const ShowReason reason)
{
    QuestAssistCardState state;
    state.status = QuestAssistCardStatus::Loading;
    state.visible = true;
    state.activeGameId = m_targetGameId;
    state.missionHash = m_lastSourceFingerprint;
    state.statusText = QString::fromUtf8(u8"جاري تجهيز المهمة...");
    state.requestId = QStringLiteral("quest_assist_loading_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    showState(state, kLoadingDwellMs, reasonName(reason));
}

void QuestAssistController::showLoadingForRequest(const QString &requestId, const QString &statusText)
{
    QuestAssistCardState state;
    state.status = QuestAssistCardStatus::Loading;
    state.visible = true;
    state.activeGameId = m_targetGameId;
    state.activeGameTitle = m_targetGameTitle;
    state.requestId = requestId.trimmed();
    state.statusText = Utility::normalizeDisplayText(statusText).isEmpty()
        ? QString::fromUtf8(u8"جاري فهم المهمة...")
        : statusText;
    showState(state, kLoadingDwellMs, QStringLiteral("request_loading"));
}

void QuestAssistController::showEmpty(const ShowReason reason)
{
    QuestAssistCardState state;
    state.status = QuestAssistCardStatus::Empty;
    state.visible = true;
    state.activeGameId = m_targetGameId;
    state.statusText = QString::fromUtf8(u8"لا توجد مهمة واضحة حالياً");
    state.requestId = QStringLiteral("quest_assist_empty_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    showState(state, kEmptyDwellMs, reasonName(reason));
}

void QuestAssistController::showError(const QString &message, const QString &requestId, const QString &missionHash)
{
    QuestAssistCardState state;
    state.status = QuestAssistCardStatus::Error;
    state.visible = true;
    state.activeGameId = m_targetGameId;
    state.activeGameTitle = m_targetGameTitle;
    state.requestId = requestId.trimmed().isEmpty()
        ? QStringLiteral("quest_assist_error_%1").arg(QUuid::createUuid().toString(QUuid::WithoutBraces))
        : requestId.trimmed();
    state.missionHash = missionHash.trimmed();
    state.statusText = Utility::normalizeDisplayText(message).isEmpty()
        ? insufficientQuestInfoText()
        : message;
    m_runtimeState = RuntimeState::Error;
    showState(state, kEmptyDwellMs, QStringLiteral("error"));
}

void QuestAssistController::showState(const QuestAssistCardState &state, const int dwellMs, const QString &reason)
{
    if (m_shuttingDown || m_overlay == nullptr)
    {
        return;
    }
    QuestAssistCardState displayState = state;
    displayState.title = cappedText(displayState.title, 90);
    displayState.objective = cappedText(displayState.objective, 150);
    displayState.nextStep = cappedText(displayState.nextStep, 110);
    displayState.destinationOrTarget = cappedText(displayState.destinationOrTarget, 110);
    displayState.hint = cappedText(displayState.hint, 110);
    displayState.translatedMissionText = cappedText(displayState.translatedMissionText, 90);
    displayState.translatedObjectiveText = cappedText(displayState.translatedObjectiveText, 150);
    displayState.originalQuestTitle = cappedText(displayState.originalQuestTitle, 90);
    displayState.visibleSourceSummary = cappedText(displayState.visibleSourceSummary, 150);
    displayState.statusText = cappedText(displayState.statusText, 80);

    if (displayState.status == QuestAssistCardStatus::Ready
        && m_visible
        && !displayState.missionHash.isEmpty()
        && displayState.missionHash == m_currentRenderedHash)
    {
        return;
    }

    refreshOverlayTarget();
    m_visible = true;
    m_overlay->showQuestCard(displayState);
    emit cardStateChanged(displayState);
    m_lastShownMissionHash = displayState.missionHash;
    if (displayState.status == QuestAssistCardStatus::Ready)
    {
        m_currentRenderedHash = displayState.missionHash;
    }
    if (m_subtitleOverlayActive)
    {
        logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_SAFE_GEOMETRY_SELECTED reason='subtitle_overlay_active'"));
    }
    else
    {
        logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_SAFE_GEOMETRY_SELECTED reason='default_top_left'"));
    }
    logInfo(questAssistCategory(),
            QStringLiteral("QUEST_ASSIST_CARD_SHOW requestId='%1' gameId='%2' hash='%3' status='%4' reason='%5'")
                .arg(displayState.requestId,
                     displayState.activeGameId,
                     displayState.missionHash.left(16),
                     cardStatusName(displayState.status),
                     reason));
    Q_UNUSED(dwellMs);
}

void QuestAssistController::scheduleAutoHide(const int dwellMs, const QString &reason)
{
    if (m_shuttingDown)
    {
        return;
    }
    m_autoHideTimer.start(qMax(1000, dwellMs));
    logInfo(questAssistCategory(), QStringLiteral("QUEST_ASSIST_AUTO_HIDE_SCHEDULED ms=%1 reason='%2'")
                                   .arg(QString::number(qMax(1000, dwellMs)), reason));
}

void QuestAssistController::refreshOverlayTarget()
{
    if (m_overlay == nullptr)
    {
        return;
    }
    m_overlay->setSubtitleOverlayActive(m_subtitleOverlayActive);
    m_overlay->setTargetWindow(m_targetWindowHandle, m_targetWindowRect);
}

QuestAssistCardState QuestAssistController::cardStateForMission() const
{
    QuestAssistCardState state;
    state.status = QuestAssistCardStatus::Ready;
    state.visible = true;
    state.activeGameId = m_targetGameId;
    state.requestId = QStringLiteral("quest_assist_safe_%1")
        .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    state.missionHash = m_localizedText.fingerprint;
    state.title = m_localizedText.missionTitleArabic;
    state.objective = m_localizedText.objectiveArabic;
    state.nextStep = m_localizedText.nextStepArabic;
    state.hint = m_localizedText.hintArabic;
    state.originalQuestTitle = QString();
    state.translatedMissionText = state.title;
    state.translatedObjectiveText = state.objective;
    state.sourceLabel = QString();
    state.lastUpdatedAt = m_sourceText.observedAt;
    return state;
}

QuestAssistSourceText QuestAssistController::sourceFromMission(const QuestAssistMission &mission) const
{
    QuestAssistSourceText source;
    source.missionTitle = Utility::normalizeDisplayText(mission.translatedTitle).isEmpty()
        ? mission.originalTitle
        : mission.translatedTitle;
    source.objective = Utility::normalizeDisplayText(mission.translatedObjective).isEmpty()
        ? mission.originalObjective
        : mission.translatedObjective;
    source.nextStep = mission.nextStep;
    source.hint = mission.hint;
    source.sourceTag = mission.source;
    source.gameId = m_targetGameId;
    source.locale = QStringLiteral("ar");
    source.observedAt = mission.timestamp;
    source.explicitUserRequest = false;
    return source;
}

QString QuestAssistController::semanticMissionTextFromEvidence(const QuestOcrEvidence &evidence) const
{
    QStringList fields;
    const QString title = firstNonEmpty({evidence.questTitle, evidence.rawQuestTitle});
    const QString objective = firstNonEmpty({evidence.objective, evidence.rawObjective});
    const QString location = firstNonEmpty({evidence.location, evidence.rawLocation});
    const QString description = firstNonEmpty({evidence.description, evidence.rawDescription, evidence.visibleTextHint});
    if (!title.isEmpty()) fields.append(title);
    if (!objective.isEmpty()) fields.append(objective);
    if (!location.isEmpty()) fields.append(location);
    if (!description.isEmpty()) fields.append(description);
    return normalizeSemanticMissionText(fields.join(QLatin1Char('\n')));
}

QString QuestAssistController::semanticMissionTextFromResult(const QuestHelpResult &result) const
{
    QStringList fields;
    const QString title = firstNonEmpty({result.questTitle, result.selectedQuestTitle});
    const QString objective = firstNonEmpty({result.objectiveText, result.selectedObjective});
    const QString location = firstNonEmpty({result.locationText, result.selectedLocation});
    const QString description = firstNonEmpty({result.descriptionText, result.selectedDescription, result.visibleSourceSummary});
    if (!title.isEmpty()) fields.append(title);
    if (!objective.isEmpty()) fields.append(objective);
    if (!location.isEmpty()) fields.append(location);
    if (!description.isEmpty()) fields.append(description);
    return normalizeSemanticMissionText(fields.join(QLatin1Char('\n')));
}

QString QuestAssistController::semanticMissionHash(const QString &text) const
{
    const QString normalized = Utility::normalizeComparableText(normalizeSemanticMissionText(text));
    if (normalized.isEmpty())
    {
        return {};
    }
    return QString::fromLatin1(QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString QuestAssistController::cacheKeyForMissionHash(const QString &missionHash) const
{
    const QString normalizedHash = missionHash.trimmed();
    if (normalizedHash.isEmpty())
    {
        return {};
    }
    return QStringLiteral("%1|ar|%2").arg(Utility::normalizeComparableText(m_targetGameId), normalizedHash);
}

QuestAssistCardState QuestAssistController::cardStateFromResult(const QuestHelpResult &result,
                                                                const QString &missionHash,
                                                                const QString &cacheKey) const
{
    QuestAssistCardState state;
    state.status = QuestAssistCardStatus::Ready;
    state.visible = true;
    state.activeGameId = result.gameId.trimmed().isEmpty() ? m_targetGameId : result.gameId.trimmed();
    state.activeGameTitle = result.gameTitle.trimmed().isEmpty() ? m_targetGameTitle : result.gameTitle.trimmed();
    state.requestId = result.requestId;
    state.missionHash = missionHash;
    state.questSignature = result.questSignature;
    state.questStableSignature = result.questStableSignature;
    state.rawMissionText = semanticMissionTextFromResult(result);
    state.normalizedMissionText = normalizeSemanticMissionText(state.rawMissionText);
    state.originalQuestTitle = firstNonEmpty({result.questTitle, result.selectedQuestTitle});
    state.title = firstNonEmpty({result.questTitleArabic, result.questTitle, result.selectedQuestTitle});
    state.objective = firstNonEmpty({result.currentObjectiveArabic, result.objectiveText, result.selectedObjective});
    state.nextStep = firstNonEmpty({result.nextStepArabic, result.shortExplanationArabic});
    state.destinationOrTarget = firstNonEmpty({result.destinationOrTargetArabic, result.locationArabic, result.locationText, result.selectedLocation});
    state.hint = firstNonEmpty({result.shortExplanationArabic, result.briefContextArabic, result.descriptionArabic});
    state.visibleSourceSummary = firstNonEmpty({result.visibleSourceSummary, state.rawMissionText});
    state.confidence = result.confidence;
    state.translatedMissionText = state.title;
    state.translatedObjectiveText = state.objective;
    state.sourceLabel = cacheKey;
    state.lastUpdatedAt = result.completedAt.isValid()
        ? result.completedAt
        : QDateTime::currentDateTimeUtc();
    if (Utility::normalizeDisplayText(state.objective).isEmpty())
    {
        state.objective = insufficientQuestInfoText();
    }
    if (Utility::normalizeDisplayText(state.nextStep).isEmpty())
    {
        state.nextStep = insufficientQuestInfoText();
    }
    return state;
}

QuestAssistCardState QuestAssistController::cachedCardForCurrentResult() const
{
    return m_currentCacheKey.isEmpty() ? QuestAssistCardState{} : m_resultCache.value(m_currentCacheKey);
}

void QuestAssistController::rememberCachedCard(const QString &cacheKey, const QuestAssistCardState &state)
{
    const QString normalizedKey = cacheKey.trimmed();
    if (normalizedKey.isEmpty())
    {
        return;
    }
    m_resultCache.insert(normalizedKey, state);
    savePersistentCache();
}

QString QuestAssistController::persistentCachePath() const
{
    const QString root = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (root.isEmpty())
    {
        return {};
    }
    return QDir(root).filePath(QStringLiteral("quest_assist_cache.json"));
}

void QuestAssistController::loadPersistentCache()
{
    const QString path = persistentCachePath();
    if (path.isEmpty())
    {
        return;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return;
    }
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!document.isObject())
    {
        return;
    }
    const QJsonObject root = document.object();
    const QJsonArray entries = root.value(QStringLiteral("entries")).toArray();
    for (const QJsonValue &entryValue : entries)
    {
        const QJsonObject entry = entryValue.toObject();
        const QString key = entry.value(QStringLiteral("cache_key")).toString().trimmed();
        if (key.isEmpty())
        {
            continue;
        }
        QuestAssistCardState state;
        state.status = QuestAssistCardStatus::Ready;
        state.visible = false;
        state.activeGameId = entry.value(QStringLiteral("game_id")).toString();
        state.activeGameTitle = entry.value(QStringLiteral("game_title")).toString();
        state.missionHash = entry.value(QStringLiteral("mission_hash")).toString();
        state.title = entry.value(QStringLiteral("title")).toString();
        state.objective = entry.value(QStringLiteral("objective")).toString();
        state.nextStep = entry.value(QStringLiteral("next_step")).toString();
        state.destinationOrTarget = entry.value(QStringLiteral("destination_or_target")).toString();
        state.hint = entry.value(QStringLiteral("hint")).toString();
        state.visibleSourceSummary = entry.value(QStringLiteral("visible_source_summary")).toString();
        state.originalQuestTitle = entry.value(QStringLiteral("original_title")).toString();
        state.confidence = entry.value(QStringLiteral("confidence")).toString();
        state.sourceLabel = key;
        m_resultCache.insert(key, state);
    }
}

void QuestAssistController::savePersistentCache() const
{
    const QString path = persistentCachePath();
    if (path.isEmpty())
    {
        return;
    }
    QDir directory = QFileInfo(path).absoluteDir();
    if (!directory.exists() && !directory.mkpath(QStringLiteral(".")))
    {
        return;
    }
    QJsonArray entries;
    for (auto it = m_resultCache.cbegin(); it != m_resultCache.cend(); ++it)
    {
        const QuestAssistCardState &state = it.value();
        entries.append(QJsonObject{
            {QStringLiteral("cache_key"), it.key()},
            {QStringLiteral("game_id"), state.activeGameId},
            {QStringLiteral("game_title"), state.activeGameTitle},
            {QStringLiteral("mission_hash"), state.missionHash},
            {QStringLiteral("title"), state.title},
            {QStringLiteral("objective"), state.objective},
            {QStringLiteral("next_step"), state.nextStep},
            {QStringLiteral("destination_or_target"), state.destinationOrTarget},
            {QStringLiteral("hint"), state.hint},
            {QStringLiteral("visible_source_summary"), state.visibleSourceSummary},
            {QStringLiteral("original_title"), state.originalQuestTitle},
            {QStringLiteral("confidence"), state.confidence}
        });
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return;
    }
    file.write(QJsonDocument(QJsonObject{{QStringLiteral("entries"), entries}}).toJson(QJsonDocument::Compact));
}

QString QuestAssistController::normalizedMissionHash(const QuestAssistMission &mission) const
{
    const QString comparable = Utility::normalizeComparableText(missionComparableText(mission));
    if (comparable.isEmpty())
    {
        return {};
    }
    return QString::fromLatin1(QCryptographicHash::hash(comparable.toUtf8(), QCryptographicHash::Sha256).toHex());
}

bool QuestAssistController::hasFreshMission() const
{
    if (m_lastSourceFingerprint.trimmed().isEmpty())
    {
        return false;
    }
    if (!m_sourceText.observedAt.isValid())
    {
        return false;
    }
    return m_sourceText.observedAt.msecsTo(QDateTime::currentDateTimeUtc()) <= kMissionFreshnessMs;
}
