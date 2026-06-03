#include "context/context_ai_client.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

#include <limits>

#include "core/logging.h"
#include "core/openai_model_config.h"
#include "core/utility.h"

namespace
{

QString defaultContextModel()
{
    return activeOpenAiTextModelOrDesired();
}

QString extractApiError(const QJsonObject &root)
{
    return root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
}

QString taskTypeName(const ContextAiTaskType type)
{
    switch (type)
    {
    case ContextAiTaskType::IdentifyGame:
        return QStringLiteral("identify_game");
    case ContextAiTaskType::ClassifyUnknownTerm:
        return QStringLiteral("classify_unknown_term");
    case ContextAiTaskType::ResolveAmbiguity:
        return QStringLiteral("resolve_ambiguity");
    case ContextAiTaskType::ContextualRefineHint:
        return QStringLiteral("contextual_refine_hint");
    }

    return QStringLiteral("unknown");
}


bool responseCompletedCleanly(const QJsonObject &root)
{
    const QString status = root.value(QStringLiteral("status")).toString().trimmed();
    const QString incompleteReason = root.value(QStringLiteral("incomplete_details"))
                                         .toObject()
                                         .value(QStringLiteral("reason"))
                                         .toString()
                                         .trimmed();
    return status.compare(QStringLiteral("completed"), Qt::CaseInsensitive) == 0
        && incompleteReason.isEmpty();
}
QStringList uniqueSortedTerms(QStringList terms)
{
    for (QString &term : terms)
    {
        term = term.trimmed();
    }

    terms.removeAll(QString());
    terms.removeDuplicates();
    terms.sort(Qt::CaseInsensitive);
    return terms;
}

QString limitedJoinedTerms(QStringList terms, const int maxTerms = 12)
{
    terms = uniqueSortedTerms(terms);
    if (terms.size() > maxTerms)
    {
        terms = terms.mid(0, maxTerms);
    }

    return terms.join(QStringLiteral(", "));
}

QString systemPromptForTask(const ContextAiTaskType type)
{
    switch (type)
    {
    case ContextAiTaskType::IdentifyGame:
        return QStringLiteral(
            "You map a running PC game signature to one known local game id. "
            "Choose only from the provided candidates or return unknown. "
            "Return strict JSON only with keys: game_id, display_name, confidence, rationale.");
    case ContextAiTaskType::ClassifyUnknownTerm:
        return QStringLiteral(
            "You classify one repeated unknown game term. "
            "Choose one category only: protected_term, preserve_term, allowed_latin_term, ignore, uncertain. "
            "Return strict JSON only with keys: term, category, confidence, protected_terms, preserve_terms, allowed_latin_terms, rationale.");
    case ContextAiTaskType::ResolveAmbiguity:
        return QStringLiteral(
            "You resolve only the minimal game-dialogue ambiguity needed to protect terminology and meaning. "
            "Return strict JSON only with keys: hint, protected_terms, preserve_terms, allowed_latin_terms, confidence, rationale.");
    case ContextAiTaskType::ContextualRefineHint:
        return QStringLiteral(
            "You provide one short context hint for an Arabic subtitle refiner. "
            "Do not rewrite the subtitle. "
            "Return strict JSON only with keys: hint, protected_terms, preserve_terms, allowed_latin_terms, confidence, rationale.");
    }

    return QStringLiteral("Return strict JSON only.");
}

QStringList stringListFromJson(const QJsonObject &object, const QString &key)
{
    QStringList values;
    const QJsonArray array = object.value(key).toArray();
    values.reserve(array.size());

    for (const QJsonValue &value : array)
    {
        const QString stringValue = value.toString().trimmed();
        if (!stringValue.isEmpty())
        {
            values.append(stringValue);
        }
    }

    return uniqueSortedTerms(values);
}

}

ContextAiClient::ContextAiClient(QObject *parent)
    : QObject(parent)
{
}

bool ContextAiClient::isAvailable() const
{
    return !m_apiKey.trimmed().isEmpty();
}

void ContextAiClient::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    if (m_apiKey.isEmpty())
    {
        abortAll();
        resetSession();
    }
}

void ContextAiClient::setSessionGeneration(const quint64 generation)
{
    m_sessionGeneration = generation;
}

