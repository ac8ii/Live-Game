#include "context/quest_help_client.h"

#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>

#include <initializer_list>

#include "context/quest_explanation_grounding.h"
#include "core/logging.h"
#include "core/openai_model_config.h"
#include "core/utility.h"
#include "translation/openai_translator.h"

namespace
{

const QRegularExpression kQuestHelpFencePattern(QStringLiteral("^```(?:json|JSON)?\\s*|\\s*```$"));
const QRegularExpression kQuestHelpLeadingLabelPattern(
    QStringLiteral("^\\s*(?:json|response|output)\\s*[:\\-]\\s*"),
    QRegularExpression::CaseInsensitiveOption);

QString removeInvisibleFormattingChars(const QString &text);

QString defaultQuestHelpModel()
{
    return activeOpenAiTextModelOrDesired();
}

QString extractApiError(const QJsonObject &root)
{
    return root.value(QStringLiteral("error")).toObject().value(QStringLiteral("message")).toString().trimmed();
}

bool hasArabicLetters(const QString &text)
{
    static const QRegularExpression kArabicLetterPattern(QStringLiteral("[\\p{Script=Arabic}]"));
    return kArabicLetterPattern.match(text).hasMatch();
}

bool hasQuestHelpEnglishLeak(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    static const QRegularExpression kLatinWordPattern(QStringLiteral("\\b[A-Za-z][A-Za-z'\\-]{2,}\\b"));
    int unexpectedLatinWords = 0;
    QRegularExpressionMatchIterator iterator = kLatinWordPattern.globalMatch(normalized);
    while (iterator.hasNext())
    {
        const QString token = iterator.next().captured(0).trimmed();
        if (token.isEmpty())
        {
            continue;
        }

        const QString lowered = token.toCaseFolded();
        if (lowered == QStringLiteral("hp")
            || lowered == QStringLiteral("mp")
            || lowered == QStringLiteral("xp")
            || lowered == QStringLiteral("ui")
            || lowered == QStringLiteral("hud"))
        {
            continue;
        }

        ++unexpectedLatinWords;
        if (unexpectedLatinWords >= 2)
        {
            return true;
        }
    }

    return !hasArabicLetters(normalized) && unexpectedLatinWords > 0;
}

bool responseCompletedCleanly(const QJsonObject &root)
{
    const QString status = root.value(QStringLiteral("status")).toString().trimmed();
    const QString incompleteReason = root.value(QStringLiteral("incomplete_details")).toObject().value(QStringLiteral("reason")).toString().trimmed();
    return status.compare(QStringLiteral("completed"), Qt::CaseInsensitive) == 0 && incompleteReason.isEmpty();
}

QString strippedLead(QString text)
{
    text = text.trimmed();
    while (!text.isEmpty())
    {
        const QChar first = text.front();
        if (first == QLatin1Char('{')
            || first == QLatin1Char('[')
            || first == QLatin1Char('"'))
        {
            break;
        }
        if (!first.isPunct() && !first.isSymbol())
        {
            break;
        }
        text.remove(0, 1);
        text = text.trimmed();
    }
    return text;
}

struct JsonNormalizationDiagnostic
{
    QString rawTrimmed;
    QString afterFenceRemoval;
    QString afterLabelRemoval;
    QString afterStrippedLead;
    QString finalText;
};

QString edgePreview(const QString &text, const int count = 8)
{
    const QString normalized = text;
    if (normalized.isEmpty())
    {
        return QStringLiteral("<empty>");
    }

    const int prefixSize = qMin(count, normalized.size());
    const int suffixSize = qMin(count, normalized.size());
    const QString prefix = normalized.left(prefixSize);
    const QString suffix = normalized.right(suffixSize);
    return QStringLiteral("prefix='%1' suffix='%2' first_u+%3")
        .arg(prefix,
             suffix,
             QString::number(normalized.front().unicode(), 16));
}

JsonNormalizationDiagnostic normalizeJsonStages(QString text)
{
    JsonNormalizationDiagnostic diagnostic;
    text = removeInvisibleFormattingChars(text);
    diagnostic.rawTrimmed = text.trimmed();
    text = diagnostic.rawTrimmed;
    text.remove(kQuestHelpFencePattern);
    diagnostic.afterFenceRemoval = text.trimmed();
    text.remove(kQuestHelpLeadingLabelPattern);
    diagnostic.afterLabelRemoval = text.trimmed();

    const QString labelTrimmed = diagnostic.afterLabelRemoval;
    if (labelTrimmed.startsWith(QLatin1Char('{')) || labelTrimmed.startsWith(QLatin1Char('[')))
    {
        diagnostic.afterStrippedLead = labelTrimmed;
        diagnostic.finalText = labelTrimmed;
        return diagnostic;
    }

    text = strippedLead(labelTrimmed);
    diagnostic.afterStrippedLead = text.trimmed();
    text = diagnostic.afterStrippedLead;
    if (text.startsWith(QStringLiteral("```")))
    {
        text.remove(QRegularExpression(QStringLiteral("^```(?:json|JSON)?\\s*")));
    }
    if (text.endsWith(QStringLiteral("```")))
    {
        text.remove(QRegularExpression(QStringLiteral("\\s*```$")));
    }
    diagnostic.finalText = text.trimmed();
    return diagnostic;
}

QString normalizedFailureCode(QString error)
{
    error = error.trimmed();
    const int separator = error.indexOf(QLatin1Char(':'));
    return separator > 0 ? error.left(separator).trimmed() : error;
}

QuestHelpResult makeImmediateFailure(const QuestHelpRequest &request,
                                     const QuestHelpFailureReason failureReason,
                                     const QString &error)
{
    QuestHelpResult result;
    result.requestId = request.requestId;
    result.cacheKey = request.cacheKey;
    result.questStableSignature = request.questStableSignature;
    result.questSignature = request.questSignature;
    result.gameId = request.gameId;
    result.gameTitle = request.gameTitle;
    result.questTitle = Utility::normalizeDisplayText(request.questTitle);
    result.objectiveText = Utility::normalizeDisplayText(request.objectiveText);
    result.locationText = Utility::normalizeDisplayText(request.locationText);
    result.descriptionText = Utility::normalizeDisplayText(request.descriptionText);
    result.autoTriggered = request.autoTriggered;
    result.resultMode = QuestHelpResultMode::HardFailure;
    result.failureReason = failureReason;
    result.error = error;
    result.completedAt = QDateTime::currentDateTimeUtc();
    return result;
}

QuestHelpResultMode resultModeForExplanation(const QuestHelpResult &result)
{
    if (result.usedGroundedFallback)
    {
        return QuestHelpResultMode::GroundedFallbackSuccess;
    }

    const bool hasObjective = !Utility::normalizeDisplayText(result.currentObjectiveArabic).isEmpty();
    const bool hasDescription = !Utility::normalizeDisplayText(result.descriptionArabic).isEmpty();
    return (hasObjective && hasDescription)
        ? QuestHelpResultMode::FullStructuredSuccess
        : QuestHelpResultMode::PartialStructuredSuccess;
}

QStringList parsedQualitySignals(QString text)
{
    text = Utility::normalizeDisplayText(text);
    if (text.isEmpty())
    {
        return {};
    }

    QStringList signalList = text.split(QRegularExpression(QStringLiteral("\\s*[,|;]+\\s*")),
                                        Qt::SkipEmptyParts);
    signalList.removeDuplicates();
    return signalList;
}

QString explanationConfidenceForGrounding(const QuestExplanationGrounding::ValidationResult &grounding)
{
    if (grounding.qualityScore >= 88 && grounding.explanation.qualityTier == QuestHelpQualityTier::TierA)
    {
        return QStringLiteral("high");
    }
    if (grounding.qualityScore >= 72)
    {
        return QStringLiteral("medium");
    }
    return QStringLiteral("low");
}

int sourceWordCount(const QString &text)
{
    const QString simplified = Utility::normalizeDisplayText(text);
    return simplified.isEmpty() ? 0 : simplified.count(QLatin1Char(' ')) + 1;
}

bool hasSentencePunctuation(const QString &text)
{
    return text.contains(QLatin1Char('.'))
        || text.contains(QLatin1Char(','))
        || text.contains(QLatin1Char('!'))
        || text.contains(QLatin1Char('?'))
        || text.contains(QChar(0x060C))
        || text.contains(QChar(0x061F));
}

bool containsDistinctField(const QString &container, const QString &field)
{
    const QString normalizedContainer = Utility::normalizeDisplayText(container);
    const QString normalizedField = Utility::normalizeDisplayText(field);
    if (normalizedContainer.isEmpty() || normalizedField.isEmpty())
    {
        return false;
    }
    if (QuestObjectiveExtractor::looksEquivalent(normalizedContainer, normalizedField))
    {
        return false;
    }
    return normalizedContainer.contains(normalizedField, Qt::CaseInsensitive);
}

bool looksCorruptedObjectiveFragment(const QString &objective)
{
    const QString normalized = Utility::normalizeDisplayText(objective);
    if (normalized.isEmpty())
    {
        return false;
    }

    const QString comparable = Utility::normalizeComparableText(normalized);
    static const QStringList danglingSuffixes{
        QStringLiteral(" a"),
        QStringLiteral(" an"),
        QStringLiteral(" the"),
        QStringLiteral(" to"),
        QStringLiteral(" of"),
        QStringLiteral(" on"),
        QStringLiteral(" in"),
        QStringLiteral(" at"),
        QStringLiteral(" for"),
        QStringLiteral(" from")
    };
    for (const QString &suffix : danglingSuffixes)
    {
        if (comparable.endsWith(suffix))
        {
            return true;
        }
    }

    return QRegularExpression(QStringLiteral("\\b\\p{L}$")).match(normalized).hasMatch();
}

bool looksMenuListBlobDescription(const QString &description,
                                  const QString &title,
                                  const QString &objective,
                                  const QString &location)
{
    const QString normalized = Utility::normalizeDisplayText(description);
    if (normalized.isEmpty())
    {
        return false;
    }

    int embeddedFieldCount = 0;
    if (containsDistinctField(normalized, title))
    {
        ++embeddedFieldCount;
    }
    if (containsDistinctField(normalized, objective))
    {
        ++embeddedFieldCount;
    }
    if (containsDistinctField(normalized, location))
    {
        ++embeddedFieldCount;
    }

    if (normalized.contains(QLatin1Char('\n'))
        && !hasSentencePunctuation(normalized)
        && sourceWordCount(normalized) >= 8)
    {
        return true;
    }

    if (!hasSentencePunctuation(normalized) && embeddedFieldCount >= 2)
    {
        return true;
    }

    if (!title.trimmed().isEmpty()
        && normalized.contains(title, Qt::CaseInsensitive)
        && !QuestObjectiveExtractor::looksEquivalent(normalized, title)
        && !hasSentencePunctuation(normalized))
    {
        return true;
    }

    return false;
}

struct QuestSourceValidation
{
    bool valid = true;
    QString reason;
    QString detail;
};

QuestSourceValidation validateQuestSourceFields(const QString &title,
                                                const QString &objective,
                                                const QString &location,
                                                const QString &description)
{
    const QString normalizedTitle = Utility::normalizeDisplayText(title);
    const QString normalizedObjective = Utility::normalizeDisplayText(objective);
    const QString normalizedLocation = Utility::normalizeDisplayText(location);
    const QString normalizedDescription = Utility::normalizeDisplayText(description);

    if (!normalizedTitle.isEmpty() && !normalizedLocation.isEmpty()
        && QuestObjectiveExtractor::looksEquivalent(normalizedTitle, normalizedLocation))
    {
        return {false,
                QStringLiteral("source_title_matches_location"),
                QStringLiteral("title_location_equivalent")};
    }

    if (!normalizedObjective.isEmpty() && looksCorruptedObjectiveFragment(normalizedObjective))
    {
        return {false,
                QStringLiteral("source_objective_fragmented"),
                QStringLiteral("objective_fragment_corrupted")};
    }

    if (!normalizedDescription.isEmpty()
        && looksMenuListBlobDescription(normalizedDescription,
                                        normalizedTitle,
                                        normalizedObjective,
                                        normalizedLocation))
    {
        return {false,
                QStringLiteral("source_description_menu_blob"),
                QStringLiteral("description_menu_blob")};
    }

    return {};
}

QString questHelpSystemPrompt()
{
    return QStringLiteral(
        "You are producing Arabic quest help for a player in live gameplay using OCR-confirmed quest fields from a game's quest screen. "
        "Return strict JSON only with keys: status, quality_tier, detected_game, quest_title_original, objective_original, description_original, quest_title_translated, objective_translated, description_translated, short_explanation_ar, confidence. "
        "Allowed status values: ok or refuse. "
        "Allowed quality_tier values: tier_a, tier_b, tier_c. "
        "The OCR quest title, OCR objective, OCR location, and OCR description are the only authoritative quest evidence. "
        "Supporting context lines may appear in the payload, but they are weak auxiliary context for phrasing only. "
        "Do not use supporting context lines to identify the quest, infer missing facts, override OCR fields, or add lore, locations, entities, events, or steps not grounded by the OCR fields. "
        "quest_title_original, objective_original, and description_original must copy the OCR source text exactly when that field exists, otherwise return an empty string. "
        "quest_title_translated must be Arabic when the quest title is visible. "
        "objective_translated must clearly translate what the player needs to do right now in fluent natural Arabic imperative wording. "
        "description_translated must be a full Arabic translation of the entire visible quest description paragraph. Do not summarize, shorten, or skip sentences. "
        "short_explanation_ar is optional. When present, keep it to one or two short lines that explain what the player should understand or do next without repeating objective_translated or description_translated sentence-by-sentence. "
        "confidence must be one of high, medium, or low. "
        "Use natural Arabic suitable for gameplay. Arabic-first output is mandatory for gameplay instructions. "
        "Do not replace the quest translation with a summary. Translation comes first; explanation is secondary. "
        "Do not write filler, lore inflation, repeated quest-title narration, or generic wording such as 'كما يظهر في سجل المهام' or 'هذه المهمة تدور حول'. "
        "Do not output malformed literal phrases, broken half-translated commands, or awkward verbs when the intent is to travel, talk, collect, investigate, or defeat. "
        "Do not mix broken Arabic and English prose. The Arabic fields quest_title_translated, objective_translated, description_translated, and short_explanation_ar must not contain English sentences or copied English quest prose. "
        "Proper names, official item names, and explicit place or character names must be rendered naturally in Arabic transliteration inside the Arabic text instead of being left as raw English whenever possible. "
        "If you cannot produce a clean Arabic translation for a field, return an empty string for that Arabic field instead of copying the English source into it. "
        "If the OCR evidence is insufficient for a grounded answer, return status='refuse', quality_tier='tier_c', and empty strings for all translated fields. "
        "Do not wrap the JSON in markdown, code fences, commentary, prose, or duplicate objects.");
}

const QStringList &questHelpResponseKeys()
{
    static const QStringList keys{
        QStringLiteral("status"),
        QStringLiteral("quality_tier"),
        QStringLiteral("detected_game"),
        QStringLiteral("quest_title_original"),
        QStringLiteral("objective_original"),
        QStringLiteral("description_original"),
        QStringLiteral("quest_title_translated"),
        QStringLiteral("objective_translated"),
        QStringLiteral("description_translated"),
        QStringLiteral("short_explanation_ar"),
        QStringLiteral("confidence")
    };
    return keys;
}

bool requestHasAuthoritativeQuestText(const QuestHelpRequest &request)
{
    Q_UNUSED(request);
    return false;
}

QString questHelpVisionSystemPrompt()
{
    return QStringLiteral(
        "You are a gameplay quest assistant for live gameplay, not a literal translation box. "
        "You will receive the full active game-window screenshot whenever possible, not a pre-cropped OCR region, plus auxiliary OCR hints that may be noisy. "
        "Look at the full screenshot and identify the active, selected, highlighted, focused, or tracked quest/objective from the image itself. "
        "Prefer the quest tracker, quest journal, mission panel, objective list, highlighted row, selected UI item, expanded details, and text near cursor or keyboard focus. "
        "Ignore unrelated UI text, menus, chat, inventory, map labels, background lore, and unselected quest list rows unless they only clarify which quest is selected. "
        "Return strict JSON only with keys: status, quality_tier, ui_state, confidence, ambiguity_reason, selected_quest_title, selected_location, current_objective, full_description_text, title_en, objective_en, description_en, short_explanation_en, quest_title_ar, objective_ar, description_ar, short_explanation_ar, next_step_ar, destination_or_target_ar, visible_source_summary. "
        "Allowed status values: ok, ambiguous, or refuse. "
        "Allowed quality_tier values: tier_a, tier_b, tier_c. "
        "The quest image is the primary evidence. OCR hints and supporting context lines are weak auxiliary hints only. "
        "Do not hallucinate hidden quest data, do not invent names or steps, and do not merge text from unrelated visible quests. Ignore non-selected list entries unless they only help confirm which quest is selected. "
        "If the selected quest is ambiguous, say so with status='ambiguous' and fill ambiguity_reason. "
        "If no active quest can be identified, return status='ambiguous' or status='refuse'; do not invent an objective. "
        "selected_location is metadata only and must never replace selected_quest_title. "
        "selected_quest_title, current_objective, and full_description_text must reflect only what is visible and attributable to the selected quest. "
        "title_en must be the English selected quest title when visible. objective_en must be the English current objective. description_en must be the full visible English quest description paragraph, not a summary. "
        "short_explanation_en is optional. When present, keep it to one or two short English lines and make it a brief helpful clarification rather than a near-copy of the description. "
        "Explain the identified quest clearly in Arabic in quest_title_ar, objective_ar, description_ar, short_explanation_ar, next_step_ar, and destination_or_target_ar. "
        "Prioritize gameplay usefulness over literal sentence translation: explain what the player is trying to accomplish, what action should happen next, who or what to interact with, where the destination is if visible, and what the visible mission context means in practical gameplay terms. "
        "next_step_ar must be an actionable next player action, not a repeated literal objective. destination_or_target_ar must name the visible NPC, item, enemy, object, or destination when one is grounded by the screenshot; otherwise return an empty string. "
        "visible_source_summary must be a short source-language summary of only the visible quest evidence used for the answer. "
        "Keep proper names, item names, place names, and character names in their visible source form when translating would be misleading. "
        "If the visible quest evidence is insufficient for a grounded answer, return status='refuse', quality_tier='tier_c', and empty strings for extracted English fields. "
        "For ambiguous/refuse responses, put this exact Arabic sentence in next_step_ar: المعلومات الظاهرة غير كافية لتحديد الخطوة التالية بدقة. "
        "Do not wrap the JSON in markdown, code fences, commentary, prose, or duplicate objects.");
}

const QStringList &questHelpVisionResponseKeys()
{
    static const QStringList keys{
        QStringLiteral("status"),
        QStringLiteral("quality_tier"),
        QStringLiteral("ui_state"),
        QStringLiteral("confidence"),
        QStringLiteral("ambiguity_reason"),
        QStringLiteral("selected_quest_title"),
        QStringLiteral("selected_location"),
        QStringLiteral("current_objective"),
        QStringLiteral("full_description_text"),
        QStringLiteral("title_en"),
        QStringLiteral("objective_en"),
        QStringLiteral("description_en"),
        QStringLiteral("short_explanation_en"),
        QStringLiteral("quest_title_ar"),
        QStringLiteral("objective_ar"),
        QStringLiteral("description_ar"),
        QStringLiteral("short_explanation_ar"),
        QStringLiteral("next_step_ar"),
        QStringLiteral("destination_or_target_ar"),
        QStringLiteral("visible_source_summary")
    };
    return keys;
}

QJsonObject stringSchema()
{
    return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}};
}

