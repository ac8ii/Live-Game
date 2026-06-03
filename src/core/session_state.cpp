#include "core/session_state.h"

namespace
{

constexpr int kMaxDiagnosticEvents = 18;
constexpr qint64 kDiagnosticDedupWindowMs = 4000;
constexpr double kAudioActivityLevelDeadband = 0.01;

bool audioActivityEquivalent(const AudioActivitySnapshot &left, const AudioActivitySnapshot &right)
{
    return qAbs(left.level - right.level) < kAudioActivityLevelDeadband
        && qAbs(left.peak - right.peak) < kAudioActivityLevelDeadband
        && left.aboveThreshold == right.aboveThreshold
        && left.captureActive == right.captureActive;
}

bool runtimeStatusEqual(const RuntimeStatusSnapshot &left, const RuntimeStatusSnapshot &right)
{
    return left.activeGameId == right.activeGameId
        && left.activeGameDisplayName == right.activeGameDisplayName
        && left.rememberedGameId == right.rememberedGameId
        && left.rememberedGameDisplayName == right.rememberedGameDisplayName
        && left.rememberedGameExecutablePath == right.rememberedGameExecutablePath
        && left.activeContentType == right.activeContentType
        && left.activeContentTitle == right.activeContentTitle
        && left.activeContentAppName == right.activeContentAppName
        && left.foregroundExecutablePath == right.foregroundExecutablePath
        && left.targetWindowHandle == right.targetWindowHandle
        && left.targetWindowRect == right.targetWindowRect
        && left.profileLoaded == right.profileLoaded
        && left.profileSupportTier == right.profileSupportTier
        && left.profileQualityLabel == right.profileQualityLabel
        && left.profileVersion == right.profileVersion
        && left.experienceMode == right.experienceMode
        && left.recommendedModeAvailable == right.recommendedModeAvailable
        && left.recommendedMode == right.recommendedMode
        && left.contextSource == right.contextSource
        && left.translationMode == right.translationMode
        && left.sessionHealth == right.sessionHealth
        && left.overlayActive == right.overlayActive
        && left.audioCaptureActive == right.audioCaptureActive
        && left.contextStable == right.contextStable
        && left.contextRecentlyChanged == right.contextRecentlyChanged
        && left.fallbackMode == right.fallbackMode
        && left.refinementAvailable == right.refinementAvailable
        && left.aiAssistAvailable == right.aiAssistAvailable
        && left.pipelineRequested == right.pipelineRequested
        && left.firstRunPending == right.firstRunPending
        && left.profileStatusText == right.profileStatusText
        && left.experienceStatusText == right.experienceStatusText
        && left.statusNote == right.statusNote;
}

bool subtitlePresentationEqual(const SubtitlePresentationSnapshot &left,
                               const SubtitlePresentationSnapshot &right)
{
    return left.text == right.text
        && left.sourceText == right.sourceText
        && left.logicalRequestId == right.logicalRequestId
        && left.sequence == right.sequence
        && left.sourceRevision == right.sourceRevision
        && left.finalPresentation == right.finalPresentation;
}

bool translationFeedSnapshotEqual(const TranslationFeedSnapshot &left,
                                  const TranslationFeedSnapshot &right)
{
    if (left.size() != right.size())
    {
        return false;
    }
    for (int index = 0; index < left.size(); ++index)
    {
        const TranslationFeedSnapshotEntry &a = left.at(index);
        const TranslationFeedSnapshotEntry &b = right.at(index);
        if (a.feedEntryId != b.feedEntryId
            || a.subtitleUnitId != b.subtitleUnitId
            || a.revisionId != b.revisionId
            || a.logicalRequestId != b.logicalRequestId
            || a.sourceText != b.sourceText
            || a.translatedText != b.translatedText
            || a.targetLanguage != b.targetLanguage
            || a.timestampMs != b.timestampMs
            || a.sequence != b.sequence
            || a.sourceRevision != b.sourceRevision
            || a.finalPresentation != b.finalPresentation
            || a.gameId != b.gameId
            || a.speakerId != b.speakerId
            || a.pinned != b.pinned
            || a.correctionPending != b.correctionPending
            || a.correctionId != b.correctionId
            || a.correctionStatus != b.correctionStatus
            || a.hasAcceptedCorrection != b.hasAcceptedCorrection
            || a.correctedTranslatedText != b.correctedTranslatedText
            || a.correctedTextLength != b.correctedTextLength
            || a.correctedTextHash != b.correctedTextHash)
        {
            return false;
        }
    }
    return true;
}

} // namespace

