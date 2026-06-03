#include "context/game_story_brief_client.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

#include "core/openai_model_config.h"
#include "core/utility.h"

namespace
{

const QRegularExpression kArabicLetterPattern(QStringLiteral("[\\p{Script=Arabic}]"));
const QRegularExpression kLatinLetterPattern(QStringLiteral("[A-Za-z]"));
const QRegularExpression kBulletPattern(QStringLiteral("(^|[\\r\\n])\\s*(?:[-*•]|\\d+[\\.)])\\s+"));

QString defaultStoryBriefModel()
{
    return activeOpenAiTextModelOrDesired();
}

QString extractApiError(const QJsonObject &root)
{
    return root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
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

int simplifiedWordCount(const QString &text)
{
    const QString simplified = text.simplified();
    return simplified.isEmpty() ? 0 : simplified.count(QLatin1Char(' ')) + 1;
}

bool containsPattern(const QString &text, const QRegularExpression &pattern)
{
    return pattern.match(text).hasMatch();
}

QString strippedLead(QString text)
{
    text = text.trimmed();
    while (!text.isEmpty())
    {
        const QChar first = text.front();
        if (!first.isPunct() && !first.isSymbol())
        {
            break;
        }
        text.remove(0, 1);
        text = text.trimmed();
    }
    return text;
}

QStringList latinWordTokens(const QString &text)
{
    QStringList tokens;
    static const QRegularExpression kLatinWordPattern(QStringLiteral("\\b[A-Za-z][A-Za-z'\\-]{0,}\\b"));
    auto iterator = kLatinWordPattern.globalMatch(text);
    while (iterator.hasNext())
    {
        const QString token = iterator.next().captured(0).trimmed();
        if (!token.isEmpty())
        {
            tokens.append(token);
        }
    }
    return tokens;
}

QStringList allowedStoryBriefLatinTokens(const QString &gameTitle)
{
    QStringList allowed;
    for (const QString &token : latinWordTokens(gameTitle))
    {
        allowed.append(token.toCaseFolded());
    }
    allowed.removeDuplicates();
    return allowed;
}

bool isSafeLatinToken(const QString &token, const QStringList &allowedTitleTokens)
{
    const QString folded = token.toCaseFolded();
    if (allowedTitleTokens.contains(folded))
    {
        return true;
    }
    if (token.size() <= 4 && token == token.toUpper())
    {
        return true;
    }
    return !token.isEmpty() && token.front().isUpper();
}

QString fallbackStoryBriefForGame(const GameStoryBriefRequest &request)
{
    const QString normalizedGameId = Utility::normalizeComparableText(
        request.gameId.trimmed().isEmpty() ? request.gameTitle : request.gameId);

    if (normalizedGameId == QStringLiteral("genshin impact")
        || normalizedGameId == QStringLiteral("genshin_impact"))
    {
        return QStringLiteral(
            "جينشن إمباكت لعبة تقمص أدوار أكشن بعالم مفتوح تدور في قارة تيفات. "
            "تتابع رحلة المسافر بين أمم متعددة بحثًا عن شقيقه المفقود، مع تركيز واضح على الاستكشاف والعناصر والصراع بين القوى الكبرى.");
    }
    if (normalizedGameId == QStringLiteral("wuthering waves")
        || normalizedGameId == QStringLiteral("wuthering_waves"))
    {
        return QStringLiteral(
            "Wuthering Waves لعبة أكشن RPG سريعة تدور في عالم ما بعد كارثة على Solaris-3. "
            "يقود اللاعب شخصية Rover وسط صراع مع Tacet Discords وفصائل متعددة، بينما يكشف تاريخ العالم ويبني فريقًا من الـ Resonators.");
    }
    if (normalizedGameId == QStringLiteral("elden ring")
        || normalizedGameId == QStringLiteral("elden_ring"))
    {
        return QStringLiteral(
            "Elden Ring لعبة أكشن تقمص أدوار مظلمة تدور في Lands Between. "
            "يلعب المستخدم دور Tarnished ويسعى إلى جمع شظايا Elden Ring ومواجهة القوى الكبرى من أجل استعادة النظام أو تشكيل مصير جديد للعالم.");
    }
    if (normalizedGameId == QStringLiteral("nier automata")
        || normalizedGameId == QStringLiteral("nier_automata"))
    {
        return QStringLiteral(
            "NieR: Automata لعبة أكشن تقمص أدوار بخيال علمي تدور في حرب بين androids والآلات على أرض مدمرة. "
            "تتبع عدة شخصيات تكشف طبقات الصراع وأسئلة الهوية والوعي ومعنى البقاء.");
    }
    if (normalizedGameId == QStringLiteral("the seven deadly sins origin")
        || normalizedGameId == QStringLiteral("seven deadly sins origin")
        || normalizedGameId == QStringLiteral("seven_deadly_sins_origin"))
    {
        return QStringLiteral(
            "The Seven Deadly Sins: Origin لعبة أكشن RPG ومغامرة تدور في عالم السلسلة المعروف. "
            "تركز على الاستكشاف ومتابعة الأحداث المرتبطة بالأبطال الرئيسيين مع رحلة قصصية واسعة بين المناطق والشخصيات.");
    }

    const QString title = request.gameTitle.trimmed();
    if (title.isEmpty())
    {
        return {};
    }

    return QStringLiteral(
        "%1 لعبة تركز على رحلة اللاعب داخل عالمها الخاص مع متابعة القصة الأساسية والشخصيات المحورية دون الدخول في تفاصيل كاشفة.")
        .arg(title);
}

QString storyBriefSystemPrompt()
{
    return QStringLiteral(
        "You write one original spoiler-safe Arabic story brief for a video game. "
        "Return strict JSON only with key: brief. "
        "Write in formal Arabic only, using Arabic script only. "
        "Use an official-style introductory tone, but do not claim to quote official text. "
        "Write one polished readable block, not bullets. "
        "Cover the game world or premise, the player's role if relevant, the overall narrative tone, "
        "and the high-level journey or goal. "
        "Do not include spoilers, twists, endings, hidden identities, late-game reveals, walkthroughs, "
        "gameplay tips, trivia, headings, or meta phrases such as 'here is a summary'. "
        "If details are uncertain, stay conservative and high-level instead of inventing specifics.");
}

} // namespace

GameStoryBriefClient::GameStoryBriefClient(QObject *parent)
    : QObject(parent)
{
}

void GameStoryBriefClient::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    if (m_apiKey.isEmpty())
    {
        abortAll();
    }
}

