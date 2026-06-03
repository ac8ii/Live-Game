#include "context/guide_client.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

#include "core/logging.h"
#include "core/openai_model_config.h"
#include "core/utility.h"

namespace
{

const QString kUiGuideCategory = QStringLiteral("UiGuide");

QString extractApiError(const QJsonObject &root)
{
    return root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
}

bool responseCompletedCleanly(const QJsonObject &root)
{
    const QString status = root.value(QStringLiteral("status")).toString().trimmed();
    const QString incompleteReason = root.value(QStringLiteral("incomplete_details")).toObject().value(QStringLiteral("reason")).toString().trimmed();
    return status.compare(QStringLiteral("completed"), Qt::CaseInsensitive) == 0 && incompleteReason.isEmpty();
}

QString pngDataUrl(const QByteArray &pngBytes)
{
    if (pngBytes.isEmpty())
    {
        return {};
    }
    return QStringLiteral("data:image/png;base64,%1").arg(QString::fromLatin1(pngBytes.toBase64()));
}

QJsonObject stringSchema()
{
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}};
}

QJsonObject uiElementSchema()
{
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("additionalProperties"), false},
        {QStringLiteral("required"),
         QJsonArray{QStringLiteral("original_term"),
                    QStringLiteral("arabic_explanation"),
                    QStringLiteral("optional_visible_value"),
                    QStringLiteral("optional_gameplay_significance")}},
        {QStringLiteral("properties"),
         QJsonObject{{QStringLiteral("original_term"), stringSchema()},
                     {QStringLiteral("arabic_explanation"), stringSchema()},
                     {QStringLiteral("optional_visible_value"), stringSchema()},
                     {QStringLiteral("optional_gameplay_significance"), stringSchema()}}}
    };
}

QJsonObject actionSchema()
{
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("additionalProperties"), false},
        {QStringLiteral("required"),
         QJsonArray{QStringLiteral("action_label_original"),
                    QStringLiteral("arabic_meaning"),
                    QStringLiteral("optional_effect_note")}},
        {QStringLiteral("properties"),
         QJsonObject{{QStringLiteral("action_label_original"), stringSchema()},
                     {QStringLiteral("arabic_meaning"), stringSchema()},
                     {QStringLiteral("optional_effect_note"), stringSchema()}}}
    };
}

QJsonObject uiGuideResponseFormat()
{
    const QJsonArray required{
        QStringLiteral("screen_title"),
        QStringLiteral("screen_type"),
        QStringLiteral("short_summary"),
        QStringLiteral("what_this_screen_shows"),
        QStringLiteral("highlighted_subject"),
        QStringLiteral("important_elements"),
        QStringLiteral("visible_actions"),
        QStringLiteral("practical_note"),
        QStringLiteral("optional_confidence_note")
    };
    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("json_schema")},
        {QStringLiteral("strict"), true},
        {QStringLiteral("name"), QStringLiteral("ui_guide_response")},
        {QStringLiteral("schema"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                     {QStringLiteral("additionalProperties"), false},
                     {QStringLiteral("required"), required},
                     {QStringLiteral("properties"),
                      QJsonObject{{QStringLiteral("screen_title"), stringSchema()},
                                  {QStringLiteral("screen_type"), stringSchema()},
                                  {QStringLiteral("short_summary"), stringSchema()},
                                  {QStringLiteral("what_this_screen_shows"), stringSchema()},
                                  {QStringLiteral("highlighted_subject"), stringSchema()},
                                  {QStringLiteral("important_elements"),
                                   QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                                               {QStringLiteral("maxItems"), 5},
                                               {QStringLiteral("items"), uiElementSchema()}}},
                                  {QStringLiteral("visible_actions"),
                                   QJsonObject{{QStringLiteral("type"), QStringLiteral("array")},
                                               {QStringLiteral("maxItems"), 5},
                                               {QStringLiteral("items"), actionSchema()}}},
                                  {QStringLiteral("practical_note"), stringSchema()},
                                  {QStringLiteral("optional_confidence_note"), stringSchema()}}}}}
    };
}

QString normalizedField(const QJsonObject &object, const QString &key)
{
    return Utility::normalizeDisplayText(object.value(key).toString());
}

