#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include "streaming/StablePrefixDetector.hpp"
#include "streaming/StreamingTypes.hpp"

class StreamingTranscriptAuthority final : public QObject
{
    Q_OBJECT

public:
    explicit StreamingTranscriptAuthority(QObject *parent = nullptr);

    StreamingTranscriptAuthorityDiagnostics diagnostics() const;
    LiveTranscriptUnit unitForItem(const QString &itemId) const;

public slots:
    void configure(const StablePrefixSettings &settings);
    void reset();
    void onTranscriptEvent(const StreamingTranscriptEvent &event);
    void onArabicTranslationEvent(const StreamingArabicTranslationEvent &event);

signals:
    void sourceCommitReady(const StreamingSourceCommitEvent &event);
    void diagnosticsChanged(const StreamingTranscriptAuthorityDiagnostics &diagnostics);

private:
    LiveTranscriptUnit &unitForEvent(const StreamingTranscriptEvent &event);
    void handleDelta(const StreamingTranscriptEvent &event, qint64 nowMs);
    void handleFinal(const StreamingTranscriptEvent &event, qint64 nowMs);
    void emitStableCommit(LiveTranscriptUnit &unit,
                          const StreamingTranscriptEvent &event,
                          const QString &fullStableText,
                          const QString &newSuffix,
                          StreamingSourceCommitKind kind,
                          qint64 nowMs,
                          const QString &correctionReason = QString());
    bool usefulText(const QString &text) const;
    bool finalCompatibleWithCommitted(const LiveTranscriptUnit &unit, const QString &finalText) const;
    void recordEmptySuppressed(const StreamingTranscriptEvent &event, const QString &reason);
    void recordTruncationSuspect(const StreamingTranscriptEvent &event, const QString &reason);
    void emitDiagnostics();
    static QString subtitleUnitIdFor(const QString &itemId);
    static QString normalizedComparable(QString text);
    static qint64 nowMs();

    QHash<QString, LiveTranscriptUnit> m_units;
    StablePrefixDetector m_detector;
    StreamingTranscriptAuthorityDiagnostics m_diagnostics;
};