QJsonObject questHelpResponseFormat()
{
    QJsonObject properties;
    for (const QString &key : questHelpVisionResponseKeys())
    {
        properties.insert(key, stringSchema());
    }
    properties.insert(QStringLiteral("status"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                  {QStringLiteral("enum"),
                                   QJsonArray{QStringLiteral("ok"),
                                              QStringLiteral("ambiguous"),
                                              QStringLiteral("refuse")}}});
    properties.insert(QStringLiteral("quality_tier"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                  {QStringLiteral("enum"),
                                   QJsonArray{QStringLiteral("tier_a"),
                                              QStringLiteral("tier_b"),
                                              QStringLiteral("tier_c")}}});

    QJsonArray required;
    for (const QString &key : questHelpVisionResponseKeys())
    {
        required.append(key);
    }

    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("json_schema")},
        {QStringLiteral("strict"), true},
        {QStringLiteral("name"), QStringLiteral("quest_help_response")},
        {QStringLiteral("schema"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                     {QStringLiteral("additionalProperties"), false},
                     {QStringLiteral("required"), required},
                     {QStringLiteral("properties"), properties}}}
    };
}

QJsonObject questHelpTextResponseFormat()
{
    QJsonObject properties;
    for (const QString &key : questHelpResponseKeys())
    {
        properties.insert(key, stringSchema());
    }
    properties.insert(QStringLiteral("status"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                  {QStringLiteral("enum"),
                                   QJsonArray{QStringLiteral("ok"),
                                              QStringLiteral("refuse")}}});
    properties.insert(QStringLiteral("quality_tier"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                  {QStringLiteral("enum"),
                                   QJsonArray{QStringLiteral("tier_a"),
                                              QStringLiteral("tier_b"),
                                              QStringLiteral("tier_c")}}});
    properties.insert(QStringLiteral("confidence"),
                      QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                  {QStringLiteral("enum"),
                                   QJsonArray{QStringLiteral("high"),
                                              QStringLiteral("medium"),
                                              QStringLiteral("low")}}});

    QJsonArray required;
    for (const QString &key : questHelpResponseKeys())
    {
        required.append(key);
    }

    return QJsonObject{
        {QStringLiteral("type"), QStringLiteral("json_schema")},
        {QStringLiteral("strict"), true},
        {QStringLiteral("name"), QStringLiteral("quest_help_text_response")},
        {QStringLiteral("schema"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("object")},
                     {QStringLiteral("additionalProperties"), false},
                     {QStringLiteral("required"), required},
                     {QStringLiteral("properties"), properties}}}
    };
}

QString jsonQuotedString(const QString &value)
{
    const QString arrayJson = QString::fromUtf8(QJsonDocument(QJsonArray{value}).toJson(QJsonDocument::Compact));
    return arrayJson.mid(1, arrayJson.size() - 2);
}

bool isExpectedQuestHelpStringKey(const QString &key)
{
    return questHelpVisionResponseKeys().contains(key)
        || questHelpResponseKeys().contains(key)
        || key == QStringLiteral("brief_context_ar")
        || key == QStringLiteral("current_objective_ar")
        || key == QStringLiteral("location_ar")
        || key == QStringLiteral("next_step_ar")
        || key == QStringLiteral("explanation_confidence")
        || key == QStringLiteral("explanation_quality_signals");
}

bool isQuestHelpInvisibleChar(const QChar ch)
{
    switch (ch.unicode())
    {
    case 0xFEFF:
    case 0x200B:
    case 0x200C:
    case 0x200D:
    case 0x2060:
        return true;
    default:
        return false;
    }
}

QString removeInvisibleFormattingChars(const QString &text)
{
    QString cleaned;
    cleaned.reserve(text.size());
    for (const QChar ch : text)
    {
        if (!isQuestHelpInvisibleChar(ch))
        {
            cleaned.append(ch);
        }
    }
    return cleaned;
}

QString diagnosticPreview(QString text, const int limit = 180)
{
    text = removeInvisibleFormattingChars(text);
    text.replace(QRegularExpression(QStringLiteral("\\s+")), QStringLiteral(" "));
    text = text.trimmed();
    if (text.size() > limit)
    {
        text = text.left(limit) + QStringLiteral("...");
    }
    return text;
}

QString pngDataUrl(const QByteArray &pngBytes)
{
    if (pngBytes.isEmpty())
    {
        return {};
    }

    return QStringLiteral("data:image/png;base64,%1")
        .arg(QString::fromLatin1(pngBytes.toBase64()));
}

QString normalizeKnownQuestHelpKeys(QString text, bool *changed)
{
    if (changed != nullptr)
    {
        *changed = false;
    }

    for (const QString &key : questHelpVisionResponseKeys())
    {
        const QRegularExpression pattern(
            QStringLiteral("(^|[\\{,]\\s*)['\"]?(%1)['\"]?\\s*:").arg(QRegularExpression::escape(key)));
        QString replaced = text;
        replaced.replace(pattern, QStringLiteral("\\1\"%1\":").arg(key));
        if (replaced != text)
        {
            text = replaced;
            if (changed != nullptr)
            {
                *changed = true;
            }
        }
    }

    return text;
}

QString replaceJsonSyntaxVariants(QString text)
{
    QString normalized;
    normalized.reserve(text.size());
    bool inString = false;
    bool escaped = false;

    for (const QChar ch : text)
    {
        if (escaped)
        {
            normalized.append(ch);
            escaped = false;
            continue;
        }

        if (ch == QLatin1Char('\\'))
        {
            normalized.append(ch);
            if (inString)
            {
                escaped = true;
            }
            continue;
        }

        if (ch == QLatin1Char('"'))
        {
            normalized.append(ch);
            inString = !inString;
            continue;
        }

        if (!inString)
        {
            switch (ch.unicode())
            {
            case 0x201C:
            case 0x201D:
            case 0x2033:
                normalized.append(QLatin1Char('"'));
                continue;
            case 0xFF1A:
            case 0x2236:
                normalized.append(QLatin1Char(':'));
                continue;
            case 0x060C:
            case 0x061B:
            case 0xFF0C:
                normalized.append(QLatin1Char(','));
                continue;
            default:
                break;
            }
        }

        normalized.append(ch);
    }

    return normalized;
}

QString stripTrailingJsonCommas(QString text)
{
    QString normalized;
    normalized.reserve(text.size());
    bool inString = false;
    bool escaped = false;

    for (int index = 0; index < text.size(); ++index)
    {
        const QChar ch = text.at(index);
        if (escaped)
        {
            normalized.append(ch);
            escaped = false;
            continue;
        }

        if (ch == QLatin1Char('\\'))
        {
            normalized.append(ch);
            if (inString)
            {
                escaped = true;
            }
            continue;
        }

        if (ch == QLatin1Char('"'))
        {
            normalized.append(ch);
            inString = !inString;
            continue;
        }

        if (!inString && ch == QLatin1Char(','))
        {
            int probe = index + 1;
            while (probe < text.size() && text.at(probe).isSpace())
            {
                ++probe;
            }
            if (probe < text.size()
                && (text.at(probe) == QLatin1Char('}') || text.at(probe) == QLatin1Char(']')))
            {
                continue;
            }
        }

        normalized.append(ch);
    }

    return normalized;
}

int findJsonValueEnd(const QString &text, const int start)
{
    bool inString = false;
    bool escaped = false;
    int objectDepth = 0;
    int arrayDepth = 0;

    for (int index = start; index < text.size(); ++index)
    {
        const QChar ch = text.at(index);
        if (escaped)
        {
            escaped = false;
            continue;
        }
        if (ch == QLatin1Char('\\'))
        {
            if (inString)
            {
                escaped = true;
            }
            continue;
        }
        if (ch == QLatin1Char('"'))
        {
            inString = !inString;
            continue;
        }
        if (inString)
        {
            continue;
        }

        if (ch == QLatin1Char('{'))
        {
            ++objectDepth;
            continue;
        }
        if (ch == QLatin1Char('}'))
        {
            if (objectDepth == 0 && arrayDepth == 0)
            {
                return index;
            }
            objectDepth = qMax(0, objectDepth - 1);
            continue;
        }
        if (ch == QLatin1Char('['))
        {
            ++arrayDepth;
            continue;
        }
        if (ch == QLatin1Char(']'))
        {
            if (arrayDepth == 0 && objectDepth == 0)
            {
                return index;
            }
            arrayDepth = qMax(0, arrayDepth - 1);
            continue;
        }
        if (ch == QLatin1Char(',') && objectDepth == 0 && arrayDepth == 0)
        {
            return index;
        }
    }

    return text.size();
}

QString repairExpectedStringValues(QString text, bool *changed)
{
    if (changed != nullptr)
    {
        *changed = false;
    }

    const QRegularExpression keyPattern(
        QStringLiteral("(?:\"([A-Za-z_]+)\"|'([A-Za-z_]+)'|\\b([A-Za-z_]+)\\b)\\s*:\\s*"),
        QRegularExpression::UseUnicodePropertiesOption);
    int offset = 0;

    while (offset < text.size())
    {
        const QRegularExpressionMatch match = keyPattern.match(text, offset);
        if (!match.hasMatch())
        {
            break;
        }

        const QString key = !match.captured(1).trimmed().isEmpty()
            ? match.captured(1).trimmed()
            : !match.captured(2).trimmed().isEmpty() ? match.captured(2).trimmed()
                                                     : match.captured(3).trimmed();
        offset = match.capturedEnd(0);
        if (!isExpectedQuestHelpStringKey(key))
        {
            continue;
        }

        int valueStart = offset;
        while (valueStart < text.size() && text.at(valueStart).isSpace())
        {
            ++valueStart;
        }
        if (valueStart >= text.size())
        {
            break;
        }

        const QChar startChar = text.at(valueStart);
        int valueEnd = -1;
        if (startChar == QLatin1Char('"')
            || startChar == QLatin1Char('{')
            || startChar == QLatin1Char('['))
        {
            continue;
        }
        if (startChar == QLatin1Char('\''))
        {
            valueEnd = text.indexOf(QLatin1Char('\''), valueStart + 1);
            if (valueEnd >= 0)
            {
                ++valueEnd;
            }
        }
        if (valueEnd < 0)
        {
            valueEnd = findJsonValueEnd(text, valueStart);
        }
        QString rawValue = text.mid(valueStart, valueEnd - valueStart).trimmed();
        if (rawValue.isEmpty())
        {
            continue;
        }

        if (rawValue.startsWith(QLatin1Char('\'')) && rawValue.endsWith(QLatin1Char('\'')) && rawValue.size() >= 2)
        {
            rawValue = rawValue.mid(1, rawValue.size() - 2);
        }

        QString replacement = rawValue.compare(QStringLiteral("null"), Qt::CaseInsensitive) == 0
            ? QStringLiteral("\"\"")
            : jsonQuotedString(rawValue);
        text.replace(valueStart, valueEnd - valueStart, replacement);
        if (changed != nullptr)
        {
            *changed = true;
        }
        offset = valueStart + replacement.size();
    }

    return text;
}

QStringList isolatedJsonObjects(const QString &text)
{
    QStringList candidates;
    bool inString = false;
    bool escaped = false;
    int depth = 0;
    int start = -1;

    for (int index = 0; index < text.size(); ++index)
    {
        const QChar ch = text.at(index);
        if (escaped)
        {
            escaped = false;
            continue;
        }
        if (ch == QLatin1Char('\\'))
        {
            if (inString)
            {
                escaped = true;
            }
            continue;
        }
        if (ch == QLatin1Char('"'))
        {
            inString = !inString;
            continue;
        }
        if (inString)
        {
            continue;
        }

        if (ch == QLatin1Char('{'))
        {
            if (depth == 0)
            {
                start = index;
            }
            ++depth;
        }
        else if (ch == QLatin1Char('}') && depth > 0)
        {
            --depth;
            if (depth == 0 && start >= 0)
            {
                candidates.append(text.mid(start, index - start + 1).trimmed());
                start = -1;
            }
        }
    }

    return candidates;
}

int scoreQuestHelpCandidate(const QJsonObject &object)
{
    int score = 0;
    for (const QString &key : questHelpVisionResponseKeys())
    {
        if (object.contains(key))
        {
            ++score;
        }
    }
    for (const QString &key : questHelpResponseKeys())
    {
        if (object.contains(key))
        {
            ++score;
        }
    }
    if (object.contains(QStringLiteral("brief_context_ar")))
    {
        score += 2;
    }
    if (object.contains(QStringLiteral("short_explanation_ar")))
    {
        score += 2;
    }
    if (object.contains(QStringLiteral("current_objective_ar")))
    {
        score += 2;
    }
    if (object.contains(QStringLiteral("objective_ar")))
    {
        score += 2;
    }
    return score;
}

struct ParsedQuestHelpJson
{
    bool valid = false;
    QJsonObject object;
    QString recoveryStage;
    QString failureDetail;
};

struct RecoveredQuestHelpFields
{
    QString status;
    QString qualityTier;
    QString uiState;
    QString confidence;
    QString ambiguityReason;
    QString detectedGame;
    QString selectedQuestTitle;
    QString currentObjective;
    QString location;
    QString description;
    QString questTitleArabic;
    QString currentObjectiveArabic;
    QString shortExplanationArabic;
    QString locationArabic;
    QString descriptionArabic;
    QString briefContextArabic;
    QString nextStepArabic;
    QString explanationConfidence;
    QString explanationQualitySignals;
    QStringList fieldsFound;

    bool hasUsefulContent() const
    {
        return !Utility::normalizeDisplayText(selectedQuestTitle).isEmpty()
            || !Utility::normalizeDisplayText(currentObjective).isEmpty()
            || !Utility::normalizeDisplayText(questTitleArabic).isEmpty()
            || !Utility::normalizeDisplayText(currentObjectiveArabic).isEmpty()
            || !Utility::normalizeDisplayText(shortExplanationArabic).isEmpty()
            || !Utility::normalizeDisplayText(briefContextArabic).isEmpty()
            || !Utility::normalizeDisplayText(descriptionArabic).isEmpty()
            || !Utility::normalizeDisplayText(description).isEmpty();
    }
};

struct GroundedFallbackExplanation
{
    bool valid = false;
    QString explanationText;
    QString rejectionReason;
};

bool questFieldsLookEquivalent(const QString &left, const QString &right)
{
    const QString normalizedLeft = Utility::normalizeComparableText(left);
    const QString normalizedRight = Utility::normalizeComparableText(right);
    if (normalizedLeft.isEmpty() || normalizedRight.isEmpty())
    {
        return false;
    }

    return QuestObjectiveExtractor::looksEquivalent(normalizedLeft, normalizedRight);
}

QString punctuatedArabicSentence(QString text)
{
    text = Utility::normalizeDisplayText(text);
    if (text.isEmpty())
    {
        return {};
    }

    const QChar last = text.back();
    if (last == QLatin1Char('.')
        || last == QLatin1Char('!')
        || last == QLatin1Char('?')
        || last == QChar(0x061F)
        || last == QChar(0x06D4))
    {
        return text;
    }

    return text + QChar(0x06D4);
}