void ContextAiClient::resetSession()
{
    if (m_pending.reply != nullptr)
    {
        m_pending.reply->abort();
    }

    m_queue.clear();
    m_cache.clear();
    m_cacheInsertedAt.clear();
    m_lastAttempts.clear();
    m_pendingCacheKeys.clear();
}

void ContextAiClient::enqueueIdentifyGame(const IdentifyGameAiRequest &request)
{
    enqueueTask(makeTask(request));
}

void ContextAiClient::enqueueUnknownTermClassification(const UnknownTermClassificationRequest &request)
{
    enqueueTask(makeTask(request));
}

void ContextAiClient::enqueueAmbiguityResolution(const ResolveAmbiguityRequest &request)
{
    enqueueTask(makeTask(request));
}

void ContextAiClient::enqueueContextualRefineHint(const ContextualRefineHintRequest &request)
{
    enqueueTask(makeTask(request));
}

void ContextAiClient::abortAll()
{
    m_queue.clear();
    m_pendingCacheKeys.clear();
    if (m_pending.reply != nullptr)
    {
        m_pending.reply->abort();
    }
}

void ContextAiClient::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

void ContextAiClient::enqueueTask(const InternalTask &task)
{
    if (!isAvailable())
    {
        return;
    }

    const QString cacheKey = buildCacheKey(task);
    pruneCache();
    pruneAttempts();

    const auto cachedIt = m_cache.constFind(cacheKey);
    if (cachedIt != m_cache.cend())
    {
        emitCachedResult(task, cachedIt.value());
        return;
    }

    if (isWithinCooldown(cacheKey, task.type) || m_pendingCacheKeys.contains(cacheKey))
    {
        return;
    }

    if (m_queue.size() >= MaxQueueDepth)
    {
        logWarning(QStringLiteral("ContextAI"),
                   QStringLiteral("Dropped %1 task because the context-assist queue is saturated.").arg(taskTypeName(task.type)));
        return;
    }

    m_lastAttempts.insert(cacheKey, QDateTime::currentDateTimeUtc());
    m_pendingCacheKeys.insert(cacheKey);
    m_queue.enqueue(task);
    if (!m_busy)
    {
        processNext();
    }
}

void ContextAiClient::processNext()
{
    if (m_busy || m_queue.isEmpty() || !isAvailable())
    {
        return;
    }

    ensureNetwork();

    m_busy = true;
    m_pending.task = m_queue.dequeue();
    m_pending.timedOut = false;

    QNetworkRequest request(QUrl(QStringLiteral("https://api.openai.com/v1/responses")));
    request.setRawHeader("Authorization", QByteArray("Bearer ") + m_apiKey.toUtf8());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setRawHeader("Accept", "application/json");
    request.setTransferTimeout(m_pending.task.timeoutMs);

    m_pending.reply = m_network->post(request, buildRequestBody(m_pending.task));
    m_pending.timer = new QTimer(this);
    m_pending.timer->setSingleShot(true);

    connect(m_pending.timer, &QTimer::timeout, this, [this]() {
        m_pending.timedOut = true;
        if (m_pending.reply != nullptr)
        {
            m_pending.reply->abort();
        }
    });

    connect(m_pending.reply, &QNetworkReply::finished, this, [this]() {
        if (m_pending.timer != nullptr)
        {
            m_pending.timer->stop();
            m_pending.timer->deleteLater();
        }

        const InternalTask completedTask = m_pending.task;
        const QString cacheKey = buildCacheKey(completedTask);
        InternalResult result = parseReply(completedTask, m_pending.reply, m_pending.timedOut);
        if (m_pending.reply != nullptr)
        {
            m_pending.reply->deleteLater();
        }

        m_pending.reply = nullptr;
        m_pending.timer = nullptr;
        m_pending.timedOut = false;
        m_busy = false;
        m_pendingCacheKeys.remove(cacheKey);

        const bool currentGeneration = completedTask.sessionGeneration == m_sessionGeneration;
        if (currentGeneration && result.success)
        {
            m_cache.insert(cacheKey, result);
            m_cacheInsertedAt.insert(cacheKey, QDateTime::currentDateTimeUtc());
            pruneCache();
        }

        if (currentGeneration)
        {
            dispatchResult(completedTask, result);
        }
        processNext();
    });

    m_pending.timer->start(m_pending.task.timeoutMs);
}

