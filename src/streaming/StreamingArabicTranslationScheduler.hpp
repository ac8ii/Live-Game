#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

#include "context/intelligence_context.h"
#include "core/types.h"
#include "streaming/StreamingTypes.hpp"
#include "translation/translation_context_builder.h"

class OpenAiTranslator;

struct StreamingTranslationConfig
{
    bool enabled = false;
    QString apiKey;
    QString model;
    QString pipelineSessionId;
    QString pipelineMode = QStringLiteral("LegacyBatch");
    GameContextSnapshot gameContext;
    int previewDebounceMs = 180;
    int minStableChars = 18;
    int minStableWords = 3;
    int stabilityRepeats = 2;
    int finalTimeoutMs = 8000;
};
Q_DECLARE_METATYPE(StreamingTranslationConfig)

class StreamingArabicTranslationScheduler final : public QObject
{
    Q_OBJECT

public:
    explicit StreamingArabicTranslationScheduler(QObject *parent = nullptr);

    StreamingTranslationDiagnostics diagnostics() const;

public slots:
    void configure(const StreamingTranslationConfig &config);
    void setEnabled(bool enabled);
    void reset();
    void onSourceCommit(const StreamingSourceCommitEvent &event);

signals:
    void arabicPreviewUpdated(const StreamingArabicTranslationEvent &event);
    void arabicTranslationFinalized(const StreamingArabicTranslationEvent &event);
    void streamingTranslationDiagnosticsChanged(const StreamingTranslationDiagnostics &diagnostics);

private slots:
    void onTranslationReady(const TranslationResult &result);
    void onRequestDropped(const QueueDropEvent &event);

private:
    struct ItemState
    {
        int activeRevision = 0;
        bool finalReceived = false;
        QString activeRequestId;
        QString committedSourceText;
        QString committedArabicText;
    };

    struct RequestMeta
    {
        QString itemId;
        QString subtitleUnitId;
        QString sourceText;
        QString stableSourceText;
        QString fullStableSourceContext;
        QString newSourceSuffix;
        QString previousCommittedSourceText;
        QString previousCommittedArabicText;
        bool preview = false;
        bool final = false;
        bool correction = false;
        int sourceRevision = 0;
        qint64 sourceFirstAudioMs = 0;
        qint64 firstAudioSentMs = 0;
        qint64 firstTranscriptDeltaMs = 0;
        qint64 finalTranscriptMs = 0;
        qint64 transcriptEventMs = 0;
        qint64 startedMs = 0;
        QString pipelineSessionId;
        QString streamingUtteranceId;
        QString traceId;
        StreamingSourceCommitKind commitKind = StreamingSourceCommitKind::StableDeltaCommit;
    };

    void startTranslationRequest(const StreamingSourceCommitEvent &event, bool correctionOverride = false);
    TranslationRequest buildTranslationRequest(const QString &requestId,
                                               const StreamingSourceCommitEvent &event,
                                               const QString &sourceText,
                                               bool preview,
                                               bool correction) const;
    bool isActiveStreamingCommit(const StreamingSourceCommitEvent &event, QString *reason) const;
    bool usefulSourceText(const QString &text) const;
    bool usefulArabicText(const QString &text) const;
    bool continuationLooksAppendable(const RequestMeta &meta, const QString &arabicText, QString *reason) const;
    void markStale(const QString &requestId);
    void recordStaleDrop(const QString &itemId, int eventRevision, int activeRevision, const QString &reason);
    void recordError(const QString &itemId, const QString &code, const QString &message);
    void emitDiagnostics();
    static int revisionFor(const StreamingSourceCommitEvent &event);
    static qint64 nowMs();
    static QString sanitized(const QString &message);
    static QString normalizedComparable(QString text);

    StreamingTranslationConfig m_config;
    StreamingTranslationDiagnostics m_diagnostics;
    TranslationContextBuilder m_contextBuilder;
    OpenAiTranslator *m_translator = nullptr;
    QHash<QString, ItemState> m_items;
    QHash<QString, RequestMeta> m_requests;
    QSet<QString> m_staleRequestIds;
    bool m_enabled = false;
};