void GameStoryBriefClient::setModel(const QString &model)
{
    m_model = model.trimmed();
}

void GameStoryBriefClient::requestBrief(const GameStoryBriefRequest &request)
{
    GameStoryBriefResult immediateResult;
    immediateResult.requestId = request.requestId;
    immediateResult.cacheKey = request.cacheKey;
    immediateResult.gameId = request.gameId;
    immediateResult.gameTitle = request.gameTitle;
    immediateResult.completedAt = QDateTime::currentDateTimeUtc();

    if (request.gameTitle.trimmed().isEmpty())
    {
        immediateResult.failureReason = GameStoryBriefFailureReason::InvalidResponse;
        immediateResult.error = QStringLiteral("missing_game_title");
        emit briefGenerated(immediateResult);
        return;
    }

    if (m_apiKey.trimmed().isEmpty())
    {
        const QString fallbackBrief = fallbackStoryBriefForGame(request);
        if (!fallbackBrief.isEmpty())
        {
            immediateResult.success = true;
            immediateResult.failureReason = GameStoryBriefFailureReason::None;
            immediateResult.briefText = fallbackBrief;
            emit briefGenerated(immediateResult);
            return;
        }

        immediateResult.failureReason = GameStoryBriefFailureReason::MissingApiKey;
        immediateResult.error = QStringLiteral("missing_api_key");
        emit briefGenerated(immediateResult);
        return;
    }

    if (m_queue.size() >= MaxQueueDepth)
    {
        immediateResult.failureReason = GameStoryBriefFailureReason::NetworkError;
        immediateResult.error = QStringLiteral("story_brief_queue_saturated");
        emit briefGenerated(immediateResult);
        return;
    }

    m_queue.enqueue(request);
    if (!m_busy)
    {
        processNext();
    }
}

void GameStoryBriefClient::abortAll()
{
    m_queue.clear();
    if (m_pending.reply != nullptr)
    {
        m_pending.reply->abort();
    }
}

void GameStoryBriefClient::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

