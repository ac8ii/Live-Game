#include "translation/terminology_dictionary.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace
{

TerminologyDictionary::MatchMode parseMatchMode(const QString &rawMode)
{
    return rawMode.trimmed().compare(QStringLiteral("contextual"), Qt::CaseInsensitive) == 0
        ? TerminologyDictionary::MatchMode::Contextual
        : TerminologyDictionary::MatchMode::Strict;
}

}

bool TerminologyDictionary::loadFromFile(const QString &path, QString *errorMessage)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to open terminology file: %1").arg(path);
        }
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!document.isObject())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Invalid terminology JSON document: %1").arg(parseError.errorString());
        }
        return false;
    }

    const QJsonArray jsonEntries = document.object().value(QStringLiteral("entries")).toArray();
    QVector<Entry> parsedEntries;
    parsedEntries.reserve(jsonEntries.size());

    for (const QJsonValue &value : jsonEntries)
    {
        const QJsonObject object = value.toObject();
        Entry entry;
        entry.source = object.value(QStringLiteral("source")).toString().trimmed();
        entry.target = object.value(QStringLiteral("target")).toString().trimmed();
        entry.preserveSource = object.value(QStringLiteral("preserve_source")).toBool(false);
        entry.wholeWord = object.value(QStringLiteral("whole_word")).toBool(true);
        entry.matchMode = parseMatchMode(object.value(QStringLiteral("match_mode")).toString());

        const QJsonArray aliases = object.value(QStringLiteral("aliases")).toArray();
        for (const QJsonValue &alias : aliases)
        {
            const QString aliasText = alias.toString().trimmed();
            if (!aliasText.isEmpty())
            {
                entry.aliases.append(aliasText);
            }
        }

        const QJsonArray contextKeywords = object.value(QStringLiteral("context_keywords")).toArray();
        for (const QJsonValue &keyword : contextKeywords)
        {
            const QString keywordText = keyword.toString().trimmed();
            if (!keywordText.isEmpty())
            {
                entry.contextKeywords.append(keywordText);
            }
        }

        if (!entry.source.isEmpty() && (!entry.target.isEmpty() || entry.preserveSource))
        {
            parsedEntries.append(entry);
        }
    }

    m_entries = parsedEntries;
    return !m_entries.isEmpty();
}

QVector<TerminologyDictionary::Entry> TerminologyDictionary::entries() const
{
    return m_entries;
}

bool TerminologyDictionary::isEmpty() const
{
    return m_entries.isEmpty();
}
