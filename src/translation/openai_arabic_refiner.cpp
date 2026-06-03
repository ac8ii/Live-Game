#include "translation/openai_arabic_refiner.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include "core/logging.h"
#include "core/openai_model_config.h"
#include "core/utility.h"

namespace
{

const QString kLatencyCategory = QStringLiteral("SubtitleTiming");

QString defaultRefinementModel()
{
    return activeOpenAiTextModelOrDesired();
}

QString extractApiError(const QJsonObject &root)
{
    return root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
}

QString responseStatusDetail(const QJsonObject &root)
{
    const QString status = root.value(QStringLiteral("status")).toString().trimmed();
    const QString incompleteReason = root.value(QStringLiteral("incomplete_details"))
                                         .toObject()
                                         .value(QStringLiteral("reason"))
                                         .toString()
                                         .trimmed();
    if (status.isEmpty())
    {
        return incompleteReason.isEmpty()
            ? QStringLiteral("missing status")
            : QStringLiteral("missing status: %1").arg(incompleteReason);
    }

    return incompleteReason.isEmpty()
        ? status
        : QStringLiteral("%1: %2").arg(status, incompleteReason);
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

}

OpenAiArabicRefiner::OpenAiArabicRefiner(QObject *parent)
    : QObject(parent)
{
}

void OpenAiArabicRefiner::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
}

void OpenAiArabicRefiner::enqueueRequest(const ArabicRefinementRequest &request)
{
    ArabicRefinementRequest normalizedRequest = request;
    normalizedRequest.model = activeOpenAiTextModelOrDesired();
    normalizedRequest.timeoutMs = qBound(1200, normalizedRequest.timeoutMs, 8000);
    QString reason;
    if (tryEnqueueRequest(normalizedRequest, &reason))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("REFINEMENT_ENQUEUE request=%1 chain=%2 rev=%3 seq=%4 polish=%5 repair=%6 model='%7' timeout_ms=%8 queue_depth=%9")
                    .arg(normalizedRequest.requestId,
                         normalizedRequest.logicalRequestId,
                         QString::number(normalizedRequest.sourceRevision),
                         QString::number(normalizedRequest.sequence),
                         normalizedRequest.polishRequest ? QStringLiteral("1") : QStringLiteral("0"),
                         normalizedRequest.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                         normalizedRequest.model,
                         QString::number(normalizedRequest.timeoutMs),
                         QString::number(m_queue.size())));
        if (!m_busy)
        {
            processNext();
        }
    }
    else
    {
        logInfo(kLatencyCategory,
                QStringLiteral("REFINEMENT_DROP request=%1 chain=%2 rev=%3 seq=%4 polish=%5 repair=%6 model='%7' reason='%8' queue_depth=%9")
                    .arg(normalizedRequest.requestId,
                         normalizedRequest.logicalRequestId,
                         QString::number(normalizedRequest.sourceRevision),
                         QString::number(normalizedRequest.sequence),
                         normalizedRequest.polishRequest ? QStringLiteral("1") : QStringLiteral("0"),
                         normalizedRequest.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                         normalizedRequest.model,
                         reason,
                         QString::number(m_queue.size())));
    }
}

void OpenAiArabicRefiner::abortAll()
{
    m_queue.clear();
    if (m_pending.reply != nullptr)
    {
        m_pending.reply->abort();
    }
}

void OpenAiArabicRefiner::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

bool OpenAiArabicRefiner::tryEnqueueRequest(const ArabicRefinementRequest &request, QString *reason)
{
    for (int index = m_queue.size() - 1; index >= 0; --index)
    {
        if (isSameLogicalChain(m_queue.at(index), request) && requestIsOlder(m_queue.at(index), request))
        {
            dropQueuedRequest(index, QStringLiteral("Superseded by fresher refinement request"));
        }
    }

    if (m_busy && isSameLogicalChain(m_pending.request, request) && requestIsOlder(m_pending.request, request))
    {
        if (m_pending.reply != nullptr)
        {
            m_pending.reply->abort();
        }
    }

    while (m_queue.size() >= MaxQueueDepth)
    {
        const int index = evictionIndex();
        if (index < 0)
        {
            break;
        }

        dropQueuedRequest(index, QStringLiteral("Dropped stale refinement request in favor of fresher dialogue"));
    }

    if (m_queue.size() >= MaxQueueDepth)
    {
        const QString dropReason = QStringLiteral("Arabic refinement queue is full");
        if (reason != nullptr)
        {
            *reason = dropReason;
        }

        emit requestDropped(QueueDropEvent{
            request.requestId,
            QStringLiteral("arabic_refinement"),
            dropReason,
            QDateTime::currentDateTimeUtc()
        });
        return false;
    }

    m_queue.enqueue(request);
    return true;
}

