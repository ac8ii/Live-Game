#pragma once

#include <QHash>
#include <QMutex>
#include <QString>
#include <QStringList>

#include "translation/terminology_dictionary.h"

struct PreparedTranslationContext
{
    QString sourceText;
    QString preparedText;
    QString glossaryPrompt;
    QString activeGameId;
    QString activeGameDisplayName;
    QString gameContextSource;
    QHash<QString, QString> tokenOutputs;
    QStringList protectedProperNouns;
    QStringList contextProtectedTerms;
    QStringList contextPreserveTerms;
    QStringList allowedLatinTerms;
};

class GamingContextEngine
{
public:
    bool loadDictionary(const QString &path, QString *errorMessage = nullptr);
    void setEnabled(bool enabled);
    bool isEnabled() const;

    PreparedTranslationContext prepareForTranslation(const QString &sourceText) const;
    QString finalizeTranslation(QString translatedText, const PreparedTranslationContext &context) const;

private:
    struct Candidate
    {
        int start = 0;
        int length = 0;
        QString matchedText;
        QString targetText;
        bool preserveSource = false;
    };

    bool hasGameplayContext(const QString &sourceText,
                            const TerminologyDictionary::Entry &entry,
                            const QString &matchedText) const;
    QVector<Candidate> collectCandidates(const QString &sourceText,
                                         const QVector<TerminologyDictionary::Entry> &entries) const;

    mutable QMutex m_stateMutex;
    TerminologyDictionary m_dictionary;
    bool m_enabled = true;
};
