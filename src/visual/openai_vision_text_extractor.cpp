#include "visual/openai_vision_text_extractor.h"

#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#include "core/logging.h"
#include "core/openai_model_config.h"
#include "core/utility.h"

namespace
{
const QString kCorCategory = QStringLiteral("COR");

QString pngDataUrl(const QByteArray &bytes)
{
    return QStringLiteral("data:image/png;base64,%1").arg(QString::fromLatin1(bytes.toBase64()));
}

QJsonObject stringSchema()
{
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}};
}

QJsonObject numberSchema()
{
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("number")}};
}

QJsonObject boolSchema()
{
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("boolean")}};
}

QJsonObject corResponseFormat()
{
    const QJsonArray required{
        QStringLiteral("has_text"),
        QStringLiteral("raw_text"),
        QStringLiteral("speaker_name"),
        QStringLiteral("source_language"),
        QStringLiteral("text_type"),
        QStringLiteral("confidence"),
        QStringLiteral("should_translate")
    };
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("json_schema")},
        {QStringLiteral("strict"), true},
        {QStringLiteral("name"), QStringLiteral("livegame_cor_text_extraction")},
        {QStringLiteral("schema"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                     {QStringLiteral("additionalProperties"), false},
                     {QStringLiteral("required"), required},
                     {QStringLiteral("properties"),
                      QJsonObject{{QStringLiteral("has_text"), boolSchema()},
                                  {QStringLiteral("raw_text"), stringSchema()},
                                  {QStringLiteral("speaker_name"), stringSchema()},
                                  {QStringLiteral("source_language"), stringSchema()},
                                  {QStringLiteral("text_type"), stringSchema()},
                                  {QStringLiteral("confidence"), numberSchema()},
                                  {QStringLiteral("should_translate"), boolSchema()}}}}}
    };
}

QString normalizedJsonText(QString text)
{
    text = text.trimmed();
    if (text.startsWith(QStringLiteral("```")))
    {
        const int firstNewline = text.indexOf(QLatin1Char('\n'));
        const int lastFence = text.lastIndexOf(QStringLiteral("```"));
        if (firstNewline >= 0 && lastFence > firstNewline)
        {
            text = text.mid(firstNewline + 1, lastFence - firstNewline - 1).trimmed();
        }
    }
    return text;
}

QString extractApiError(const QJsonObject &root)
{
    const QJsonObject error = root.value(QStringLiteral("error")).toObject();
    return error.value(QStringLiteral("message")).toString().trimmed();
}

QString extractResponseText(const QJsonObject &root, QString *errorMessage)
{
    if (errorMessage != nullptr)
    {
        errorMessage->clear();
    }
    const QString direct = root.value(QStringLiteral("output_text")).toString().trimmed();
    if (!direct.isEmpty())
    {
        return direct;
    }

    QStringList snippets;
    const QJsonArray output = root.value(QStringLiteral("output")).toArray();
    for (const QJsonValue &itemValue : output)
    {
        const QJsonObject item = itemValue.toObject();
        const QJsonArray content = item.value(QStringLiteral("content")).toArray();
        for (const QJsonValue &contentValue : content)
        {
            const QJsonObject contentItem = contentValue.toObject();
            const QString type = contentItem.value(QStringLiteral("type")).toString();
            if (type == QStringLiteral("output_text") || type == QStringLiteral("text"))
            {
                const QString text = contentItem.value(QStringLiteral("text")).toString().trimmed();
                if (!text.isEmpty())
                {
                    snippets.append(text);
                }
            }
        }
    }
    if (!snippets.isEmpty())
    {
        return snippets.join(QLatin1Char('\n')).trimmed();
    }
    if (errorMessage != nullptr)
    {
        *errorMessage = QStringLiteral("empty_vision_response");
    }
    return {};
}
}

OpenAiVisionTextExtractor::OpenAiVisionTextExtractor(QObject *parent)
    : IVisualTextExtractor(parent)
{
    qRegisterMetaType<VisualTextExtractionRequest>();
    qRegisterMetaType<VisualTextExtractionResult>();
}

void OpenAiVisionTextExtractor::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
}

void OpenAiVisionTextExtractor::extractText(const VisualTextExtractionRequest &request)
{
    if (request.crop.image.isNull() || request.crop.pngBytes.isEmpty())
    {
        emit extractionReady(errorResult(request, QStringLiteral("empty_region_crop")));
        return;
    }
    if (m_queue.size() >= MaxQueuedRequests)
    {
        VisualTextExtractionResult result = errorResult(request, QStringLiteral("vision_queue_full"));
        logWarning(kCorCategory,
                   QStringLiteral("COR_VISION_REQUEST_FAILED request=%1 reason=vision_queue_full").arg(request.requestId));
        emit extractionReady(result);
        return;
    }
    m_queue.enqueue(request);
    processQueue();
}

