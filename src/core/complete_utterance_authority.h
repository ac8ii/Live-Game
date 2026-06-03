#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

class CompleteUtteranceAuthority final
{
public:
    static constexpr bool HighAccuracySpeechCompletenessMode = true;

    enum class Action
    {
        Held,
        Accepted,
        Promoted,
        CorrectionPromoted,
        DowngradeBlocked,
        DuplicateIgnored
    };

    struct SourceCandidate
    {
        QString utteranceId;
        QString epochId;
        QString sourceText;
        QString sourceHash;
        int sourceRevision = 0;
        qint64 sourceSequenceId = 0;
        qint64 observedAtMs = 0;
        qint64 lastAudioActivityMs = 0;
        qint64 audioDurationMs = 0;
        bool finalCandidate = false;
        bool rolling = false;
        bool continuation = false;
        QStringList protectedTerms;
        QStringList preserveTerms;
        QStringList allowedLatinTerms;
    };

    struct SourceDecision
    {
        Action action = Action::Held;
        bool shouldTranslate = false;
        bool standaloneShort = false;
        bool fullerPromoted = false;
        bool correctionPromoted = false;
        bool forcedRetranslate = false;
        bool staleOlderTranslationShouldDemote = false;
        bool finalCandidate = false;
        bool completeEnoughForBaseTranslation = false;
        bool completeEnoughForFinalTranslation = false;
        bool deepDialogueMode = false;
        QString utteranceId;
        QString epochId;
        QString sourceText;
        QString sourceHash;
        QString previousBestText;
        QString reason;
        QString completenessLevel;
        int sourceRevision = 0;
        int previousBestRevision = 0;
    };

    struct TranslationResultDecision
    {
        bool accepted = false;
        bool stale = false;
        QString reason;
    };

    struct StateSnapshot
    {
        QString utteranceId;
        QString epochId;
        QString currentBestSourceText;
        QString currentBestSourceHash;
        int currentBestSourceRevision = 0;
        int currentBestSourceChars = 0;
        int currentBestSourceWords = 0;
        int currentBestClauseCount = 0;
        QString lastSttText;
        qint64 lastSttArrivalMs = 0;
        qint64 lastAudioActivityMs = 0;
        bool provisionalTranslationSent = false;
        bool finalTranslationSent = false;
        int visibleRevision = 0;
        int translatedRevision = 0;
        int pendingFullerRevision = 0;
        bool isFinalCandidate = false;
        bool isCompleteEnoughForBaseTranslation = false;
        bool isCompleteEnoughForFinalTranslation = false;
        bool deepDialogueMode = false;
    };

    SourceDecision observeSource(const SourceCandidate &candidate);
    void markTranslationRequested(const QString &utteranceId, int sourceRevision, bool finalRequest);
    TranslationResultDecision observeTranslationResult(const QString &utteranceId,
                                                       int sourceRevision,
                                                       const QString &sourceHash,
                                                       bool provisional) const;
    void markVisible(const QString &utteranceId, int sourceRevision, bool finalPresentation);
    StateSnapshot snapshot(const QString &utteranceId) const;
    QStringList recentAcceptedSourceSnippets(int limit = 2) const;
    void reset();

    static int wordCount(const QString &text);
    static int clauseCount(const QString &text);
    static QString normalized(const QString &text);
    static bool isStandaloneShortCommand(const QString &text);
    static bool shouldUseDeepDialogueMode(const QString &sourceText, const QStringList &terms = {});
    static bool isDeepDialogueOutputStructurallyComplete(const QString &sourceText,
                                                         const QString &outputText,
                                                         const QStringList &protectedTerms = {},
                                                         QString *reason = nullptr);

private:
    struct UtteranceState
    {
        StateSnapshot snapshot;
        QString normalizedBest;
        QStringList recentAcceptedSnippets;
    };

    static QString sourceHashFor(const QString &text);
    static bool containsSubsequence(const QStringList &larger, const QStringList &smaller);
    static bool isFullerThan(const QString &candidate,
                             const QString &previous,
                             const QStringList &candidateTerms,
                             const QStringList &previousTerms,
                             QString *reason = nullptr);
    static bool isLikelyCorrection(const QString &candidate,
                                   const QString &previous,
                                   const QStringList &candidateTerms,
                                   const QStringList &previousTerms,
                                   QString *reason = nullptr);
    static bool isDangerouslyShort(const SourceCandidate &candidate, QString *reason = nullptr);
    static QStringList presentTerms(const QString &text, const QStringList &terms);
    static void appendRecentSnippet(QStringList *snippets, const QString &text);

    QHash<QString, UtteranceState> m_states;
};