SessionState::SessionState(QObject *parent)
    : QObject(parent)
{
}

bool SessionState::isRunning() const
{
    return m_running;
}

bool SessionState::pipelineRequested() const
{
    return m_pipelineRequested;
}

bool SessionState::audioActive() const
{
    return m_audioActive;
}

AudioActivitySnapshot SessionState::audioActivity() const
{
    return m_audioActivity;
}

ServiceState SessionState::audioState() const
{
    return m_audioState;
}

ServiceState SessionState::sttState() const
{
    return m_sttState;
}

ServiceState SessionState::translationState() const
{
    return m_translationState;
}

ServiceState SessionState::overlayState() const
{
    return m_overlayState;
}

QString SessionState::audioDetail() const
{
    return m_audioDetail;
}

QString SessionState::sttDetail() const
{
    return m_sttDetail;
}

QString SessionState::translationDetail() const
{
    return m_translationDetail;
}

QString SessionState::overlayDetail() const
{
    return m_overlayDetail;
}

QString SessionState::currentDeviceName() const
{
    return m_currentDeviceName;
}

QString SessionState::transcriptPreview() const
{
    return m_transcriptPreview;
}

QString SessionState::translationPreview() const
{
    return m_translationPreview;
}

SubtitlePresentationSnapshot SessionState::subtitlePresentation() const
{
    return m_subtitlePresentation;
}

bool SessionState::terminologyEnabled() const
{
    return m_terminologyEnabled;
}

bool SessionState::overlayVisible() const
{
    return m_overlayVisible;
}

int SessionState::droppedSttJobs() const
{
    return m_droppedSttJobs;
}

int SessionState::droppedTranslationJobs() const
{
    return m_droppedTranslationJobs;
}

RuntimeStatusSnapshot SessionState::runtimeStatus() const
{
    return m_runtimeStatus;
}

DiagnosticEventList SessionState::diagnosticEvents() const
{
    return m_diagnosticEvents;
}

TranslationFeedSnapshot SessionState::translationFeedSnapshot() const
{
    return m_translationFeedSnapshot;
}

void SessionState::setRunning(const bool running)
{
    if (m_running == running)
    {
        return;
    }

    m_running = running;
    emit runningChanged(m_running);
}

void SessionState::setPipelineRequested(const bool requested)
{
    if (m_pipelineRequested == requested)
    {
        return;
    }

    m_pipelineRequested = requested;
    emit pipelineRequestedChanged(m_pipelineRequested);
}

void SessionState::setAudioActive(const bool active)
{
    if (m_audioActive == active)
    {
        return;
    }

    m_audioActive = active;
    emit audioActiveChanged(m_audioActive);
}

void SessionState::setAudioActivity(const AudioActivitySnapshot &activity)
{
    if (audioActivityEquivalent(m_audioActivity, activity))
    {
        return;
    }

    m_audioActivity = activity;
    emit audioActivityChanged(m_audioActivity);
}

void SessionState::setAudioStatus(const ServiceState state, const QString &detail)
{
    if (m_audioState == state && m_audioDetail == detail)
    {
        return;
    }

    m_audioState = state;
    m_audioDetail = detail;
    emit audioStatusChanged(state, detail);
}

void SessionState::setSttStatus(const ServiceState state, const QString &detail)
{
    if (m_sttState == state && m_sttDetail == detail)
    {
        return;
    }

    m_sttState = state;
    m_sttDetail = detail;
    emit sttStatusChanged(state, detail);
}

void SessionState::setTranslationStatus(const ServiceState state, const QString &detail)
{
    if (m_translationState == state && m_translationDetail == detail)
    {
        return;
    }

    m_translationState = state;
    m_translationDetail = detail;
    emit translationStatusChanged(state, detail);
}