QString decodedLooseValue(QString value)
{
    value = value.trimmed();
    if ((value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
        || (value.startsWith(QLatin1Char('\'')) && value.endsWith(QLatin1Char('\''))))
    {
        value = value.mid(1, value.size() - 2);
    }

    value.replace(QStringLiteral("\\n"), QStringLiteral("\n"));
    value.replace(QStringLiteral("\\r"), QStringLiteral("\r"));
    value.replace(QStringLiteral("\\t"), QStringLiteral("\t"));
    value.replace(QStringLiteral("\\\""), QStringLiteral("\""));
    value.replace(QStringLiteral("\\'"), QStringLiteral("'"));
    value.replace(QStringLiteral("\\/"), QStringLiteral("/"));
    value.replace(QRegularExpression(QStringLiteral("[,;]+$")), QString());
    return Utility::normalizeDisplayText(value);
}

QString extractLooseFieldValue(const QString &text, const QString &key)
{
    const QString escapedKey = QRegularExpression::escape(key);
    const QList<QRegularExpression> patterns{
        QRegularExpression(QStringLiteral("(?:\"%1\"|%1)\\s*:\\s*\"((?:\\\\.|[^\"\\\\])*)\"").arg(escapedKey)),
        QRegularExpression(QStringLiteral("(?:\"%1\"|%1)\\s*:\\s*'([^'\\n\\r]*)'").arg(escapedKey)),
        QRegularExpression(QStringLiteral("(?:\"%1\"|%1)\\s*:\\s*([^,\\n\\r\\}]+)").arg(escapedKey))
    };

    for (const QRegularExpression &pattern : patterns)
    {
        const QRegularExpressionMatch match = pattern.match(text);
        if (match.hasMatch())
        {
            const QString value = decodedLooseValue(match.captured(1));
            if (!value.isEmpty())
            {
                return value;
            }
        }
    }

    const QStringList lines = text.split(QRegularExpression(QStringLiteral("[\\r\\n]+")),
                                         Qt::SkipEmptyParts);
    for (QString line : lines)
    {
        line = Utility::normalizeDisplayText(line);
        if (line.isEmpty())
        {
            continue;
        }

        if (line.startsWith(QStringLiteral("%1:").arg(key), Qt::CaseInsensitive)
            || line.startsWith(QStringLiteral("\"%1\":").arg(key), Qt::CaseInsensitive))
        {
            const int colonIndex = line.indexOf(QLatin1Char(':'));
            if (colonIndex > 0)
            {
                const QString value = decodedLooseValue(line.mid(colonIndex + 1));
                if (!value.isEmpty())
                {
                    return value;
                }
            }
        }
    }

    return {};
}

RecoveredQuestHelpFields recoverFieldsFromRawText(QString rawText)
{
    RecoveredQuestHelpFields recovered;
    bool keysNormalized = false;
    rawText = removeInvisibleFormattingChars(rawText);
    rawText = replaceJsonSyntaxVariants(rawText);
    rawText = normalizeKnownQuestHelpKeys(rawText, &keysNormalized);
    rawText = rawText.trimmed();

    const auto extractInto = [&](const QString &key, QString *target) {
        const QString value = extractLooseFieldValue(rawText, key);
        if (!value.isEmpty())
        {
            *target = value;
            recovered.fieldsFound.append(key);
        }
    };

    extractInto(QStringLiteral("status"), &recovered.status);
    extractInto(QStringLiteral("quality_tier"), &recovered.qualityTier);
    extractInto(QStringLiteral("ui_state"), &recovered.uiState);
    extractInto(QStringLiteral("confidence"), &recovered.confidence);
    extractInto(QStringLiteral("ambiguity_reason"), &recovered.ambiguityReason);
    extractInto(QStringLiteral("detected_game"), &recovered.detectedGame);
    extractInto(QStringLiteral("quest_title_original"), &recovered.selectedQuestTitle);
    extractInto(QStringLiteral("objective_original"), &recovered.currentObjective);
    extractInto(QStringLiteral("description_original"), &recovered.description);
    extractInto(QStringLiteral("selected_quest_title"), &recovered.selectedQuestTitle);
    extractInto(QStringLiteral("current_objective"), &recovered.currentObjective);
    extractInto(QStringLiteral("location"), &recovered.location);
    extractInto(QStringLiteral("description"), &recovered.description);
    extractInto(QStringLiteral("full_description_text"), &recovered.description);
    if (recovered.selectedQuestTitle.isEmpty())
    {
        extractInto(QStringLiteral("title_echo"), &recovered.selectedQuestTitle);
    }
    if (recovered.currentObjective.isEmpty())
    {
        extractInto(QStringLiteral("objective_echo"), &recovered.currentObjective);
    }
    if (recovered.location.isEmpty())
    {
        extractInto(QStringLiteral("location_echo"), &recovered.location);
    }
    if (recovered.description.isEmpty())
    {
        extractInto(QStringLiteral("description_echo"), &recovered.description);
    }
    extractInto(QStringLiteral("quest_title_translated"), &recovered.questTitleArabic);
    extractInto(QStringLiteral("objective_translated"), &recovered.currentObjectiveArabic);
    extractInto(QStringLiteral("description_translated"), &recovered.descriptionArabic);
    extractInto(QStringLiteral("quest_title_ar"), &recovered.questTitleArabic);
    extractInto(QStringLiteral("objective_ar"), &recovered.currentObjectiveArabic);
    extractInto(QStringLiteral("current_objective_ar"), &recovered.currentObjectiveArabic);
    extractInto(QStringLiteral("description_ar"), &recovered.descriptionArabic);
    extractInto(QStringLiteral("short_explanation_ar"), &recovered.shortExplanationArabic);
    extractInto(QStringLiteral("confidence"), &recovered.explanationConfidence);
    extractInto(QStringLiteral("location_ar"), &recovered.locationArabic);
    extractInto(QStringLiteral("brief_context_ar"), &recovered.briefContextArabic);
    extractInto(QStringLiteral("next_step_ar"), &recovered.nextStepArabic);
    extractInto(QStringLiteral("explanation_confidence"), &recovered.explanationConfidence);
    extractInto(QStringLiteral("explanation_quality_signals"), &recovered.explanationQualitySignals);
    recovered.fieldsFound.removeDuplicates();

    return recovered;
}

GroundedFallbackExplanation buildGroundedFallbackExplanation(const QuestHelpRequest &request)
{
    GroundedFallbackExplanation fallback;

    const QString questTitle = Utility::normalizeDisplayText(request.questTitle);
    const QString objectiveText = Utility::normalizeDisplayText(request.objectiveText);
    const QString locationText = Utility::normalizeDisplayText(request.locationText);
    const QString descriptionText = Utility::normalizeDisplayText(request.descriptionText);

    if (questTitle.isEmpty() || objectiveText.isEmpty())
    {
        fallback.rejectionReason = QStringLiteral("hard_fail_snapshot_too_weak");
        return fallback;
    }

    QString summary = !descriptionText.isEmpty() && !questFieldsLookEquivalent(descriptionText, questTitle)
        ? QStringLiteral("هذه المهمة تدور حول \"%1\"، ويعرض سجل المهمة عنها النص التالي: %2")
              .arg(questTitle, descriptionText)
        : QStringLiteral("هذه المهمة تدور حول \"%1\" كما يظهر في سجل المهام").arg(questTitle);
    summary = punctuatedArabicSentence(summary);

    QString currentTask = locationText.isEmpty()
        ? QStringLiteral("المطلوب منك الآن هو تنفيذ الهدف الظاهر حاليًا: %1").arg(objectiveText)
        : QStringLiteral("المطلوب منك الآن هو تنفيذ الهدف الظاهر حاليًا: %1. وترتبط هذه الخطوة بالموقع أو المنطقة التالية: %2")
              .arg(objectiveText, locationText);
    currentTask = punctuatedArabicSentence(currentTask);

    QString nextStep;
    if (!locationText.isEmpty())
    {
        nextStep = punctuatedArabicSentence(QStringLiteral("ابدأ من %1 ثم اتبع الهدف الحالي كما هو مكتوب في السجل حتى تتحدث المهمة بخطوة جديدة")
                                                .arg(locationText));
    }
    else if (!descriptionText.isEmpty()
             && !questFieldsLookEquivalent(descriptionText, objectiveText)
             && !questFieldsLookEquivalent(descriptionText, questTitle))
    {
        nextStep = punctuatedArabicSentence(QStringLiteral("استند إلى وصف المهمة أثناء تنفيذ الهدف الحالي، لأن هذا الوصف هو أوضح سياق داعم متاح لهذه الخطوة"));
    }

    QString supportingNote;
    if (!descriptionText.isEmpty()
        && !questFieldsLookEquivalent(descriptionText, objectiveText)
        && !questFieldsLookEquivalent(descriptionText, questTitle))
    {
        supportingNote = punctuatedArabicSentence(QStringLiteral("النص الداعم المتاح في شاشة المهمة هو: %1").arg(descriptionText));
    }

    QStringList sections;
    sections.append(QStringLiteral("ما تدور حوله المهمة:\n%1").arg(summary));
    sections.append(QStringLiteral("ما المطلوب الآن:\n%1").arg(currentTask));
    if (!nextStep.isEmpty())
    {
        sections.append(QStringLiteral("الخطوة التالية المباشرة:\n%1").arg(nextStep));
    }
    if (!supportingNote.isEmpty())
    {
        sections.append(QStringLiteral("تفصيل داعم:\n%1").arg(supportingNote));
    }

    fallback.explanationText = Utility::normalizeDisplayText(sections.join(QStringLiteral("\n\n")));
    fallback.valid = !fallback.explanationText.isEmpty();
    if (!fallback.valid)
    {
        fallback.rejectionReason = QStringLiteral("hard_fail_both_paths_failed");
    }
    return fallback;
}

int structuredBodySectionCount(const QuestHelpResult &result)
{
    int count = 0;
    if (!Utility::normalizeDisplayText(result.currentObjectiveArabic).isEmpty()) ++count;
    if (!Utility::normalizeDisplayText(result.descriptionArabic).isEmpty()) ++count;
    if (!Utility::normalizeDisplayText(result.shortExplanationArabic).isEmpty()) ++count;
    return count;
}

bool explanationTextLooksRenderable(QString text)
{
    text = Utility::normalizeDisplayText(text);
    if (text.isEmpty())
    {
        return false;
    }
    if (text.contains(QStringLiteral("المطلوب الآن"))
        || text.contains(QStringLiteral("الفكرة باختصار"))
        || text.contains(QStringLiteral("الخطوة التالية"))
        || text.contains(QStringLiteral("شرح موجز"))
        || text.contains(QStringLiteral("تفصيل مفيد"))
        || text.contains(QStringLiteral("الموقع"))
        || text.contains(QStringLiteral("الوصف")))
    {
        return true;
    }
    if (text.startsWith(QStringLiteral("عنوان المهمة:")))
    {
        const int splitIndex = text.indexOf(QStringLiteral("\n\n"));
        text = splitIndex >= 0 ? text.mid(splitIndex + 2).trimmed() : QString();
    }
    return text.size() >= 24;
}

GroundedFallbackExplanation buildGroundedFallbackExplanation(const QuestHelpRequest &request,
                                                            const QuestHelpResult &hint)
{
    GroundedFallbackExplanation fallback;

    const QString questTitle = Utility::normalizeDisplayText(
        hint.questTitleArabic.trimmed().isEmpty() ? request.questTitle : hint.questTitleArabic);
    const QString objectiveText = Utility::normalizeDisplayText(hint.currentObjectiveArabic);
    const QString locationText = Utility::normalizeDisplayText(
        hint.locationArabic.trimmed().isEmpty() ? request.locationText : hint.locationArabic);
    const QString descriptionText = Utility::normalizeDisplayText(
        hint.descriptionArabic.trimmed().isEmpty() ? request.descriptionText : hint.descriptionArabic);
    const QString briefText = Utility::normalizeDisplayText(hint.briefContextArabic);
    const QString nextStepText = Utility::normalizeDisplayText(hint.nextStepArabic);

    if (questTitle.isEmpty()
        && objectiveText.isEmpty()
        && locationText.isEmpty()
        && descriptionText.isEmpty()
        && briefText.isEmpty()
        && nextStepText.isEmpty())
    {
        fallback.rejectionReason = QStringLiteral("hard_fail_snapshot_too_weak");
        return fallback;
    }

    QStringList sections;
    const QString displayTitle = questTitle.isEmpty() ? QStringLiteral("مهمة حالية") : questTitle;
    sections.append(QStringLiteral("عنوان المهمة:\n%1").arg(displayTitle));

    if (!objectiveText.isEmpty())
    {
        sections.append(QStringLiteral("المطلوب الآن:\n%1").arg(objectiveText));
    }

    QString summary = briefText;
    if (summary.isEmpty() && !descriptionText.isEmpty())
    {
        if (!questFieldsLookEquivalent(descriptionText, objectiveText)
            && !questFieldsLookEquivalent(descriptionText, displayTitle))
        {
            summary = punctuatedArabicSentence(descriptionText);
        }
    }
    if (summary.isEmpty() && !locationText.isEmpty())
    {
        summary = punctuatedArabicSentence(QStringLiteral("ترتبط الخطوة الحالية بالموقع التالي: %1").arg(locationText));
    }
    if (!summary.isEmpty())
    {
        sections.append(QStringLiteral("شرح موجز:\n%1").arg(summary));
    }

    QString nextStep = nextStepText;
    if (nextStep.isEmpty() && !locationText.isEmpty() && !objectiveText.isEmpty())
    {
        nextStep = punctuatedArabicSentence(QStringLiteral("ابدأ من %1 ونفذ الهدف الحالي هناك").arg(locationText));
    }
    if (!nextStep.isEmpty())
    {
        sections.append(QStringLiteral("الخطوة التالية:\n%1").arg(nextStep));
    }

    fallback.explanationText = Utility::normalizeDisplayText(sections.join(QStringLiteral("\n\n")));
    fallback.valid = explanationTextLooksRenderable(fallback.explanationText);
    if (!fallback.valid)
    {
        fallback.rejectionReason = QStringLiteral("sparse_structured_fallback");
    }
    return fallback;
}

bool ensureRenderableResult(const QuestHelpRequest &request,
                            QuestHelpResult *result,
                            bool *usedFallbackBody,
                            QString *failureReason)
{
    if (usedFallbackBody != nullptr)
    {
        *usedFallbackBody = false;
    }
    if (failureReason != nullptr)
    {
        failureReason->clear();
    }
    if (result == nullptr)
    {
        if (failureReason != nullptr)
        {
            *failureReason = QStringLiteral("renderability_failed");
        }
        return false;
    }

    const bool hasPrimaryTranslation = !Utility::normalizeDisplayText(result->currentObjectiveArabic).isEmpty()
        || !Utility::normalizeDisplayText(result->descriptionArabic).isEmpty();
    if (hasPrimaryTranslation && structuredBodySectionCount(*result) > 0)
    {
        return true;
    }
    if (explanationTextLooksRenderable(result->explanationText))
    {
        if (usedFallbackBody != nullptr)
        {
            *usedFallbackBody = true;
        }
        return true;
    }

    const GroundedFallbackExplanation bodyFallback = buildGroundedFallbackExplanation(request, *result);
    if (bodyFallback.valid)
    {
        result->explanationText = bodyFallback.explanationText;
        if (usedFallbackBody != nullptr)
        {
            *usedFallbackBody = true;
        }
        return true;
    }

    if (failureReason != nullptr)
    {
        *failureReason = QStringLiteral("renderability_failed");
    }
    return false;
}

ParsedQuestHelpJson parseQuestHelpJsonText(const QString &text)
{
    ParsedQuestHelpJson parsed;
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8(), &parseError);
    if (document.isObject())
    {
        parsed.valid = true;
        parsed.object = document.object();
        if (parsed.object.isEmpty())
        {
            parsed.valid = false;
            parsed.failureDetail = QStringLiteral("unrecoverable_empty_object");
        }
        return parsed;
    }

    parsed.failureDetail = parseError.error == QJsonParseError::IllegalNumber
        ? QStringLiteral("unrecoverable_illegal_number")
        : QStringLiteral("malformed_extracted_model_json:%1").arg(parseError.errorString());
    return parsed;
}

} // namespace

QuestHelpClient::QuestHelpClient(QObject *parent)
    : QObject(parent)
    , m_translationContextBuilder(&m_contextEngine, &m_properNounEngine)
{
    m_translator = new OpenAiTranslator(this);
    connect(m_translator,
            &OpenAiTranslator::translationReady,
            this,
            &QuestHelpClient::handleQuestTranslationReady);

    QString terminologyError;
    if (!m_contextEngine.loadDictionary(QStringLiteral(":/terminology/default_terminology.json"), &terminologyError))
    {
        logWarning(QStringLiteral("Terminology"),
                   QStringLiteral("Quest Help translation terminology unavailable: %1").arg(terminologyError));
    }

    QString properNounError;
    if (!m_properNounEngine.loadDictionary(QStringLiteral(":/proper_nouns/default_proper_nouns.json"), &properNounError))
    {
        logWarning(QStringLiteral("ProperNouns"),
                   QStringLiteral("Quest Help proper noun dictionary unavailable: %1").arg(properNounError));
    }

    QString registryError;
    if (!m_gameRegistry.loadFromFile(QStringLiteral(":/games/game_registry.json"), &registryError))
    {
        logWarning(QStringLiteral("GameContext"),
                   QStringLiteral("Quest Help game profile registry unavailable: %1").arg(registryError));
    }
    m_profileManager.setRegistry(&m_gameRegistry);
}

void QuestHelpClient::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
    if (m_translator != nullptr)
    {
        m_translator->setApiKey(m_apiKey);
    }
    if (m_apiKey.isEmpty())
    {
        abortAll();
    }
}

void QuestHelpClient::setModel(const QString &model)
{
    m_model = model.trimmed();
}

