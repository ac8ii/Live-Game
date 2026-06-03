#pragma once

#include <QHash>
#include <QQueue>
#include <QString>
#include <QStringList>

enum class SpeakerEvidence
{
    DiarizationCluster,
    KnownSpeakerReference,
    VisualSpeakerName,
    ExplicitNameInText,
    GameProfileCastMatch,
    PreviousTurnContinuity,
    UserAlias,
    LowConfidenceHeuristic,
    ConflictingEvidence
};

QString speakerEvidenceLabel(SpeakerEvidence evidence);

struct DialogueAttributionInput
{
    QString segmentLineageId;
    QString providerSpeakerId;
    QString sourceText;
    int sourceRevision = 0;
    bool finalResult = true;
    qint64 segmentOpenedAtMs = 0;
    qint64 segmentEmittedAtMs = 0;
    qint64 completedAtMs = 0;
};

struct DialogueAttributionResult
{
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    QString speakerLabel;
    QString speakerName;
    QStringList speakerEvidence;
    double speakerConfidence = 0.0;
    int speakerSlot = 0;
    bool newTurn = false;
    bool providerAttributed = false;
    bool displaySpeakerPrefix = false;
    QString reason;
};

struct DialogueTurn
{
    QString sequenceId;
    qint64 sourceStartTimeMs = 0;
    qint64 sourceEndTimeMs = 0;
    QString rawTranscript;
    QString normalizedTranscript;
    QString arabicTranslation;
    QString displayText;
    QString speakerClusterId;
    QString speakerLabel;
    QString speakerName;
    double speakerConfidence = 0.0;
    QStringList speakerEvidence;
    QString tone;
    bool isContinuationOfPrevious = false;
    QString sceneContextSummary;
    QString finality;
};

class SpeakerRegistry final
{
public:
    struct Resolution
    {
        QString clusterId;
        QString displayLabel;
        QString characterName;
        double confidence = 0.0;
        QStringList evidence;
        bool displaySpeakerPrefix = false;
    };

    Resolution resolve(const QString &clusterId,
                       int speakerSlot,
                       double confidence,
                       const QStringList &evidence,
                       const QString &sourceText);
    void reset();

private:
    struct Entry
    {
        QString clusterId;
        QString displayLabel;
        QString characterName;
        QString pendingCandidateName;
        double confidence = 0.0;
        QStringList evidenceHistory;
        qint64 lastSeenAt = 0;
        QStringList recentLines;
        QStringList auditTrail;
        int conflictCount = 0;
    };

    QString labelForSlot(int speakerSlot);
    QString extractExplicitSelfName(const QString &sourceText) const;
    void rememberLine(Entry *entry, const QString &sourceText) const;

    QHash<QString, Entry> m_entries;
    int m_nextUnknownLabel = 1;
};

class DialogueMemory final
{
public:
    void observeTurn(const DialogueTurn &turn);
    QList<DialogueTurn> recentTurns() const;
    void reset();

private:
    QQueue<DialogueTurn> m_turns;
};

class DialogueAttributionEngine final
{
public:
    DialogueAttributionResult assignTurn(const DialogueAttributionInput &input);
    DialogueTurn buildDialogueTurn(const DialogueAttributionResult &attribution,
                                   const DialogueAttributionInput &input,
                                   const QString &arabicTranslation,
                                   const QString &finality);
    QString displayTextForTurn(const DialogueTurn &turn) const;
    void reset();

private:
    struct TurnState
    {
        QString segmentLineageId;
        QString turnId;
        QString speakerId;
        int speakerSlot = 0;
        int latestSourceRevision = 0;
        QString lastSourceText;
        qint64 lastEndedAtMs = 0;
        bool providerAttributed = false;
    };

    QString normalizeLineageId(const QString &lineageId) const;
    QString normalizeProviderSpeakerId(const QString &speakerId) const;
    int slotForProviderSpeaker(const QString &speakerId);
    int fallbackSlotForNewLineage(const DialogueAttributionInput &input, QString *reason) const;
    QString makeFallbackSpeakerId(int slot) const;
    QString makeTurnId(const QString &lineageId);
    void rememberTurn(const DialogueAttributionInput &input,
                      const DialogueAttributionResult &result,
                      const QString &sourceText);

    QHash<QString, TurnState> m_lineageTurns;
    QHash<QString, int> m_providerSpeakerSlots;
    SpeakerRegistry m_speakerRegistry;
    DialogueMemory m_dialogueMemory;
    TurnState m_lastTurn;
    int m_nextTurnNumber = 0;
};