void OpenAiVisionTextExtractor::abortAll()
{
    m_queue.clear();
    QList<QNetworkReply *> replies;
    for (auto it = m_active.cbegin(); it != m_active.cend(); ++it)
    {
        if (it.value().reply != nullptr)
        {
            replies.append(it.value().reply);
        }
    }
    for (QNetworkReply *reply : replies)
    {
        reply->abort();
    }
}

void OpenAiVisionTextExtractor::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

void OpenAiVisionTextExtractor::processQueue()
{
    if (m_active.size() >= MaxConcurrentRequests || m_queue.isEmpty())
    {
        return;
    }
    if (m_apiKey.isEmpty())
    {
        const VisualTextExtractionRequest request = m_queue.dequeue();
        emit extractionReady(errorResult(request, QStringLiteral("OPENAI_API_KEY is missing")));
        QTimer::singleShot(0, this, &OpenAiVisionTextExtractor::processQueue);
        return;
    }
    startRequest(m_queue.dequeue());
}

void OpenAiVisionTextExtractor::startRequest(const VisualTextExtractionRequest &request)
{
    ensureNetwork();
    PendingReply pending;
    pending.request = request;
    pending.timer = new QTimer(this);
    pending.timer->setSingleShot(true);
    pending.timer->setInterval(qBound(2000, request.options.timeoutMs, 45000));

    QNetworkRequest networkRequest(QUrl(QStringLiteral("https://api.openai.com/v1/responses")));
    networkRequest.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    networkRequest.setRawHeader("Authorization", QByteArray("Bearer ") + m_apiKey.toUtf8());
    pending.reply = m_network->post(networkRequest, buildRequestBody(request));

    logInfo(kCorCategory,
            QStringLiteral("COR_VISION_REQUEST_START request=%1 region=%2 type=%3 crop=%4x%5 detail=%6")
                .arg(request.requestId,
                     request.crop.region.id,
                     visualTextTypeName(request.crop.region.type),
                     QString::number(request.crop.image.width()),
                     QString::number(request.crop.image.height()),
                     request.options.highDetail ? QStringLiteral("high") : QStringLiteral("low")));

    connect(pending.timer, &QTimer::timeout, this, [this, requestId = request.requestId]() {
        auto it = m_active.find(requestId);
        if (it == m_active.end())
        {
            return;
        }
        it->timedOut = true;
        if (it->reply != nullptr)
        {
            it->reply->abort();
        }
    });
    connect(pending.reply, &QNetworkReply::finished, this, [this, requestId = request.requestId]() {
        auto it = m_active.find(requestId);
        if (it == m_active.end())
        {
            return;
        }
        PendingReply pending = it.value();
        m_active.erase(it);
        if (pending.timer != nullptr)
        {
            pending.timer->stop();
            pending.timer->deleteLater();
        }
        VisualTextExtractionResult result = parseReply(pending.request, pending.reply, pending.timedOut);
        if (pending.reply != nullptr)
        {
            pending.reply->deleteLater();
        }
        emit extractionReady(result);
        processQueue();
    });

    m_active.insert(request.requestId, pending);
    pending.timer->start();
}

QByteArray OpenAiVisionTextExtractor::buildRequestBody(const VisualTextExtractionRequest &request) const
{
    QJsonArray content;
    const QJsonObject promptPayload{
        {QStringLiteral("region_id"), request.crop.region.id},
        {QStringLiteral("region_type"), visualTextTypeName(request.crop.region.type)},
        {QStringLiteral("crop_hash"), request.crop.cropHash},
        {QStringLiteral("game_title"), request.crop.frame.gameTitle}
    };
    const QString prompt = QStringLiteral(
        "LiveGame COR crop payload:\n%1\n"
        "Extract only visible game text from this cropped region. Preserve exact names and line order. "
        "Do not summarize, explain, or invent text. If unreadable or no game text is visible, return has_text=false and raw_text empty. "
        "Return speaker_name only if visibly present. Return JSON only.")
        .arg(QString::fromUtf8(QJsonDocument(promptPayload).toJson(QJsonDocument::Compact)));
    content.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("input_text")},
                               {QStringLiteral("text"), prompt}});
    content.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("input_image")},
                               {QStringLiteral("image_url"), pngDataUrl(request.crop.pngBytes)},
                               {QStringLiteral("detail"), request.options.highDetail ? QStringLiteral("high") : QStringLiteral("low")}});

    const QString model = request.options.model.trimmed().isEmpty()
        ? activeOpenAiTextModelOrDesired()
        : request.options.model.trimmed();
    const QJsonObject payload{
        {QStringLiteral("model"), model},
        {QStringLiteral("instructions"),
         QStringLiteral("You are a strict videogame visual text extraction engine. You read only the provided crop, never full-screen context. Return strict JSON in the supplied schema. Do not output prose, markdown, comments, or explanations.")},
        {QStringLiteral("input"),
         QJsonArray{QJsonObject{{QStringLiteral("role"), QStringLiteral("user")},
                                {QStringLiteral("content"), content}}}},
        {QStringLiteral("text"), QJsonObject{{QStringLiteral("format"), corResponseFormat()}}},
        {QStringLiteral("max_output_tokens"), 450}
    };
    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

