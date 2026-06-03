#pragma once

#include <QDateTime>
#include <QObject>
#include <QRect>
#include <QString>
#include <QVector>

#include "core/product_preferences.h"
#include "core/types.h"
#include "feed/translation_feed_read_model.h"

enum class RuntimeContextSource
{
    Unknown,
    Local,
    AiAssisted
};
Q_DECLARE_METATYPE(RuntimeContextSource)

enum class RuntimeTranslationMode
{
    PrimaryOnly,
    Polishing,
    Refining,
    PolishingRecent,
    RefinementRecent
};
Q_DECLARE_METATYPE(RuntimeTranslationMode)

enum class SessionHealth
{
    Standby,
    Starting,
    Ready,
    HeuristicContext,
    ContextUpdating,
    Fallback,
    AttentionRequired
};
Q_DECLARE_METATYPE(SessionHealth)

enum class ProfileSupportTier
{
    Unknown,
    FullySupported,
    Enhanced,
    Basic
};
Q_DECLARE_METATYPE(ProfileSupportTier)

enum class RuntimeContentType
{
    General,
    Game,
    Music,
    Video
};
Q_DECLARE_METATYPE(RuntimeContentType)

enum class DiagnosticEventKind
{
    Session,
    Context,
    Profile,
    Refinement,
    Fallback,
    AiAssist
};
Q_DECLARE_METATYPE(DiagnosticEventKind)

enum class DiagnosticEventSeverity
{
    Info,
    Notice,
    Warning
};
Q_DECLARE_METATYPE(DiagnosticEventSeverity)

struct RuntimeStatusSnapshot
{
    QString activeGameId;
    QString activeGameDisplayName;
    QString rememberedGameId;
    QString rememberedGameDisplayName;
    QString rememberedGameExecutablePath;
    RuntimeContentType activeContentType = RuntimeContentType::General;
    QString activeContentTitle;
    QString activeContentAppName;
    QString foregroundExecutablePath;
    quintptr targetWindowHandle = 0;
    QRect targetWindowRect;
    bool profileLoaded = false;
    ProfileSupportTier profileSupportTier = ProfileSupportTier::Unknown;
    QString profileQualityLabel;
    QString profileVersion;
    ExperienceMode experienceMode = ExperienceMode::Balanced;
    bool recommendedModeAvailable = false;
    ExperienceMode recommendedMode = ExperienceMode::Balanced;
    RuntimeContextSource contextSource = RuntimeContextSource::Unknown;
    RuntimeTranslationMode translationMode = RuntimeTranslationMode::PrimaryOnly;
    SessionHealth sessionHealth = SessionHealth::Standby;
    bool overlayActive = false;
    bool audioCaptureActive = false;
    bool contextStable = false;
    bool contextRecentlyChanged = false;
    bool fallbackMode = false;
    bool refinementAvailable = false;
    bool aiAssistAvailable = false;
    bool pipelineRequested = false;
    bool firstRunPending = false;
    QString profileStatusText;
    QString experienceStatusText;
    QString statusNote;
};
Q_DECLARE_METATYPE(RuntimeStatusSnapshot)

struct DiagnosticEvent
{
    QDateTime timestamp;
    DiagnosticEventKind kind = DiagnosticEventKind::Session;
    DiagnosticEventSeverity severity = DiagnosticEventSeverity::Info;
    QString summary;
};
Q_DECLARE_METATYPE(DiagnosticEvent)

using DiagnosticEventList = QVector<DiagnosticEvent>;
Q_DECLARE_METATYPE(DiagnosticEventList)

using TranslationFeedSnapshot = QVector<TranslationFeedSnapshotEntry>;
Q_DECLARE_METATYPE(TranslationFeedSnapshot)

class SessionState final : public QObject
{
    Q_OBJECT

public:
    explicit SessionState(QObject *parent = nullptr);

