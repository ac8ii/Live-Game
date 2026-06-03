#include "translation/gemini_arabic_refiner.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStringList>
#include <QTimer>
#include <QUrl>

#include "core/utility.h"

namespace
{

QString defaultGeminiModel()
{
    return QStringLiteral("gemini-2.5-flash");
}

}

GeminiArabicRefiner::GeminiArabicRefiner(QObject *parent)
    : QObject(parent)
{
}

void GeminiArabicRefiner::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
}

void GeminiArabicRefiner::enqueueRequest(const ArabicRefinementRequest &request)
{
    QString reason;
    if (tryEnqueueRequest(request, &reason) && !m_busy)
    {
        processNext();
    }
}

void GeminiArabicRefiner::abortAll()
{
    m_queue.clear();
    if (m_pending.reply != nullptr)
    {
        m_pending.reply->abort();
    }
}

void GeminiArabicRefiner::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

bool GeminiArabicRefiner::tryEnqueueRequest(const ArabicRefinementRequest &request, QString *reason)
{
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

void GeminiArabicRefiner::processNext()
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
        emit refinementReady(buildErrorResult(request, QStringLiteral("GEMINI_API_KEY is missing.")));
        QTimer::singleShot(0, this, &GeminiArabicRefiner::processNext);
        return;
    }

    ensureNetwork();

    m_busy = true;
    m_pending.request = m_queue.dequeue();

    QUrl url(QStringLiteral("https://generativelanguage.googleapis.com/v1beta/models/%1:generateContent")
                 .arg(m_pending.request.model.trimmed().isEmpty() ? defaultGeminiModel() : m_pending.request.model.trimmed()));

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

        ArabicRefinementResult result = parseReply(m_pending.request, m_pending.reply);
        m_pending.reply->deleteLater();
        m_pending.reply = nullptr;
        m_pending.timer = nullptr;
        m_busy = false;

        emit refinementReady(result);
        processNext();
    });

    m_pending.timer->start(m_pending.request.timeoutMs);
}

QByteArray GeminiArabicRefiner::buildRequestBody(const ArabicRefinementRequest &request) const
{
    const QString systemPrompt =
        QStringLiteral("You are a strict Arabic subtitle post-editor for serious modern video games. "
                       "Your job is to refine an already-translated Arabic subtitle line only when the Arabic phrasing sounds awkward, literal, robotic, or unnatural. "
                       "Preserve the exact meaning, tone, intent, drama, urgency, pronouns, and gaming terminology. "
                       "Do not retranslate freely. Use the source transcript only to resolve ambiguity when necessary. "
                       "Do not add information. Do not remove information. Do not summarize. Do not explain. Do not output alternatives. "
                       "Keep the result in strong, natural, subtitle-friendly Modern Standard Arabic. "
                       "Return exactly one final Arabic line and nothing else.");

    QString userPrompt =
        QStringLiteral("Refine the current Arabic subtitle only if it needs polishing. If it is already strong and natural, keep it nearly unchanged.\n");

    if (!request.sourceTranscript.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Source transcript (for disambiguation only):\n%1\n")
            .arg(request.sourceTranscript.trimmed());
    }

    if (!request.terminologyHint.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Protected gaming terminology to preserve when present:\n%1\n")
            .arg(request.terminologyHint.trimmed());
    }

    userPrompt += QStringLiteral("Current Arabic subtitle:\n%1").arg(request.candidateText.trimmed());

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
             {QStringLiteral("temperature"), 0.15},
             {QStringLiteral("topP"), 0.8},
             {QStringLiteral("topK"), 20},
             {QStringLiteral("maxOutputTokens"), 192},
             {QStringLiteral("responseMimeType"), QStringLiteral("text/plain")}
         }}
    };

    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

ArabicRefinementResult GeminiArabicRefiner::buildErrorResult(const ArabicRefinementRequest &request, const QString &message, const int httpStatus) const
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
    result.success = false;
    result.error = message;
    result.httpStatus = httpStatus;
    result.model = request.model;
    return result;
}

ArabicRefinementResult GeminiArabicRefiner::parseReply(const ArabicRefinementRequest &request, QNetworkReply *reply) const
{
    const QByteArray payload = reply->readAll();
    const int httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

    if (reply->error() != QNetworkReply::NoError)
    {
        ArabicRefinementResult result = buildErrorResult(request, reply->errorString(), httpStatus);
        result.cancelled = reply->error() == QNetworkReply::OperationCanceledError;
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (!document.isObject())
    {
        ArabicRefinementResult result = buildErrorResult(request,
                                                         QStringLiteral("Malformed Gemini refinement response: %1").arg(parseError.errorString()),
                                                         httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    const QJsonObject root = document.object();
    const QString apiError = root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
    if (!apiError.isEmpty())
    {
        ArabicRefinementResult result = buildErrorResult(request, apiError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    QString finishReason;
    QString textError;
    const QString text = normalizeOutput(extractText(root, &textError, &finishReason));
    if (!textError.isEmpty())
    {
        ArabicRefinementResult result = buildErrorResult(request, textError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (text.isEmpty())
    {
        const QString detail = finishReason.isEmpty()
            ? QStringLiteral("Gemini returned an empty refinement.")
            : QStringLiteral("Gemini returned an empty refinement (%1).").arg(finishReason);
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
    result.success = true;
    result.text = text;
    result.httpStatus = httpStatus;
    result.rawResponse = QString::fromUtf8(payload);
    result.model = request.model;
    return result;
}

QString GeminiArabicRefiner::extractText(const QJsonObject &root, QString *apiError, QString *finishReason) const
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

        const QJsonArray parts = candidate.value(QStringLiteral("content")).toObject().value(QStringLiteral("parts")).toArray();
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
        *apiError = QStringLiteral("Gemini blocked the refinement response: %1").arg(promptBlock);
    }

    return QString();
}

QString GeminiArabicRefiner::normalizeOutput(QString text) const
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