ContextAiClient::InternalTask ContextAiClient::makeTask(const IdentifyGameAiRequest &request) const
{
    InternalTask task;
    task.taskId = request.taskId.trimmed();
    task.type = ContextAiTaskType::IdentifyGame;
    task.sessionGeneration = request.sessionGeneration;
    task.key = request.signatureKey.trimmed();
    task.primaryText = QStringLiteral("process=%1\ntitle=%2\nsignature=%3")
                           .arg(request.processName.trimmed(),
                                request.windowTitle.trimmed(),
                                request.normalizedSignature.trimmed());
    for (int i = 0; i < qMin(request.candidateGameIds.size(), request.candidateDisplayNames.size()); ++i)
    {
        task.candidates.append(QStringLiteral("%1|%2")
                                   .arg(request.candidateGameIds.at(i).trimmed(),
                                        request.candidateDisplayNames.at(i).trimmed()));
    }
    if (task.candidates.isEmpty())
    {
        task.candidates = uniqueSortedTerms(request.candidateGameIds);
    }
    task.timeoutMs = request.timeoutMs;
    return task;
}

ContextAiClient::InternalTask ContextAiClient::makeTask(const UnknownTermClassificationRequest &request) const
{
    InternalTask task;
    task.taskId = request.taskId.trimmed();
    task.type = ContextAiTaskType::ClassifyUnknownTerm;
    task.sessionGeneration = request.sessionGeneration;
    task.key = Utility::normalizeComparableText(request.term);
    task.gameId = request.gameId.trimmed();
    task.gameDisplayName = request.gameDisplayName.trimmed();
    task.primaryText = request.surroundingText.trimmed();
    task.terms = QStringList{request.term.trimmed()};
    task.protectedTerms = request.protectedTerms;
    task.allowedLatinTerms = request.allowedLatinTerms;
    task.sightings = request.sightings;
    task.timeoutMs = request.timeoutMs;
    return task;
}

ContextAiClient::InternalTask ContextAiClient::makeTask(const ResolveAmbiguityRequest &request) const
{
    InternalTask task;
    task.taskId = request.taskId.trimmed();
    task.type = ContextAiTaskType::ResolveAmbiguity;
    task.sessionGeneration = request.sessionGeneration;
    task.key = request.ambiguityKey.trimmed();
    task.gameId = request.gameId.trimmed();
    task.gameDisplayName = request.gameDisplayName.trimmed();
    task.primaryText = request.sourceText.trimmed();
    task.secondaryText = request.candidateText.trimmed();
    task.terms = request.terms;
    task.protectedTerms = request.protectedTerms;
    task.allowedLatinTerms = request.allowedLatinTerms;
    task.timeoutMs = request.timeoutMs;
    return task;
}

ContextAiClient::InternalTask ContextAiClient::makeTask(const ContextualRefineHintRequest &request) const
{
    InternalTask task;
    task.taskId = request.taskId.trimmed();
    task.type = ContextAiTaskType::ContextualRefineHint;
    task.sessionGeneration = request.sessionGeneration;
    task.key = request.hintKey.trimmed();
    task.gameId = request.gameId.trimmed();
    task.gameDisplayName = request.gameDisplayName.trimmed();
    task.primaryText = request.sourceText.trimmed();
    task.secondaryText = request.candidateText.trimmed();
    task.contextHint = request.ambiguityHint.trimmed();
    task.protectedTerms = request.protectedTerms;
    task.preserveTerms = request.preserveTerms;
    task.allowedLatinTerms = request.allowedLatinTerms;
    task.timeoutMs = request.timeoutMs;
    return task;
}

QString ContextAiClient::buildCacheKey(const InternalTask &task) const
{
    return QStringLiteral("%1|%2|%3|%4|%5|%6")
        .arg(taskTypeName(task.type),
             Utility::normalizeComparableText(task.key),
             Utility::normalizeComparableText(task.gameId),
             Utility::normalizeComparableText(task.primaryText).left(180),
             Utility::normalizeComparableText(task.secondaryText).left(180),
             Utility::normalizeComparableText(task.terms.join(QLatin1Char(' '))).left(100));
}

