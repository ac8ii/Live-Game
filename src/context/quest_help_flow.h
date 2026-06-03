#pragma once

#include <QDateTime>
#include <QCryptographicHash>
#include <QMetaType>
#include <QRect>
#include <QString>
#include <QStringList>

#include "core/utility.h"
#include "context/quest_objective_extractor.h"

enum class QuestHelpFlowState
{
    Idle,
    WaitingForInitialCapture,
    AnalyzingCurrentQuest,
    DisplayingResult,
    MonitoringForChange,
    RefreshPending,
    OcrRejected,
    ExplanationFailed,
    Cancelled
};

inline QString questHelpFlowStateName(const QuestHelpFlowState state)
{
    switch (state)
    {
    case QuestHelpFlowState::Idle:
        return QStringLiteral("idle");
    case QuestHelpFlowState::WaitingForInitialCapture:
        return QStringLiteral("waiting_for_initial_capture");
    case QuestHelpFlowState::AnalyzingCurrentQuest:
        return QStringLiteral("analyzing_current_quest");
    case QuestHelpFlowState::DisplayingResult:
        return QStringLiteral("displaying_result");
    case QuestHelpFlowState::MonitoringForChange:
        return QStringLiteral("monitoring_for_change");
    case QuestHelpFlowState::RefreshPending:
        return QStringLiteral("refresh_pending");
    case QuestHelpFlowState::OcrRejected:
        return QStringLiteral("ocr_rejected");
    case QuestHelpFlowState::ExplanationFailed:
        return QStringLiteral("explanation_failed");
    case QuestHelpFlowState::Cancelled:
        return QStringLiteral("cancelled");
    }

    return QStringLiteral("idle");
}

inline bool questHelpFlowStateIsTerminal(const QuestHelpFlowState state)
{
    return state == QuestHelpFlowState::Idle
        || state == QuestHelpFlowState::OcrRejected
        || state == QuestHelpFlowState::ExplanationFailed
        || state == QuestHelpFlowState::Cancelled;
}

enum class QuestHelpQualityTier
{
    None,
    TierA,
    TierB,
    TierC
};

inline QString questHelpQualityTierName(const QuestHelpQualityTier tier)
{
    switch (tier)
    {
    case QuestHelpQualityTier::None:
        return QStringLiteral("none");
    case QuestHelpQualityTier::TierA:
        return QStringLiteral("tier_a");
    case QuestHelpQualityTier::TierB:
        return QStringLiteral("tier_b");
    case QuestHelpQualityTier::TierC:
        return QStringLiteral("tier_c");
    }

    return QStringLiteral("none");
}
Q_DECLARE_METATYPE(QuestHelpQualityTier)

struct QuestSemanticIdentity
{
    QString gameKey;
    QString titleKey;
    QString objectiveKey;
    QString locationKey;
    QString descriptionKey;

    bool isMeaningful() const
    {
        return !gameKey.isEmpty()
            && (!titleKey.isEmpty() || !objectiveKey.isEmpty() || !descriptionKey.isEmpty());
    }
};

inline QString normalizedQuestSemanticField(QString text)
{
    return Utility::normalizeComparableText(Utility::normalizeDisplayText(text));
}

inline bool questSemanticFieldLooksMeaningful(const QString &text)
{
    return normalizedQuestSemanticField(text).size() >= 4;
}

inline bool questSemanticFieldsLookEquivalent(const QString &left, const QString &right)
{
    const QString normalizedLeft = normalizedQuestSemanticField(left);
    const QString normalizedRight = normalizedQuestSemanticField(right);
    if (normalizedLeft.isEmpty() || normalizedRight.isEmpty())
    {
        return false;
    }

    return QuestObjectiveExtractor::looksEquivalent(normalizedLeft, normalizedRight)
        || normalizedLeft == normalizedRight;
}

inline QString questSemanticSignatureForIdentity(const QuestSemanticIdentity &identity)
{
    if (!identity.isMeaningful())
    {
        return {};
    }

    QByteArray payload;
    payload.append(identity.gameKey.toUtf8());
    payload.append('\n');
    if (!identity.titleKey.isEmpty())
    {
        payload.append("title:");
        payload.append(identity.titleKey.toUtf8());
        payload.append('\n');
    }
    if (!identity.objectiveKey.isEmpty())
    {
        payload.append("objective:");
        payload.append(identity.objectiveKey.toUtf8());
        payload.append('\n');
    }
    if (!identity.locationKey.isEmpty())
    {
        payload.append("location:");
        payload.append(identity.locationKey.toUtf8());
        payload.append('\n');
    }
    if (!identity.descriptionKey.isEmpty())
    {
        payload.append("description:");
        payload.append(identity.descriptionKey.toUtf8());
    }

    return QString::fromLatin1(QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex());
}

