#pragma once

#include <QHash>
#include <QString>

#include "streaming/StreamingTypes.hpp"

struct StablePrefixSettings
{
    int minStableChars = 18;
    int minStableWords = 3;
    int stabilityRepeats = 2;
    int previewDebounceMs = 180;
};

struct StablePrefixResult
{
    QString itemId;
    QString stableText;
    bool eligible = false;
    bool final = false;
    int sourceRevision = 0;
};

class StablePrefixDetector final
{
public:
    void configure(const StablePrefixSettings &settings);
    void reset();
    StablePrefixResult observe(const StreamingTranscriptEvent &event, qint64 nowMs);

private:
    struct ItemState
    {
        QString previousText;
        QString candidatePrefix;
        QString lastEmittedPrefix;
        int candidateRepeats = 0;
        qint64 candidateFirstSeenMs = 0;
    };

    static QString stableCandidateFor(const QString &previousText, const QString &newText);
    static QString trimToWordBoundary(QString text);
    static int wordCount(const QString &text);
    bool meetsMinimums(const QString &text, bool final) const;

    StablePrefixSettings m_settings;
    QHash<QString, ItemState> m_items;
};