bool ContextAiClient::isWithinCooldown(const QString &cacheKey, const ContextAiTaskType type) const
{
    const auto it = m_lastAttempts.constFind(cacheKey);
    if (it == m_lastAttempts.cend())
    {
        return false;
    }

    return it.value().msecsTo(QDateTime::currentDateTimeUtc()) < cooldownMs(type);
}

int ContextAiClient::cooldownMs(const ContextAiTaskType type) const
{
    switch (type)
    {
    case ContextAiTaskType::IdentifyGame:
        return 60000;
    case ContextAiTaskType::ClassifyUnknownTerm:
        return 180000;
    case ContextAiTaskType::ResolveAmbiguity:
        return 120000;
    case ContextAiTaskType::ContextualRefineHint:
        return 90000;
    }

    return 120000;
}

qint64 ContextAiClient::cacheTtlMs(const ContextAiTaskType type) const
{
    switch (type)
    {
    case ContextAiTaskType::IdentifyGame:
        return 20LL * 60LL * 1000LL;
    case ContextAiTaskType::ClassifyUnknownTerm:
        return 2LL * 60LL * 60LL * 1000LL;
    case ContextAiTaskType::ResolveAmbiguity:
        return 30LL * 60LL * 1000LL;
    case ContextAiTaskType::ContextualRefineHint:
        return 20LL * 60LL * 1000LL;
    }

    return 30LL * 60LL * 1000LL;
}

QString ContextAiClient::buildUserPrompt(const InternalTask &task) const
{
    QString prompt = QStringLiteral("task=%1\n").arg(taskTypeName(task.type));

    if (!task.key.trimmed().isEmpty())
    {
        prompt += QStringLiteral("key=%1\n").arg(task.key.trimmed());
    }
    if (!task.gameId.trimmed().isEmpty())
    {
        prompt += QStringLiteral("game_id=%1\n").arg(task.gameId.trimmed());
    }
    if (!task.gameDisplayName.trimmed().isEmpty())
    {
        prompt += QStringLiteral("game_display_name=%1\n").arg(task.gameDisplayName.trimmed());
    }
    if (!task.candidates.isEmpty())
    {
        prompt += QStringLiteral("candidates=%1\n").arg(limitedJoinedTerms(task.candidates, 10));
    }
    if (!task.terms.isEmpty())
    {
        prompt += QStringLiteral("terms=%1\n").arg(limitedJoinedTerms(task.terms, 12));
    }
    if (!task.protectedTerms.isEmpty())
    {
        prompt += QStringLiteral("protected_terms=%1\n").arg(limitedJoinedTerms(task.protectedTerms, 12));
    }
    if (!task.preserveTerms.isEmpty())
    {
        prompt += QStringLiteral("preserve_terms=%1\n").arg(limitedJoinedTerms(task.preserveTerms, 12));
    }
    if (!task.allowedLatinTerms.isEmpty())
    {
        prompt += QStringLiteral("allowed_latin_terms=%1\n").arg(limitedJoinedTerms(task.allowedLatinTerms, 12));
    }
    if (!task.contextHint.trimmed().isEmpty())
    {
        prompt += QStringLiteral("context_hint=%1\n").arg(task.contextHint.trimmed());
    }
    if (task.sightings > 0)
    {
        prompt += QStringLiteral("sightings=%1\n").arg(task.sightings);
    }
    if (!task.primaryText.trimmed().isEmpty())
    {
        prompt += QStringLiteral("primary_text=\n%1\n").arg(task.primaryText.trimmed());
    }
    if (!task.secondaryText.trimmed().isEmpty())
    {
        prompt += QStringLiteral("secondary_text=\n%1\n").arg(task.secondaryText.trimmed());
    }

    return prompt.trimmed();
}