QList<UiGuidePresentationElement> elementsFromJson(const QJsonObject &object)
{
    QList<UiGuidePresentationElement> elements;
    const QJsonArray array = object.value(QStringLiteral("important_elements")).toArray();
    for (const QJsonValue &value : array)
    {
        if (elements.size() >= 5)
        {
            break;
        }
        const QJsonObject item = value.toObject();
        UiGuidePresentationElement element;
        element.originalTerm = normalizedField(item, QStringLiteral("original_term"));
        element.arabicExplanation = normalizedField(item, QStringLiteral("arabic_explanation"));
        element.visibleValue = normalizedField(item, QStringLiteral("optional_visible_value"));
        element.gameplaySignificance = normalizedField(item, QStringLiteral("optional_gameplay_significance"));
        if (!element.originalTerm.isEmpty() || !element.arabicExplanation.isEmpty() || !element.visibleValue.isEmpty())
        {
            elements.append(element);
        }
    }
    return elements;
}

QList<UiGuidePresentationAction> actionsFromJson(const QJsonObject &object)
{
    QList<UiGuidePresentationAction> actions;
    const QJsonArray array = object.value(QStringLiteral("visible_actions")).toArray();
    for (const QJsonValue &value : array)
    {
        if (actions.size() >= 5)
        {
            break;
        }
        const QJsonObject item = value.toObject();
        UiGuidePresentationAction action;
        action.actionLabelOriginal = normalizedField(item, QStringLiteral("action_label_original"));
        action.arabicMeaning = normalizedField(item, QStringLiteral("arabic_meaning"));
        action.effectNote = normalizedField(item, QStringLiteral("optional_effect_note"));
        if (!action.actionLabelOriginal.isEmpty() || !action.arabicMeaning.isEmpty() || !action.effectNote.isEmpty())
        {
            actions.append(action);
        }
    }
    return actions;
}

UiGuidePresentationModel presentationFromJson(const QJsonObject &object)
{
    UiGuidePresentationModel presentation;
    presentation.screenTitle = normalizedField(object, QStringLiteral("screen_title"));
    presentation.screenType = normalizedField(object, QStringLiteral("screen_type"));
    presentation.shortSummary = normalizedField(object, QStringLiteral("short_summary"));
    presentation.whatThisScreenShows = normalizedField(object, QStringLiteral("what_this_screen_shows"));
    presentation.highlightedSubject = normalizedField(object, QStringLiteral("highlighted_subject"));
    presentation.importantElements = elementsFromJson(object);
    presentation.visibleActions = actionsFromJson(object);
    presentation.practicalNote = normalizedField(object, QStringLiteral("practical_note"));
    presentation.confidenceNote = normalizedField(object, QStringLiteral("optional_confidence_note"));
    return presentation;
}

bool hasRenderableContent(const UiGuidePresentationModel &presentation)
{
    return !presentation.screenTitle.isEmpty()
        || !presentation.screenType.isEmpty()
        || !presentation.shortSummary.isEmpty()
        || !presentation.whatThisScreenShows.isEmpty()
        || !presentation.highlightedSubject.isEmpty()
        || !presentation.importantElements.isEmpty()
        || !presentation.visibleActions.isEmpty()
        || !presentation.practicalNote.isEmpty();
}

} // namespace

UiGuideClient::UiGuideClient(QObject *parent)
    : QObject(parent)
{
    qRegisterMetaType<UiGuideAnalysisRequest>();
    qRegisterMetaType<UiGuideAnalysisResult>();
    qRegisterMetaType<UiGuidePresentationElement>();
    qRegisterMetaType<UiGuidePresentationAction>();
    qRegisterMetaType<UiGuidePresentationModel>();
}

void UiGuideClient::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    if (m_apiKey.isEmpty())
    {
        abortAll();
    }
}

void UiGuideClient::setModel(const QString &model)
{
    m_model = model.trimmed();
}

void UiGuideClient::requestAnalysis(const UiGuideAnalysisRequest &request)
{
    if (request.screenshotPng.isEmpty())
    {
        emit analysisReady(makeErrorResult(request, QStringLiteral("screenshot_missing")));
        return;
    }
    if (m_apiKey.trimmed().isEmpty())
    {
        emit analysisReady(makeErrorResult(request, QStringLiteral("missing_api_key")));
        return;
    }
    if (m_queue.size() >= MaxQueueDepth)
    {
        emit analysisReady(makeErrorResult(request, QStringLiteral("ui_guide_queue_saturated")));
        return;
    }

    m_queue.enqueue(request);
    if (!m_busy)
    {
        processNext();
    }
}

void UiGuideClient::abortAll()
{
    while (!m_queue.isEmpty())
    {
        emit analysisReady(makeErrorResult(m_queue.dequeue(), QStringLiteral("ui_guide_aborted")));
    }
    if (m_pending.reply != nullptr)
    {
        m_pending.reply->abort();
    }
}

void UiGuideClient::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