struct QuestSemanticProfile
{
    QuestSemanticIdentity stableIdentity;
    QuestSemanticIdentity stageIdentity;

    bool hasStableMeaning() const
    {
        return stableIdentity.isMeaningful();
    }

    bool hasStageMeaning() const
    {
        return stageIdentity.isMeaningful()
            && (!stageIdentity.objectiveKey.isEmpty()
                || !stageIdentity.descriptionKey.isEmpty()
                || !stageIdentity.locationKey.isEmpty());
    }

    QString stableSignature() const
    {
        return questSemanticSignatureForIdentity(stableIdentity);
    }

    QString stageSignature() const
    {
        return questSemanticSignatureForIdentity(stageIdentity);
    }
};

enum class QuestSemanticChangeKind
{
    WeakSnapshot,
    Unchanged,
    StageChanged,
    QuestChanged
};

inline QString questSemanticChangeKindName(const QuestSemanticChangeKind kind)
{
    switch (kind)
    {
    case QuestSemanticChangeKind::WeakSnapshot:
        return QStringLiteral("weak_snapshot");
    case QuestSemanticChangeKind::Unchanged:
        return QStringLiteral("unchanged");
    case QuestSemanticChangeKind::StageChanged:
        return QStringLiteral("stage_changed");
    case QuestSemanticChangeKind::QuestChanged:
        return QStringLiteral("quest_changed");
    }

    return QStringLiteral("weak_snapshot");
}

inline QuestSemanticIdentity buildQuestStableIdentity(const QString &gameId,
                                                      const QString &questTitle,
                                                      const QString &objectiveText,
                                                      const QString &locationText = QString(),
                                                      const QString &descriptionText = QString())
{
    QuestSemanticIdentity identity;
    identity.gameKey = normalizedQuestSemanticField(gameId);
    identity.titleKey = normalizedQuestSemanticField(questTitle);
    identity.objectiveKey = identity.titleKey.isEmpty()
        ? normalizedQuestSemanticField(objectiveText)
        : QString();
    identity.locationKey = identity.titleKey.isEmpty()
        ? normalizedQuestSemanticField(locationText)
        : QString();
    identity.descriptionKey = identity.titleKey.isEmpty()
        ? normalizedQuestSemanticField(descriptionText)
        : QString();
    return identity;
}

inline QuestSemanticIdentity buildQuestStageIdentity(const QString &gameId,
                                                     const QString &questTitle,
                                                     const QString &objectiveText,
                                                     const QString &locationText = QString(),
                                                     const QString &descriptionText = QString())
{
    QuestSemanticIdentity identity;
    identity.gameKey = normalizedQuestSemanticField(gameId);
    identity.titleKey = normalizedQuestSemanticField(questTitle);
    identity.objectiveKey = normalizedQuestSemanticField(objectiveText);
    identity.locationKey = normalizedQuestSemanticField(locationText);

    const QString normalizedDescription = normalizedQuestSemanticField(descriptionText);
    if (!normalizedDescription.isEmpty()
        && normalizedDescription != identity.titleKey
        && normalizedDescription != identity.objectiveKey
        && normalizedDescription != identity.locationKey
        && !QuestObjectiveExtractor::looksEquivalent(normalizedDescription, identity.objectiveKey)
        && !QuestObjectiveExtractor::looksEquivalent(normalizedDescription, identity.titleKey))
    {
        identity.descriptionKey = normalizedDescription;
    }

    return identity;
}

inline QuestSemanticProfile buildQuestSemanticProfile(const QString &gameId,
                                                      const QString &questTitle,
                                                      const QString &objectiveText,
                                                      const QString &locationText = QString(),
                                                      const QString &descriptionText = QString())
{
    QuestSemanticProfile profile;
    profile.stableIdentity = buildQuestStableIdentity(gameId,
                                                      questTitle,
                                                      objectiveText,
                                                      locationText,
                                                      descriptionText);
    profile.stageIdentity = buildQuestStageIdentity(gameId,
                                                    questTitle,
                                                    objectiveText,
                                                    locationText,
                                                    descriptionText);
    return profile;
}

