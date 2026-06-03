#include "translation/gemini_translator.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include "core/logging.h"

namespace
{

QJsonArray lowInterferenceSafetySettings()
{
    const QStringList categories{
        QStringLiteral("HARM_CATEGORY_HARASSMENT"),
        QStringLiteral("HARM_CATEGORY_HATE_SPEECH"),
        QStringLiteral("HARM_CATEGORY_SEXUALLY_EXPLICIT"),
        QStringLiteral("HARM_CATEGORY_DANGEROUS_CONTENT")
    };

    QJsonArray array;
    for (const QString &category : categories)
    {
        array.append(QJsonObject{
            {QStringLiteral("category"), category},
            {QStringLiteral("threshold"), QStringLiteral("BLOCK_ONLY_HIGH")}
        });
    }
    return array;
}

}

GeminiTranslator::GeminiTranslator(QObject *parent)
    : QObject(parent)
{
}

void GeminiTranslator::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
}

void GeminiTranslator::enqueueRequest(const TranslationRequest &request)
{
    QString reason;
    if (tryEnqueueRequest(request, &reason) && !m_busy)
    {
        processNext();
    }
}

void GeminiTranslator::abortAll()
{
    m_queue.clear();
    if (m_pending.reply != nullptr)
    {
        m_pending.reply->abort();
    }
}

void GeminiTranslator::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

bool GeminiTranslator::tryEnqueueRequest(const TranslationRequest &request, QString *reason)
{
    if (m_queue.size() >= MaxQueueDepth)
    {
        const QString dropReason = QStringLiteral("Translation queue is full");
        if (reason != nullptr)
        {
            *reason = dropReason;
        }

        emit requestDropped(QueueDropEvent{
            request.requestId,
            QStringLiteral("translation"),
            dropReason,
            QDateTime::currentDateTimeUtc()
        });
        return false;
    }

    m_queue.enqueue(request);
    return true;
}

void GeminiTranslator::processNext()
{
    if (m_busy)
    {
        return;
    }

    if (m_queue.isEmpty())
    {
        emit stateChanged(ServiceState::Idle, QStringLiteral("Translation queue idle"));
        return;
    }

    if (m_apiKey.isEmpty())
    {
        const TranslationRequest request = m_queue.dequeue();
        emit translationReady(buildErrorResult(request,
                                               QStringLiteral("Gemini API key is missing. Set GEMINI_API_KEY in the environment before starting LiveGame.")));
        emit stateChanged(ServiceState::Error, QStringLiteral("Missing Gemini API key"));
        QTimer::singleShot(0, this, &GeminiTranslator::processNext);
        return;
    }

    ensureNetwork();

    m_busy = true;
    m_pending.request = m_queue.dequeue();
    emit stateChanged(ServiceState::Running, QStringLiteral("Translating live dialogue"));

    QUrl url(QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models/%1:generateContent")
                 .arg(m_pending.request.model));

    QNetworkRequest networkRequest(url);
    networkRequest.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    networkRequest.setRawHeader("x-goog-api-key", m_apiKey.toUtf8());
    networkRequest.setTransferTimeout(m_pending.request.timeoutMs);

    m_pending.reply = m_network->post(networkRequest, buildRequestBody(m_pending.request));
    m_pending.timer = new QTimer(this);
    m_pending.timer->setSingleShot(true);

    connect(m_pending.timer, &QTimer::timeout, this, [this]() {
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

        TranslationResult result = parseReply(m_pending.request, m_pending.reply);
        m_pending.reply->deleteLater();
        m_pending.reply = nullptr;
        m_pending.timer = nullptr;
        m_busy = false;

        if (result.success)
        {
            emit stateChanged(ServiceState::Running, QStringLiteral("Translation ready"));
        }
        else if (result.cancelled)
        {
            emit stateChanged(ServiceState::Stopped, QStringLiteral("Translation stopped"));
        }
        else if (result.empty)
        {
            emit stateChanged(ServiceState::Running, QStringLiteral("Empty translation"));
        }
        else if (!result.error.trimmed().isEmpty())
        {
            emit stateChanged(ServiceState::Error, result.error);
        }

        emit translationReady(result);
        processNext();
    });

    m_pending.timer->start(m_pending.request.timeoutMs);
}