void UiGuideClient::processNext()
{
    if (m_busy || m_queue.isEmpty() || m_apiKey.trimmed().isEmpty())
    {
        return;
    }

    ensureNetwork();
    m_busy = true;
    m_pending.request = m_queue.dequeue();
    m_pending.timedOut = false;

    QNetworkRequest networkRequest(QUrl(QStringLiteral("https://api.openai.com/v1/responses")));
    networkRequest.setRawHeader("Authorization", QByteArray("Bearer ") + m_apiKey.toUtf8());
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
        const UiGuideAnalysisRequest completedRequest = m_pending.request;
        if (m_pending.timer != nullptr)
        {
            m_pending.timer->stop();
            m_pending.timer->deleteLater();
        }

        UiGuideAnalysisResult result = parseReply(completedRequest, m_pending.reply, m_pending.timedOut);
        if (m_pending.reply != nullptr)
        {
            m_pending.reply->deleteLater();
        }
        m_pending.reply = nullptr;
        m_pending.timer = nullptr;
        m_pending.timedOut = false;
        m_busy = false;

        emit analysisReady(result);
        processNext();
    });

    m_pending.timer->start(m_pending.request.timeoutMs);
}

QByteArray UiGuideClient::buildRequestBody(const UiGuideAnalysisRequest &request) const
{
    QJsonArray content;
    content.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("input_text")},
                               {QStringLiteral("text"), buildPrompt(request)}});
    content.append(QJsonObject{{QStringLiteral("type"), QStringLiteral("input_image")},
                               {QStringLiteral("image_url"), pngDataUrl(request.screenshotPng)},
                               {QStringLiteral("detail"), QStringLiteral("high")}});

    const QJsonObject payload{
        {QStringLiteral("model"), normalizedModel(request)},
        {QStringLiteral("instructions"),
         QStringLiteral("You explain videogame UI screens for Arabic-speaking players. Return strict JSON only in the supplied schema. Interpret only visible screenshot evidence. Do not invent hidden stats, mechanics, lore, rewards, values, or consequences. Write clean, direct Modern Standard Arabic. Preserve official game/system/item/character/menu/button terms in their original visible form when recognizable, and add a short Arabic explanation beside them only when useful. Never blindly translate proper names into fake Arabic names. Keep the result generic for any game UI. If something is unclear, say it is unclear in Arabic instead of guessing.")},
        {QStringLiteral("input"),
         QJsonArray{QJsonObject{{QStringLiteral("role"), QStringLiteral("user")},
                                {QStringLiteral("content"), content}}}},
        {QStringLiteral("text"), QJsonObject{{QStringLiteral("format"), uiGuideResponseFormat()}}},
        {QStringLiteral("max_output_tokens"), 1200}
    };
    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