void SessionState::setOverlayStatus(const ServiceState state, const QString &detail)
{
    if (m_overlayState == state && m_overlayDetail == detail)
    {
        return;
    }

    m_overlayState = state;
    m_overlayDetail = detail;
    emit overlayStatusChanged(state, detail);
}

void SessionState::setCurrentDeviceName(const QString &deviceName)
{
    if (m_currentDeviceName == deviceName)
    {
        return;
    }

    m_currentDeviceName = deviceName;
    emit currentDeviceChanged(m_currentDeviceName);
}

void SessionState::setTranscriptPreview(const QString &preview)
{
    if (m_transcriptPreview == preview)
    {
        return;
    }

    m_transcriptPreview = preview;
    emit transcriptPreviewChanged(m_transcriptPreview);
}

void SessionState::setTranslationPreview(const QString &preview)
{
    if (m_translationPreview == preview)
    {
        return;
    }

    m_translationPreview = preview;
    emit translationPreviewChanged(m_translationPreview);
}

void SessionState::setSubtitlePresentation(const SubtitlePresentationSnapshot &presentation)
{
    if (subtitlePresentationEqual(m_subtitlePresentation, presentation))
    {
        return;
    }

    m_subtitlePresentation = presentation;
    if (m_translationPreview != m_subtitlePresentation.text)
    {
        m_translationPreview = m_subtitlePresentation.text;
        emit translationPreviewChanged(m_translationPreview);
    }

    emit subtitlePresentationChanged(m_subtitlePresentation);
}

void SessionState::setTerminologyEnabled(const bool enabled)
{
    if (m_terminologyEnabled == enabled)
    {
        return;
    }

    m_terminologyEnabled = enabled;
    emit terminologyEnabledChanged(m_terminologyEnabled);
}

void SessionState::setOverlayVisible(const bool visible)
{
    if (m_overlayVisible == visible)
    {
        return;
    }

    m_overlayVisible = visible;
    emit overlayVisibilityChanged(m_overlayVisible);
}

void SessionState::setDroppedJobCounts(const int sttDropped, const int translationDropped)
{
    if (m_droppedSttJobs == sttDropped && m_droppedTranslationJobs == translationDropped)
    {
        return;
    }

    m_droppedSttJobs = sttDropped;
    m_droppedTranslationJobs = translationDropped;
    emit droppedJobCountsChanged(m_droppedSttJobs, m_droppedTranslationJobs);
}

void SessionState::setRuntimeStatus(const RuntimeStatusSnapshot &snapshot)
{
    if (runtimeStatusEqual(m_runtimeStatus, snapshot))
    {
        return;
    }

    m_runtimeStatus = snapshot;
    emit runtimeStatusChanged(m_runtimeStatus);
}

void SessionState::setTranslationFeedSnapshot(const TranslationFeedSnapshot &snapshot)
{
    if (translationFeedSnapshotEqual(m_translationFeedSnapshot, snapshot))
    {
        return;
    }

    m_translationFeedSnapshot = snapshot;
    emit translationFeedSnapshotChanged(m_translationFeedSnapshot);
}

void SessionState::pushDiagnosticEvent(const DiagnosticEvent &event)
{
    if (event.summary.trimmed().isEmpty())
    {
        return;
    }

    if (!m_diagnosticEvents.isEmpty())
    {
        const DiagnosticEvent &last = m_diagnosticEvents.constLast();
        if (last.kind == event.kind
            && last.severity == event.severity
            && last.summary == event.summary
            && last.timestamp.msecsTo(event.timestamp) >= 0
            && last.timestamp.msecsTo(event.timestamp) <= kDiagnosticDedupWindowMs)
        {
            return;
        }
    }

    m_diagnosticEvents.append(event);
    while (m_diagnosticEvents.size() > kMaxDiagnosticEvents)
    {
        m_diagnosticEvents.removeFirst();
    }

    emit diagnosticEventsChanged(m_diagnosticEvents);
}

void SessionState::clearDiagnosticEvents()
{
    if (m_diagnosticEvents.isEmpty())
    {
        return;
    }

    m_diagnosticEvents.clear();
    emit diagnosticEventsChanged(m_diagnosticEvents);
}
