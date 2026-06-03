#pragma once

#include <QJsonArray>
#include <QString>
#include <QVector>

namespace CharacterIntelligence
{

struct DevelopmentContentRegistryValidationIssue
{
    QString severity;
    QString entityType;
    QString entityId;
    QString message;
};

struct DevelopmentContentRegistry
{
    QJsonArray games;
    QJsonArray characters;
    QJsonArray builds;
    QJsonArray teams;
};

struct DevelopmentContentRegistryLoadResult
{
    bool success = false;
    DevelopmentContentRegistry registry;
    QVector<DevelopmentContentRegistryValidationIssue> issues;

    QStringList errorMessages() const;
};

class DevelopmentContentRegistryLoader final
{
public:
    DevelopmentContentRegistryLoadResult loadFromDirectory(const QString &directoryPath) const;

private:
    static QJsonArray readArrayFile(const QString &path,
                                    const QString &arrayKey,
                                    QVector<DevelopmentContentRegistryValidationIssue> *issues);
    static void validateRegistry(DevelopmentContentRegistryLoadResult *result);
    static void addIssue(QVector<DevelopmentContentRegistryValidationIssue> *issues,
                         const QString &entityType,
                         const QString &entityId,
                         const QString &message);
};

} // namespace CharacterIntelligence