QString UiGuideClient::buildPrompt(const UiGuideAnalysisRequest &request) const
{
    const QJsonObject payload{
        {QStringLiteral("game_title"), request.gameTitle.trimmed()},
        {QStringLiteral("game_id"), request.gameId.trimmed()},
        {QStringLiteral("screenshot_hash"), request.screenshotHash.trimmed()},
        {QStringLiteral("visual_fingerprint"), request.visualFingerprint.trimmed()}
    };
    return QStringLiteral(
               "UI Guide payload:\n%1\n"
               "Analyze the screenshot as the current in-game UI screen and fill only the structured UI Guide fields. "
               "screen_title should be the visible original screen/menu/title when readable, or a concise Arabic description if no title is readable. "
               "screen_type must be a short category such as inventory, equipment, quest, map, settings, battle HUD, shop, dialogue, tutorial, character, crafting, social, or unknown. "
               "short_summary must be Arabic and no more than two short lines. what_this_screen_shows must explain what is visible now, not hidden mechanics. highlighted_subject must name the selected item/system/character/menu if visible, preserving official terms. "
               "important_elements must contain at most 5 visible UI elements, ordered by player usefulness. Each item must keep original_term as the exact visible/original term when it is a real game term, and arabic_explanation must explain it briefly in Arabic. optional_visible_value is only for readable values. optional_gameplay_significance is only for grounded visible significance. "
               "visible_actions must contain at most 5 visible buttons/actions. Keep action_label_original recognizable; arabic_meaning must be one short Arabic line; optional_effect_note must only describe visible/obvious effect. "
               "practical_note must be Arabic and no more than two short lines. optional_confidence_note must be empty unless the screenshot is unclear or important visible text is unreadable. "
               "Preserve recognizable official terms exactly when appropriate, including Artifact, Flower of Life, Circlet of Logos, Arlecchino, Bond of Life, Request Board, Codex, talent names, item names, set names, menu names, and useful button labels. "
               "Do not produce raw prose, markdown, bullet strings, long paragraphs, unsupported advice, duplicate JSON, nulls, or invented Arabic replacements for proper names.")
        .arg(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
}

UiGuideAnalysisResult UiGuideClient::parseReply(const UiGuideAnalysisRequest &request,
                                                QNetworkReply *reply,
                                                const bool timedOut) const
{
    UiGuideAnalysisResult result = makeErrorResult(request, QString(), timedOut);
    result.completedAt = QDateTime::currentDateTimeUtc();

    if (reply == nullptr)
    {
        result.error = QStringLiteral("network_reply_missing");
        return result;
    }

    const QByteArray payload = reply->readAll();
    result.rawModelText = QString::fromUtf8(payload);
    QJsonParseError rootParseError;
    const QJsonDocument rootDocument = QJsonDocument::fromJson(payload, &rootParseError);
    const QJsonObject root = rootDocument.isObject() ? rootDocument.object() : QJsonObject{};
    const QString apiError = extractApiError(root);

    if (reply->error() != QNetworkReply::NoError)
    {
        result.error = timedOut ? QStringLiteral("ui_guide_timed_out")
                                : (apiError.isEmpty() ? reply->errorString() : apiError);
        return result;
    }
    if (!rootDocument.isObject())
    {
        result.error = QStringLiteral("malformed_openai_response:%1").arg(rootParseError.errorString());
        return result;
    }
    if (!apiError.isEmpty())
    {
        result.error = apiError;
        return result;
    }

    QString textError;
    QString statusDetail;
    const QString payloadText = normalizedJsonText(extractText(root, &textError, &statusDetail));
    if (!textError.isEmpty())
    {
        result.error = textError;
        return result;
    }
    if (payloadText.isEmpty())
    {
        result.error = statusDetail.isEmpty()
            ? QStringLiteral("empty_ui_guide_response")
            : QStringLiteral("empty_ui_guide_response:%1").arg(statusDetail);
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payloadText.toUtf8(), &parseError);
    if (!document.isObject())
    {
        result.error = QStringLiteral("malformed_ui_guide_json:%1").arg(parseError.errorString());
        return result;
    }

    result.presentation = presentationFromJson(document.object());

    if (!hasRenderableContent(result.presentation))
    {
        result.error = QStringLiteral("empty_structured_ui_guide_content");
        return result;
    }

    result.success = true;
    result.error.clear();
    logInfo(kUiGuideCategory,
            QStringLiteral("analysis_ready component='UiGuideClient' requestId='%1' gameId='%2' type='%3' title='%4'")
                .arg(result.requestId,
                     result.gameId,
                     result.presentation.screenType,
                     result.presentation.screenTitle));
    return result;
}

QString UiGuideClient::extractText(const QJsonObject &root, QString *errorMessage, QString *statusDetail) const
{
    if (errorMessage != nullptr) errorMessage->clear();
    if (statusDetail != nullptr) statusDetail->clear();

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
                if (!text.isEmpty()) snippets.append(text);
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
        const QString incompleteReason = root.value(QStringLiteral("incomplete_details")).toObject().value(QStringLiteral("reason")).toString().trimmed();
        if (statusDetail != nullptr) *statusDetail = incompleteReason.isEmpty() ? status : QStringLiteral("%1: %2").arg(status, incompleteReason);
        if (errorMessage != nullptr) *errorMessage = QStringLiteral("ui_guide_response_not_completed");
        return {};
    }
    if (!directText.isEmpty()) return directText;
    if (!snippets.isEmpty()) return snippets.join(QLatin1Char('\n'));
    if (errorMessage != nullptr && !refusal.isEmpty()) *errorMessage = QStringLiteral("model_refusal");
    return {};
}

QString UiGuideClient::normalizedJsonText(QString text) const
{
    text = text.trimmed();
    text.remove(QRegularExpression(QStringLiteral("^```(?:json|JSON)?\\s*")));
    text.remove(QRegularExpression(QStringLiteral("\\s*```$")));
    return text.trimmed();
}

QString UiGuideClient::normalizedModel(const UiGuideAnalysisRequest &request) const
{
    Q_UNUSED(request);
    return activeOpenAiTextModelOrDesired();
}

UiGuideAnalysisResult UiGuideClient::makeErrorResult(const UiGuideAnalysisRequest &request,
                                                     const QString &error,
                                                     const bool timedOut) const
{
    UiGuideAnalysisResult result;
    result.requestId = request.requestId;
    result.gameId = request.gameId;
    result.gameTitle = request.gameTitle;
    result.success = false;
    result.timedOut = timedOut;
    result.error = error.trimmed();
    result.completedAt = QDateTime::currentDateTimeUtc();
    return result;
}
