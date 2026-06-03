#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QList>
#include <QRect>
#include <QString>
#include <QStringList>

enum class QuestFieldRole
{
    Unknown,
    Title,
    Objective,
    Location,
    Description,
    Selection,
    Combined
};

enum class QuestScreenMode
{
    Unknown,
    HudTracker,
    QuestJournal,
    QuestDetailsPanel,
    MenuSidePanel,
    GenericTextPanel
};

enum class QuestPreprocessProfile
{
    Balanced,
    StrongContrast,
    BodyText
};

enum class QuestOcrScanPurpose
{
    InitialSemanticCapture,
    MonitorProbe,
    RefreshSemanticCapture
};

enum class QuestOcrRequestPriority
{
    Background,
    UserInitiated
};

enum class QuestOcrLifecycleState
{
    Queued,
    Dispatched,
    Capturing,
    OcrProcessing,
    Completed,
    Cancelled,
    Superseded
};

struct QuestTextRegionSpec
{
    QString id;
    QString familyId;
    QString profileId;
    QuestFieldRole fieldRole = QuestFieldRole::Unknown;
    QuestScreenMode screenMode = QuestScreenMode::Unknown;
    QuestPreprocessProfile preprocessProfile = QuestPreprocessProfile::Balanced;
    QRect captureRect;
    int priority = 0;
    bool profileBoost = false;
};

struct QuestTextFieldCandidate
{
    QString regionId;
    QString familyId;
    QString profileId;
    QString variantId;
    QuestFieldRole fieldRole = QuestFieldRole::Unknown;
    QuestScreenMode screenMode = QuestScreenMode::Unknown;
    QRect captureRect;
    QString rawText;
    QString normalizedText;
    QString comparableText;
    QString rejectionReason;
    QStringList scoreBreakdown;
    int baseScore = 0;
    int score = 0;
    int variantMatchCount = 0;
    bool valid = false;
};

struct QuestOcrEvidence
{
    QString requestId;
    QString questHelpRequestId;
    QString gameId;
    QString gameTitle;
    qint64 generation = 0;
    qint64 ocrGenerationId = 0;
    QDateTime capturedAt;
    bool liveTargetValid = false;
    bool captureTrusted = false;
    bool valid = false;
    QString rejectionReason;
    QuestScreenMode screenMode = QuestScreenMode::Unknown;
    QString regionFamilyId;
    QString profileId;
    QStringList acceptedRegionIds;
    QStringList attemptedRegionIds;
    QStringList cropIdsTried;
    QStringList debugArtifactPaths;
    QStringList scoreBreakdown;
    QByteArray questScreenImagePng;
    QString questScreenImageHash;
    QString visibleTextHint;
    QString rawCombinedText;
    QString rawQuestTitle;
    QString rawObjective;
    QString rawLocation;
    QString rawDescription;
    QString questTitle;
    QString objective;
    QString location;
    QString description;
    QString comparableQuestTitle;
    QString comparableObjective;
    QString comparableLocation;
    QString comparableDescription;
    QString visualFingerprint;
    QString provisionalQuestSignature;
    QString provisionalQuestStableSignature;
    QuestOcrScanPurpose scanPurpose = QuestOcrScanPurpose::InitialSemanticCapture;
    QuestOcrRequestPriority requestPriority = QuestOcrRequestPriority::UserInitiated;
    QuestOcrLifecycleState lifecycleState = QuestOcrLifecycleState::Queued;
    QString captureBackend;
    QString captureSourceProcessPath;
    QString captureSourceWindowTitle;
    qint64 enqueuedAtMs = 0;
    qint64 dispatchedAtMs = 0;
    qint64 completedAtMs = 0;
    qint64 queueWaitMs = 0;
    bool captureBackendTrusted = false;
    bool sourceIdentityTrusted = false;
    bool visualFingerprintUnchanged = false;
    bool semanticScreenVisible = false;
    bool provisionalSignatureMeaningful = false;
    int qualityScore = 0;
    QRect captureRect;
};

class QuestObjectiveExtractor final
{
public:
    static bool supportsGame(const QString &gameId);
    static QRect recommendedQuestCaptureRect(const QString &gameId, const QRect &clientRect);
    static QList<QuestTextRegionSpec> candidateRegions(const QString &gameId, const QRect &clientRect);
    static QuestTextFieldCandidate evaluateRegionText(const QuestTextRegionSpec &region,
                                                      const QString &rawText);
    static QuestOcrEvidence buildEvidence(const QString &requestId,
                                          const QString &gameId,
                                          const QString &gameTitle,
                                          qint64 generation,
                                          const QDateTime &capturedAt,
                                          bool liveTargetValid,
                                          bool captureTrusted,
                                          const QList<QuestTextFieldCandidate> &candidates,
                                          const QStringList &debugArtifactPaths = {});
    static bool looksEquivalent(const QString &leftComparable, const QString &rightComparable);
    static QString screenModeName(QuestScreenMode mode);
};
