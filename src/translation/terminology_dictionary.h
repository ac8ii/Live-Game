#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

class TerminologyDictionary
{
public:
    enum class MatchMode
    {
        Strict,
        Contextual
    };

    struct Entry
    {
        QString source;
        QString target;
        QStringList aliases;
        QStringList contextKeywords;
        bool preserveSource = false;
        bool wholeWord = true;
        MatchMode matchMode = MatchMode::Strict;
    };

    bool loadFromFile(const QString &path, QString *errorMessage = nullptr);
    QVector<Entry> entries() const;
    bool isEmpty() const;

private:
    QVector<Entry> m_entries;
};