void OpenAiArabicRefiner::dropQueuedRequest(const int index, const QString &reason)
{
    if (index < 0 || index >= m_queue.size())
    {
        return;
    }

    const ArabicRefinementRequest dropped = m_queue.takeAt(index);
    logInfo(kLatencyCategory,
            QStringLiteral("REFINEMENT_DROP request=%1 chain=%2 rev=%3 seq=%4 polish=%5 repair=%6 model='%7' reason='%8' queue_depth=%9")
                .arg(dropped.requestId,
                     dropped.logicalRequestId,
                     QString::number(dropped.sourceRevision),
                     QString::number(dropped.sequence),
                     dropped.polishRequest ? QStringLiteral("1") : QStringLiteral("0"),
                     dropped.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                     dropped.model,
                     reason,
                     QString::number(m_queue.size())));
    emit requestDropped(QueueDropEvent{
        dropped.requestId,
        QStringLiteral("arabic_refinement"),
        reason,
        QDateTime::currentDateTimeUtc()
    });
}

bool OpenAiArabicRefiner::isSameLogicalChain(const ArabicRefinementRequest &left, const ArabicRefinementRequest &right) const
{
    return !left.logicalRequestId.trimmed().isEmpty()
        && left.logicalRequestId.compare(right.logicalRequestId, Qt::CaseInsensitive) == 0;
}

bool OpenAiArabicRefiner::requestIsOlder(const ArabicRefinementRequest &candidate, const ArabicRefinementRequest &incoming) const
{
    if (!isSameLogicalChain(candidate, incoming))
    {
        return false;
    }

    if (candidate.sourceRevision != incoming.sourceRevision)
    {
        return candidate.sourceRevision < incoming.sourceRevision;
    }

    if (candidate.sequence != incoming.sequence)
    {
        return candidate.sequence < incoming.sequence;
    }

    return candidate.createdAtMs > 0
        && incoming.createdAtMs > 0
        && candidate.createdAtMs < incoming.createdAtMs;
}

int OpenAiArabicRefiner::evictionIndex() const
{
    return m_queue.isEmpty() ? -1 : 0;
}

void OpenAiArabicRefiner::processNext()
{
    if (m_busy)
    {
        return;
    }

    if (m_queue.isEmpty())
    {
        return;
    }

    if (m_apiKey.isEmpty())
    {
        const ArabicRefinementRequest request = m_queue.dequeue();
        emit refinementReady(buildErrorResult(request, QStringLiteral("OPENAI_REFINE_API_KEY is missing.")));
        QTimer::singleShot(0, this, &OpenAiArabicRefiner::processNext);
        return;
    }

    ensureNetwork();

    m_busy = true;
    m_pending.request = m_queue.dequeue();
    m_pending.timedOut = false;
    logInfo(kLatencyCategory,
            QStringLiteral("REFINEMENT_START request=%1 chain=%2 rev=%3 seq=%4 polish=%5 repair=%6 model='%7' timeout_ms=%8 queue_depth=%9")
                .arg(m_pending.request.requestId,
                     m_pending.request.logicalRequestId,
                     QString::number(m_pending.request.sourceRevision),
                     QString::number(m_pending.request.sequence),
                     m_pending.request.polishRequest ? QStringLiteral("1") : QStringLiteral("0"),
                     m_pending.request.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                     m_pending.request.model,
                     QString::number(m_pending.request.timeoutMs),
                     QString::number(m_queue.size())));

    QNetworkRequest networkRequest(QUrl(QStringLiteral("https://api.openai.com/v1/responses")));
    const QByteArray bearerHeader = QByteArray("Bearer ") + m_apiKey.toUtf8();
    networkRequest.setRawHeader("Authorization", bearerHeader);
    networkRequest.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    networkRequest.setRawHeader("Accept", "application/json");
    networkRequest.setTransferTimeout(m_pending.request.timeoutMs);

    m_pending.reply = m_network->post(networkRequest, buildRequestBody(m_pending.request));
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

        const bool timedOut = m_pending.timedOut;
        ArabicRefinementResult result = parseReply(m_pending.request, m_pending.reply, timedOut);
        logInfo(kLatencyCategory,
                QStringLiteral("REFINEMENT_DONE request=%1 chain=%2 rev=%3 seq=%4 polish=%5 repair=%6 success=%7 model='%8' text_chars=%9 error='%10'")
                    .arg(result.requestId,
                         result.logicalRequestId,
                         QString::number(result.sourceRevision),
                         QString::number(result.sequence),
                         result.polishRequest ? QStringLiteral("1") : QStringLiteral("0"),
                         result.semanticRepairRequest ? QStringLiteral("1") : QStringLiteral("0"),
                         result.success ? QStringLiteral("1") : QStringLiteral("0"),
                         result.model,
                         QString::number(result.text.size()),
                         result.error.left(120)));
        m_pending.reply->deleteLater();
        m_pending.reply = nullptr;
        m_pending.timer = nullptr;
        m_pending.timedOut = false;
        m_busy = false;

        emit refinementReady(result);
        processNext();
    });

    m_pending.timer->start(m_pending.request.timeoutMs);
}