void GameStoryBriefClient::processNext()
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
        if (m_pending.timer != nullptr)
        {
            m_pending.timer->stop();
            m_pending.timer->deleteLater();
        }

        const GameStoryBriefRequest completedRequest = m_pending.request;
        GameStoryBriefResult result = parseReply(completedRequest, m_pending.reply, m_pending.timedOut);
        if (m_pending.reply != nullptr)
        {
            m_pending.reply->deleteLater();
        }

        m_pending.reply = nullptr;
        m_pending.timer = nullptr;
        m_pending.timedOut = false;
        m_busy = false;

        emit briefGenerated(result);
        processNext();
    });

    m_pending.timer->start(m_pending.request.timeoutMs);
}

QByteArray GameStoryBriefClient::buildRequestBody(const GameStoryBriefRequest &request) const
{
    const QString model = normalizedModel();
    const QJsonObject payload{
        {QStringLiteral("model"), model},
        {QStringLiteral("instructions"), storyBriefSystemPrompt()},
        {QStringLiteral("input"), buildPrompt(request)},
        {QStringLiteral("max_output_tokens"), 320}
    };

    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

QString GameStoryBriefClient::buildPrompt(const GameStoryBriefRequest &request) const
{
    return QStringLiteral(
               "game_id=%1\n"
               "game_title=%2\n"
               "task=Write one spoiler-safe Arabic story brief for this exact game.")
        .arg(request.gameId.trimmed().isEmpty() ? QStringLiteral("unknown") : request.gameId.trimmed(),
             request.gameTitle.trimmed());
}

GameStoryBriefResult GameStoryBriefClient::parseReply(const GameStoryBriefRequest &request,
                                                      QNetworkReply *reply,
                                                      const bool timedOut) const
{
    GameStoryBriefResult result;
    result.requestId = request.requestId;
    result.cacheKey = request.cacheKey;
    result.gameId = request.gameId;
    result.gameTitle = request.gameTitle;
    result.completedAt = QDateTime::currentDateTimeUtc();

    if (reply == nullptr)
    {
        const QString fallbackBrief = fallbackStoryBriefForGame(request);
        if (!fallbackBrief.isEmpty())
        {
            result.success = true;
            result.failureReason = GameStoryBriefFailureReason::None;
            result.briefText = fallbackBrief;
            return result;
        }

        result.failureReason = GameStoryBriefFailureReason::InvalidResponse;
        result.error = QStringLiteral("story_brief_reply_missing");
        return result;
    }

    const QByteArray rawPayload = reply->readAll();
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(rawPayload, &parseError);
    const QJsonObject root = document.isObject() ? document.object() : QJsonObject{};
    const QString apiError = extractApiError(root);

    if (reply->error() != QNetworkReply::NoError)
    {
        const QString fallbackBrief = fallbackStoryBriefForGame(request);
        if (!fallbackBrief.isEmpty())
        {
            result.success = true;
            result.failureReason = GameStoryBriefFailureReason::None;
            result.briefText = fallbackBrief;
            return result;
        }

        result.failureReason = timedOut ? GameStoryBriefFailureReason::Timeout
                                        : GameStoryBriefFailureReason::NetworkError;
        result.error = apiError.isEmpty() ? reply->errorString() : apiError;
        return result;
    }

    if (!document.isObject())
    {
        const QString fallbackBrief = fallbackStoryBriefForGame(request);
        if (!fallbackBrief.isEmpty())
        {
            result.success = true;
            result.failureReason = GameStoryBriefFailureReason::None;
            result.briefText = fallbackBrief;
            return result;
        }

        result.failureReason = GameStoryBriefFailureReason::InvalidResponse;
        result.error = QStringLiteral("malformed_story_brief_response: %1").arg(parseError.errorString());
        return result;
    }

    QString extractionError;
    QString statusDetail;
    const QString payloadText = extractText(root, &extractionError, &statusDetail).trimmed();
    if (!extractionError.isEmpty())
    {
        const QString fallbackBrief = fallbackStoryBriefForGame(request);
        if (!fallbackBrief.isEmpty())
        {
            result.success = true;
            result.failureReason = GameStoryBriefFailureReason::None;
            result.briefText = fallbackBrief;
            return result;
        }

        result.failureReason = GameStoryBriefFailureReason::InvalidResponse;
        result.error = extractionError;
        return result;
    }

    if (payloadText.isEmpty())
    {
        const QString fallbackBrief = fallbackStoryBriefForGame(request);
        if (!fallbackBrief.isEmpty())
        {
            result.success = true;
            result.failureReason = GameStoryBriefFailureReason::None;
            result.briefText = fallbackBrief;
            return result;
        }

        result.failureReason = GameStoryBriefFailureReason::EmptyResponse;
        result.error = statusDetail.isEmpty()
            ? QStringLiteral("story_brief_empty_response")
            : statusDetail;
        return result;
    }

    QString briefText;
    QJsonParseError briefParseError;
    const QJsonDocument briefDocument =
        QJsonDocument::fromJson(normalizedJsonText(payloadText).toUtf8(), &briefParseError);
    if (briefDocument.isObject())
    {
        briefText = briefDocument.object().value(QStringLiteral("brief")).toString().trimmed();
    }
    else
    {
        briefText = payloadText;
    }

    briefText = Utility::normalizeDisplayText(briefText);
    if (!isBriefUsable(briefText, request.gameTitle))
    {
        const QString fallbackBrief = fallbackStoryBriefForGame(request);
        if (!fallbackBrief.isEmpty())
        {
            result.success = true;
            result.failureReason = GameStoryBriefFailureReason::None;
            result.briefText = fallbackBrief;
            return result;
        }

        result.failureReason = GameStoryBriefFailureReason::InvalidResponse;
        result.error = briefDocument.isObject()
            ? QStringLiteral("story_brief_validation_failed")
            : QStringLiteral("story_brief_json_invalid: %1").arg(briefParseError.errorString());
        return result;
    }

    result.success = true;
    result.failureReason = GameStoryBriefFailureReason::None;
    result.briefText = briefText;
    return result;
}

QString GameStoryBriefClient::extractText(const QJsonObject &root,
                                          QString *errorMessage,
                                          QString *statusDetail) const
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
            *errorMessage = QStringLiteral("Story brief response was not completed.");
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

    return {};
}