QByteArray ContextAiClient::buildRequestBody(const InternalTask &task) const
{
    int maxOutputTokens = 180;
    if (task.type == ContextAiTaskType::ContextualRefineHint)
    {
        maxOutputTokens = 220;
    }

    const QJsonObject payload{
        {QStringLiteral("model"), defaultContextModel()},
        {QStringLiteral("instructions"), systemPromptForTask(task.type)},
        {QStringLiteral("input"), buildUserPrompt(task)},
        {QStringLiteral("max_output_tokens"), maxOutputTokens}
    };

    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

ContextAiClient::InternalResult ContextAiClient::parseReply(const InternalTask &task,
                                                            QNetworkReply *reply,
                                                            const bool timedOut) const
{
    InternalResult result;
    result.taskId = task.taskId;
    result.type = task.type;
    result.timedOut = timedOut;
    result.cacheKey = buildCacheKey(task);
    result.completedAt = QDateTime::currentDateTimeUtc();

    if (reply == nullptr)
    {
        result.error = QStringLiteral("Context AI reply object is missing.");
        return result;
    }

    const QByteArray rawPayload = reply->readAll();
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(rawPayload, &parseError);
    const QJsonObject root = document.isObject() ? document.object() : QJsonObject{};
    const QString apiError = extractApiError(root);

    if (reply->error() != QNetworkReply::NoError)
    {
        result.error = apiError.isEmpty() ? reply->errorString() : apiError;
        return result;
    }

    if (!document.isObject())
    {
        result.error = QStringLiteral("Malformed context AI response: %1").arg(parseError.errorString());
        return result;
    }

    QString extractionError;
    QString statusDetail;
    const QString payloadText = extractText(root, &extractionError, &statusDetail).trimmed();
    if (!extractionError.isEmpty())
    {
        result.error = extractionError;
        return result;
    }

    if (payloadText.isEmpty())
    {
        result.error = statusDetail.isEmpty()
            ? QStringLiteral("Context AI returned an empty response.")
            : QStringLiteral("Context AI returned an empty response (%1).").arg(statusDetail);
        return result;
    }

    result = parseTaskPayload(task, payloadText);
    result.completedAt = QDateTime::currentDateTimeUtc();
    return result;
}

QString ContextAiClient::extractText(const QJsonObject &root, QString *errorMessage, QString *statusDetail) const
{
    if (errorMessage != nullptr)
    {
        errorMessage->clear();
    }
    if (statusDetail != nullptr)
    {
        statusDetail->clear();
    }

    const QString directText = root.value(QStringLiteral("output_text")).toString().trimmed();

    QString refusal;
    QStringList snippets;
    const QJsonArray output = root.value(QStringLiteral("output")).toArray();
    for (const QJsonValue &itemValue : output)
    {
        const QJsonObject item = itemValue.toObject();
        const QJsonArray content = item.value(QStringLiteral("content")).toArray();
        for (const QJsonValue &contentValue : content)
        {
            const QJsonObject part = contentValue.toObject();
            const QString type = part.value(QStringLiteral("type")).toString();
            if (type == QStringLiteral("output_text"))
            {
                const QString text = part.value(QStringLiteral("text")).toString().trimmed();
                if (!text.isEmpty())
                {
                    snippets.append(text);
                }
            }
            else if (type == QStringLiteral("refusal") && refusal.isEmpty())
            {
                refusal = part.value(QStringLiteral("refusal")).toString().trimmed();
            }
        }
    }

    if (!responseCompletedCleanly(root))
    {
        const QString status = root.value(QStringLiteral("status")).toString().trimmed();
        const QString incompleteReason = root.value(QStringLiteral("incomplete_details"))
                                             .toObject()
                                             .value(QStringLiteral("reason"))
                                             .toString()
                                             .trimmed();
        if (statusDetail != nullptr)
        {
            *statusDetail = incompleteReason.isEmpty()
                ? status
                : QStringLiteral("%1: %2").arg(status, incompleteReason);
        }
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Context AI response was not completed (%1).").arg(
                statusDetail != nullptr ? *statusDetail : QStringLiteral("missing status"));
        }
        return {};
    }

    if (!directText.isEmpty())
    {
        return directText;
    }

    if (!snippets.isEmpty())
    {
        return snippets.join(QLatin1Char(' '));
    }

    if (errorMessage != nullptr && !refusal.isEmpty())
    {
        *errorMessage = refusal;
    }

    const QString status = root.value(QStringLiteral("status")).toString().trimmed();
    const QString incompleteReason = root.value(QStringLiteral("incomplete_details"))
                                         .toObject()
                                         .value(QStringLiteral("reason"))
                                         .toString()
                                         .trimmed();
    if (statusDetail != nullptr)
    {
        *statusDetail = incompleteReason.isEmpty()
            ? status
            : QStringLiteral("%1: %2").arg(status, incompleteReason);
    }

    return {};
}