void QuestHelpClient::requestQuestHelp(const QuestHelpRequest &request)
{
    if (request.gameTitle.trimmed().isEmpty())
    {
        QuestHelpResult immediateResult = makeImmediateFailure(request,
                                                               QuestHelpFailureReason::InvalidResponse,
                                                               QStringLiteral("app_game_not_latched"));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("hard_fail_snapshot_too_weak component='QuestHelpClient' requestId='%1' gameId='%2' reason='missing_game_title'")
                       .arg(request.requestId, request.gameId));
        transitionRequestState(request.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               QStringLiteral("explanation_failed"),
                               immediateResult.error,
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        emit questHelpGenerated(immediateResult);
        return;
    }
    if (request.questScreenImagePng.isEmpty() || request.questScreenImageHash.trimmed().isEmpty())
    {
        QuestHelpResult immediateResult = makeImmediateFailure(request,
                                                               QuestHelpFailureReason::InsufficientContext,
                                                               QStringLiteral("capture_failed"));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("hard_fail_snapshot_too_weak component='QuestHelpClient' requestId='%1' gameId='%2' reason='quest_screen_capture_missing'")
                       .arg(request.requestId, request.gameId));
        transitionRequestState(request.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               QStringLiteral("explanation_failed"),
                               immediateResult.error,
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        emit questHelpGenerated(immediateResult);
        return;
    }
    const QuestSourceValidation preflightValidation =
        validateQuestSourceFields(request.questTitle,
                                  request.objectiveText,
                                  request.locationText,
                                  request.descriptionText);
    if (!preflightValidation.valid)
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("semantic_request_weak_hints component='QuestHelpClient' requestId='%1' gameId='%2' reason='%3' detail='%4' title='%5' objective='%6' description='%7'")
                    .arg(request.requestId,
                         request.gameId,
                         preflightValidation.reason,
                         preflightValidation.detail,
                         diagnosticPreview(request.questTitle),
                         diagnosticPreview(request.objectiveText),
                         diagnosticPreview(request.descriptionText)));
    }
    if (m_apiKey.trimmed().isEmpty())
    {
        QuestHelpResult immediateResult = makeImmediateFailure(request,
                                                               QuestHelpFailureReason::MissingApiKey,
                                                               QStringLiteral("missing_api_key"));
        transitionRequestState(request.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               QStringLiteral("explanation_failed"),
                               immediateResult.error,
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        emit questHelpGenerated(immediateResult);
        return;
    }
    if (m_queue.size() >= MaxQueueDepth)
    {
        QuestHelpResult immediateResult = makeImmediateFailure(request,
                                                               QuestHelpFailureReason::NetworkError,
                                                               QStringLiteral("quest_help_queue_saturated"));
        transitionRequestState(request.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               QStringLiteral("explanation_failed"),
                               immediateResult.error,
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        emit questHelpGenerated(immediateResult);
        return;
    }

    m_queue.enqueue(request);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("request_queued component='QuestHelpClient' requestId='%1' gameId='%2' layout='%3' cacheKey='%4' queueDepth=%5")
                .arg(request.requestId,
                     request.gameId,
                     request.extractionMode,
                     request.cacheKey,
                     QString::number(m_queue.size())));
    if (!m_busy)
    {
        processNext();
    }
}

void QuestHelpClient::abortAll()
{
    while (!m_queue.isEmpty())
    {
        const QuestHelpRequest abandoned = m_queue.dequeue();
        QuestHelpResult result = makeImmediateFailure(abandoned,
                                                      QuestHelpFailureReason::NetworkError,
                                                      QStringLiteral("quest_help_aborted"));
        transitionRequestState(abandoned.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               QStringLiteral("explanation_failed"),
                               result.error,
                               abandoned.cacheKey,
                               abandoned.gameId,
                               abandoned.extractionMode);
        emit questHelpGenerated(result);
    }

    if (m_pending.reply != nullptr)
    {
        m_pending.reply->abort();
    }

    const QList<QString> activeQuestRequestIds = m_pendingTranslationBatches.keys();
    for (const QString &questRequestId : activeQuestRequestIds)
    {
        failTranslationBatch(questRequestId, QStringLiteral("quest_help_aborted"));
    }
    m_pendingFieldTranslations.clear();
    m_pendingTranslationBatches.clear();
    if (m_translator != nullptr)
    {
        m_translator->abortAll();
    }
}

void QuestHelpClient::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

void QuestHelpClient::processNext()
{
    if (m_busy || m_queue.isEmpty() || m_apiKey.trimmed().isEmpty())
    {
        return;
    }

    ensureNetwork();
    m_busy = true;
    m_pending.request = m_queue.dequeue();
    m_pending.timedOut = false;

    transitionRequestState(m_pending.request.requestId,
                           QuestHelpFlowState::AnalyzingCurrentQuest,
                           QStringLiteral("explanation_http_started"),
                           QString(),
                           m_pending.request.cacheKey,
                           m_pending.request.gameId,
                           m_pending.request.extractionMode);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("quest_fields_prepared component='QuestHelpClient' requestId='%1' gameId='%2' mode='%3' semantic_image=true title_hint='%4' objective_hint='%5' description_hint='%6' fingerprint='%7'")
                .arg(m_pending.request.requestId,
                     m_pending.request.gameId,
                     m_pending.request.extractionMode,
                     diagnosticPreview(m_pending.request.questTitle),
                     diagnosticPreview(m_pending.request.objectiveText),
                     diagnosticPreview(m_pending.request.descriptionText),
                     m_pending.request.visualFingerprint));
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] ocr_started requestId='%1' gameId='%2' provider='openai_vision' image_bytes=%3")
                .arg(m_pending.request.requestId,
                     m_pending.request.gameId,
                     QString::number(m_pending.request.questScreenImagePng.size())));
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] QUEST_AI_REQUEST_START requestId='%1' gameId='%2' provider='openai_vision' image_bytes=%3")
                .arg(m_pending.request.requestId,
                     m_pending.request.gameId,
                     QString::number(m_pending.request.questScreenImagePng.size())));
    QImage imageProbe;
    imageProbe.loadFromData(m_pending.request.questScreenImagePng, "PNG");
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] QUEST_AI_IMAGE_SENT requestId='%1' gameId='%2' size='%3x%4' bytes=%5")
                .arg(m_pending.request.requestId,
                     m_pending.request.gameId,
                     QString::number(imageProbe.width()),
                     QString::number(imageProbe.height()),
                     QString::number(m_pending.request.questScreenImagePng.size())));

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
        const QuestHelpRequest completedRequest = m_pending.request;
        const int httpStatus = m_pending.reply != nullptr
            ? m_pending.reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            : 0;
        const QString networkError = m_pending.reply != nullptr
            && m_pending.reply->error() != QNetworkReply::NoError
            ? m_pending.reply->errorString().trimmed()
            : QString();

        if (m_pending.timer != nullptr)
        {
            m_pending.timer->stop();
            m_pending.timer->deleteLater();
        }

        QuestHelpResult result = parseVisionReply(completedRequest, m_pending.reply, m_pending.timedOut);
        if (result.success)
        {
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("[QUEST_HELP] ocr_success requestId='%1' gameId='%2' provider='openai_vision'")
                        .arg(completedRequest.requestId, completedRequest.gameId));
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("[QUEST_HELP] QUEST_AI_RESPONSE_OK requestId='%1' gameId='%2' provider='openai_vision'")
                        .arg(completedRequest.requestId, completedRequest.gameId));
        }
        else
        {
            logWarning(QStringLiteral("QuestHelp"),
                       QStringLiteral("[QUEST_HELP] ocr_failed requestId='%1' gameId='%2' provider='openai_vision' reason='%3'")
                           .arg(completedRequest.requestId,
                                completedRequest.gameId,
                                result.error));
            logWarning(QStringLiteral("QuestHelp"),
                       QStringLiteral("[QUEST_HELP] QUEST_AI_RESPONSE_FAIL requestId='%1' gameId='%2' provider='openai_vision' reason='%3'")
                           .arg(completedRequest.requestId,
                                completedRequest.gameId,
                                result.error));
        }
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("explanation_http_finished component='QuestHelpClient' requestId='%1' gameId='%2' layout='%3' cacheKey='%4' status='%5' timedOut=%6 networkError='%7'")
                    .arg(completedRequest.requestId,
                         completedRequest.gameId,
                         completedRequest.extractionMode,
                         completedRequest.cacheKey,
                         QString::number(httpStatus),
                         m_pending.timedOut ? QStringLiteral("true") : QStringLiteral("false"),
                         networkError));

        if (m_pending.reply != nullptr)
        {
            m_pending.reply->deleteLater();
        }

        m_pending.reply = nullptr;
        m_pending.timer = nullptr;
        m_pending.timedOut = false;

        if (!result.success)
        {
            m_busy = false;
            emit questHelpGenerated(result);
            processNext();
            return;
        }

        const bool visionProvidedArabic =
            !Utility::normalizeDisplayText(result.currentObjectiveArabic).isEmpty()
            || !Utility::normalizeDisplayText(result.descriptionArabic).isEmpty()
            || !Utility::normalizeDisplayText(result.explanationText).isEmpty();
        if (visionProvidedArabic)
        {
            bool usedFallbackBody = false;
            QString renderabilityFailure;
            QuestHelpRequest groundedRequest = completedRequest;
            groundedRequest.questTitle = result.questTitle;
            groundedRequest.objectiveText = result.objectiveText;
            groundedRequest.locationText = result.locationText;
            groundedRequest.descriptionText = result.descriptionText;
            if (!ensureRenderableResult(groundedRequest, &result, &usedFallbackBody, &renderabilityFailure))
            {
                result.success = false;
                result.failureReason = QuestHelpFailureReason::InvalidResponse;
                result.error = QStringLiteral("renderability_failed");
                transitionRequestState(completedRequest.requestId,
                                       QuestHelpFlowState::ExplanationFailed,
                                       QStringLiteral("translation_stage_failed"),
                                       result.error,
                                       completedRequest.cacheKey,
                                       completedRequest.gameId,
                                       completedRequest.extractionMode);
            }
            else
            {
                if (usedFallbackBody && result.structuredFailureReason.trimmed().isEmpty())
                {
                    result.structuredFailureReason = QStringLiteral("fallback_body_used");
                }
                result.resultMode = resultModeForExplanation(result);
                transitionRequestState(completedRequest.requestId,
                                       QuestHelpFlowState::DisplayingResult,
                                       QStringLiteral("explanation_ready"),
                                       QStringLiteral("vision_arabic_direct"),
                                       completedRequest.cacheKey,
                                       completedRequest.gameId,
                                       completedRequest.extractionMode);
            }
            m_busy = false;
            emit questHelpGenerated(result);
            processNext();
            return;
        }

        if (!enqueueTranslationStage(completedRequest, result))
        {
            result.success = false;
            result.failureReason = QuestHelpFailureReason::InvalidResponse;
            result.error = QStringLiteral("quest_translation_stage_empty");
            transitionRequestState(completedRequest.requestId,
                                   QuestHelpFlowState::ExplanationFailed,
                                   QStringLiteral("translation_stage_failed"),
                                   result.error,
                                   completedRequest.cacheKey,
                                   completedRequest.gameId,
                                   completedRequest.extractionMode);
            m_busy = false;
            emit questHelpGenerated(result);
            processNext();
        }
    });

    m_pending.timer->start(m_pending.request.timeoutMs);
}

QByteArray QuestHelpClient::buildRequestBody(const QuestHelpRequest &request) const
{
    const QString model = normalizedModel();
    const QString promptText = buildPrompt(request);
    QJsonArray content;
    content.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("input_text")},
        {QStringLiteral("text"), promptText}
    });
    const QString imageUrl = pngDataUrl(request.questScreenImagePng);
    const bool imageIncluded = !imageUrl.isEmpty();
    if (!imageUrl.isEmpty())
    {
        content.append(QJsonObject{
            {QStringLiteral("type"), QStringLiteral("input_image")},
            {QStringLiteral("image_url"), imageUrl},
            {QStringLiteral("detail"), QStringLiteral("high")}
        });
    }
    const QJsonObject payload{{QStringLiteral("model"), model},
                              {QStringLiteral("instructions"), questHelpVisionSystemPrompt()},
                              {QStringLiteral("input"),
                               QJsonArray{QJsonObject{
                                   {QStringLiteral("role"), QStringLiteral("user")},
                                   {QStringLiteral("content"), content}
                               }}},
                              {QStringLiteral("text"),
                               QJsonObject{{QStringLiteral("format"), questHelpResponseFormat()}}},
                              {QStringLiteral("max_output_tokens"), 860}};
    const QJsonObject formatObject = payload.value(QStringLiteral("text")).toObject().value(QStringLiteral("format")).toObject();
    const QJsonObject schemaObject = formatObject.value(QStringLiteral("schema")).toObject();
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("request_payload_summary component='QuestHelpClient' requestId='%1' gameId='%2' model='%3' semantic_image=%4 image_bytes=%5 image_hash='%6' prompt_len=%7 format_name='%8' strict=%9 required_count=%10 schema_type='%11'")
                .arg(request.requestId,
                     request.gameId,
                     model,
                     imageIncluded ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(request.questScreenImagePng.size()),
                     request.questScreenImageHash,
                     QString::number(promptText.size()),
                     formatObject.value(QStringLiteral("name")).toString(),
                     formatObject.value(QStringLiteral("strict")).toBool() ? QStringLiteral("true")
                                                                           : QStringLiteral("false"),
                     QString::number(schemaObject.value(QStringLiteral("required")).toArray().size()),
                     schemaObject.value(QStringLiteral("type")).toString()));
    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