VisualTextExtractionResult OpenAiVisionTextExtractor::errorResult(const VisualTextExtractionRequest &request,
                                                                  const QString &reason) const
{
    VisualTextExtractionResult result;
    result.requestId = request.requestId;
    result.crop = request.crop;
    result.failureReason = reason;
    result.completedAt = QDateTime::currentDateTimeUtc();
    return result;
}

VisualTextExtractionResult OpenAiVisionTextExtractor::parseReply(const VisualTextExtractionRequest &request,
                                                                 QNetworkReply *reply,
                                                                 const bool timedOut) const
{
    VisualTextExtractionResult result = errorResult(request, QString());
    if (reply == nullptr)
    {
        result.failureReason = QStringLiteral("network_reply_missing");
        logWarning(kCorCategory, QStringLiteral("COR_VISION_REQUEST_FAILED request=%1 reason=network_reply_missing").arg(request.requestId));
        return result;
    }

    const QByteArray payload = reply->readAll();
    result.rawResponse = QString::fromUtf8(payload);
    QJsonParseError rootParseError;
    const QJsonDocument rootDoc = QJsonDocument::fromJson(payload, &rootParseError);
    const QJsonObject root = rootDoc.isObject() ? rootDoc.object() : QJsonObject{};
    const QString apiError = extractApiError(root);

    if (reply->error() != QNetworkReply::NoError)
    {
        result.failureReason = timedOut ? QStringLiteral("vision_timed_out")
                                        : (apiError.isEmpty() ? reply->errorString() : apiError);
        logWarning(kCorCategory,
                   QStringLiteral("COR_VISION_REQUEST_FAILED request=%1 reason=%2")
                       .arg(request.requestId, result.failureReason));
        return result;
    }
    if (!rootDoc.isObject())
    {
        result.failureReason = QStringLiteral("malformed_openai_response:%1").arg(rootParseError.errorString());
        logWarning(kCorCategory, QStringLiteral("COR_VISION_JSON_INVALID request=%1 reason=root_json").arg(request.requestId));
        return result;
    }
    if (!apiError.isEmpty())
    {
        result.failureReason = apiError;
        logWarning(kCorCategory,
                   QStringLiteral("COR_VISION_REQUEST_FAILED request=%1 reason=%2").arg(request.requestId, apiError));
        return result;
    }

    QString textError;
    const QString payloadText = normalizedJsonText(extractResponseText(root, &textError));
    if (!textError.isEmpty() || payloadText.isEmpty())
    {
        result.failureReason = textError.isEmpty() ? QStringLiteral("empty_vision_response") : textError;
        logInfo(kCorCategory, QStringLiteral("COR_VISION_NO_TEXT request=%1 reason=%2").arg(request.requestId, result.failureReason));
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument doc = QJsonDocument::fromJson(payloadText.toUtf8(), &parseError);
    if (!doc.isObject())
    {
        result.failureReason = QStringLiteral("malformed_visual_text_json:%1").arg(parseError.errorString());
        logWarning(kCorCategory,
                   QStringLiteral("COR_VISION_JSON_INVALID request=%1 reason=%2")
                       .arg(request.requestId, parseError.errorString()));
        return result;
    }

    const QJsonObject object = doc.object();
    result.hasText = object.value(QStringLiteral("has_text")).toBool(false);
    result.rawText = Utility::normalizeDisplayText(object.value(QStringLiteral("raw_text")).toString());
    result.speakerName = Utility::normalizeDisplayText(object.value(QStringLiteral("speaker_name")).toString());
    result.sourceLanguage = object.value(QStringLiteral("source_language")).toString().trimmed();
    result.textType = visualTextTypeFromName(object.value(QStringLiteral("text_type")).toString());
    result.confidence = qBound(0.0, object.value(QStringLiteral("confidence")).toDouble(0.0), 1.0);
    result.shouldTranslate = object.value(QStringLiteral("should_translate")).toBool(false);

    if (!result.hasText || result.rawText.isEmpty())
    {
        result.hasText = false;
        result.shouldTranslate = false;
        result.failureReason = QStringLiteral("no_visible_text");
        logInfo(kCorCategory, QStringLiteral("COR_VISION_NO_TEXT request=%1").arg(request.requestId));
        return result;
    }
    if (!result.shouldTranslate)
    {
        result.failureReason = QStringLiteral("model_marked_do_not_translate");
        logInfo(kCorCategory, QStringLiteral("COR_VISION_NO_TEXT request=%1 reason=should_translate_false").arg(request.requestId));
        return result;
    }

    result.failureReason.clear();
    logInfo(kCorCategory,
            QStringLiteral("COR_VISION_TEXT_EXTRACTED request=%1 chars=%2 confidence=%3 type=%4")
                .arg(request.requestId,
                     QString::number(result.rawText.size()),
                     QString::number(result.confidence, 'f', 2),
                     visualTextTypeName(result.textType)));
    logInfo(kCorCategory, QStringLiteral("COR_VISION_REQUEST_DONE request=%1").arg(request.requestId));
    return result;
}