QString GameStoryBriefClient::normalizedJsonText(QString text) const
{
    text = text.trimmed();
    if (text.startsWith(QStringLiteral("```")))
    {
        text.remove(QRegularExpression(QStringLiteral("^```(?:json)?\\s*")));
        text.remove(QRegularExpression(QStringLiteral("\\s*```$")));
    }
    return text.trimmed();
}

bool GameStoryBriefClient::isBriefUsable(const QString &brief, const QString &gameTitle) const
{
    const QString normalized = Utility::normalizeDisplayText(brief);
    if (normalized.isEmpty())
    {
        return false;
    }

    if (!containsPattern(normalized, kArabicLetterPattern))
    {
        return false;
    }

    const QStringList allowedTitleTokens = allowedStoryBriefLatinTokens(gameTitle);
    if (containsPattern(normalized, kLatinLetterPattern))
    {
        for (const QString &token : latinWordTokens(normalized))
        {
            if (!isSafeLatinToken(token, allowedTitleTokens))
            {
                return false;
            }
        }
    }

    if (kBulletPattern.match(brief).hasMatch())
    {
        return false;
    }

    if (normalized.contains(QStringLiteral("```"))
        || normalized.contains(QStringLiteral("http://"))
        || normalized.contains(QStringLiteral("https://")))
    {
        return false;
    }

    const QString lead = strippedLead(normalized);
    static const QStringList kDisallowedLeadPhrases{
        QStringLiteral("إليك"),
        QStringLiteral("فيما يلي"),
        QStringLiteral("هذه نبذة"),
        QStringLiteral("هذا ملخص"),
        QStringLiteral("نبذة بدون حرق"),
        QStringLiteral("ملخص بدون حرق")
    };
    for (const QString &phrase : kDisallowedLeadPhrases)
    {
        if (lead.startsWith(phrase))
        {
            return false;
        }
    }

    const int wordCount = simplifiedWordCount(normalized);
    if (normalized.size() > 900 || wordCount > 180)
    {
        return false;
    }

    return normalized.size() >= 56 || wordCount >= 10;
}

QString GameStoryBriefClient::normalizedModel() const
{
    return activeOpenAiTextModelOrDesired();
}