QString ContextAiClient::normalizedJsonText(QString text) const
{
    text = text.trimmed();
    if (text.startsWith(QStringLiteral("```")))
    {
        text.remove(QRegularExpression(QStringLiteral("^```(?:json)?\\s*")));
        text.remove(QRegularExpression(QStringLiteral("\\s*```$")));
    }

    return text.trimmed();
}

ContextAiClient::InternalResult ContextAiClient::parseTaskPayload(const InternalTask &task,
                                                                  const QString &payloadText) const
{
    InternalResult result;
    result.taskId = task.taskId;
    result.type = task.type;
    result.cacheKey = buildCacheKey(task);
    result.completedAt = QDateTime::currentDateTimeUtc();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(normalizedJsonText(payloadText).toUtf8(), &parseError);
    if (!document.isObject())
    {
        result.error = QStringLiteral("Context AI did not return valid JSON: %1").arg(parseError.errorString());
        return result;
    }

    const QJsonObject object = document.object();
    result.gameId = object.value(QStringLiteral("game_id")).toString().trimmed();
    result.displayName = object.value(QStringLiteral("display_name")).toString().trimmed();
    result.normalizedTerm = object.value(QStringLiteral("term")).toString().trimmed();
    result.category = object.value(QStringLiteral("category")).toString().trimmed();
    result.resolvedText = object.value(QStringLiteral("hint")).toString().trimmed();
    result.rationale = object.value(QStringLiteral("rationale")).toString().trimmed();
    result.confidence = qBound(0.0, object.value(QStringLiteral("confidence")).toDouble(), 1.0);
    result.protectedTerms = stringListFromJson(object, QStringLiteral("protected_terms"));
    result.preserveTerms = stringListFromJson(object, QStringLiteral("preserve_terms"));
    result.allowedLatinTerms = stringListFromJson(object, QStringLiteral("allowed_latin_terms"));

    switch (task.type)
    {
    case ContextAiTaskType::IdentifyGame:
        result.success = !result.gameId.isEmpty()
            && result.gameId.compare(QStringLiteral("unknown"), Qt::CaseInsensitive) != 0
            && result.confidence >= 0.72;
        break;
    case ContextAiTaskType::ClassifyUnknownTerm:
        result.success = !result.category.isEmpty()
            && result.category.compare(QStringLiteral("ignore"), Qt::CaseInsensitive) != 0
            && result.category.compare(QStringLiteral("uncertain"), Qt::CaseInsensitive) != 0
            && result.confidence >= 0.84;
        if (result.normalizedTerm.isEmpty() && !task.terms.isEmpty())
        {
            result.normalizedTerm = task.terms.first().trimmed();
        }
        if (result.category.compare(QStringLiteral("protected_term"), Qt::CaseInsensitive) == 0
            && result.protectedTerms.isEmpty()
            && !result.normalizedTerm.isEmpty())
        {
            result.protectedTerms.append(result.normalizedTerm);
        }
        if (result.category.compare(QStringLiteral("preserve_term"), Qt::CaseInsensitive) == 0
            && result.preserveTerms.isEmpty()
            && !result.normalizedTerm.isEmpty())
        {
            result.preserveTerms.append(result.normalizedTerm);
        }
        if (result.category.compare(QStringLiteral("allowed_latin_term"), Qt::CaseInsensitive) == 0
            && result.allowedLatinTerms.isEmpty()
            && !result.normalizedTerm.isEmpty())
        {
            result.allowedLatinTerms.append(result.normalizedTerm);
        }
        break;
    case ContextAiTaskType::ResolveAmbiguity:
        result.success = !result.resolvedText.isEmpty() && result.confidence >= 0.76;
        break;
    case ContextAiTaskType::ContextualRefineHint:
        result.success = !result.resolvedText.isEmpty() && result.confidence >= 0.76;
        break;
    }

    return result;
}