QString QuestHelpClient::buildPrompt(const QuestHelpRequest &request) const
{
    const QJsonObject payload{
        {QStringLiteral("game_title"), request.gameTitle.trimmed()},
        {QStringLiteral("quest_screen_image_hash"), request.questScreenImageHash.trimmed()},
        {QStringLiteral("visual_fingerprint"), request.visualFingerprint.trimmed()},
        {QStringLiteral("visible_text_hint"), request.visibleTextHint.trimmed()},
        {QStringLiteral("weak_selected_quest_title_hint"), request.weakSelectedQuestTitleHint.trimmed()},
        {QStringLiteral("weak_selected_location_hint"), request.weakSelectedLocationHint.trimmed()},
        {QStringLiteral("weak_current_objective_hint"), request.weakCurrentObjectiveHint.trimmed()},
        {QStringLiteral("weak_description_hint"), request.weakDescriptionHint.trimmed()},
        {QStringLiteral("provisional_quest_signature_hint"), request.provisionalQuestSignature.trimmed()},
        {QStringLiteral("supporting_context_lines"), QJsonArray::fromStringList(request.contextLines)},
        {QStringLiteral("extraction_mode"), request.extractionMode.trimmed()},
        {QStringLiteral("source_region_family"), request.sourceRegionFamily.trimmed()},
        {QStringLiteral("screen_mode_hint"), request.screenMode.trimmed()},
        {QStringLiteral("quest_screen_regions"), QJsonArray::fromStringList(request.regionIds)},
        {QStringLiteral("capture_quality_score"), request.ocrQualityScore}
    };
    return QStringLiteral(
               "Vision quest payload:\n%1\n"
               "Use the full game screenshot as the primary source of truth. Treat visible_text_hint, provisional_quest_signature_hint, and weak_* hints as auxiliary clues only. "
               "First identify the active selected, highlighted, tracked, or focused quest/objective shown in the image. Prefer the quest tracker, quest journal, mission panel, objective list, highlighted rows, selected journal entries, active objective trackers, cursor/focus proximity, text near focus, and currently expanded details over unrelated lore, menus, chat, inventory, map labels, or background UI text. "
               "Then extract only that selected quest's title, selected location metadata, current objective, and full visible description paragraph as English source text only. "
               "Support different game UI layouts without assuming a fixed screen corner. If local OCR hints conflict with the image, follow the image. "
               "Return exactly one JSON object and nothing else. "
               "Use double-quoted JSON keys and double-quoted JSON string values for every field, including status. "
               "Do not emit markdown fences, comments, repeated objects, trailing commas, bare numbers, null, or unquoted tokens. "
               "selected_location is metadata only and must never replace selected_quest_title. "
               "title_en, objective_en, and description_en are the primary extracted payload for a later translation stage. "
               "description_en must be the full visible description paragraph, not a summary. "
               "Preserve names, locations, items, factions, abilities, and game terms exactly as visible when possible; never invent a quest title, destination, NPC, item, or objective. "
               "If text is partially visible, include only the grounded visible portion and explain the limitation through ambiguity_reason when necessary. "
               "Also explain the selected quest clearly in Arabic using quest_title_ar, objective_ar, description_ar, short_explanation_ar, next_step_ar, and destination_or_target_ar. "
               "This is gameplay assistance, not literal translation. Prioritize what the player is trying to do, the next practical action, the visible interaction target, and the visible destination over sentence-by-sentence translation. "
               "If the selected quest is unclear, do not guess; set status to ambiguous and explain in Arabic that the active quest/objective is not identifiable from this screenshot. "
               "Set quality_tier=tier_a only when title_en, objective_en, and description_en are all grounded in the image. "
               "Set quality_tier=tier_b when the selected objective and description are grounded but one optional field is limited or omitted. "
               "Set quality_tier=tier_c when you can only trust partial extracted English fields and should avoid pretending a richer explanation exists. "
               "short_explanation_en is optional and must stay short, useful, and non-generic. "
               "If the active selected quest cannot be identified confidently from the image, or multiple plausible quest/objective texts compete, return status='ambiguous' instead of guessing.")
        .arg(QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
}

QuestHelpResult QuestHelpClient::parseVisionReply(const QuestHelpRequest &request,
                                                  QNetworkReply *reply,
                                                  const bool timedOut) const
{
    QuestHelpResult result = makeImmediateFailure(request, QuestHelpFailureReason::None, QString());
    const QByteArray payload = reply != nullptr ? reply->readAll() : QByteArray{};
    result.rawModelText = QString::fromUtf8(payload);
    const int httpStatus = reply != nullptr
        ? reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
        : 0;

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    const QJsonObject root = document.isObject() ? document.object() : QJsonObject{};
    const QString apiError = extractApiError(root);

    const auto rejectVision = [&](const QuestHelpFailureReason reason,
                                  const QString &error,
                                  const QString &event,
                                  const QString &detail = QString()) {
        QuestHelpResult rejected = result;
        rejected.success = false;
        rejected.resultMode = QuestHelpResultMode::HardFailure;
        rejected.failureReason = reason;
        rejected.error = reason == QuestHelpFailureReason::Timeout
            ? QStringLiteral("request_timed_out")
            : QStringLiteral("vision_extraction_failed");
        rejected.structuredFailureReason = error.trimmed();
        rejected.structuredFailureDetail = detail.trimmed();
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("vision_extraction_rejected component='QuestHelpClient' requestId='%1' gameId='%2' reason='%3' detail='%4' raw_reason='%5'")
                       .arg(request.requestId, request.gameId, rejected.error, rejected.structuredFailureDetail, error.trimmed()));
        transitionRequestState(request.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               event.trimmed().isEmpty() ? QStringLiteral("explanation_failed") : event.trimmed(),
                               rejected.error,
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        return rejected;
    };

    if (reply == nullptr)
    {
        return rejectVision(QuestHelpFailureReason::NetworkError,
                            QStringLiteral("network_reply_missing"),
                            QStringLiteral("explanation_failed"));
    }
    if (reply->error() != QNetworkReply::NoError)
    {
        return rejectVision(timedOut ? QuestHelpFailureReason::Timeout : QuestHelpFailureReason::NetworkError,
                            timedOut
                                ? QStringLiteral("openai_vision_timed_out")
                                : (apiError.isEmpty() ? reply->errorString() : apiError),
                            QStringLiteral("explanation_failed"));
    }
    if (!document.isObject())
    {
        return rejectVision(QuestHelpFailureReason::InvalidResponse,
                            QStringLiteral("malformed_openai_response"),
                            QStringLiteral("explanation_parse_failed"),
                            parseError.errorString());
    }
    if (!apiError.isEmpty())
    {
        return rejectVision(QuestHelpFailureReason::NetworkError,
                            apiError,
                            QStringLiteral("explanation_failed"),
                            QStringLiteral("http_status:%1").arg(httpStatus));
    }

    QString statusDetail;
    QString textError;
    QString payloadText = extractText(root, &textError, &statusDetail);
    if (!textError.isEmpty())
    {
        return rejectVision(QuestHelpFailureReason::InvalidResponse,
                            textError,
                            QStringLiteral("explanation_parse_failed"),
                            statusDetail);
    }
    payloadText = normalizedJsonText(payloadText);
    if (payloadText.isEmpty())
    {
        return rejectVision(QuestHelpFailureReason::EmptyResponse,
                            QStringLiteral("empty_vision_payload"),
                            QStringLiteral("explanation_parse_failed"),
                            statusDetail);
    }

    ParsedQuestHelpJson parsed = parseQuestHelpJsonText(payloadText);
    if (!parsed.valid)
    {
        QString cleanedPayloadText = replaceJsonSyntaxVariants(payloadText);
        bool normalizedKeys = false;
        cleanedPayloadText = normalizeKnownQuestHelpKeys(cleanedPayloadText, &normalizedKeys);
        cleanedPayloadText = stripTrailingJsonCommas(cleanedPayloadText);
        bool repairedExpectedValues = false;
        cleanedPayloadText = repairExpectedStringValues(cleanedPayloadText, &repairedExpectedValues);
        cleanedPayloadText = stripTrailingJsonCommas(cleanedPayloadText);
        parsed = parseQuestHelpJsonText(cleanedPayloadText);
        if (parsed.valid)
        {
            parsed.recoveryStage = normalizedKeys || repairedExpectedValues
                ? QStringLiteral("cleanup_and_key_normalization")
                : QStringLiteral("cleanup");
        }
    }
    if (!parsed.valid)
    {
        return rejectVision(QuestHelpFailureReason::InvalidResponse,
                            QStringLiteral("malformed_json"),
                            QStringLiteral("explanation_parse_failed"),
                            parsed.failureDetail);
    }

    const QJsonObject helpObject = parsed.object;
    const auto fieldValue = [&](std::initializer_list<const char *> keys) {
        for (const char *key : keys)
        {
            const QString value = Utility::normalizeDisplayText(
                helpObject.value(QString::fromLatin1(key)).toString().trimmed());
            if (!value.isEmpty())
            {
                return value;
            }
        }
        return QString();
    };

    const QString status = helpObject.value(QStringLiteral("status")).toString().trimmed().toCaseFolded();
    const QString qualityTier = helpObject.value(QStringLiteral("quality_tier")).toString().trimmed().toCaseFolded();
    const QString ambiguityReason = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("ambiguity_reason")).toString());
    const QString detectedGame = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("detected_game")).toString());
    const QString modelConfidence = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("confidence")).toString()).toCaseFolded();

    QString selectedQuestTitle = fieldValue({"title_en", "selected_quest_title", "quest_title_original", "title_echo"});
    QString selectedObjective = fieldValue({"objective_en", "current_objective", "objective_original", "objective_echo"});
    QString selectedLocation = fieldValue({"selected_location", "location", "location_echo"});
    QString selectedDescription = fieldValue({"description_en", "full_description_text", "description", "description_original", "description_echo"});
    QString shortExplanation = fieldValue({"short_explanation_en", "short_explanation", "brief_context_en"});
    const QString questTitleArabic = fieldValue({"quest_title_ar", "quest_title_translated"});
    const QString objectiveArabic = fieldValue({"objective_ar", "objective_translated", "current_objective_ar"});
    const QString descriptionArabic = fieldValue({"description_ar", "description_translated"});
    const QString shortExplanationArabic = fieldValue({"short_explanation_ar", "brief_context_ar"});
    const QString nextStepArabic = fieldValue({"next_step_ar"});
    const QString destinationOrTargetArabic = fieldValue({"destination_or_target_ar", "target_ar", "destination_ar"});
    const QString visibleSourceSummary = fieldValue({"visible_source_summary", "source_summary"});

    const bool modelReturnedNoEnglish = selectedQuestTitle.isEmpty()
        && selectedObjective.isEmpty()
        && selectedDescription.isEmpty();
    if (selectedQuestTitle.isEmpty())
    {
        selectedQuestTitle = Utility::normalizeDisplayText(request.questTitle);
    }
    if (selectedObjective.isEmpty())
    {
        selectedObjective = Utility::normalizeDisplayText(request.objectiveText);
    }
    if (selectedLocation.isEmpty())
    {
        selectedLocation = Utility::normalizeDisplayText(request.locationText);
    }
    if (selectedDescription.isEmpty())
    {
        selectedDescription = Utility::normalizeDisplayText(request.descriptionText);
    }

    if ((status == QStringLiteral("refuse") || status == QStringLiteral("ambiguous")) && modelReturnedNoEnglish)
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("vision_english_fallback component='QuestHelpClient' requestId='%1' gameId='%2' status='%3' reason='%4'")
                    .arg(request.requestId, request.gameId, status, ambiguityReason));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("[QUEST_HELP] QUEST_RESULT_EMPTY_OR_AMBIGUOUS requestId='%1' gameId='%2' status='%3' reason='%4'")
                       .arg(request.requestId, request.gameId, status, ambiguityReason));
        result.success = true;
        result.resultMode = QuestHelpResultMode::PartialStructuredSuccess;
        result.failureReason = QuestHelpFailureReason::None;
        result.error.clear();
        result.questTitle = QStringLiteral("Unclear active quest");
        result.objectiveText = QStringLiteral("The active quest or objective is unclear in the screenshot.");
        result.descriptionText = ambiguityReason.isEmpty()
            ? QStringLiteral("No selected, tracked, or highlighted quest objective could be identified without guessing.")
            : ambiguityReason;
        result.questTitleArabic = questTitleArabic.isEmpty() ? QStringLiteral("المهمة غير واضحة") : questTitleArabic;
        result.currentObjectiveArabic = objectiveArabic.isEmpty()
            ? QStringLiteral("لم أستطع تحديد المهمة أو الهدف النشط من الصورة بشكل موثوق.")
            : objectiveArabic;
        result.descriptionArabic = descriptionArabic.isEmpty()
            ? QStringLiteral("الصورة لا تعرض مهمة محددة أو عنصرًا مختارًا بوضوح، لذلك لن أخترع هدفًا غير ظاهر.")
            : descriptionArabic;
        result.shortExplanationArabic = shortExplanationArabic.isEmpty()
            ? QStringLiteral("افتح سجل المهام أو اجعل المهمة المحددة ظاهرة ثم جرّب مرة أخرى.")
            : shortExplanationArabic;
        result.nextStepArabic = nextStepArabic.isEmpty()
            ? QStringLiteral("أظهر المهمة النشطة أو الصف المحدد في واجهة اللعبة ثم أعد طلب المساعدة.")
            : nextStepArabic;
        result.destinationOrTargetArabic = destinationOrTargetArabic;
        result.visibleSourceSummary = visibleSourceSummary;
        result.explanationText = result.descriptionArabic;
        result.confidence = QStringLiteral("low");
        result.explanationConfidence = QStringLiteral("low");
        result.qualityTier = QuestHelpQualityTier::TierC;
        return result;
    }
    else if (!status.isEmpty() && status != QStringLiteral("ok"))
    {
        return rejectVision(status == QStringLiteral("ambiguous") ? QuestHelpFailureReason::InsufficientContext
                                                                  : QuestHelpFailureReason::InvalidResponse,
                            status == QStringLiteral("ambiguous") ? QStringLiteral("quest_selection_ambiguous")
                                                                  : QStringLiteral("model_contract_mismatch"),
                            QStringLiteral("explanation_failed"),
                            ambiguityReason);
    }

    const bool hasSelectedFields = !selectedQuestTitle.isEmpty()
        || !selectedObjective.isEmpty()
        || !selectedDescription.isEmpty();
    if (!hasSelectedFields)
    {
        return rejectVision(QuestHelpFailureReason::InvalidResponse,
                            QStringLiteral("missing_selected_quest_fields"),
                            QStringLiteral("explanation_grounding_failed"),
                            QStringLiteral("vision_and_ocr_empty"));
    }

    const QuestSourceValidation structuredValidation =
        validateQuestSourceFields(selectedQuestTitle,
                                  selectedObjective,
                                  selectedLocation,
                                  selectedDescription);
    if (!structuredValidation.valid)
    {
        return rejectVision(QuestHelpFailureReason::InvalidResponse,
                            structuredValidation.reason,
                            QStringLiteral("explanation_grounding_failed"),
                            structuredValidation.detail);
    }

    result.success = true;
    result.failureReason = QuestHelpFailureReason::None;
    result.error.clear();
    result.selectedQuestTitle = selectedQuestTitle;
    result.selectedLocation = selectedLocation;
    result.selectedObjective = selectedObjective;
    result.selectedDescription = selectedDescription;
    result.questTitle = selectedQuestTitle;
    result.objectiveText = selectedObjective;
    result.locationText = selectedLocation;
    result.descriptionText = selectedDescription;
    result.questTitleArabic = questTitleArabic;
    result.currentObjectiveArabic = objectiveArabic;
    result.descriptionArabic = descriptionArabic;
    result.shortExplanationArabic = shortExplanationArabic;
    result.nextStepArabic = nextStepArabic;
    result.destinationOrTargetArabic = destinationOrTargetArabic;
    result.visibleSourceSummary = visibleSourceSummary;
    result.explanationText = !descriptionArabic.isEmpty()
        ? descriptionArabic
        : shortExplanationArabic;
    result.confidence = (modelConfidence == QStringLiteral("high")
                         || modelConfidence == QStringLiteral("medium")
                         || modelConfidence == QStringLiteral("low"))
        ? modelConfidence
        : QStringLiteral("medium");
    result.explanationConfidence = result.confidence;
    result.qualityTier = qualityTier == QStringLiteral("tier_a")
        ? QuestHelpQualityTier::TierA
        : qualityTier == QStringLiteral("tier_b")
            ? QuestHelpQualityTier::TierB
            : qualityTier == QStringLiteral("tier_c")
                ? QuestHelpQualityTier::TierC
                : QuestHelpQualityTier::None;
    result.questStableSignature = questStableSignature(result.gameId,
                                                       result.selectedQuestTitle,
                                                       result.selectedObjective,
                                                       result.selectedLocation,
                                                       result.selectedDescription);
    result.questSignature = questSemanticSignature(result.gameId,
                                                   result.selectedQuestTitle,
                                                   result.selectedObjective,
                                                   result.selectedLocation,
                                                   result.selectedDescription);

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("semantic_fields_extracted component='QuestHelpClient' requestId='%1' gameId='%2' detected_game='%3' selected_title='%4' selected_location='%5' selected_objective='%6' description_len=%7 translation_stage='main_pipeline'")
                .arg(request.requestId,
                     request.gameId,
                     diagnosticPreview(detectedGame),
                     diagnosticPreview(result.questTitle),
                     diagnosticPreview(result.locationText),
                     diagnosticPreview(result.objectiveText),
                     QString::number(result.descriptionText.size())));
    return result;
}

QuestHelpResult QuestHelpClient::parseReply(const QuestHelpRequest &request, QNetworkReply *reply, const bool timedOut) const
{
    QuestHelpResult result = makeImmediateFailure(request, QuestHelpFailureReason::None, QString());
    bool fallbackRejected = false;
    QString fallbackRejectionReason;
    const auto tryGroundedFallback = [&](const QString &structuredReason,
                                         const QString &detail,
                                         const QString &event,
                                         const QString &selectedQuestTitle = QString(),
                                         const QString &selectedObjective = QString(),
                                         const QString &selectedLocation = QString(),
                                         const QString &selectedDescription = QString(),
                                         const QString &questTitleArabic = QString(),
                                         const QString &currentObjectiveArabic = QString(),
                                         const QString &locationArabic = QString(),
                                         const QString &descriptionArabic = QString()) {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("structured_path_failed component='QuestHelpClient' requestId='%1' gameId='%2' reason='%3' detail='%4'")
                       .arg(request.requestId,
                            request.gameId,
                            structuredReason.trimmed(),
                            detail.trimmed()));

        QuestHelpRequest groundedRequest = request;
        if (!Utility::normalizeDisplayText(selectedQuestTitle).isEmpty())
        {
            groundedRequest.questTitle = Utility::normalizeDisplayText(selectedQuestTitle);
        }
        if (!Utility::normalizeDisplayText(selectedObjective).isEmpty())
        {
            groundedRequest.objectiveText = Utility::normalizeDisplayText(selectedObjective);
        }
        if (!Utility::normalizeDisplayText(selectedLocation).isEmpty())
        {
            groundedRequest.locationText = Utility::normalizeDisplayText(selectedLocation);
        }
        if (!Utility::normalizeDisplayText(selectedDescription).isEmpty())
        {
            groundedRequest.descriptionText = Utility::normalizeDisplayText(selectedDescription);
        }

        const QuestExplanationGrounding::ValidationResult fallback =
            QuestExplanationGrounding::buildGroundedFallback(groundedRequest,
                                                             questTitleArabic,
                                                             currentObjectiveArabic,
                                                             locationArabic,
                                                             descriptionArabic);
        if (!fallback.valid)
        {
            fallbackRejected = true;
            fallbackRejectionReason = fallback.rejectionReason.trimmed().isEmpty()
                ? QStringLiteral("hard_fail_both_paths_failed")
                : fallback.rejectionReason.trimmed();
            logWarning(QStringLiteral("QuestHelp"),
                       QStringLiteral("hard_fail_both_paths_failed component='QuestHelpClient' requestId='%1' gameId='%2' structured_reason='%3' structured_detail='%4' fallback_reason='%5'")
                           .arg(request.requestId,
                                request.gameId,
                                structuredReason.trimmed(),
                                detail.trimmed(),
                                fallbackRejectionReason));
            return false;
        }

        result.success = true;
        result.usedGroundedFallback = true;
        result.failureReason = QuestHelpFailureReason::None;
        result.error.clear();
        result.structuredFailureReason = structuredReason.trimmed();
        result.structuredFailureDetail = detail.trimmed();
        result.questTitle = groundedRequest.questTitle;
        result.objectiveText = groundedRequest.objectiveText;
        result.locationText = groundedRequest.locationText;
        result.descriptionText = groundedRequest.descriptionText;
        result.qualityTier = fallback.explanation.qualityTier;
        result.questTitleArabic = fallback.explanation.questTitleArabic;
        result.currentObjectiveArabic = fallback.explanation.currentObjectiveArabic;
        result.shortExplanationArabic = fallback.explanation.shortExplanationArabic;
        result.briefContextArabic = fallback.explanation.briefContextArabic;
        result.nextStepArabic = fallback.explanation.nextStepArabic;
        result.locationArabic = fallback.explanation.locationArabic;
        result.descriptionArabic = fallback.explanation.descriptionArabic;
        result.explanationText = fallback.explanation.renderedText;
        result.confidence = explanationConfidenceForGrounding(fallback);
        result.explanationConfidence = explanationConfidenceForGrounding(fallback);
        result.explanationQualitySignals = fallback.qualitySignals;
        bool usedFallbackBody = false;
        QString renderabilityFailure;
        if (!ensureRenderableResult(groundedRequest, &result, &usedFallbackBody, &renderabilityFailure))
        {
            fallbackRejected = true;
            fallbackRejectionReason = renderabilityFailure.trimmed().isEmpty()
                ? QStringLiteral("renderability_gate_failed")
                : renderabilityFailure.trimmed();
            logWarning(QStringLiteral("QuestHelp"),
                       QStringLiteral("renderability_gate_failed component='QuestHelpClient' requestId='%1' gameId='%2' reason='%3'")
                           .arg(request.requestId,
                                request.gameId,
                                fallbackRejectionReason));
            return false;
        }
        if (usedFallbackBody)
        {
            result.structuredFailureReason = QStringLiteral("fallback_body_used");
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("fallback_body_used component='QuestHelpClient' requestId='%1' gameId='%2' reason='sparse_structured_fallback'")
                        .arg(request.requestId, request.gameId));
        }
        transitionRequestState(request.requestId,
                               QuestHelpFlowState::DisplayingResult,
                               QStringLiteral("explanation_ready"),
                               QStringLiteral("fallback_grounded_used"),
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("fallback_grounded_used component='QuestHelpClient' requestId='%1' gameId='%2' prior_reason='%3' event='%4' quality_tier='%5' quality_score=%6 quality_signals='[%7]'")
                    .arg(request.requestId,
                         request.gameId,
                         structuredReason.trimmed(),
                         event.trimmed(),
                         questHelpQualityTierName(result.qualityTier),
                         QString::number(fallback.qualityScore),
                         fallback.qualitySignals.join(QStringLiteral(", "))));
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("quest_fields_translated component='QuestHelpClient' requestId='%1' gameId='%2' path='grounded_fallback' title_original='%3' objective_original='%4' description_original='%5' title_translated='%6' objective_translated='%7' description_translated='%8' short_explanation='%9'")
                    .arg(request.requestId,
                         request.gameId,
                         diagnosticPreview(result.questTitle),
                         diagnosticPreview(result.objectiveText),
                         diagnosticPreview(result.descriptionText),
                         diagnosticPreview(result.questTitleArabic),
                         diagnosticPreview(result.currentObjectiveArabic),
                         diagnosticPreview(result.descriptionArabic),
                         diagnosticPreview(result.shortExplanationArabic)));
        return true;
    };
    const auto reject = [&](const QuestHelpFailureReason failureReason,
                            const QString &errorCode,
                            const QString &event,
                            const QString &detail = QString(),
                            const QString &selectedQuestTitle = QString(),
                            const QString &selectedObjective = QString(),
                            const QString &selectedLocation = QString(),
                            const QString &selectedDescription = QString(),
                            const QString &questTitleArabic = QString(),
                            const QString &currentObjectiveArabic = QString(),
                            const QString &locationArabic = QString(),
                            const QString &descriptionArabic = QString()) {
        const bool hasSemanticSelection = !Utility::normalizeDisplayText(selectedQuestTitle).isEmpty()
            || !Utility::normalizeDisplayText(selectedObjective).isEmpty()
            || !Utility::normalizeDisplayText(selectedDescription).isEmpty();
        if (hasSemanticSelection
            && tryGroundedFallback(errorCode,
                                   detail,
                                   event,
                                   selectedQuestTitle,
                                   selectedObjective,
                                   selectedLocation,
                                   selectedDescription,
                                   questTitleArabic,
                                   currentObjectiveArabic,
                                   locationArabic,
                                   descriptionArabic))
        {
            return result;
        }
        const QString terminalErrorCode = fallbackRejected
            ? fallbackRejectionReason
            : errorCode.trimmed();
        result.failureReason = failureReason;
        result.error = terminalErrorCode;
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("explanation_rejected component='QuestHelpClient' requestId='%1' gameId='%2' reason='%3' detail='%4'")
                       .arg(request.requestId,
                            request.gameId,
                            terminalErrorCode,
                            detail.trimmed()));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("semantic_request_rejected component='QuestHelpClient' requestId='%1' gameId='%2' reason='%3' detail='%4'")
                       .arg(request.requestId,
                            request.gameId,
                            terminalErrorCode,
                            detail.trimmed()));
        transitionRequestState(request.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               event.trimmed().isEmpty() ? QStringLiteral("explanation_failed") : event.trimmed(),
                               result.error,
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        return result;
    };
    const auto tryRawRecovery = [&](const QString &rawText,
                                    const QString &structuredReason,
                                    const QString &detail,
                                    const QString &event) {
        Q_UNUSED(rawText);
        Q_UNUSED(structuredReason);
        Q_UNUSED(detail);
        Q_UNUSED(event);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("RAW_RECOVERY_ATTEMPT component='QuestHelpClient' requestId='%1' gameId='%2' RECOVERY_USED=false RECOVERY_FIELDS_FOUND='[]' reason='semantic_mode_fail_closed'")
                    .arg(request.requestId, request.gameId));
        return false;