inline QuestSemanticProfile buildQuestSemanticProfile(const QuestOcrEvidence &evidence)
{
    const QString title = Utility::normalizeDisplayText(evidence.questTitle).isEmpty()
        ? evidence.rawQuestTitle
        : evidence.questTitle;
    const QString objective = Utility::normalizeDisplayText(evidence.objective).isEmpty()
        ? evidence.rawObjective
        : evidence.objective;
    const QString location = Utility::normalizeDisplayText(evidence.location).isEmpty()
        ? evidence.rawLocation
        : evidence.location;
    const QString description = Utility::normalizeDisplayText(evidence.description).isEmpty()
        ? evidence.rawDescription
        : evidence.description;
    return buildQuestSemanticProfile(evidence.gameId, title, objective, location, description);
}

inline bool questStableIdentityMatchesOrSimilar(const QuestSemanticIdentity &left,
                                                const QuestSemanticIdentity &right)
{
    if (!left.isMeaningful() || !right.isMeaningful() || left.gameKey != right.gameKey)
    {
        return false;
    }

    if (!left.titleKey.isEmpty() && !right.titleKey.isEmpty())
    {
        return QuestObjectiveExtractor::looksEquivalent(left.titleKey, right.titleKey);
    }

    if (!left.objectiveKey.isEmpty() && !right.objectiveKey.isEmpty())
    {
        if (!QuestObjectiveExtractor::looksEquivalent(left.objectiveKey, right.objectiveKey))
        {
            return false;
        }

        if (!left.locationKey.isEmpty() && !right.locationKey.isEmpty())
        {
            return QuestObjectiveExtractor::looksEquivalent(left.locationKey, right.locationKey);
        }

        if (!left.descriptionKey.isEmpty() && !right.descriptionKey.isEmpty())
        {
            return QuestObjectiveExtractor::looksEquivalent(left.descriptionKey, right.descriptionKey);
        }

        return true;
    }

    if (!left.descriptionKey.isEmpty() && !right.descriptionKey.isEmpty())
    {
        return QuestObjectiveExtractor::looksEquivalent(left.descriptionKey, right.descriptionKey);
    }

    return false;
}

inline bool questStageIdentityMatchesOrSimilar(const QuestSemanticIdentity &left,
                                               const QuestSemanticIdentity &right)
{
    if (!left.isMeaningful() || !right.isMeaningful() || left.gameKey != right.gameKey)
    {
        return false;
    }

    const bool titlesPresent = !left.titleKey.isEmpty() && !right.titleKey.isEmpty();
    const bool objectivesPresent = !left.objectiveKey.isEmpty() && !right.objectiveKey.isEmpty();
    const bool descriptionsPresent = !left.descriptionKey.isEmpty() && !right.descriptionKey.isEmpty();
    const bool locationsPresent = !left.locationKey.isEmpty() && !right.locationKey.isEmpty();

    if (titlesPresent && !QuestObjectiveExtractor::looksEquivalent(left.titleKey, right.titleKey))
    {
        return false;
    }
    if (objectivesPresent && !QuestObjectiveExtractor::looksEquivalent(left.objectiveKey, right.objectiveKey))
    {
        return false;
    }
    if (descriptionsPresent && !QuestObjectiveExtractor::looksEquivalent(left.descriptionKey, right.descriptionKey))
    {
        return false;
    }
    if (locationsPresent
        && !QuestObjectiveExtractor::looksEquivalent(left.locationKey, right.locationKey)
        && left.locationKey != right.locationKey)
    {
        return false;
    }

    if (titlesPresent && objectivesPresent)
    {
        return true;
    }
    if (titlesPresent && descriptionsPresent)
    {
        return true;
    }
    if (objectivesPresent && descriptionsPresent)
    {
        return true;
    }
    if (objectivesPresent && locationsPresent)
    {
        return true;
    }

    return titlesPresent ? objectivesPresent || descriptionsPresent : objectivesPresent || descriptionsPresent;
}

inline QuestSemanticChangeKind detectQuestSemanticChange(const QuestSemanticProfile &previous,
                                                         const QuestSemanticProfile &current)
{
    if (!current.hasStableMeaning() && !current.hasStageMeaning())
    {
        return QuestSemanticChangeKind::WeakSnapshot;
    }

    if (!previous.hasStableMeaning() && !previous.hasStageMeaning())
    {
        return current.hasStageMeaning() || current.hasStableMeaning()
            ? QuestSemanticChangeKind::QuestChanged
            : QuestSemanticChangeKind::WeakSnapshot;
    }

    if (current.hasStageMeaning() && previous.hasStageMeaning()
        && questStageIdentityMatchesOrSimilar(previous.stageIdentity, current.stageIdentity))
    {
        return QuestSemanticChangeKind::Unchanged;
    }

    if (current.hasStableMeaning() && previous.hasStableMeaning()
        && questStableIdentityMatchesOrSimilar(previous.stableIdentity, current.stableIdentity))
    {
        return current.hasStageMeaning()
            ? QuestSemanticChangeKind::StageChanged
            : QuestSemanticChangeKind::WeakSnapshot;
    }

    if (!current.hasStableMeaning())
    {
        return current.hasStageMeaning() && previous.hasStageMeaning()
            && questStageIdentityMatchesOrSimilar(previous.stageIdentity, current.stageIdentity)
            ? QuestSemanticChangeKind::Unchanged
            : QuestSemanticChangeKind::WeakSnapshot;
    }

    return QuestSemanticChangeKind::QuestChanged;
}