void ContextAiClient::pruneCache()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = m_cache.begin(); it != m_cache.end();)
    {
        const auto insertedAt = m_cacheInsertedAt.constFind(it.key());
        const qint64 ageMs = insertedAt == m_cacheInsertedAt.cend()
            ? std::numeric_limits<qint64>::max()
            : insertedAt.value().msecsTo(now);
        if (ageMs > cacheTtlMs(it->type))
        {
            m_cacheInsertedAt.remove(it.key());
            it = m_cache.erase(it);
        }
        else
        {
            ++it;
        }
    }

    while (m_cache.size() > MaxCacheEntries)
    {
        auto oldest = m_cacheInsertedAt.begin();
        for (auto it = m_cacheInsertedAt.begin(); it != m_cacheInsertedAt.end(); ++it)
        {
            if (it.value() < oldest.value())
            {
                oldest = it;
            }
        }

        m_cache.remove(oldest.key());
        m_cacheInsertedAt.erase(oldest);
    }
}

void ContextAiClient::pruneAttempts()
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    for (auto it = m_lastAttempts.begin(); it != m_lastAttempts.end();)
    {
        if (it.value().msecsTo(now) > AttemptTtlMs)
        {
            it = m_lastAttempts.erase(it);
        }
        else
        {
            ++it;
        }
    }

    while (m_lastAttempts.size() > MaxAttemptEntries)
    {
        auto oldest = m_lastAttempts.begin();
        for (auto it = m_lastAttempts.begin(); it != m_lastAttempts.end(); ++it)
        {
            if (it.value() < oldest.value())
            {
                oldest = it;
            }
        }

        m_lastAttempts.erase(oldest);
    }
}

void ContextAiClient::dispatchResult(const InternalTask &task, const InternalResult &result)
{
    if (task.sessionGeneration != m_sessionGeneration)
    {
        return;
    }

    ContextAiResponseMeta meta;
    meta.taskId = result.taskId;
    meta.type = result.type;
    meta.sessionGeneration = task.sessionGeneration;
    meta.success = result.success;
    meta.fromCache = result.fromCache;
    meta.timedOut = result.timedOut;
    meta.cacheKey = result.cacheKey;
    meta.confidence = result.confidence;
    meta.rationale = result.rationale;
    meta.error = result.error;
    meta.completedAt = result.completedAt;

    switch (task.type)
    {
    case ContextAiTaskType::IdentifyGame:
    {
        IdentifyGameAiResult typedResult;
        typedResult.meta = meta;
        typedResult.signatureKey = task.key;
        typedResult.gameId = result.gameId;
        typedResult.displayName = result.displayName;
        emit identifyGameResolved(typedResult);
        break;
    }
    case ContextAiTaskType::ClassifyUnknownTerm:
    {
        UnknownTermClassificationResult typedResult;
        typedResult.meta = meta;
        typedResult.gameId = task.gameId;
        typedResult.term = result.normalizedTerm;
        typedResult.category = result.category;
        typedResult.protectedTerms = result.protectedTerms;
        typedResult.preserveTerms = result.preserveTerms;
        typedResult.allowedLatinTerms = result.allowedLatinTerms;
        emit unknownTermClassified(typedResult);
        break;
    }
    case ContextAiTaskType::ResolveAmbiguity:
    {
        ResolveAmbiguityResult typedResult;
        typedResult.meta = meta;
        typedResult.gameId = task.gameId;
        typedResult.ambiguityKey = task.key;
        typedResult.hint = result.resolvedText;
        typedResult.protectedTerms = result.protectedTerms;
        typedResult.preserveTerms = result.preserveTerms;
        typedResult.allowedLatinTerms = result.allowedLatinTerms;
        emit ambiguityResolved(typedResult);
        break;
    }
    case ContextAiTaskType::ContextualRefineHint:
    {
        ContextualRefineHintResult typedResult;
        typedResult.meta = meta;
        typedResult.gameId = task.gameId;
        typedResult.hintKey = task.key;
        typedResult.hint = result.resolvedText;
        typedResult.protectedTerms = result.protectedTerms;
        typedResult.preserveTerms = result.preserveTerms;
        typedResult.allowedLatinTerms = result.allowedLatinTerms;
        emit contextualRefineHintReady(typedResult);
        break;
    }
    }
}

void ContextAiClient::emitCachedResult(const InternalTask &task, const InternalResult &result)
{
    InternalResult cached = result;
    cached.taskId = task.taskId;
    cached.type = task.type;
    cached.fromCache = true;

    QTimer::singleShot(0, this, [this, task, cached]() {
        if (task.sessionGeneration != m_sessionGeneration)
        {
            return;
        }

        dispatchResult(task, cached);
    });
}