#if 0
        const RecoveredQuestHelpFields recovered = recoverFieldsFromRawText(rawText);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("RAW_RECOVERY_ATTEMPT component='QuestHelpClient' requestId='%1' gameId='%2' RECOVERY_USED=%3 RECOVERY_FIELDS_FOUND='[%4]'")
                    .arg(request.requestId,
                         request.gameId,
                         recovered.hasUsefulContent() ? QStringLiteral("true")
                                                      : QStringLiteral("false"),
                         recovered.fieldsFound.join(QStringLiteral(", "))));
        if (!recovered.hasUsefulContent())
        {
            return false;
        }

        QuestHelpRequest groundedRequest = request;
        if (!recovered.selectedQuestTitle.isEmpty())
        {
            groundedRequest.questTitle = recovered.selectedQuestTitle;
        }
        if (!recovered.currentObjective.isEmpty())
        {
            groundedRequest.objectiveText = recovered.currentObjective;
        }
        if (!recovered.location.isEmpty())
        {
            groundedRequest.locationText = recovered.location;
        }
        if (!recovered.description.isEmpty())
        {
            groundedRequest.descriptionText = recovered.description;
        }
        const QuestSourceValidation recoveredValidation =
            validateQuestSourceFields(groundedRequest.questTitle,
                                      groundedRequest.objectiveText,
                                      groundedRequest.locationText,
                                      groundedRequest.descriptionText);
        if (!recoveredValidation.valid)
        {
            logWarning(QStringLiteral("QuestHelp"),
                       QStringLiteral("source_fields_rejected component='QuestHelpClient' requestId='%1' gameId='%2' phase='raw_recovery' reason='%3' detail='%4' title='%5' objective='%6' description='%7'")
                           .arg(request.requestId,
                                request.gameId,
                                recoveredValidation.reason,
                                recoveredValidation.detail,
                                diagnosticPreview(groundedRequest.questTitle),
                                diagnosticPreview(groundedRequest.objectiveText),
                                diagnosticPreview(groundedRequest.descriptionText)));
            return false;
        }

        QuestExplanationGrounding::ValidationResult grounding =
            QuestExplanationGrounding::validateAndBuild(groundedRequest,
                                                       recovered.questTitleArabic,
                                                       recovered.currentObjectiveArabic,
                                                       recovered.locationArabic,
                                                       recovered.descriptionArabic,
                                                       recovered.shortExplanationArabic.trimmed().isEmpty()
                                                           ? recovered.briefContextArabic
                                                           : recovered.shortExplanationArabic,
                                                       recovered.qualityTier);
        if (!grounding.valid)
        {
            grounding = QuestExplanationGrounding::buildGroundedFallback(groundedRequest,
                                                                         recovered.questTitleArabic,
                                                                         recovered.currentObjectiveArabic,
                                                                         recovered.locationArabic,
                                                                         recovered.descriptionArabic);
            if (!grounding.valid)
            {
                return false;
            }
            result.usedGroundedFallback = true;
        }

        result.success = true;
        result.failureReason = QuestHelpFailureReason::None;
        result.error.clear();
        result.questTitle = groundedRequest.questTitle;
        result.objectiveText = groundedRequest.objectiveText;
        result.locationText = groundedRequest.locationText;
        result.descriptionText = groundedRequest.descriptionText;
        result.qualityTier = grounding.explanation.qualityTier;
        result.questTitleArabic = grounding.explanation.questTitleArabic;
        result.currentObjectiveArabic = grounding.explanation.currentObjectiveArabic;
        result.shortExplanationArabic = grounding.explanation.shortExplanationArabic;
        result.briefContextArabic = grounding.explanation.briefContextArabic;
        result.nextStepArabic = grounding.explanation.nextStepArabic;
        result.locationArabic = grounding.explanation.locationArabic;
        result.descriptionArabic = grounding.explanation.descriptionArabic;
        result.explanationText = grounding.explanation.renderedText;
        const QString recoveredConfidence = recovered.explanationConfidence.trimmed().toCaseFolded();
        result.confidence = recoveredConfidence == QStringLiteral("high")
                || recoveredConfidence == QStringLiteral("medium")
                || recoveredConfidence == QStringLiteral("low")
            ? recoveredConfidence
            : explanationConfidenceForGrounding(grounding);
        result.explanationConfidence = recoveredConfidence == QStringLiteral("high")
                || recoveredConfidence == QStringLiteral("medium")
                || recoveredConfidence == QStringLiteral("low")
            ? recoveredConfidence
            : explanationConfidenceForGrounding(grounding);
        result.explanationQualitySignals = grounding.qualitySignals;
        for (const QString &signal : parsedQualitySignals(recovered.explanationQualitySignals))
        {
            if (!result.explanationQualitySignals.contains(signal))
            {
                result.explanationQualitySignals.append(signal);
            }
        }
        result.structuredFailureReason = structuredReason;
        result.structuredFailureDetail = detail;
        result.usedRecoveryMode = true;
        result.recoveryFieldsFound = recovered.fieldsFound;

        bool usedFallbackBody = false;
        QString renderabilityFailure;
        if (!ensureRenderableResult(groundedRequest, &result, &usedFallbackBody, &renderabilityFailure))
        {
            return false;
        }
        if (usedFallbackBody)
        {
            result.structuredFailureReason = QStringLiteral("fallback_body_used");
        }

        transitionRequestState(request.requestId,
                               QuestHelpFlowState::DisplayingResult,
                               QStringLiteral("explanation_ready"),
                               QStringLiteral("raw_text_recovery_used"),
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("RAW_RECOVERY_SUCCEEDED component='QuestHelpClient' requestId='%1' gameId='%2' event='%3' RECOVERY_FIELDS_FOUND='[%4]'")
                    .arg(request.requestId,
                         request.gameId,
                         event,
                         recovered.fieldsFound.join(QStringLiteral(", "))));
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("quest_fields_translated component='QuestHelpClient' requestId='%1' gameId='%2' path='raw_recovery' title_original='%3' objective_original='%4' description_original='%5' title_translated='%6' objective_translated='%7' description_translated='%8' short_explanation='%9'")
                    .arg(request.requestId,
                         request.gameId,
                         diagnosticPreview(result.questTitle),
                         diagnosticPreview(result.objectiveText),
                         diagnosticPreview(result.descriptionText),
                         diagnosticPreview(result.questTitleArabic),
                         diagnosticPreview(result.currentObjectiveArabic),
                         diagnosticPreview(result.descriptionArabic),
                         diagnosticPreview(result.shortExplanationArabic)));
        return true;
