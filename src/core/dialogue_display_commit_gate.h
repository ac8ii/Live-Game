#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

#include "core/types.h"

struct DialogueDisplayCandidate
{
    QString text;
    QString sourceText;
    QString logicalRequestId;
    QString subtitleUnitId;
    QString revisionId;
    QString revisionKind;
    QString sourceMaturity;
    QString supersedesRevisionId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    bool dialogueMetadataValidated = false;
    qint64 sequence = 0;
    int sourceRevision = 0;
    bool finalPresentation = true;
    SubtitleSource source = SubtitleSource::Audio;
    VisualTextType visualTextType = VisualTextType::Unknown;
    QString visualRegionId;
    int visualRevision = 0;
    QString visualSourceTextHash;
    QDateTime visualCaptureTimestamp;
    bool controllerApprovedProvisional = false;
    bool controllerApprovedForDisplay = false;
    QString speechEpochId;
    qint64 sourceSequenceId = 0;
    QString commitKind;
    QString resultType;
    QString progressiveUtteranceId;
    qint64 progressiveRevision = 0;
    int stablePrefixLength = 0;
    int mutableTailStart = 0;
    QString progressivePatchKind;
    QString appendSuffix;
    QString replacementTail;
    bool progressiveFinal = false;
    ProgressivePatchScope progressivePatchScope = ProgressivePatchScope::LogicalUtterance;
    QString progressiveChainId;
    QString paragraphOwnerKey;
    qint64 baseRevision = -1;
    quint64 baseLogicalHash = 0;
    int stablePrefixGraphemes = -1;
    QString joiner;
};

struct DialogueDisplayCommitResult
{
    bool accepted = false;
    bool published = false;
    QString reason;
};

class CommittedSubtitlePublisher
{
public:
    virtual ~CommittedSubtitlePublisher() = default;
    virtual void publishCommittedSubtitle(const DialogueDisplayCandidate &candidate) = 0;
};

class DialogueDisplayCommitGate final : public QObject
{
    Q_OBJECT

public:
    explicit DialogueDisplayCommitGate(QObject *parent = nullptr);

    void setPublisher(CommittedSubtitlePublisher *publisher);
    void setAllowLiveRewrite(bool allowLiveRewrite);
    void reset();

    DialogueDisplayCommitResult submitCandidate(const DialogueDisplayCandidate &candidate);

    bool hasCommitted(const QString &dialogueUnitId) const;
    int committedCount() const;
    int overlayPublishCount() const;
    QStringList committedDialogueUnitIds() const;

private:
    struct CommittedLine
    {
        QString unitId;
        QString textHash;
        QString sourceHash;
        QString speechEpochId;
        qint64 sequence = 0;
        qint64 sourceSequenceId = 0;
        int sourceRevision = 0;
        QString progressiveUtteranceId;
        qint64 progressiveRevision = 0;
        bool finalPresentation = false;
    };

    static QString normalizeDisplayText(const QString &text);
    static QString comparableHash(const QString &text);
    static bool isGenericSpeakerLabel(const QString &text);
    static bool containsMetaHallucination(const QString &text);
    static bool hasSpeakerLabelLeak(const QString &text);

    DialogueDisplayCommitResult reject(const DialogueDisplayCandidate &candidate, const QString &reason) const;
    DialogueDisplayCandidate sanitizedCandidate(const DialogueDisplayCandidate &candidate) const;

    CommittedSubtitlePublisher *m_publisher = nullptr;
    bool m_allowLiveRewrite = false;
    QHash<QString, CommittedLine> m_committedByUnitId;
    QHash<QString, CommittedLine> m_committedBySourceHash;
    int m_overlayPublishCount = 0;
};
