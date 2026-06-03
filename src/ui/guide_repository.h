#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>

struct GuideStep
{
    QString title;
    QString bodyHtml;
    QString visualKey;
    QString calloutType;
    QStringList keyTerms;
    QString primaryActionLabel;
    QString targetUiKey;
};

struct GuideTopic
{
    QString id;
    QString title;
    QString subtitle;
    QString category;
    QStringList tags;
    int estimatedReadSeconds = 0;
    int priority = 0;
    QString heroVisualKey;
    QString relatedRoute;
    QString relatedSettingKey;
    QList<GuideStep> steps;
};

struct GuideProgress
{
    QSet<QString> completedTopicIds;
    QString lastOpenedTopicId;
    QHash<QString, int> lastStepByTopicId;
};

class GuideRepository
{
public:
    bool load(const QString &resourcePath = QStringLiteral(":/guides/ar/livegame_guides.json"));
    bool isValid() const;
    QString errorString() const;
    QList<GuideTopic> topics() const;
    const GuideTopic *topicById(const QString &id) const;
    QList<GuideTopic> search(const QString &query, const QString &category) const;
    bool validateRequiredTopics(QString *errorMessage = nullptr) const;

private:
    static GuideTopic topicFromObject(const QJsonObject &object);
    static GuideStep stepFromObject(const QJsonObject &object);
    static bool topicMatches(const GuideTopic &topic, const QString &needle);

    QList<GuideTopic> m_topics;
    QHash<QString, int> m_topicIndexById;
    QString m_errorString;
};

class GuideProgressStore
{
public:
    GuideProgress load() const;
    void save(const GuideProgress &progress) const;
    void markOpened(GuideProgress *progress, const QString &topicId, int stepIndex) const;
    void markCompleted(GuideProgress *progress, const QString &topicId) const;
};