#endif
    };

    if (reply == nullptr)
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("parse_failed"),
                      QStringLiteral("explanation_parse_failed"),
                      QStringLiteral("reply_missing"));
    }

    const QByteArray rawPayload = reply->readAll();
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(rawPayload, &parseError);
    const QJsonObject root = document.isObject() ? document.object() : QJsonObject{};
    const QString apiError = extractApiError(root);

    if (reply->error() != QNetworkReply::NoError)
    {
        return reject(timedOut ? QuestHelpFailureReason::Timeout : QuestHelpFailureReason::NetworkError,
                      apiError.isEmpty() ? reply->errorString().trimmed() : apiError,
                      QStringLiteral("explanation_failed"));
    }
    if (!document.isObject())
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("malformed_json"),
                      QStringLiteral("explanation_parse_failed"),
                      QStringLiteral("malformed_top_level_http_json:%1").arg(parseError.errorString()));
    }

    QString extractionError;
    QString statusDetail;
    const QString payloadText = extractText(root, &extractionError, &statusDetail).trimmed();
    result.rawModelText = payloadText;
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("RAW_TEXT_PREVIEW component='QuestHelpClient' requestId='%1' gameId='%2' RAW_TEXT_PREVIEW='%3'")
                .arg(request.requestId,
                     request.gameId,
                     diagnosticPreview(payloadText, 300)));
    if (!extractionError.isEmpty())
    {
        return reject(extractionError == QStringLiteral("model_refusal")
                          ? QuestHelpFailureReason::InsufficientContext
                          : QuestHelpFailureReason::InvalidResponse,
                      extractionError == QStringLiteral("model_refusal")
                          ? QStringLiteral("insufficient_grounding")
                          : QStringLiteral("parse_failed"),
                      extractionError == QStringLiteral("model_refusal")
                          ? QStringLiteral("explanation_failed")
                          : QStringLiteral("explanation_parse_failed"),
                      extractionError == QStringLiteral("model_refusal") ? QStringLiteral("model_refusal")
                                                                         : statusDetail);
    }
    const JsonNormalizationDiagnostic normalization = normalizeJsonStages(payloadText);
    const QString normalizedPayloadText = normalization.finalText.trimmed();
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("response_text_stages component='QuestHelpClient' requestId='%1' gameId='%2' raw_len=%3 raw_has_open_brace=%4 raw_has_close_brace=%5 raw_edge=\"%6\" fence_len=%7 label_len=%8 stripped_len=%9 final_len=%10 final_has_open_brace=%11 final_has_close_brace=%12 final_edge=\"%13\"")
                .arg(request.requestId,
                     request.gameId,
                     QString::number(normalization.rawTrimmed.size()),
                     normalization.rawTrimmed.startsWith(QLatin1Char('{')) ? QStringLiteral("true")
                                                                           : QStringLiteral("false"),
                     normalization.rawTrimmed.endsWith(QLatin1Char('}')) ? QStringLiteral("true")
                                                                         : QStringLiteral("false"),
                     edgePreview(normalization.rawTrimmed),
                     QString::number(normalization.afterFenceRemoval.size()),
                     QString::number(normalization.afterLabelRemoval.size()),
                     QString::number(normalization.afterStrippedLead.size()),
                     QString::number(normalizedPayloadText.size()),
                     normalizedPayloadText.startsWith(QLatin1Char('{')) ? QStringLiteral("true")
                                                                        : QStringLiteral("false"),
                     normalizedPayloadText.endsWith(QLatin1Char('}')) ? QStringLiteral("true")
                                                                      : QStringLiteral("false"),
                     edgePreview(normalizedPayloadText)));
    if (normalizedPayloadText.isEmpty())
    {
        if (tryRawRecovery(payloadText,
                           QStringLiteral("empty_after_sanitize"),
                           statusDetail.isEmpty() ? QStringLiteral("empty_payload_after_sanitize")
                                                  : statusDetail,
                           QStringLiteral("raw_text_recovery_after_sanitize")))
        {
            return result;
        }
        return reject(QuestHelpFailureReason::EmptyResponse,
                      QStringLiteral("empty_after_sanitize"),
                      QStringLiteral("explanation_failed"),
                      statusDetail.isEmpty() ? QStringLiteral("empty_payload_after_sanitize")
                                             : statusDetail);
    }

    ParsedQuestHelpJson parsedHelp = parseQuestHelpJsonText(normalizedPayloadText);
    if (!parsedHelp.valid)
    {
        const QString sanitizedPreview = diagnosticPreview(normalizedPayloadText);
        QString cleanedPayloadText = replaceJsonSyntaxVariants(normalizedPayloadText);
        const bool punctuationChanged = cleanedPayloadText != normalizedPayloadText;

        bool normalizedKeys = false;
        cleanedPayloadText = normalizeKnownQuestHelpKeys(cleanedPayloadText, &normalizedKeys);

        const QString commaNormalizedText = stripTrailingJsonCommas(cleanedPayloadText);
        const bool commasChanged = commaNormalizedText != cleanedPayloadText;
        cleanedPayloadText = commaNormalizedText;

        bool repairedExpectedValues = false;
        cleanedPayloadText = repairExpectedStringValues(cleanedPayloadText, &repairedExpectedValues);
        const QString finalCommaNormalizedText = stripTrailingJsonCommas(cleanedPayloadText);
        cleanedPayloadText = finalCommaNormalizedText;
        const bool cleanupChanged = punctuationChanged
            || normalizedKeys
            || commasChanged
            || repairedExpectedValues
            || cleanedPayloadText != normalizedPayloadText;
        const QString cleanedPreview = diagnosticPreview(cleanedPayloadText);

        const ParsedQuestHelpJson cleanedParsed = parseQuestHelpJsonText(cleanedPayloadText);
        if (cleanedParsed.valid)
        {
            parsedHelp = cleanedParsed;
            parsedHelp.recoveryStage = QStringLiteral("recovered_after_cleanup");
            logInfo(QStringLiteral("QuestHelp"),
                    QStringLiteral("explanation_recovered component='QuestHelpClient' requestId='%1' gameId='%2' stage='%3' cleanup_changed=%4 normalized_keys=%5 repaired_values=%6")
                        .arg(request.requestId,
                             request.gameId,
                             parsedHelp.recoveryStage,
                             cleanupChanged ? QStringLiteral("true") : QStringLiteral("false"),
                             normalizedKeys ? QStringLiteral("true") : QStringLiteral("false"),
                             repairedExpectedValues ? QStringLiteral("true") : QStringLiteral("false")));
        }
        else
        {
            int bestScore = -1;
            ParsedQuestHelpJson bestCandidate;
            const QStringList candidates = isolatedJsonObjects(cleanedPayloadText);
            for (const QString &candidate : candidates)
            {
                bool repairedCandidateValues = false;
                bool normalizedCandidateKeys = false;
                QString repairedCandidate = normalizeKnownQuestHelpKeys(candidate, &normalizedCandidateKeys);
                repairedCandidate = repairExpectedStringValues(repairedCandidate, &repairedCandidateValues);
                repairedCandidate = stripTrailingJsonCommas(repairedCandidate);
                const ParsedQuestHelpJson candidateParsed = parseQuestHelpJsonText(repairedCandidate);
                if (!candidateParsed.valid)
                {
                    continue;
                }

                const int score = scoreQuestHelpCandidate(candidateParsed.object);
                if (score > bestScore)
                {
                    bestScore = score;
                    bestCandidate = candidateParsed;
                }
            }

            if (bestScore >= 0)
            {
                parsedHelp = bestCandidate;
                parsedHelp.recoveryStage = QStringLiteral("recovered_after_object_isolation");
                logInfo(QStringLiteral("QuestHelp"),
                        QStringLiteral("explanation_recovered component='QuestHelpClient' requestId='%1' gameId='%2' stage='%3' candidate_count=%4")
                            .arg(request.requestId,
                                 request.gameId,
                                 parsedHelp.recoveryStage,
                                 QString::number(candidates.size())));
            }
            else
            {
                const QString detail = cleanedParsed.failureDetail.startsWith(QStringLiteral("unrecoverable_"))
                    ? cleanedParsed.failureDetail
                    : parsedHelp.failureDetail;
                logWarning(QStringLiteral("QuestHelp"),
                           QStringLiteral("explanation_parse_diagnostic component='QuestHelpClient' requestId='%1' gameId='%2' extracted_len=%3 cleanup_changed=%4 candidate_count=%5 sanitized_preview='%6' cleaned_preview='%7'")
                               .arg(request.requestId,
                                    request.gameId,
                                    QString::number(normalizedPayloadText.size()),
                                    cleanupChanged ? QStringLiteral("true") : QStringLiteral("false"),
                                    QString::number(candidates.size()),
                                    sanitizedPreview,
                                    cleanedPreview));
                if (tryRawRecovery(payloadText,
                                   QStringLiteral("malformed_json"),
                                   detail,
                                   QStringLiteral("raw_text_recovery_after_parse_failure")))
                {
                    return result;
                }
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("malformed_json"),
                      QStringLiteral("explanation_parse_failed"),
                      detail);
            }
        }
    }

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("parse_success component='QuestHelpClient' requestId='%1' gameId='%2' recovery_stage='%3' parsed_keys=%4")
                .arg(request.requestId,
                     request.gameId,
                     parsedHelp.recoveryStage.trimmed().isEmpty() ? QStringLiteral("direct")
                                                                  : parsedHelp.recoveryStage,
                     QString::number(parsedHelp.object.keys().size())));

    const QJsonObject helpObject = parsedHelp.object;
    const bool expectedTextGrounded = false;
    const QString status = helpObject.value(QStringLiteral("status")).toString().trimmed();
    const QString qualityTier = helpObject.value(QStringLiteral("quality_tier")).toString().trimmed();
    const QString uiState = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("ui_state")).toString().trimmed());
    const QString confidence = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("confidence")).toString().trimmed());
    const QString ambiguityReason = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("ambiguity_reason")).toString().trimmed());
    const QString detectedGame = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("detected_game")).toString().trimmed());
    const QString titleEcho = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("quest_title_original")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("title_echo")).toString().trimmed()
            : helpObject.value(QStringLiteral("quest_title_original")).toString().trimmed());
    const QString objectiveEcho = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("objective_original")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("objective_echo")).toString().trimmed()
            : helpObject.value(QStringLiteral("objective_original")).toString().trimmed());
    const QString locationEcho = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("location_echo")).toString().trimmed());
    const QString descriptionEcho = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("description_original")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("description_echo")).toString().trimmed()
            : helpObject.value(QStringLiteral("description_original")).toString().trimmed());
    const QString selectedQuestTitle = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("selected_quest_title")).toString().trimmed().isEmpty()
            ? titleEcho
            : helpObject.value(QStringLiteral("selected_quest_title")).toString().trimmed());
    const QString selectedObjective = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("current_objective")).toString().trimmed().isEmpty()
            ? objectiveEcho
            : helpObject.value(QStringLiteral("current_objective")).toString().trimmed());
    const QString selectedLocation = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("selected_location")).toString().trimmed().isEmpty()
            ? (helpObject.value(QStringLiteral("location")).toString().trimmed().isEmpty()
                   ? locationEcho
                   : helpObject.value(QStringLiteral("location")).toString().trimmed())
            : helpObject.value(QStringLiteral("selected_location")).toString().trimmed());
    const QString selectedDescription = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("full_description_text")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("description")).toString().trimmed().isEmpty()
                ? descriptionEcho
                : helpObject.value(QStringLiteral("description")).toString().trimmed()
            : helpObject.value(QStringLiteral("full_description_text")).toString().trimmed());
    const QString titleArabic = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("quest_title_ar")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("quest_title_translated")).toString().trimmed()
            : helpObject.value(QStringLiteral("quest_title_ar")).toString().trimmed());
    const QString objectiveArabic = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("objective_ar")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("objective_translated")).toString().trimmed().isEmpty()
                ? helpObject.value(QStringLiteral("current_objective_ar")).toString().trimmed()
                : helpObject.value(QStringLiteral("objective_translated")).toString().trimmed()
            : helpObject.value(QStringLiteral("objective_ar")).toString().trimmed());
    const QString locationArabic = Utility::normalizeDisplayText(helpObject.value(QStringLiteral("location_ar")).toString().trimmed());
    const QString descriptionArabic = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("description_ar")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("description_translated")).toString().trimmed()
            : helpObject.value(QStringLiteral("description_ar")).toString().trimmed());
    const QString shortExplanationArabic = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("short_explanation_ar")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("brief_context_ar")).toString().trimmed()
            : helpObject.value(QStringLiteral("short_explanation_ar")).toString().trimmed());
    const QString modelConfidence = Utility::normalizeDisplayText(
        helpObject.value(QStringLiteral("confidence")).toString().trimmed().isEmpty()
            ? helpObject.value(QStringLiteral("explanation_confidence")).toString().trimmed()
            : helpObject.value(QStringLiteral("confidence")).toString().trimmed()).toCaseFolded();
    if (expectedTextGrounded
        && (!isAnchorEchoValid(request.questTitle, titleEcho)
            || !isAnchorEchoValid(request.objectiveText, objectiveEcho)
            || !isAnchorEchoValid(request.locationText, locationEcho)
            || !isAnchorEchoValid(request.descriptionText, descriptionEcho)))
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("anchor_echo_mismatch"),
                      QStringLiteral("explanation_grounding_failed"),
                      QStringLiteral("ocr_echo_mismatch"),
                      selectedQuestTitle,
                      selectedObjective,
                      selectedLocation,
                      selectedDescription,
                      titleArabic,
                      objectiveArabic,
                      locationArabic,
                      descriptionArabic);
    }

    const QString normalizedStatus = status.toCaseFolded();
    const bool hasVisibleQuestFields = !selectedQuestTitle.isEmpty()
        || !selectedObjective.isEmpty()
        || !selectedLocation.isEmpty()
        || !selectedDescription.isEmpty();
    if (normalizedStatus == QStringLiteral("refuse"))
    {
        return reject(QuestHelpFailureReason::InsufficientContext,
                      QStringLiteral("insufficient_grounding"),
                      QStringLiteral("explanation_failed"));
    }
    if (normalizedStatus == QStringLiteral("ambiguous"))
    {
        result.failureReason = QuestHelpFailureReason::InsufficientContext;
        result.error = QStringLiteral("quest_selection_ambiguous");
        result.structuredFailureDetail = ambiguityReason;
        transitionRequestState(request.requestId,
                               QuestHelpFlowState::ExplanationFailed,
                               QStringLiteral("explanation_failed"),
                               result.error,
                               request.cacheKey,
                               request.gameId,
                               request.extractionMode);
        return result;
    }
    const bool hasCoreStructuredSections = !objectiveArabic.isEmpty() || !descriptionArabic.isEmpty();
    if (!normalizedStatus.isEmpty() && normalizedStatus != QStringLiteral("ok"))
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("model_contract_mismatch"),
                      QStringLiteral("explanation_parse_failed"),
                      QStringLiteral("invalid_status:%1").arg(status));
    }
    if (normalizedStatus.isEmpty() && !hasCoreStructuredSections)
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("model_contract_mismatch"),
                      QStringLiteral("explanation_parse_failed"),
                      QStringLiteral("missing_status_and_core_sections"));
    }

    if (!hasVisibleQuestFields && !hasCoreStructuredSections)
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("missing_selected_quest_fields"),
                      QStringLiteral("explanation_grounding_failed"),
                      QStringLiteral("ui_state:%1 confidence:%2").arg(uiState, confidence));
    }
    const QuestSourceValidation structuredValidation =
        validateQuestSourceFields(selectedQuestTitle,
                                  selectedObjective,
                                  selectedLocation,
                                  selectedDescription);
    if (!structuredValidation.valid)
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      structuredValidation.reason,
                      QStringLiteral("explanation_grounding_failed"),
                      structuredValidation.detail,
                      selectedQuestTitle,
                      selectedObjective,
                      selectedLocation,
                      selectedDescription,
                      titleArabic,
                      objectiveArabic,
                      locationArabic,
                      descriptionArabic);
    }

    const bool requiresTranslatedTitle = !Utility::normalizeDisplayText(request.questTitle).isEmpty()
        || !selectedQuestTitle.isEmpty();
    const bool requiresTranslatedObjective = !Utility::normalizeDisplayText(request.objectiveText).isEmpty()
        || !selectedObjective.isEmpty();
    const bool requiresTranslatedDescription = !Utility::normalizeDisplayText(request.descriptionText).isEmpty()
        || !selectedDescription.isEmpty();
    if (requiresTranslatedTitle && titleArabic.isEmpty())
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("title_translation_missing component='QuestHelpClient' requestId='%1' gameId='%2' title_original='%3' strategy='grounding_fallback_pending'")
                    .arg(request.requestId,
                         request.gameId,
                         diagnosticPreview(selectedQuestTitle.isEmpty() ? request.questTitle : selectedQuestTitle)));
    }
    if (requiresTranslatedObjective && objectiveArabic.isEmpty())
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("missing_required_sections"),
                      QStringLiteral("explanation_grounding_failed"),
                      QStringLiteral("objective_translation_missing"),
                      selectedQuestTitle,
                      selectedObjective,
                      selectedLocation,
                      selectedDescription,
                      titleArabic,
                      objectiveArabic,
                      locationArabic,
                      descriptionArabic);
    }
    if (requiresTranslatedDescription && descriptionArabic.isEmpty())
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("missing_required_sections"),
                      QStringLiteral("explanation_grounding_failed"),
                      QStringLiteral("description_translation_missing"),
                      selectedQuestTitle,
                      selectedObjective,
                      selectedLocation,
                      selectedDescription,
                      titleArabic,
                      objectiveArabic,
                      locationArabic,
                      descriptionArabic);
    }

    QuestHelpRequest groundedRequest = request;
    if (!selectedQuestTitle.isEmpty())
    {
        groundedRequest.questTitle = selectedQuestTitle;
    }
    if (!selectedObjective.isEmpty())
    {
        groundedRequest.objectiveText = selectedObjective;
    }
    if (!selectedLocation.isEmpty())
    {
        groundedRequest.locationText = selectedLocation;
    }
    if (!selectedDescription.isEmpty())
    {
        groundedRequest.descriptionText = selectedDescription;
    }
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("semantic_fields_extracted component='QuestHelpClient' requestId='%1' gameId='%2' detected_game='%3' selected_title='%4' selected_location='%5' selected_objective='%6' description_len=%7")
                .arg(request.requestId,
                     request.gameId,
                     diagnosticPreview(detectedGame),
                     diagnosticPreview(groundedRequest.questTitle),
                     diagnosticPreview(groundedRequest.locationText),
                     diagnosticPreview(groundedRequest.objectiveText),
                     QString::number(groundedRequest.descriptionText.size())));

    const QuestExplanationGrounding::ValidationResult grounding =
        QuestExplanationGrounding::validateAndBuild(groundedRequest,
                                                   titleArabic,
                                                   objectiveArabic,
                                                   locationArabic,
                                                   descriptionArabic,
                                                   shortExplanationArabic,
                                                   qualityTier);
    if (!grounding.valid)
    {
        const QString normalizedGroundingReason = normalizedFailureCode(grounding.rejectionReason);
        const QString failureCode = normalizedGroundingReason == QStringLiteral("missing_required_sections")
            ? QStringLiteral("missing_required_sections")
            : normalizedGroundingReason == QStringLiteral("empty_after_sanitize")
                ? QStringLiteral("empty_after_sanitize")
                : QStringLiteral("grounding_rejected");
        return reject(QuestHelpFailureReason::InvalidResponse,
                      failureCode,
                      QStringLiteral("explanation_grounding_failed"),
                      grounding.rejectionReason,
                      groundedRequest.questTitle,
                      groundedRequest.objectiveText,
                      groundedRequest.locationText,
                      groundedRequest.descriptionText,
                      titleArabic,
                      objectiveArabic,
                      locationArabic,
                      descriptionArabic);
    }

    result.success = true;
    result.failureReason = QuestHelpFailureReason::None;
    result.error.clear();
    result.selectedQuestTitle = groundedRequest.questTitle;
    result.selectedLocation = groundedRequest.locationText;
    result.selectedObjective = groundedRequest.objectiveText;
    result.selectedDescription = groundedRequest.descriptionText;
    result.questTitle = groundedRequest.questTitle;
    result.objectiveText = groundedRequest.objectiveText;
    result.locationText = groundedRequest.locationText;
    result.descriptionText = groundedRequest.descriptionText;
    result.questStableSignature = questStableSignature(result.gameId,
                                                       result.selectedQuestTitle,
                                                       result.selectedObjective,
                                                       result.selectedLocation,
                                                       result.selectedDescription);
    result.questSignature = questSemanticSignature(result.gameId,
                                                   result.selectedQuestTitle,
                                                   result.selectedObjective,
                                                   result.selectedLocation,
                                                   result.selectedDescription);
    result.qualityTier = grounding.explanation.qualityTier;
    result.questTitleArabic = grounding.explanation.questTitleArabic;
    result.currentObjectiveArabic = grounding.explanation.currentObjectiveArabic;
    result.shortExplanationArabic = grounding.explanation.shortExplanationArabic;
    result.briefContextArabic = grounding.explanation.briefContextArabic;
    result.nextStepArabic = grounding.explanation.nextStepArabic;
    result.locationArabic = grounding.explanation.locationArabic;
    result.descriptionArabic = grounding.explanation.descriptionArabic;
    result.explanationText = grounding.explanation.renderedText;
    const bool confidenceValid = modelConfidence == QStringLiteral("high")
        || modelConfidence == QStringLiteral("medium")
        || modelConfidence == QStringLiteral("low");
    result.confidence = !confidenceValid
        ? explanationConfidenceForGrounding(grounding)
        : modelConfidence;
    result.explanationConfidence = !confidenceValid
        ? explanationConfidenceForGrounding(grounding)
        : modelConfidence;
    result.explanationQualitySignals = grounding.qualitySignals;
    if (requiresTranslatedTitle && Utility::normalizeDisplayText(result.questTitleArabic).isEmpty())
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("missing_required_sections"),
                      QStringLiteral("explanation_grounding_failed"),
                      QStringLiteral("title_translation_missing_after_grounding"),
                      groundedRequest.questTitle,
                      groundedRequest.objectiveText,
                      groundedRequest.locationText,
                      groundedRequest.descriptionText,
                      titleArabic,
                      objectiveArabic,
                      locationArabic,
                      descriptionArabic);
    }
    if (requiresTranslatedDescription
        && (Utility::normalizeDisplayText(result.descriptionArabic).isEmpty()
            || hasQuestHelpEnglishLeak(result.descriptionArabic)))
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      QStringLiteral("missing_required_sections"),
                      QStringLiteral("explanation_grounding_failed"),
                      Utility::normalizeDisplayText(result.descriptionArabic).isEmpty()
                          ? QStringLiteral("description_translation_missing_after_grounding")
                          : QStringLiteral("description_translation_not_arabic_after_grounding"),
                      groundedRequest.questTitle,
                      groundedRequest.objectiveText,
                      groundedRequest.locationText,
                      groundedRequest.descriptionText,
                      titleArabic,
                      objectiveArabic,
                      locationArabic,
                      descriptionArabic);
    }
    bool usedFallbackBody = false;
    QString renderabilityFailure;
    if (!ensureRenderableResult(groundedRequest, &result, &usedFallbackBody, &renderabilityFailure))
    {
        return reject(QuestHelpFailureReason::InvalidResponse,
                      renderabilityFailure.trimmed().isEmpty()
                          ? QStringLiteral("renderability_gate_failed")
                          : renderabilityFailure.trimmed(),
                      QStringLiteral("explanation_grounding_failed"),
                      QStringLiteral("renderability_gate_failed"),
                      groundedRequest.questTitle,
                      groundedRequest.objectiveText,
                      groundedRequest.locationText,
                      groundedRequest.descriptionText);
    }
    if (usedFallbackBody)
    {
        result.structuredFailureReason = QStringLiteral("fallback_body_used");
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("fallback_body_used component='QuestHelpClient' requestId='%1' gameId='%2' reason='sparse_structured_fallback'")
                    .arg(request.requestId, request.gameId));
    }
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("quest_fields_translated component='QuestHelpClient' requestId='%1' gameId='%2' path='structured' detected_game='%3' title_original='%4' objective_original='%5' description_original='%6' title_translated='%7' objective_translated='%8' description_translated='%9' short_explanation='%10'")
                .arg(request.requestId,
                     request.gameId,
                     diagnosticPreview(detectedGame),
                     diagnosticPreview(result.questTitle),
                     diagnosticPreview(result.objectiveText),
                     diagnosticPreview(result.descriptionText),
                     diagnosticPreview(result.questTitleArabic),
                     diagnosticPreview(result.currentObjectiveArabic),
                     diagnosticPreview(result.descriptionArabic),
                     diagnosticPreview(result.shortExplanationArabic)));
    if (!grounding.degradedSections.isEmpty())
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("explanation_degraded component='QuestHelpClient' requestId='%1' gameId='%2' quality_tier='%3' quality_score=%4 degraded_sections='[%5]' quality_signals='[%6]'")
                    .arg(request.requestId,
                         request.gameId,
                         questHelpQualityTierName(result.qualityTier),
                         QString::number(grounding.qualityScore),
                         grounding.degradedSections.join(QStringLiteral(", ")),
                         grounding.qualitySignals.join(QStringLiteral(", "))));
    }
    transitionRequestState(request.requestId,
                           QuestHelpFlowState::DisplayingResult,
                           QStringLiteral("explanation_ready"),
                           QString(),
                           request.cacheKey,
                           request.gameId,
                           request.extractionMode);
    return result;
}

