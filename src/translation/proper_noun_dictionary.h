#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

class ProperNounDictionary
{
public:
    struct Entry
    {
        QString canonical;
        QString render;
        QStringList aliases;
        bool wholeWord = true;
    };

    bool loadFromFile(const QString &path, QString *errorMessage = nullptr);
    QVector<Entry> entries() const;
    bool isEmpty() const;

private:
    QVector<Entry> m_entries;
};
