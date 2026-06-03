#pragma once

#include <QMutex>
#include <QString>
#include <QStringList>
#include <QVector>

#include "translation/proper_noun_dictionary.h"

struct PreparedTranslationContext;

class ProperNounEngine
{
public:
    bool loadDictionary(const QString &path, QString *errorMessage = nullptr);
    bool isEmpty() const;

    QString canonicalize(const QString &sourceText) const;
    QString canonicalize(const QString &sourceText, const QStringList &preferredTerms, bool contextBounded) const;
    void protectContext(PreparedTranslationContext *context) const;

private:
    struct Candidate
    {
        int start = 0;
        int length = 0;
        QString replacement;
        int entryIndex = -1;
    };

    QString applyCandidates(const QString &text, const QVector<Candidate> &candidates) const;
    QVector<ProperNounDictionary::Entry> scopedEntries(const QStringList &preferredTerms, bool contextBounded) const;
    QVector<Candidate> collectCanonicalizationCandidates(const QString &sourceText,
                                                         const QVector<ProperNounDictionary::Entry> &entries) const;
    QVector<Candidate> collectProtectionCandidates(const QString &sourceText,
                                                   const QVector<ProperNounDictionary::Entry> &entries) const;
    QVector<Candidate> filterCandidates(QVector<Candidate> candidates) const;
    QString canonicalizeFuzzyTokens(const QString &sourceText,
                                    const QVector<ProperNounDictionary::Entry> &entries) const;
    QString rebuildGlossaryPrompt(const PreparedTranslationContext &context) const;

    static QString tokenForIndex(int index);
    static QString normalizedSignature(const QString &text);
    static int editDistance(const QString &left, const QString &right, int maxDistance);
    static int fuzzyThreshold(const QString &signature);

    mutable QMutex m_stateMutex;
    ProperNounDictionary m_dictionary;
};