    bool isRunning() const;
    bool pipelineRequested() const;
    bool audioActive() const;
    AudioActivitySnapshot audioActivity() const;
    ServiceState audioState() const;
    ServiceState sttState() const;
    ServiceState translationState() const;
    ServiceState overlayState() const;
    QString audioDetail() const;
    QString sttDetail() const;
    QString translationDetail() const;
    QString overlayDetail() const;
    QString currentDeviceName() const;
    QString transcriptPreview() const;
    QString translationPreview() const;
    SubtitlePresentationSnapshot subtitlePresentation() const;
    bool terminologyEnabled() const;
    bool overlayVisible() const;
    int droppedSttJobs() const;
    int droppedTranslationJobs() const;
    RuntimeStatusSnapshot runtimeStatus() const;
    DiagnosticEventList diagnosticEvents() const;
    TranslationFeedSnapshot translationFeedSnapshot() const;

public slots:
    void setRunning(bool running);
    void setPipelineRequested(bool requested);
    void setAudioActive(bool active);
    void setAudioActivity(const AudioActivitySnapshot &activity);
    void setAudioStatus(ServiceState state, const QString &detail);
    void setSttStatus(ServiceState state, const QString &detail);
    void setTranslationStatus(ServiceState state, const QString &detail);
    void setOverlayStatus(ServiceState state, const QString &detail);
    void setCurrentDeviceName(const QString &deviceName);
    void setTranscriptPreview(const QString &preview);
    void setTranslationPreview(const QString &preview);
    void setSubtitlePresentation(const SubtitlePresentationSnapshot &presentation);
    void setTerminologyEnabled(bool enabled);
    void setOverlayVisible(bool visible);
    void setDroppedJobCounts(int sttDropped, int translationDropped);
    void setRuntimeStatus(const RuntimeStatusSnapshot &snapshot);
    void setTranslationFeedSnapshot(const TranslationFeedSnapshot &snapshot);
    void pushDiagnosticEvent(const DiagnosticEvent &event);
    void clearDiagnosticEvents();

signals:
    void runningChanged(bool running);
    void pipelineRequestedChanged(bool requested);
    void audioActiveChanged(bool active);
    void audioActivityChanged(const AudioActivitySnapshot &activity);
    void audioStatusChanged(ServiceState state, const QString &detail);
    void sttStatusChanged(ServiceState state, const QString &detail);
    void translationStatusChanged(ServiceState state, const QString &detail);
    void overlayStatusChanged(ServiceState state, const QString &detail);
    void currentDeviceChanged(const QString &deviceName);
    void transcriptPreviewChanged(const QString &preview);
    void translationPreviewChanged(const QString &preview);
    void subtitlePresentationChanged(const SubtitlePresentationSnapshot &presentation);
    void terminologyEnabledChanged(bool enabled);
    void overlayVisibilityChanged(bool visible);
    void droppedJobCountsChanged(int sttDropped, int translationDropped);
    void runtimeStatusChanged(const RuntimeStatusSnapshot &snapshot);
    void diagnosticEventsChanged(const DiagnosticEventList &events);
    void translationFeedSnapshotChanged(const TranslationFeedSnapshot &snapshot);

private:
    bool m_running = false;
    bool m_pipelineRequested = false;
    bool m_audioActive = false;
    AudioActivitySnapshot m_audioActivity;
    ServiceState m_audioState = ServiceState::Idle;
    ServiceState m_sttState = ServiceState::Idle;
    ServiceState m_translationState = ServiceState::Idle;
    ServiceState m_overlayState = ServiceState::Idle;
    QString m_audioDetail = QStringLiteral("Idle");
    QString m_sttDetail = QStringLiteral("Idle");
    QString m_translationDetail = QStringLiteral("Idle");
    QString m_overlayDetail = QStringLiteral("Idle");
    QString m_currentDeviceName = QStringLiteral("Waiting for game audio target");
    QString m_transcriptPreview;
    QString m_translationPreview;
    SubtitlePresentationSnapshot m_subtitlePresentation;
    bool m_terminologyEnabled = true;
    bool m_overlayVisible = false;
    int m_droppedSttJobs = 0;
    int m_droppedTranslationJobs = 0;
    RuntimeStatusSnapshot m_runtimeStatus;
    DiagnosticEventList m_diagnosticEvents;
    TranslationFeedSnapshot m_translationFeedSnapshot;
};
