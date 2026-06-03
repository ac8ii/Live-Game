#include "ui/guide_repository.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QtGlobal>

#include <algorithm>

namespace
{

QStringList stringListFromArray(const QJsonArray &array)
{
    QStringList values;
    values.reserve(array.size());
    for (const QJsonValue &value : array)
    {
        const QString text = value.toString().trimmed();
        if (!text.isEmpty())
        {
            values.append(text);
        }
    }
    return values;
}

QString normalizedSearchText(QString text)
{
    text = text.trimmed().toCaseFolded();
    text.replace(QChar(0x0640), QString());
    return text;
}

QString plainText(QString html)
{
    html.replace(QRegularExpression(QStringLiteral("<[^>]*>")), QStringLiteral(" "));
    return html;
}

const QStringList &requiredTopicIds()
{
    static const QStringList ids{
        QStringLiteral("quick_start"),
        QStringLiteral("overlay_basics"),
        QStringLiteral("audio_source"),
        QStringLiteral("translation_quality"),
        QStringLiteral("game_context"),
        QStringLiteral("shortcuts"),
        QStringLiteral("troubleshooting_no_translation"),
        QStringLiteral("troubleshooting_fragmentation"),
        QStringLiteral("privacy"),
        QStringLiteral("performance_latency"),
        QStringLiteral("menu_map"),
    };
    return ids;
}

QSettings progressSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("LiveGame"), QStringLiteral("LiveGame"));
}

} // namespace

bool GuideRepository::load(const QString &resourcePath)
{
    m_topics.clear();
    m_topicIndexById.clear();
    m_errorString.clear();

    QFile file(resourcePath);
    if (!file.open(QIODevice::ReadOnly))
    {
        m_errorString = QStringLiteral("guide_json_open_failed");
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject())
    {
        m_errorString = QStringLiteral("guide_json_parse_failed: %1").arg(parseError.errorString());
        return false;
    }

    const QJsonArray topicsArray = document.object().value(QStringLiteral("topics")).toArray();
    for (const QJsonValue &value : topicsArray)
    {
        const GuideTopic topic = topicFromObject(value.toObject());
        if (topic.id.isEmpty() || topic.title.isEmpty() || topic.steps.isEmpty())
        {
            continue;
        }
        m_topicIndexById.insert(topic.id, m_topics.size());
        m_topics.append(topic);
    }

    std::sort(m_topics.begin(), m_topics.end(), [](const GuideTopic &left, const GuideTopic &right) {
        if (left.priority != right.priority)
        {
            return left.priority < right.priority;
        }
        return left.title.localeAwareCompare(right.title) < 0;
    });
    m_topicIndexById.clear();
    for (int index = 0; index < m_topics.size(); ++index)
    {
        m_topicIndexById.insert(m_topics.at(index).id, index);
    }

    QString validationError;
    if (!validateRequiredTopics(&validationError))
    {
        m_errorString = validationError;
        return false;
    }

    return true;
}

bool GuideRepository::isValid() const
{
    return m_errorString.isEmpty() && !m_topics.isEmpty();
}

QString GuideRepository::errorString() const
{
    return m_errorString;
}

QList<GuideTopic> GuideRepository::topics() const
{
    return m_topics;
}

const GuideTopic *GuideRepository::topicById(const QString &id) const
{
    const auto it = m_topicIndexById.constFind(id.trimmed());
    if (it == m_topicIndexById.cend())
    {
        return nullptr;
    }
    return &m_topics[*it];
}

QList<GuideTopic> GuideRepository::search(const QString &query, const QString &category) const
{
    const QString needle = normalizedSearchText(query);
    const QString normalizedCategory = category.trimmed();
    QList<GuideTopic> results;
    for (const GuideTopic &topic : m_topics)
    {
        if (!normalizedCategory.isEmpty()
            && normalizedCategory != QStringLiteral("الكل")
            && topic.category != normalizedCategory)
        {
            continue;
        }
        if (!needle.isEmpty() && !topicMatches(topic, needle))
        {
            continue;
        }
        results.append(topic);
    }
    return results;
}

bool GuideRepository::validateRequiredTopics(QString *errorMessage) const
{
    if (m_topics.size() < 10)
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("guide_validation_failed: expected_at_least_10_topics");
        }
        return false;
    }
    for (const QString &id : requiredTopicIds())
    {
        const GuideTopic *topic = topicById(id);
        if (topic == nullptr)
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("guide_validation_failed: missing_%1").arg(id);
            }
            return false;
        }
        if (topic->steps.isEmpty())
        {
            if (errorMessage != nullptr)
            {
                *errorMessage = QStringLiteral("guide_validation_failed: empty_%1").arg(id);
            }
            return false;
        }
    }
    return true;
}