QByteArray GeminiTranslator::buildRequestBody(const TranslationRequest &request) const
{
    const QString systemPrompt =
        QStringLiteral("You are a real-time video game dialogue translator. Translate the input into natural %1. "
                       "Return only the translated line. Preserve meaning, names, combat urgency, item names, places, "
                       "and short gamer terminology. Do not summarize. Do not explain. Do not add notes. If protected "
                       "tokens like [[TERM_0]] appear, keep them unchanged. Avoid unnecessary censorship of harmless "
                       "game dialogue.")
            .arg(request.targetLanguage);

    QString userPrompt =
        QStringLiteral("Translate this video game dialogue into %1.\n"
                       "Rules:\n"
                       "- Output only the translated subtitle line.\n"
                       "- Keep tokens unchanged.\n"
                       "- Keep the tone concise and natural.\n")
            .arg(request.targetLanguage);

    if (!request.glossaryPrompt.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Terminology:\n%1\n").arg(request.glossaryPrompt);
    }
    userPrompt += QStringLiteral("Text:\n%1").arg(request.preparedText);

    const QJsonObject payload{
        {QStringLiteral("systemInstruction"),
         QJsonObject{
             {QStringLiteral("parts"),
              QJsonArray{
                  QJsonObject{{QStringLiteral("text"), systemPrompt}}
              }}
         }},
        {QStringLiteral("contents"),
         QJsonArray{
             QJsonObject{
                 {QStringLiteral("parts"),
                  QJsonArray{
                      QJsonObject{{QStringLiteral("text"), userPrompt}}
                  }}
             }
         }},
        {QStringLiteral("generationConfig"),
         QJsonObject{
             {QStringLiteral("temperature"), 0.2},
             {QStringLiteral("topP"), 0.9},
             {QStringLiteral("topK"), 32},
             {QStringLiteral("maxOutputTokens"), 256}
         }},
        {QStringLiteral("safetySettings"), lowInterferenceSafetySettings()}
    };

    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

TranslationResult GeminiTranslator::buildErrorResult(const TranslationRequest &request, const QString &message, const int httpStatus) const
{
    TranslationResult result;
    result.requestId = request.requestId;
    result.logicalRequestId = request.logicalRequestId;
    result.turnId = request.turnId;
    result.segmentLineageId = request.segmentLineageId;
    result.speakerId = request.speakerId;
    result.speakerSlot = request.speakerSlot;
    result.sourceRevision = request.sourceRevision;
    result.preview = request.preview;
    result.chainSequence = request.chainSequence;
    result.subtitleUnitId = request.subtitleUnitId;
    result.sourceGateLogicalUnitId = request.sourceGateLogicalUnitId;
    result.revisionId = request.revisionId;
    result.revisionKind = request.revisionKind;
    result.sourceMaturity = request.sourceMaturity;
    result.supersedesRevisionId = request.supersedesRevisionId;
    result.success = false;
    result.error = message;
    result.httpStatus = httpStatus;
    result.providerResponseId = QStringLiteral("-");
    result.model = request.model;
    return result;
}

TranslationResult GeminiTranslator::parseReply(const TranslationRequest &request, QNetworkReply *reply) const
{
    const QByteArray payload = reply->readAll();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (reply->error() != QNetworkReply::NoError)
    {
        TranslationResult result = buildErrorResult(request, reply->errorString(), httpStatus);
        result.cancelled = reply->error() == QNetworkReply::OperationCanceledError;
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (!document.isObject())
    {
        TranslationResult result = buildErrorResult(request,
                                                    QStringLiteral("Malformed Gemini translation response: %1").arg(parseError.errorString()),
                                                    httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    const QJsonObject root = document.object();
    const QString apiError = root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
    if (!apiError.isEmpty())
    {
        TranslationResult result = buildErrorResult(request, apiError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    QString finishReason;
    QString textError;
    const QString text = extractText(root, &textError, &finishReason).trimmed();
    if (!textError.isEmpty())
    {
        TranslationResult result = buildErrorResult(request, textError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (text.isEmpty())
    {
        const QString detail = finishReason.isEmpty()
            ? QStringLiteral("Gemini returned an empty translation.")
            : QStringLiteral("Gemini returned an empty translation (%1).").arg(finishReason);
        TranslationResult result = buildErrorResult(request, detail, httpStatus);
        result.empty = true;
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    TranslationResult result;
    result.requestId = request.requestId;
    result.logicalRequestId = request.logicalRequestId;
    result.turnId = request.turnId;
    result.segmentLineageId = request.segmentLineageId;
    result.speakerId = request.speakerId;
    result.speakerSlot = request.speakerSlot;
    result.sourceRevision = request.sourceRevision;
    result.preview = request.preview;
    result.chainSequence = request.chainSequence;
    result.subtitleUnitId = request.subtitleUnitId;
    result.sourceGateLogicalUnitId = request.sourceGateLogicalUnitId;
    result.revisionId = request.revisionId;
    result.revisionKind = request.revisionKind;
    result.sourceMaturity = request.sourceMaturity;
    result.supersedesRevisionId = request.supersedesRevisionId;
    result.success = true;
    result.text = text;
    result.httpStatus = httpStatus;
    result.rawResponse = QString::fromUtf8(payload);
    result.providerResponseId = QStringLiteral("-");
    result.model = request.model;
    return result;
}

QString GeminiTranslator::extractText(const QJsonObject &root, QString *apiError, QString *finishReason) const
{
    if (apiError != nullptr)
    {
        apiError->clear();
    }
    if (finishReason != nullptr)
    {
        finishReason->clear();
    }

    const QJsonArray candidates = root.value(QStringLiteral("candidates")).toArray();
    for (const QJsonValue &candidateValue : candidates)
    {
        const QJsonObject candidate = candidateValue.toObject();
        if (finishReason != nullptr && finishReason->isEmpty())
        {
            *finishReason = candidate.value(QStringLiteral("finishReason")).toString().trimmed();
        }

        const QJsonArray parts = candidate
                                     .value(QStringLiteral("content"))
                                     .toObject()
                                     .value(QStringLiteral("parts"))
                                     .toArray();
        QStringList snippets;
        for (const QJsonValue &partValue : parts)
        {
            const QString text = partValue.toObject().value(QStringLiteral("text")).toString();
            if (!text.trimmed().isEmpty())
            {
                snippets.append(text.trimmed());
            }
        }
        if (!snippets.isEmpty())
        {
            return snippets.join(QLatin1Char(' '));
        }
    }

    const QString promptBlock = root.value(QStringLiteral("promptFeedback"))
                                    .toObject()
                                    .value(QStringLiteral("blockReason"))
                                    .toString()
                                    .trimmed();
    if (apiError != nullptr && !promptBlock.isEmpty())
    {
        *apiError = QStringLiteral("Gemini blocked the translation response: %1").arg(promptBlock);
    }

    return QString();
}