QByteArray OpenAiArabicRefiner::buildRequestBody(const ArabicRefinementRequest &request) const
{
    const QString systemPrompt = request.semanticRepairRequest
        ? QStringLiteral("You are a conservative semantic repair pass for Arabic live subtitles. "
                         "Only correct hard factual drift from the source transcript. Preserve exact meaning, factual nouns, entities, places, items, foods, descriptors, numbers, tone, and gameplay intent. "
                         "Do not polish style, do not paraphrase for naturalness, do not summarize, do not embellish, and do not invent context. "
                         "Return exactly one repaired Arabic subtitle line and nothing else.")
        : QStringLiteral("You are a conservative Arabic dialogue repair pass for serious modern video games. "
                         "Your job is to fix broken or unsafe Arabic output while preserving the exact meaning, tone, urgency, intent, pronouns, and gameplay terminology. "
                         "Do not rewrite freely. Do not paraphrase away details. Do not summarize. Do not add information. Do not omit information. "
                         "Use the source transcript only to resolve ambiguity. "
                         "Never add speaker labels or character names unless already present in the candidate or source. "
                         "Never mention ChatGPT, OpenAI, GPT, AI, model, system, developer, or assistant unless the source transcript contains those words. "
                         "If names, lore terms, preserve-source terms, abbreviations, or allowed Latin terms are provided, preserve them exactly. "
                         "For tactical combat commands, preserve gameplay intent over word-for-word literalism; fire-control commands refer to firing weapons, not literal flames. "
                         "Return exactly one final Arabic subtitle line and nothing else.");

    QString userPrompt = request.semanticRepairRequest
        ? QStringLiteral("Repair only the detected semantic drift.\n"
                         "Rules:\n"
                         "- Preserve every factual anchor from the source transcript.\n"
                         "- Replace wrong same-category nouns/entities/descriptors with the source-faithful meaning.\n"
                         "- Do not improve style beyond what is needed to fix the drift.\n"
                         "- Do not shorten, summarize, censor, soften, or invent context.\n")
        : QStringLiteral("Repair the current Arabic subtitle conservatively.\n"
                         "Rules:\n"
                         "- Preserve the exact meaning and tone.\n"
                         "- Preserve protected names, lore terms, preserve-source terms, and allowed Latin terms exactly.\n"
                         "- Fix only broken, unsafe, or literal output that harms meaning.\n"
                         "- Keep the result concise and subtitle-friendly.\n"
                         "- Do not summarize, censor, soften, or invent context.\n");

    if (!request.sourceTranscript.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Source transcript for disambiguation only:\n%1\n")
            .arg(request.sourceTranscript.trimmed());
    }

    if (!request.terminologyHint.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Protected / preserve terms:\n%1\n")
            .arg(request.terminologyHint.trimmed());
    }

    if (!request.contextualHint.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Context hint:\n%1\n").arg(request.contextualHint.trimmed());
    }

    if (!request.semanticDriftHint.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Semantic repair instruction:\n%1\n")
            .arg(request.semanticDriftHint.trimmed());
    }

    userPrompt += QStringLiteral("Current Arabic subtitle:\n%1").arg(request.candidateText.trimmed());

    const QString model = request.model.trimmed().isEmpty() ? defaultRefinementModel() : request.model.trimmed();

    const QJsonObject payload{
        {QStringLiteral("model"), model},
        {QStringLiteral("instructions"), systemPrompt},
        {QStringLiteral("input"), userPrompt},
        {QStringLiteral("max_output_tokens"), 192}
    };

    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

ArabicRefinementResult OpenAiArabicRefiner::buildErrorResult(const ArabicRefinementRequest &request, const QString &message, const int httpStatus) const
{
    ArabicRefinementResult result;
    result.requestId = request.requestId;
    result.logicalRequestId = request.logicalRequestId;
    result.turnId = request.turnId;
    result.segmentLineageId = request.segmentLineageId;
    result.speakerId = request.speakerId;
    result.speakerSlot = request.speakerSlot;
    result.sourceRevision = request.sourceRevision;
    result.sequence = request.sequence;
    result.polishRequest = request.polishRequest;
    result.semanticRepairRequest = request.semanticRepairRequest;
    result.success = false;
    result.error = message;
    result.httpStatus = httpStatus;
    result.model = request.model;
    return result;
}

ArabicRefinementResult OpenAiArabicRefiner::parseReply(const ArabicRefinementRequest &request,
                                                       QNetworkReply *reply,
                                                       const bool timedOut) const
{
    const QByteArray payload = reply->readAll();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    const QJsonObject root = document.isObject() ? document.object() : QJsonObject{};
    const QString apiError = extractApiError(root);

    if (reply->error() != QNetworkReply::NoError)
    {
        ArabicRefinementResult result = buildErrorResult(
            request,
            timedOut ? QStringLiteral("OpenAI refinement timed out.") : (apiError.isEmpty() ? reply->errorString() : apiError),
            httpStatus);
        result.cancelled = reply->error() == QNetworkReply::OperationCanceledError;
        result.timedOut = timedOut;
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (!document.isObject())
    {
        ArabicRefinementResult result = buildErrorResult(
            request,
            QStringLiteral("Malformed OpenAI refinement response: %1").arg(parseError.errorString()),
            httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (!apiError.isEmpty())
    {
        ArabicRefinementResult result = buildErrorResult(request, apiError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    QString statusDetail;
    QString textError;
    const QString text = normalizeOutput(extractText(root, &textError, &statusDetail));
    if (!textError.isEmpty())
    {
        ArabicRefinementResult result = buildErrorResult(request, textError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (text.isEmpty())
    {
        const QString detail = statusDetail.isEmpty()
            ? QStringLiteral("OpenAI returned an empty refinement.")
            : QStringLiteral("OpenAI returned an empty refinement (%1).").arg(statusDetail);
        ArabicRefinementResult result = buildErrorResult(request, detail, httpStatus);
        result.empty = true;
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    ArabicRefinementResult result;
    result.requestId = request.requestId;
    result.logicalRequestId = request.logicalRequestId;
    result.turnId = request.turnId;
    result.segmentLineageId = request.segmentLineageId;
    result.speakerId = request.speakerId;
    result.speakerSlot = request.speakerSlot;
    result.sourceRevision = request.sourceRevision;
    result.sequence = request.sequence;
    result.polishRequest = request.polishRequest;
    result.semanticRepairRequest = request.semanticRepairRequest;
    result.success = true;
    result.text = text;
    result.httpStatus = httpStatus;
    result.rawResponse = QString::fromUtf8(payload);
    result.model = request.model;
    return result;
}

QString OpenAiArabicRefiner::extractText(const QJsonObject &root, QString *apiError, QString *statusDetail) const
{
    if (apiError != nullptr)
    {
        apiError->clear();
    }
    if (statusDetail != nullptr)
    {
        *statusDetail = responseStatusDetail(root);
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
        if (apiError != nullptr)
        {
            const QString detail = responseStatusDetail(root);
            *apiError = QStringLiteral("OpenAI response was not completed (%1).").arg(detail);
        }
        return QString();
    }

    if (!directText.isEmpty())
    {
        return directText;
    }

    if (!snippets.isEmpty())
    {
        return snippets.join(QLatin1Char(' '));
    }

    if (apiError != nullptr && !refusal.isEmpty())
    {
        *apiError = refusal;
    }

    return QString();
}

QString OpenAiArabicRefiner::normalizeOutput(QString text) const
{
    text = text.normalized(QString::NormalizationForm_KC).trimmed();

    if (text.startsWith(QStringLiteral("```")) && text.endsWith(QStringLiteral("```")) && text.size() > 6)
    {
        text = text.mid(3, text.size() - 6).trimmed();
        const int newlineIndex = text.indexOf(QLatin1Char('\n'));
        if (newlineIndex >= 0)
        {
            text = text.mid(newlineIndex + 1).trimmed();
        }
    }

    if (text.size() >= 2)
    {
        const QChar first = text.front();
        const QChar last = text.back();
        const bool quoted = (first == QLatin1Char('"') && last == QLatin1Char('"'))
            || (first == QLatin1Char('\'') && last == QLatin1Char('\''));
        if (quoted)
        {
            text = text.mid(1, text.size() - 2).trimmed();
        }
    }

    text.remove(QRegularExpression(QStringLiteral("^(?:Arabic|Refined|Final)\\s*(?:subtitle|line|translation)?\\s*:\\s*"),
                                   QRegularExpression::CaseInsensitiveOption));
    return Utility::normalizeDisplayText(text);
}