GuideTopic GuideRepository::topicFromObject(const QJsonObject &object)
{
    GuideTopic topic;
    topic.id = object.value(QStringLiteral("id")).toString().trimmed();
    topic.title = object.value(QStringLiteral("title")).toString().trimmed();
    topic.subtitle = object.value(QStringLiteral("subtitle")).toString().trimmed();
    topic.category = object.value(QStringLiteral("category")).toString().trimmed();
    topic.tags = stringListFromArray(object.value(QStringLiteral("tags")).toArray());
    topic.estimatedReadSeconds = object.value(QStringLiteral("estimatedReadSeconds")).toInt();
    topic.priority = object.value(QStringLiteral("priority")).toInt(1000);
    topic.heroVisualKey = object.value(QStringLiteral("heroVisualKey")).toString().trimmed();
    topic.relatedRoute = object.value(QStringLiteral("relatedRoute")).toString().trimmed();
    topic.relatedSettingKey = object.value(QStringLiteral("relatedSettingKey")).toString().trimmed();
    const QJsonArray stepsArray = object.value(QStringLiteral("steps")).toArray();
    for (const QJsonValue &value : stepsArray)
    {
        const GuideStep step = stepFromObject(value.toObject());
        if (!step.title.isEmpty() && !step.bodyHtml.isEmpty())
        {
            topic.steps.append(step);
        }
    }
    return topic;
}

GuideStep GuideRepository::stepFromObject(const QJsonObject &object)
{
    GuideStep step;
    step.title = object.value(QStringLiteral("title")).toString().trimmed();
    step.bodyHtml = object.value(QStringLiteral("bodyHtml")).toString().trimmed();
    if (step.bodyHtml.isEmpty())
    {
        step.bodyHtml = object.value(QStringLiteral("body")).toString().trimmed().toHtmlEscaped();
    }
    step.visualKey = object.value(QStringLiteral("visualKey")).toString().trimmed();
    step.calloutType = object.value(QStringLiteral("calloutType")).toString(QStringLiteral("info")).trimmed();
    step.keyTerms = stringListFromArray(object.value(QStringLiteral("keyTerms")).toArray());
    step.primaryActionLabel = object.value(QStringLiteral("primaryActionLabel")).toString().trimmed();
    step.targetUiKey = object.value(QStringLiteral("targetUiKey")).toString().trimmed();
    return step;
}

bool GuideRepository::topicMatches(const GuideTopic &topic, const QString &needle)
{
    QStringList haystack{
        topic.title,
        topic.subtitle,
        topic.category,
        topic.tags.join(QLatin1Char(' ')),
    };
    for (const GuideStep &step : topic.steps)
    {
        haystack.append(step.title);
        haystack.append(plainText(step.bodyHtml));
        haystack.append(step.keyTerms.join(QLatin1Char(' ')));
    }
    return normalizedSearchText(haystack.join(QLatin1Char(' '))).contains(needle);
}

GuideProgress GuideProgressStore::load() const
{
    QSettings settings = progressSettings();
    GuideProgress progress;
    const QStringList completed = settings.value(QStringLiteral("guide/completed_topic_ids")).toStringList();
    progress.completedTopicIds = QSet<QString>(completed.cbegin(), completed.cend());
    progress.lastOpenedTopicId = settings.value(QStringLiteral("guide/last_opened_topic_id")).toString();

    settings.beginGroup(QStringLiteral("guide/last_step_by_topic"));
    const QStringList keys = settings.childKeys();
    for (const QString &key : keys)
    {
        progress.lastStepByTopicId.insert(key, settings.value(key).toInt());
    }
    settings.endGroup();
    return progress;
}

void GuideProgressStore::save(const GuideProgress &progress) const
{
    QSettings settings = progressSettings();
    QStringList completed = progress.completedTopicIds.values();
    completed.sort();
    settings.setValue(QStringLiteral("guide/completed_topic_ids"), completed);
    settings.setValue(QStringLiteral("guide/last_opened_topic_id"), progress.lastOpenedTopicId);
    settings.remove(QStringLiteral("guide/last_step_by_topic"));
    settings.beginGroup(QStringLiteral("guide/last_step_by_topic"));
    for (auto it = progress.lastStepByTopicId.cbegin(); it != progress.lastStepByTopicId.cend(); ++it)
    {
        settings.setValue(it.key(), it.value());
    }
    settings.endGroup();
    settings.sync();
}

void GuideProgressStore::markOpened(GuideProgress *progress, const QString &topicId, const int stepIndex) const
{
    if (progress == nullptr || topicId.trimmed().isEmpty())
    {
        return;
    }
    progress->lastOpenedTopicId = topicId.trimmed();
    progress->lastStepByTopicId.insert(topicId.trimmed(), qMax(0, stepIndex));
    save(*progress);
}

void GuideProgressStore::markCompleted(GuideProgress *progress, const QString &topicId) const
{
    if (progress == nullptr || topicId.trimmed().isEmpty())
    {
        return;
    }
    progress->completedTopicIds.insert(topicId.trimmed());
    progress->lastOpenedTopicId = topicId.trimmed();
    save(*progress);
}
