#include "translation/proper_noun_dictionary.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

bool ProperNounDictionary::loadFromFile(const QString &path, QString *errorMessage)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to open proper noun file: %1").arg(path);
        }
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!document.isObject())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Invalid proper noun JSON document: %1").arg(parseError.errorString());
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
        entry.canonical = object.value(QStringLiteral("canonical")).toString().trimmed();
        entry.render = object.value(QStringLiteral("render")).toString().trimmed();
        entry.wholeWord = object.value(QStringLiteral("whole_word")).toBool(true);

        const QJsonArray aliases = object.value(QStringLiteral("aliases")).toArray();
        for (const QJsonValue &alias : aliases)
        {
            const QString aliasText = alias.toString().trimmed();
            if (!aliasText.isEmpty())
            {
                entry.aliases.append(aliasText);
            }
        }

        if (entry.render.isEmpty())
        {
            entry.render = entry.canonical;
        }

        if (!entry.canonical.isEmpty() && !entry.render.isEmpty())
        {
            parsedEntries.append(entry);
        }
    }

    m_entries = parsedEntries;
    return !m_entries.isEmpty();
}

QVector<ProperNounDictionary::Entry> ProperNounDictionary::entries() const
{
    return m_entries;
}

bool ProperNounDictionary::isEmpty() const
{
    return m_entries.isEmpty();
}