inline QString questSemanticSignature(const QString &gameId,
                                      const QString &questTitle,
                                      const QString &objectiveText,
                                      const QString &locationText = QString(),
                                      const QString &descriptionText = QString())
{
    return buildQuestSemanticProfile(gameId, questTitle, objectiveText, locationText, descriptionText).stageSignature();
}

inline QString questStableSignature(const QString &gameId,
                                    const QString &questTitle,
                                    const QString &objectiveText,
                                    const QString &locationText = QString(),
                                    const QString &descriptionText = QString())
{
    return buildQuestSemanticProfile(gameId, questTitle, objectiveText, locationText, descriptionText).stableSignature();
}

inline QString questSemanticSignature(const QuestOcrEvidence &evidence)
{
    return buildQuestSemanticProfile(evidence).stageSignature();
}

inline QString questStableSignature(const QuestOcrEvidence &evidence)
{
    return buildQuestSemanticProfile(evidence).stableSignature();
}

inline bool questSemanticIdentityMatchesOrSimilar(const QuestSemanticIdentity &left,
                                                  const QuestSemanticIdentity &right)
{
    return questStageIdentityMatchesOrSimilar(left, right);
}

inline bool questSemanticMatchesOrSimilar(const QString &leftGameId,
                                          const QString &leftQuestTitle,
                                          const QString &leftObjectiveText,
                                          const QString &leftLocationText,
                                          const QString &rightGameId,
                                          const QString &rightQuestTitle,
                                          const QString &rightObjectiveText,
                                          const QString &rightLocationText)
{
    return questStageIdentityMatchesOrSimilar(buildQuestStageIdentity(leftGameId,
                                                                      leftQuestTitle,
                                                                      leftObjectiveText,
                                                                      leftLocationText),
                                              buildQuestStageIdentity(rightGameId,
                                                                      rightQuestTitle,
                                                                      rightObjectiveText,
                                                                      rightLocationText));
}

inline bool questStableMatchesOrSimilar(const QString &leftGameId,
                                        const QString &leftQuestTitle,
                                        const QString &leftObjectiveText,
                                        const QString &leftLocationText,
                                        const QString &leftDescriptionText,
                                        const QString &rightGameId,
                                        const QString &rightQuestTitle,
                                        const QString &rightObjectiveText,
                                        const QString &rightLocationText,
                                        const QString &rightDescriptionText)
{
    return questStableIdentityMatchesOrSimilar(buildQuestStableIdentity(leftGameId,
                                                                        leftQuestTitle,
                                                                        leftObjectiveText,
                                                                        leftLocationText,
                                                                        leftDescriptionText),
                                               buildQuestStableIdentity(rightGameId,
                                                                        rightQuestTitle,
                                                                        rightObjectiveText,
                                                                        rightLocationText,
                                                                        rightDescriptionText));
}

struct QuestContextSnapshot
{
    QString gameId;
    QString gameTitle;
    QString questStableSignature;
    QString questSignature;
    QString sourceExecutablePath;
    quintptr sourceWindowHandle = 0;
    QRect sourceWindowRect;
    QuestOcrEvidence evidence;
    QStringList contextLines;
    QDateTime capturedAt;
    qint64 generation = 0;
    bool valid = false;
    bool liveTargetAvailable = false;
    bool backgroundCaptured = false;
};

inline bool questContextSnapshotMatchesGame(const QuestContextSnapshot &snapshot, const QString &gameId)
{
    return snapshot.valid
        && !snapshot.gameId.trimmed().isEmpty()
        && snapshot.gameId.compare(gameId.trimmed(), Qt::CaseInsensitive) == 0;
}

inline bool questContextSnapshotIsFresh(const QuestContextSnapshot &snapshot,
                                        const qint64 freshnessWindowMs,
                                        const QDateTime &now = QDateTime::currentDateTimeUtc())
{
    return snapshot.valid
        && snapshot.capturedAt.isValid()
        && snapshot.capturedAt.msecsTo(now) <= freshnessWindowMs;
}