GameContextSnapshot QuestHelpClient::buildGameContextSnapshot(const QuestHelpRequest &request)
{
    GameContextSnapshot snapshot;
    snapshot.activeGameId = request.gameId.trimmed();
    snapshot.activeGameDisplayName = request.gameTitle.trimmed();
    snapshot.contextSource = QStringLiteral("quest_help_profile");

    QString profileError;
    const GameProfile *profile = m_profileManager.loadProfile(snapshot.activeGameId, &profileError);
    if (profile != nullptr)
    {
        snapshot.profileLoaded = true;
        snapshot.profileSupportTier = profile->supportTier;
        snapshot.profileQualityLabel = profile->profileQualityLabel;
        snapshot.profileVersion = profile->profileVersion;
        snapshot.recommendedMode = profile->recommendedMode;
        if (snapshot.activeGameDisplayName.trimmed().isEmpty())
        {
            snapshot.activeGameDisplayName = profile->displayName;
        }
        snapshot.protectedTerms = profile->contextProtectedTerms();
        snapshot.preserveTerms = profile->contextPreserveTerms();
        snapshot.allowedLatinTerms = profile->mergedAllowedLatinTerms();
    }
    else if (!profileError.trimmed().isEmpty())
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("quest_translation_profile_unavailable component='QuestHelpClient' requestId='%1' gameId='%2' reason='%3'")
                    .arg(request.requestId, request.gameId, profileError.trimmed()));
    }

    return snapshot;
}

TranslationRequest QuestHelpClient::buildQuestTranslationRequest(const QuestHelpRequest &request,
                                                                 const QuestHelpResult &visionResult,
                                                                 const QString &fieldName,
                                                                 const QString &sourceText,
                                                                 PendingFieldTranslation *field)
{
    const QString normalizedSource = Utility::normalizeDisplayText(sourceText);
    const GameContextSnapshot gameContext = buildGameContextSnapshot(request);
    PreparedTranslationContext context =
        m_translationContextBuilder.buildPreparedContext(normalizedSource, gameContext);

    TranslationIntelligenceSnapshot intelligence;
    intelligence.gameContext = gameContext;
    for (const QString &line : request.contextLines)
    {
        const QString normalizedLine = Utility::normalizeDisplayText(line);
        if (normalizedLine.isEmpty() || normalizedLine == normalizedSource)
        {
            continue;
        }
        RecentDialogueContextItem item;
        item.logicalRequestId = request.requestId;
        item.activeGameId = request.gameId;
        item.sourceText = normalizedLine;
        item.displayedAtMs = QDateTime::currentMSecsSinceEpoch();
        intelligence.session.recentDialogue.append(item);
    }

    const qint64 createdAtMs = QDateTime::currentMSecsSinceEpoch();
    TranslationRequestBuildInput input;
    input.requestId = QStringLiteral("%1::quest_%2").arg(request.requestId, fieldName);
    input.logicalRequestId = QStringLiteral("%1::quest_%2_chain").arg(request.requestId, fieldName);
    input.context = context;
    input.intelligence = intelligence;
    input.sourceRevision = 1;
    input.sequence = 1;
    input.earlyPreview = false;
    input.createdAtMs = createdAtMs;
    input.sttCompletedAtMs = createdAtMs;
    input.targetLanguage = QStringLiteral("Arabic");
    input.model = request.model;
    input.timeoutMs = qMax(request.timeoutMs, 30000);

    TranslationRequest translationRequest = m_translationContextBuilder.buildTranslationRequest(input);
    translationRequest.preview = false;
    translationRequest.timeoutMs = qMax(request.timeoutMs, 30000);

    if (field != nullptr)
    {
        field->questRequestId = request.requestId;
        field->fieldName = fieldName;
        field->context = context;
        field->primary = fieldName == QStringLiteral("objective")
            || fieldName == QStringLiteral("description");
    }

    Q_UNUSED(visionResult);
    return translationRequest;
}

bool QuestHelpClient::enqueueTranslationStage(const QuestHelpRequest &request, const QuestHelpResult &visionResult)
{
    if (m_translator == nullptr)
    {
        return false;
    }

    PendingTranslationBatch batch;
    batch.request = request;
    batch.visionResult = visionResult;
    batch.qualityTier = questHelpQualityTierName(visionResult.qualityTier);

    struct TranslationField
    {
        QString name;
        QString source;
    };
    const QList<TranslationField> fields{
        {QStringLiteral("title"), visionResult.questTitle},
        {QStringLiteral("objective"), visionResult.objectiveText},
        {QStringLiteral("location"), visionResult.locationText},
        {QStringLiteral("description"), visionResult.descriptionText},
        {QStringLiteral("short_explanation"), visionResult.shortExplanationArabic}
    };

    QList<TranslationRequest> translationRequests;
    for (const TranslationField &translationField : fields)
    {
        const QString source = Utility::normalizeDisplayText(translationField.source);
        if (source.isEmpty())
        {
            continue;
        }
        PendingFieldTranslation pendingField;
        TranslationRequest translationRequest =
            buildQuestTranslationRequest(request,
                                         visionResult,
                                         translationField.name,
                                         source,
                                         &pendingField);
        m_pendingFieldTranslations.insert(translationRequest.requestId, pendingField);
        batch.pendingRequestIds.insert(translationRequest.requestId);
        translationRequests.append(translationRequest);
    }

    if (translationRequests.isEmpty())
    {
        return false;
    }

    m_pendingTranslationBatches.insert(request.requestId, batch);
    transitionRequestState(request.requestId,
                           QuestHelpFlowState::AnalyzingCurrentQuest,
                           QStringLiteral("translation_stage_enqueued"),
                           QStringLiteral("main_translation_pipeline"),
                           request.cacheKey,
                           request.gameId,
                           request.extractionMode);
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("quest_translation_stage_enqueued component='QuestHelpClient' requestId='%1' gameId='%2' fields=%3 translator='OpenAiTranslator'")
                .arg(request.requestId, request.gameId, QString::number(translationRequests.size())));

    for (const TranslationRequest &translationRequest : translationRequests)
    {
        m_translator->enqueueRequest(translationRequest);
    }
    return true;
}

void QuestHelpClient::handleQuestTranslationReady(const TranslationResult &translationResult)
{
    const auto fieldIt = m_pendingFieldTranslations.find(translationResult.requestId);
    if (fieldIt == m_pendingFieldTranslations.end())
    {
        return;
    }

    const PendingFieldTranslation field = fieldIt.value();
    m_pendingFieldTranslations.erase(fieldIt);

    auto batchIt = m_pendingTranslationBatches.find(field.questRequestId);
    if (batchIt == m_pendingTranslationBatches.end())
    {
        return;
    }

    PendingTranslationBatch &batch = batchIt.value();
    batch.pendingRequestIds.remove(translationResult.requestId);

    if (translationResult.success)
    {
        const QString finalizedText =
            m_contextEngine.finalizeTranslation(translationResult.text, field.context);
        batch.translatedFields.insert(field.fieldName, Utility::normalizeDisplayText(finalizedText));
    }
    else
    {
        batch.fieldFailures.insert(field.fieldName,
                                   translationResult.error.trimmed().isEmpty()
                                       ? QStringLiteral("translation_failed")
                                       : translationResult.error.trimmed());
    }

    if (batch.pendingRequestIds.isEmpty())
    {
        finishTranslationBatch(field.questRequestId);
    }
}

void QuestHelpClient::failTranslationBatch(const QString &questRequestId, const QString &reason)
{
    auto batchIt = m_pendingTranslationBatches.find(questRequestId);
    if (batchIt == m_pendingTranslationBatches.end())
    {
        return;
    }

    const PendingTranslationBatch batch = batchIt.value();
    for (const QString &pendingRequestId : batch.pendingRequestIds)
    {
        m_pendingFieldTranslations.remove(pendingRequestId);
    }
    m_pendingTranslationBatches.erase(batchIt);

    QuestHelpResult result = makeImmediateFailure(batch.request,
                                                  QuestHelpFailureReason::InvalidResponse,
                                                  normalizedFailureCode(reason.trimmed()).isEmpty()
                                                      ? QStringLiteral("translation_failed")
                                                      : normalizedFailureCode(reason.trimmed()));
    result.structuredFailureReason = result.error;
    if (!reason.trimmed().isEmpty() && normalizedFailureCode(reason.trimmed()) != reason.trimmed())
    {
        result.structuredFailureDetail = reason.trimmed().mid(normalizedFailureCode(reason.trimmed()).size() + 1).trimmed();
    }
    result.rawModelText = batch.visionResult.rawModelText;
    transitionRequestState(batch.request.requestId,
                           QuestHelpFlowState::ExplanationFailed,
                           QStringLiteral("translation_stage_failed"),
                           result.error,
                           batch.request.cacheKey,
                           batch.request.gameId,
                           batch.request.extractionMode);
    logWarning(QStringLiteral("QuestHelp"),
               QStringLiteral("quest_translation_stage_failed component='QuestHelpClient' requestId='%1' gameId='%2' reason='%3'")
                   .arg(batch.request.requestId, batch.request.gameId, result.error));

    m_busy = false;
    emit questHelpGenerated(result);
    processNext();
}

void QuestHelpClient::finishTranslationBatch(const QString &questRequestId)
{
    auto batchIt = m_pendingTranslationBatches.find(questRequestId);
    if (batchIt == m_pendingTranslationBatches.end())
    {
        return;
    }

    const PendingTranslationBatch batch = batchIt.value();

    QuestHelpRequest groundedRequest = batch.request;
    groundedRequest.questTitle = batch.visionResult.questTitle;
    groundedRequest.objectiveText = batch.visionResult.objectiveText;
    groundedRequest.locationText = batch.visionResult.locationText;
    groundedRequest.descriptionText = batch.visionResult.descriptionText;

    const QString titleArabic = batch.translatedFields.value(QStringLiteral("title"));
    const QString objectiveArabic = batch.translatedFields.value(QStringLiteral("objective"));
    const QString locationArabic = batch.translatedFields.value(QStringLiteral("location"));
    const QString descriptionArabic = batch.translatedFields.value(QStringLiteral("description"));
    const QString shortExplanationArabic = batch.translatedFields.value(QStringLiteral("short_explanation"));
    const bool hasPrimaryTranslation =
        !Utility::normalizeDisplayText(objectiveArabic).isEmpty()
        || !Utility::normalizeDisplayText(descriptionArabic).isEmpty();

    QuestExplanationGrounding::ValidationResult resolvedGrounding =
        QuestExplanationGrounding::validateAndBuild(groundedRequest,
                                                   titleArabic,
                                                   objectiveArabic,
                                                   locationArabic,
                                                   descriptionArabic,
                                                   shortExplanationArabic,
                                                   batch.qualityTier);
    bool usedGroundedFallback = false;
    if (!resolvedGrounding.valid)
    {
        const QuestExplanationGrounding::ValidationResult fallback =
            QuestExplanationGrounding::buildGroundedFallback(groundedRequest,
                                                             titleArabic,
                                                             objectiveArabic,
                                                             locationArabic,
                                                             descriptionArabic);
        if (!fallback.valid)
        {
            const QString domainFailure = hasPrimaryTranslation
                ? QStringLiteral("grounding_failed")
                : QStringLiteral("translation_failed");
            const QString detail = resolvedGrounding.rejectionReason.trimmed().isEmpty()
                ? fallback.rejectionReason.trimmed()
                : resolvedGrounding.rejectionReason.trimmed();
            failTranslationBatch(questRequestId,
                                 QStringLiteral("%1:%2")
                                     .arg(domainFailure,
                                          detail.isEmpty() ? QStringLiteral("quest_help_result_unusable")
                                                           : detail));
            return;
        }
        resolvedGrounding = fallback;
        usedGroundedFallback = true;
    }

    QuestHelpResult result = batch.visionResult;
    result.success = true;
    result.failureReason = QuestHelpFailureReason::None;
    result.error.clear();
    result.usedGroundedFallback = usedGroundedFallback;
    result.selectedQuestTitle = groundedRequest.questTitle;
    result.selectedLocation = groundedRequest.locationText;
    result.selectedObjective = groundedRequest.objectiveText;
    result.selectedDescription = groundedRequest.descriptionText;
    result.questTitle = groundedRequest.questTitle;
    result.objectiveText = groundedRequest.objectiveText;
    result.locationText = groundedRequest.locationText;
    result.descriptionText = groundedRequest.descriptionText;
    result.questStableSignature = questStableSignature(result.gameId,
                                                       result.selectedQuestTitle,
                                                       result.selectedObjective,
                                                       result.selectedLocation,
                                                       result.selectedDescription);
    result.questSignature = questSemanticSignature(result.gameId,
                                                   result.selectedQuestTitle,
                                                   result.selectedObjective,
                                                   result.selectedLocation,
                                                   result.selectedDescription);
    result.qualityTier = resolvedGrounding.explanation.qualityTier;
    result.questTitleArabic = resolvedGrounding.explanation.questTitleArabic;
    result.currentObjectiveArabic = resolvedGrounding.explanation.currentObjectiveArabic;
    result.shortExplanationArabic = resolvedGrounding.explanation.shortExplanationArabic;
    result.briefContextArabic = resolvedGrounding.explanation.briefContextArabic;
    result.nextStepArabic = resolvedGrounding.explanation.nextStepArabic;
    result.locationArabic = resolvedGrounding.explanation.locationArabic;
    result.descriptionArabic = resolvedGrounding.explanation.descriptionArabic;
    result.explanationText = resolvedGrounding.explanation.renderedText;
    result.confidence = explanationConfidenceForGrounding(resolvedGrounding);
    result.explanationConfidence = result.confidence;
    result.explanationQualitySignals = resolvedGrounding.qualitySignals;

    bool usedFallbackBody = false;
    QString renderabilityFailure;
    if (!ensureRenderableResult(groundedRequest, &result, &usedFallbackBody, &renderabilityFailure))
    {
        failTranslationBatch(questRequestId,
                             QStringLiteral("renderability_failed:%1")
                                 .arg(renderabilityFailure.trimmed().isEmpty()
                                          ? QStringLiteral("quest_help_result_not_renderable")
                                          : renderabilityFailure.trimmed()));
        return;
    }
    if (usedFallbackBody)
    {
        result.structuredFailureReason = QStringLiteral("fallback_body_used");
    }
    result.resultMode = resultModeForExplanation(result);

    m_pendingTranslationBatches.remove(questRequestId);

    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("quest_fields_translated component='QuestHelpClient' requestId='%1' gameId='%2' path='main_translation_pipeline' title_original='%3' objective_original='%4' description_original='%5' title_translated='%6' objective_translated='%7' description_translated='%8' short_explanation='%9'")
                .arg(batch.request.requestId,
                     batch.request.gameId,
                     diagnosticPreview(result.questTitle),
                     diagnosticPreview(result.objectiveText),
                     diagnosticPreview(result.descriptionText),
                     diagnosticPreview(result.questTitleArabic),
                     diagnosticPreview(result.currentObjectiveArabic),
                     diagnosticPreview(result.descriptionArabic),
                     diagnosticPreview(result.shortExplanationArabic)));

    transitionRequestState(batch.request.requestId,
                           QuestHelpFlowState::DisplayingResult,
                           QStringLiteral("explanation_ready"),
                           QStringLiteral("main_translation_pipeline"),
                           batch.request.cacheKey,
                           batch.request.gameId,
                           batch.request.extractionMode);

    m_busy = false;
    emit questHelpGenerated(result);
    processNext();
}

QString QuestHelpClient::extractText(const QJsonObject &root, QString *errorMessage, QString *statusDetail) const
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
        if (errorMessage != nullptr) *errorMessage = QStringLiteral("quest_help_response_not_completed");
        return {};
    }
    if (!directText.isEmpty()) return directText;
    if (!snippets.isEmpty()) return snippets.join(QLatin1Char('\n'));
    if (errorMessage != nullptr && !refusal.isEmpty()) *errorMessage = QStringLiteral("model_refusal");
    return {};
}

QString QuestHelpClient::normalizedJsonText(QString text) const
{
    return normalizeJsonStages(text).finalText.trimmed();
}

bool QuestHelpClient::isAnchorEchoValid(const QString &expected, const QString &echo) const
{
    const QString normalizedExpected = Utility::normalizeComparableText(expected);
    const QString normalizedEcho = Utility::normalizeComparableText(echo);
    if (normalizedExpected.isEmpty()) return normalizedEcho.isEmpty();
    if (normalizedEcho.isEmpty()) return false;
    return QuestObjectiveExtractor::looksEquivalent(normalizedExpected, normalizedEcho);
}

QString QuestHelpClient::normalizedModel() const
{
    return activeOpenAiTextModelOrDesired();
}

void QuestHelpClient::transitionRequestState(const QString &requestId,
                                             const QuestHelpFlowState state,
                                             const QString &event,
                                             const QString &reason,
                                             const QString &cacheKey,
                                             const QString &gameId,
                                             const QString &layout) const
{
    const QString normalizedRequestId = requestId.trimmed();
    if (!normalizedRequestId.isEmpty())
    {
        m_requestStates.insert(normalizedRequestId, state);
    }

    const QString message =
        QStringLiteral("%1 component='QuestHelpClient' requestId='%2' gameId='%3' state='%4' layout='%5' cacheKey='%6' reason='%7'")
            .arg(event.trimmed().isEmpty() ? QStringLiteral("state_transition") : event.trimmed(),
                 normalizedRequestId,
                 gameId.trimmed(),
                 questHelpFlowStateName(state),
                 layout.trimmed(),
                 cacheKey.trimmed(),
                 reason.trimmed());
    if (state == QuestHelpFlowState::OcrRejected || state == QuestHelpFlowState::ExplanationFailed)
    {
        logWarning(QStringLiteral("QuestHelp"), message);
    }
    else
    {
        logInfo(QStringLiteral("QuestHelp"), message);
    }
}
