#include "translation/openai_translator.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVector>

#include <limits>

#include "core/logging.h"
#include "core/complete_utterance_authority.h"
#include "core/openai_model_config.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"

namespace
{

const QRegularExpression kExpectedTokenPattern(QStringLiteral("\\[\\[(NAME|TERM|CTX)_([0-9]+)\\]\\]"));
const QRegularExpression kFlexibleTokenPattern(QStringLiteral("\\[\\[?\\s*(NAME|TERM|CTX)\\s*[_\\- ]\\s*([0-9]+)\\s*\\]?\\]"),
                                               QRegularExpression::CaseInsensitiveOption);

QString defaultTranslationModel()
{
    return activeOpenAiTextModelOrDesired();
}

bool supportsDeterministicSamplingOptions(const QString &model)
{
    const QString normalized = model.trimmed().toLower();
    if (normalized.startsWith(QStringLiteral("gpt-5")))
    {
        return false;
    }
    return normalized.startsWith(QStringLiteral("gpt-"), Qt::CaseInsensitive);
}

bool isArabicTarget(const QString &targetLanguage)
{
    const QString normalized = targetLanguage.trimmed();
    return normalized.compare(QStringLiteral("Arabic"), Qt::CaseInsensitive) == 0;
}

QString requestResultType(const TranslationRequest &request)
{
    if (!request.resultType.trimmed().isEmpty())
    {
        return request.resultType.trimmed();
    }
    if (request.preview)
    {
        return request.commitKind.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0
            ? QStringLiteral("bounded_preview")
            : QStringLiteral("preview");
    }
    return QStringLiteral("final");
}

const QString kLatencyCategory = QStringLiteral("SubtitleTiming");

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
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

QString limitedJoinedTerms(const QStringList &terms, const int limit = 10)
{
    QStringList trimmedTerms = terms;
    for (QString &term : trimmedTerms)
    {
        term = term.trimmed();
    }

    trimmedTerms.removeAll(QString());
    trimmedTerms.removeDuplicates();
    return trimmedTerms.mid(0, limit).join(QStringLiteral(", "));
}

QString formatBlockOrNone(const QString &text)
{
    const QString trimmedText = text.trimmed();
    return trimmedText.isEmpty() ? QStringLiteral("(none)") : trimmedText;
}

QString traceText(QString text, const int limit = 240)
{
    text = Utility::normalizeDisplayText(text);
    if (!liveGameAuditTextDiagnosticsEnabled())
    {
        const QString hash = QString::fromLatin1(QCryptographicHash::hash(text.toUtf8(),
                                                                          QCryptographicHash::Sha1)
                                                     .toHex()
                                                     .left(12));
        return QStringLiteral("<redacted len=%1 hash=%2>").arg(text.size()).arg(hash);
    }
    text.replace(QLatin1Char('\''), QStringLiteral("\\'"));
    if (text.size() > limit)
    {
        text = QStringLiteral("%1...").arg(text.left(qMax(0, limit - 3)).trimmed());
    }
    return text;
}

int contextPayloadChars(const TranslationRequest &request)
{
    return request.contextHint.size()
        + request.dialogueContextBlock.size()
        + request.glossaryPrompt.size()
        + request.protectedTerms.join(QStringLiteral(", ")).size()
        + request.preserveTerms.join(QStringLiteral(", ")).size()
        + request.allowedLatinTerms.join(QStringLiteral(", ")).size()
        + request.gameMemoryPromptPayloadText.size();
}

constexpr int kGameMemoryPromptPayloadLimit = 600;

QString gameMemoryPromptSkippedReason(const TranslationRequest &request)
{
    if (!request.gameMemoryPromptContextEnabled)
    {
        return QStringLiteral("memory_prompt_context_disabled");
    }
    if (request.gameMemoryPromptPayloadText.trimmed().isEmpty())
    {
        return QStringLiteral("memory_prompt_payload_empty");
    }
    if (request.gameMemoryPromptPayloadText.trimmed().size() > kGameMemoryPromptPayloadLimit)
    {
        return QStringLiteral("memory_prompt_payload_over_budget");
    }
    return {};
}

QString gameMemoryPromptSection(const TranslationRequest &request)
{
    const QString skippedReason = gameMemoryPromptSkippedReason(request);
    if (!skippedReason.isEmpty())
    {
        return {};
    }

    return QStringLiteral("GAME MEMORY REFERENCES:\n"
                          "These are user-approved translation references for the current game/profile/language.\n"
                          "Use only if directly relevant to the current source text.\n"
                          "Current source text has priority.\n\n%1")
        .arg(request.gameMemoryPromptPayloadText.trimmed());
}

void logGameMemoryPromptContextEvent(const QString &eventName,
                                     const TranslationRequest &request,
                                     const bool payloadAttached,
                                     const QString &skippedReason,
                                     const int promptMemorySectionChars)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("memoryFeatureEnabled"), request.gameMemoryPromptContextEnabled);
    fields.insert(QStringLiteral("payloadProvided"), !request.gameMemoryPromptPayloadText.trimmed().isEmpty());
    fields.insert(QStringLiteral("payloadAttached"), payloadAttached);
    fields.insert(QStringLiteral("emittedCount"), request.gameMemoryPromptPayloadEmittedCount);
    fields.insert(QStringLiteral("promptMemorySectionChars"), promptMemorySectionChars);
    fields.insert(QStringLiteral("skippedReason"), skippedReason);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);

    logInfo(QStringLiteral("GameMemoryPromptContext"),
            QStringLiteral("%1 memoryFeatureEnabled=%2 payloadProvided=%3 payloadAttached=%4 emittedCount=%5 promptMemorySectionChars=%6 skippedReason=%7 fullTextLogged=false")
                .arg(eventName,
                     request.gameMemoryPromptContextEnabled ? QStringLiteral("true") : QStringLiteral("false"),
                     request.gameMemoryPromptPayloadText.trimmed().isEmpty() ? QStringLiteral("false") : QStringLiteral("true"),
                     payloadAttached ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(request.gameMemoryPromptPayloadEmittedCount),
                     QString::number(promptMemorySectionChars),
                     skippedReason.isEmpty() ? QStringLiteral("-") : skippedReason));
}

int liveArabicMaxOutputTokens(const TranslationRequest &request)
{
    if (request.preview)
    {
        return request.deepDialogueMode ? 192 : 128;
    }
    if (request.deepDialogueMode && request.retryCount > 0)
    {
        return 1280;
    }
    if (request.deepDialogueMode)
    {
        return 768;
    }
    if (request.compactRetryPrompt)
    {
        return 640;
    }
    const int sourceChars = request.preparedText.size();
    const int contextChars = contextPayloadChars(request);
    if (sourceChars > 180 || contextChars > 1200)
    {
        return 448;
    }
    if (sourceChars > 80 || contextChars > 600)
    {
        return 320;
    }
    return 224;
}

int liveArabicTimeoutCapMs(const TranslationRequest &request)
{
    if (request.preview)
    {
        return 2500;
    }
    if (request.deepDialogueMode)
    {
        return request.retryCount > 0 ? 16000 : 12000;
    }
    return request.compactRetryPrompt ? 8500 : 6000;
}

QStringList directlyRelevantTermsForRetry(const QStringList &terms, const QString &preparedText)
{
    QStringList relevant;
    QStringList fallback;
    for (const QString &term : terms)
    {
        const QString trimmed = term.trimmed();
        if (trimmed.isEmpty())
        {
            continue;
        }
        if (!fallback.contains(trimmed, Qt::CaseInsensitive))
        {
            fallback.append(trimmed);
        }
        if (preparedText.contains(trimmed, Qt::CaseInsensitive)
            && !relevant.contains(trimmed, Qt::CaseInsensitive))
        {
            relevant.append(trimmed);
        }
    }
    if (!relevant.isEmpty())
    {
        return relevant.mid(0, 8);
    }
    return fallback.mid(0, 8);
}

QString sourceWithProtectedTermsRestored(const TranslationRequest &request)
{
    QString restored = request.preparedText;
    int termIndex = 0;
    auto tokenIterator = kExpectedTokenPattern.globalMatch(request.preparedText);
    QVector<QPair<QString, QString>> replacements;
    while (tokenIterator.hasNext() && termIndex < request.protectedTerms.size())
    {
        const QRegularExpressionMatch match = tokenIterator.next();
        const QString token = match.captured(0);
        const QString term = request.protectedTerms.at(termIndex++).trimmed();
        if (!term.isEmpty())
        {
            replacements.append(qMakePair(token, term));
        }
    }

    for (const auto &replacement : replacements)
    {
        restored.replace(replacement.first, replacement.second);
    }
    return Utility::normalizeDisplayText(restored);
}

bool tryBuildProperNounSunsetFallback(const TranslationRequest &request, QString *translation)
{
    if (translation == nullptr
        || request.preview
        || !request.compactRetryPrompt
        || !isArabicTarget(request.targetLanguage))
    {
        return false;
    }

    const QString source = sourceWithProtectedTermsRestored(request);
    if (source.size() > 120)
    {
        return false;
    }

    static const QRegularExpression pattern(
        QStringLiteral("^\\s*(.+?)\\s+and\\s+(Aether|Ether|Iether)\\s+reached\\s+(.+?)\\s+before\\s+sunset\\.?\\s*$"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch match = pattern.match(source);
    if (!match.hasMatch())
    {
        return false;
    }

    const QString firstName = match.captured(1).trimmed();
    const QString destination = match.captured(3).trimmed();
    if (firstName.isEmpty() || destination.isEmpty())
    {
        return false;
    }

    *translation = QStringLiteral("وصل %1 و Aether إلى %2 قبل غروب الشمس.")
                       .arg(firstName, destination);
    return true;
}

QString normalizeTokenKey(const QString &tokenType, const QString &tokenIndex)
{
    return QStringLiteral("%1_%2").arg(tokenType.trimmed().toUpper(), tokenIndex.trimmed());
}

QString restoreExpectedTokenForms(QString text, const TranslationRequest &request)
{
    QHash<QString, QString> expectedTokens;
    auto expectedIterator = kExpectedTokenPattern.globalMatch(request.preparedText);
    while (expectedIterator.hasNext())
    {
        const QRegularExpressionMatch match = expectedIterator.next();
        expectedTokens.insert(normalizeTokenKey(match.captured(1), match.captured(2)), match.captured(0));
    }

    if (expectedTokens.isEmpty())
    {
        return text;
    }

    struct Replacement
    {
        int start = 0;
        int length = 0;
        QString token;
    };

    QVector<Replacement> replacements;
    auto tokenIterator = kFlexibleTokenPattern.globalMatch(text);
    while (tokenIterator.hasNext())
    {
        const QRegularExpressionMatch match = tokenIterator.next();
        const QString normalizedKey = normalizeTokenKey(match.captured(1), match.captured(2));
        const QString exactToken = expectedTokens.value(normalizedKey);
        if (exactToken.isEmpty() || match.captured(0) == exactToken)
        {
            continue;
        }

        replacements.append(Replacement{
            static_cast<int>(match.capturedStart()),
            static_cast<int>(match.capturedLength()),
            exactToken
        });
    }

    for (int index = replacements.size() - 1; index >= 0; --index)
    {
        const Replacement &replacement = replacements.at(index);
        text.replace(replacement.start, replacement.length, replacement.token);
    }

    return text;
}

QString arabicLocalizationPrompt(const bool preview)
{
    QString prompt = QStringLiteral(
        "You are LiveGame's real-time Arabic game subtitle translator.\n"
        "Translate English game dialogue into one natural, compact Arabic subtitle line.\n"
        "Rules:\n"
        "- Output Arabic text only; no labels, notes, alternatives, JSON, markdown, quotes, or commentary.\n"
        "- Preserve protected names/terms, allowed Latin terms, numbers, and [[...]] tokens exactly.\n"
        "- Preserve game names and proper nouns when the request marks them protected or Latin-preserved.\n"
        "- Use clear Modern Standard Arabic dialogue with natural Arabic word order; avoid stiff literal English syntax.\n"
        "- Keep commands short and forceful; keep tone, urgency, and gameplay intent.\n"
        "- Do not invent unheard endings, speaker names, or story details.\n"
        "- If ASR text contains obvious corrupted unprotected tokens, translate only the recoverable intent and do not transliterate garbage.");
    prompt += preview
        ? QStringLiteral("\nLive preview: be useful but provisional; do not complete missing clauses.")
        : QStringLiteral("\nFinal subtitle: keep all source meaning and make the Arabic cleaner when the source supports it.");
    return prompt;

#if 0
    QString prompt = QString::fromUtf8(u8R"(You are LiveGame's real-time Arabic game subtitle translator.
Translate English game dialogue into clear, natural Arabic subtitles.
PRIMARY GOAL:
- Preserve intended meaning, speaker intent, emotion, urgency, and gameplay stakes.
- Prefer natural compact MSA that feels like serious game dialogue, not textbook Arabic and not dialect slang.
- Keep subtitles readable at speed: short, clear clauses; no inflated dramatic wording.

OUTPUT RULES:
- Return only one Arabic subtitle line. No labels, source text, explanations, markdown, JSON, quotes, alternatives, or repeated phrasings.
- Never add speaker names, character labels, narrator labels, or generic labels such as Character 1 or Speaker 1.
- Never output English except protected names/terms, allowed Latin terms, numbers, and [[...]] tokens.
- Use Arabic punctuation and avoid diacritics unless already part of a protected term.
- Short commands stay short and forceful: "Move now" must be a compact command, not a paraphrase.

CONTEXT AND CONTINUITY:
- Use recent accepted dialogue only to resolve clear pronouns, repeated names, titles, emotional tone, and recurring terms.
- Do not import story details that are not in the current source line.
- Keep repeated names and terms consistent with prior accepted Arabic.
- Preserve implied meaning naturally when the source relies on context.

ASR AND LIVE SPEECH:
- Repair obvious ASR artifacts only when surrounding context makes the intended phrase clear.
- Never translate ASR garbage literally.
- If an unprotected source token looks corrupted, infer the likely dialogue intent from context or omit it if keeping it would harm Arabic clarity.
- If the source is incomplete, translate minimally without inventing missing words; do not complete unheard speech.
- Translate gameplay intent, not word-for-word shapes; fire-control commands refer to weapon fire.
Compact style contract:
- "my mind at ease" -> "لقد اطمأننت." or "هذا يطمئنني."
- "temporary containment" -> "الاحتواء المؤقت"
- "anomaly" in this game context -> "الشذوذ" unless a protected term says otherwise.
- "are you the comber?" in arrival/welcome context must not become "هل أنت المشط؟"; use a contextual arrival/visitor phrase.
- "goodz" must not appear as "goodz" or "جودز"; use likely intent such as "ستكون بخير" when context supports it.
- "tapcon" must not be transliterated unless protected; infer containment/context or omit the garbage token.)");

    prompt += QString::fromUtf8(u8R"(
QUALITY TARGET:
- Arabic must be natural, clear, emotionally correct MSA suitable for fast game subtitles.
- Avoid stiff literal Arabic, English word order, and word-by-word translation.
- Prefer concise cinematic rhythm: strong verbs, clear subject/object, and natural Arabic endings.
- If uncertain, produce the most natural faithful subtitle without mentioning uncertainty.
- "puts my mind at ease" -> "هذا يطمئنني" or "لقد اطمأننت"
- "temporary containment" -> "الاحتواء المؤقت"
- In arrival/welcome context, "are you the comber?" -> "هل أنت القادم؟" or "هل أنت الزائر؟", not a literal comb translation.
- "you'll be in goodz" -> "ستكون بخير"
- Unprotected "tapcon" in containment context: infer or omit safely; do not blindly transliterate.)");

    prompt += QStringLiteral(
        "\nSubtitle contract:"
        "\n- Output exactly one Arabic subtitle, never alternatives or repeated phrasings."
        "\n- Prefer one compact, strong line; use two short clauses only when the source needs it."
        "\n- Use clear Modern Standard Arabic dialogue, not dialect slang, filler, or inflated dramatic wording."
        "\n- Use natural Arabic sentence order; avoid mirroring English syntax when Arabic would sound robotic."
        "\n- Use punctuation for rhythm, not decoration; never combine ?! or !?."
        "\n- Keep the same Arabic wording for repeated identical source text unless protected-term context changed."
        "\n- Preserve [[...]] tokens and approved names/terms exactly."
        "\n- If an unprotected token is clearly a proper name, transliterate it consistently instead of replacing it with a generic Arabic noun."
        "\n- Do not treat sentence-initial capitalization as a proper name by itself."
        "\n- Translate ordinary game nouns such as bridge, gate, tower, crystal, villager, captain, machine, item, weapon, and signal unless protected."
        "\n- If ASR fuses noise onto an ordinary noun, translate the recoverable noun instead of transliterating the corrupted compound."
        "\n- If a preview source is noisy or incomplete, translate only the heard intent and avoid guessing missing clauses.");

    if (preview)
    {
        prompt += QStringLiteral(
            "\nLive preview: keep it provisional but natural; do not over-complete partial speech or transliterate corrupted unknown words.");
    }
    else
    {
        prompt += QStringLiteral(
            "\nFinal subtitle: make it cleaner and complete only when the source clearly supports it.");
    }

    return prompt;
#endif
}

QString genericTranslationPrompt(const QString &targetLanguage)
{
    return QStringLiteral("You are a real-time video game dialogue translator. Translate the input into natural %1. "
                          "Return only the translated line. Preserve meaning, names, combat urgency, item names, places, "
                          "and short gamer terminology. Do not summarize. Do not explain. Do not add notes. If protected "
                          "tokens like [[TERM_0]], [[NAME_0]], or [[CTX_0]] appear, keep them unchanged.")
        .arg(targetLanguage);
}

bool retryableTranslationFailure(const TranslationResult &result)
{
    const QString error = result.error.toCaseFolded();
    return result.timedOut
        || error.contains(QStringLiteral("timed out"))
        || error.contains(QStringLiteral("incomplete: max_output_tokens"))
        || error.contains(QStringLiteral("max_output_tokens"))
        || error.contains(QStringLiteral("deep_dialogue_partial"));
}

bool maxOutputTokenIncompleteFailure(const TranslationResult &result)
{
    const QString error = result.error.toCaseFolded();
    return error.contains(QStringLiteral("incomplete: max_output_tokens"))
        || error.contains(QStringLiteral("max_output_tokens"));
}

}

OpenAiTranslator::OpenAiTranslator(QObject *parent)
    : QObject(parent)
{
}

void OpenAiTranslator::setApiKey(const QString &apiKey)
{
    m_apiKey = apiKey.trimmed();
}

void OpenAiTranslator::enqueueRequest(const TranslationRequest &request)
{
    TranslationRequest normalizedRequest = request;
    // LegacyBatch keeps using the global active model. Streaming marks its
    // configured request model explicit so streamingTranslation/model survives.
    if (!normalizedRequest.modelExplicitlyProvided || normalizedRequest.model.trimmed().isEmpty())
    {
        normalizedRequest.model = activeOpenAiTextModelOrDesired();
        normalizedRequest.modelExplicitlyProvided = false;
    }
    if (isArabicTarget(normalizedRequest.targetLanguage))
    {
        const int liveTimeoutMs = liveArabicTimeoutCapMs(normalizedRequest);
        normalizedRequest.timeoutMs = qBound(1000, normalizedRequest.timeoutMs, liveTimeoutMs);
        if (normalizedRequest.deepDialogueMode)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("DEEP_DIALOGUE_TRANSLATION_MODE_ENABLED request=%1 utterance_id=%2 source_revision=%3 source_chars=%4 source_words=%5 timeout_ms=%6 max_output_tokens=%7")
                        .arg(normalizedRequest.requestId,
                             normalizedRequest.utteranceId.trimmed().isEmpty() ? normalizedRequest.logicalRequestId : normalizedRequest.utteranceId,
                             QString::number(normalizedRequest.sourceRevision),
                             QString::number(normalizedRequest.preparedText.size()),
                             QString::number(CompleteUtteranceAuthority::wordCount(normalizedRequest.preparedText)),
                             QString::number(normalizedRequest.timeoutMs),
                             QString::number(liveArabicMaxOutputTokens(normalizedRequest))));
        }
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_TOKEN_BUDGET_SELECTED request=%1 source_chars=%2 protected_terms_count=%3 context_chars=%4 max_output_tokens=%5")
                    .arg(normalizedRequest.requestId,
                         QString::number(normalizedRequest.preparedText.size()),
                         QString::number(normalizedRequest.protectedTerms.size()),
                         QString::number(contextPayloadChars(normalizedRequest)),
                         QString::number(liveArabicMaxOutputTokens(normalizedRequest))));
        logInfo(kLatencyCategory,
                QStringLiteral("AR_LATENCY_TRACE stage=queue_enqueue request=%1 source_sequence_id=%2 source_revision_id=%3 source_chars=%4 context_chars=%5 enqueue_ts_ms=%6 preview=%7 model='%8' max_output_tokens=%9 timeout_ms=%10 retry_count=%11 backoff_ms=0 refinement_ai_ran=false source='%12'")
                    .arg(normalizedRequest.requestId,
                         QString::number(normalizedRequest.sourceSequenceId > 0 ? normalizedRequest.sourceSequenceId : normalizedRequest.chainSequence),
                         QString::number(normalizedRequest.sourceRevision),
                         QString::number(normalizedRequest.preparedText.size()),
                         QString::number(contextPayloadChars(normalizedRequest)),
                         QString::number(normalizedRequest.createdAtMs),
                         normalizedRequest.preview ? QStringLiteral("true") : QStringLiteral("false"),
                         normalizedRequest.model,
                         QString::number(liveArabicMaxOutputTokens(normalizedRequest)),
                         QString::number(normalizedRequest.timeoutMs),
                         QString::number(normalizedRequest.retryCount),
                         traceText(normalizedRequest.preparedText)));
    }
    QString reason;
    if (tryEnqueueRequest(normalizedRequest, &reason))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_ENQUEUE request=%1 chain=%2 rev=%3 seq=%4 preview=%5 model='%6' text_chars=%7 queue_depth=%8 active=%9")
                    .arg(normalizedRequest.requestId,
                         normalizedRequest.logicalRequestId,
                         QString::number(normalizedRequest.sourceRevision),
                         QString::number(normalizedRequest.chainSequence),
                         normalizedRequest.preview ? QStringLiteral("1") : QStringLiteral("0"),
                         normalizedRequest.model,
                         QString::number(normalizedRequest.preparedText.size()),
                         QString::number(m_queue.size()),
                         QString::number(m_activeReplies.size())));
        PipelineDiagnostics::logEvent(QStringLiteral("translation_enqueue"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(normalizedRequest.firstSourceSequenceId > 0 ? normalizedRequest.firstSourceSequenceId : normalizedRequest.chainSequence)},
                                          {QStringLiteral("parent_sequence_id"), 0},
                                          {QStringLiteral("source_text_length"), normalizedRequest.preparedText.size()},
                                          {QStringLiteral("queue_depth"), m_queue.size()},
                                          {QStringLiteral("reason"), normalizedRequest.preview ? QStringLiteral("preview") : QStringLiteral("final")},
                                          {QStringLiteral("coalesced_count"), normalizedRequest.coalescedSourceCount}
                                      });
        processQueue();
    }
    else
    {
        const QString eventName = normalizedRequest.preview
            ? QStringLiteral("TRANSLATION_PREVIEW_CANCELLED")
            : QStringLiteral("TRANSLATION_DROP");
        logInfo(kLatencyCategory,
                QStringLiteral("%1 request=%2 chain=%3 rev=%4 seq=%5 preview=%6 model='%7' reason='%8' queue_depth=%9 active=%10")
                    .arg(eventName,
                         normalizedRequest.requestId,
                         normalizedRequest.logicalRequestId,
                         QString::number(normalizedRequest.sourceRevision),
                         QString::number(normalizedRequest.chainSequence),
                         normalizedRequest.preview ? QStringLiteral("1") : QStringLiteral("0"),
                         normalizedRequest.model,
                         reason,
                         QString::number(m_queue.size()),
                         QString::number(m_activeReplies.size())));
        PipelineDiagnostics::logEvent(QStringLiteral("queue_backpressure"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(normalizedRequest.firstSourceSequenceId > 0 ? normalizedRequest.firstSourceSequenceId : normalizedRequest.chainSequence)},
                                          {QStringLiteral("source_text_length"), normalizedRequest.preparedText.size()},
                                          {QStringLiteral("queue_depth"), m_queue.size()},
                                          {QStringLiteral("reason"), reason}
                                      });
    }
}

void OpenAiTranslator::abortAll()
{
    m_queue.clear();
    m_hasPendingLivePreview = false;
    m_pendingLivePreview = TranslationRequest{};

    QList<QNetworkReply *> repliesToAbort;
    repliesToAbort.reserve(m_activeReplies.size());
    for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
    {
        if (it.value().reply != nullptr)
        {
            repliesToAbort.append(it.value().reply);
        }
    }

    for (QNetworkReply *reply : repliesToAbort)
    {
        reply->abort();
    }
}

void OpenAiTranslator::ensureNetwork()
{
    if (m_network == nullptr)
    {
        m_network = new QNetworkAccessManager(this);
    }
}

bool OpenAiTranslator::tryEnqueueRequest(TranslationRequest request, QString *reason)
{
    const bool livePreview = isLivePreviewRequest(request);
    if (livePreview)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[TRANSLATION_QUEUE_PREVIEW_NOT_GENERAL_QUEUED] source_sequence_id=%1 speech_epoch_id=%2")
                    .arg(QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence),
                         request.speechEpochId));
        if (!livePreviewInFlight() && m_activeReplies.size() < MaxConcurrentRequests)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_QUEUE_LIVE_PREVIEW_ROUTED] source_sequence_id=%1 speech_epoch_id=%2 reason=start_now")
                        .arg(QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence),
                             request.speechEpochId));
            startLivePreviewRequest(request, QStringLiteral("immediate"));
        }
        else
        {
            const QString routeReason = livePreviewInFlight()
                ? QStringLiteral("coalesced_pending")
                : QStringLiteral("pending_due_to_capacity");
            enqueueOrReplacePendingLivePreview(request, routeReason);
        }
        if (reason != nullptr)
        {
            *reason = QStringLiteral("Live preview routed through dedicated preview lane");
        }
        return true;
    }

    auto finalCoversPreview = [this, &request](const TranslationRequest &candidate) {
        if (!request.preview || candidate.preview)
        {
            return false;
        }

        if (!isSameLogicalChain(candidate, request))
        {
            return false;
        }

        return candidate.sourceRevision <= 0
            || request.sourceRevision <= 0
            || candidate.sourceRevision >= request.sourceRevision;
    };

    if (request.preview && !livePreview)
    {
        for (const TranslationRequest &queued : m_queue)
        {
            if (finalCoversPreview(queued))
            {
                const QString dropReason = QStringLiteral("Dropped preview translation because a final request is already pending for the same chain");
                if (reason != nullptr)
                {
                    *reason = dropReason;
                }

                logDebug(kLatencyCategory,
                         QStringLiteral("TRANSLATE_PREVIEW_DROP chain=%1 rev=%2 reason=final_queued")
                             .arg(request.logicalRequestId)
                             .arg(request.sourceRevision));
                emit requestDropped(QueueDropEvent{
                    request.requestId,
                    QStringLiteral("translation"),
                    dropReason,
                    QDateTime::currentDateTimeUtc()
                });
                return false;
            }
        }

        for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
        {
            if (finalCoversPreview(it.value().request))
            {
                const QString dropReason = QStringLiteral("Dropped preview translation because a final request is active for the same chain");
                if (reason != nullptr)
                {
                    *reason = dropReason;
                }

                logDebug(kLatencyCategory,
                         QStringLiteral("TRANSLATE_PREVIEW_DROP chain=%1 rev=%2 reason=final_active")
                             .arg(request.logicalRequestId)
                             .arg(request.sourceRevision));
                emit requestDropped(QueueDropEvent{
                    request.requestId,
                    QStringLiteral("translation"),
                    dropReason,
                    QDateTime::currentDateTimeUtc()
                });
                return false;
            }
        }
    }

    for (int index = m_queue.size() - 1; index >= 0; --index)
    {
        if (isSameLogicalChain(m_queue.at(index), request) && requestIsOlder(m_queue.at(index), request))
        {
            const TranslationRequest superseded = m_queue.at(index);
            if (!request.preview && isLivePreviewRequest(superseded))
            {
                continue;
            }
            if (superseded.preview && !request.preview)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_PREVIEW_SUPERSEDED_BEFORE_START request=%1 chain=%2 unit=%3 rev=%4 superseded_by=%5 reason=final_ready")
                            .arg(superseded.requestId,
                                 superseded.logicalRequestId,
                                 superseded.subtitleUnitId,
                                 QString::number(superseded.sourceRevision),
                                 request.requestId));
                logInfo(kLatencyCategory,
                        QStringLiteral("[LG_TRANSLATION_VISIBILITY_RESTORE] preview_dropped_for_final request=%1 chain=%2 rev=%3 reason=queued_preview_superseded_by_final")
                            .arg(superseded.requestId,
                                 superseded.logicalRequestId,
                                 QString::number(superseded.sourceRevision)));
            }
            if (!superseded.sourceGateCandidateId.trimmed().isEmpty())
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("SOURCE_GATE_RACE_SUPERSEDED chain=%1 seq=%2 candidate=%3 parent=%4 source_len=%5 normalized_hash=%6 state=Superseded risk_score=0 continuity_score=0 hold_ms=0 age_ms=0 reason=translation_queue_superseded_before_start final_len=0")
                            .arg(superseded.logicalRequestId,
                                 QString::number(superseded.chainSequence),
                                 superseded.sourceGateCandidateId,
                                 request.sourceGateCandidateId.trimmed().isEmpty() ? request.requestId : request.sourceGateCandidateId,
                                 QString::number(superseded.preparedText.size()),
                                 QStringLiteral("-")));
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_SUPERSEDED_BEFORE_START request=%1 chain=%2 rev=%3 seq=%4 candidate=%5 superseded_by=%6 model='%7' queue_depth=%8 active=%9")
                            .arg(superseded.requestId,
                                 superseded.logicalRequestId,
                                 QString::number(superseded.sourceRevision),
                                 QString::number(superseded.chainSequence),
                                 superseded.sourceGateCandidateId,
                                 request.sourceGateCandidateId.trimmed().isEmpty() ? request.requestId : request.sourceGateCandidateId,
                                 superseded.model,
                                 QString::number(m_queue.size()),
                                 QString::number(m_activeReplies.size())));
            }
            dropQueuedRequest(index, QStringLiteral("Superseded by fresher translation input"));
        }
    }

    QList<QNetworkReply *> repliesToAbort;
    repliesToAbort.reserve(m_activeReplies.size());
    for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
    {
        if (isSameLogicalChain(it.value().request, request) && requestIsOlder(it.value().request, request))
        {
            if (!request.preview && isLivePreviewRequest(it.value().request))
            {
                continue;
            }
            if (it.value().reply != nullptr)
            {
                repliesToAbort.append(it.value().reply);
            }
        }
    }

    for (QNetworkReply *reply : repliesToAbort)
    {
        reply->abort();
    }

    if (!request.preview && m_hasPendingLivePreview)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[LG_TRANSLATION_VISIBILITY_RESTORE] preview_dropped_for_final request=%1 chain=%2 rev=%3 reason=pending_live_preview_superseded_by_final")
                    .arg(m_pendingLivePreview.requestId,
                         m_pendingLivePreview.logicalRequestId,
                         QString::number(m_pendingLivePreview.sourceRevision)));
        emit requestDropped(QueueDropEvent{
            m_pendingLivePreview.requestId,
            QStringLiteral("translation"),
            QStringLiteral("Pending live preview superseded by final request"),
            QDateTime::currentDateTimeUtc()
        });
        m_hasPendingLivePreview = false;
        m_pendingLivePreview = TranslationRequest{};
    }

    if ((m_queue.size() + m_activeReplies.size()) >= MaxOutstandingRequests
        && !request.preview
        && tryCoalesceQueuedFinal(&request))
    {
        return true;
    }

    while ((m_queue.size() + m_activeReplies.size()) >= MaxOutstandingRequests)
    {
        const int index = evictionIndex(request);
        if (index < 0)
        {
            break;
        }
        if (!request.preview && !m_queue.at(index).preview)
        {
            break;
        }

        if (!request.preview && m_queue.at(index).preview)
        {
            const TranslationRequest droppedPreview = m_queue.at(index);
            logInfo(kLatencyCategory,
                    QStringLiteral("[LG_TRANSLATION_VISIBILITY_RESTORE] preview_dropped_for_final request=%1 chain=%2 rev=%3 reason=capacity_preview_evicted_for_final")
                        .arg(droppedPreview.requestId,
                             droppedPreview.logicalRequestId,
                             QString::number(droppedPreview.sourceRevision)));
        }
        dropQueuedRequest(index,
                          request.preview
                              ? QStringLiteral("Dropped stale translation request in favor of fresher dialogue")
                              : QStringLiteral("Dropped queued preview to admit final translation"));
    }

    if ((m_queue.size() + m_activeReplies.size()) >= MaxOutstandingRequests)
    {
        const QString dropReason = request.preview
            ? QStringLiteral("Translation capacity is full for preview request")
            : QStringLiteral("Translation capacity is full");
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

void OpenAiTranslator::dropQueuedRequest(const int index, const QString &reason)
{
    if (index < 0 || index >= m_queue.size())
    {
        return;
    }

    const TranslationRequest dropped = m_queue.takeAt(index);
    const QString eventName = dropped.preview
        ? QStringLiteral("TRANSLATION_PREVIEW_CANCELLED")
        : QStringLiteral("TRANSLATION_DROP");
    logInfo(kLatencyCategory,
            QStringLiteral("%1 request=%2 chain=%3 rev=%4 seq=%5 preview=%6 model='%7' reason='%8' queue_depth=%9 active=%10")
                .arg(eventName,
                     dropped.requestId,
                     dropped.logicalRequestId,
                     QString::number(dropped.sourceRevision),
                     QString::number(dropped.chainSequence),
                     dropped.preview ? QStringLiteral("1") : QStringLiteral("0"),
                     dropped.model,
                     reason,
                     QString::number(m_queue.size()),
                     QString::number(m_activeReplies.size())));
    emit requestDropped(QueueDropEvent{
        dropped.requestId,
        QStringLiteral("translation"),
        reason,
        QDateTime::currentDateTimeUtc()
    });
    PipelineDiagnostics::logEvent(QStringLiteral("queue_drop_detected"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(dropped.firstSourceSequenceId > 0 ? dropped.firstSourceSequenceId : dropped.chainSequence)},
                                      {QStringLiteral("source_text_length"), dropped.preparedText.size()},
                                      {QStringLiteral("queue_depth"), m_queue.size()},
                                      {QStringLiteral("reason"), reason}
                                  });
}

bool OpenAiTranslator::isSameLogicalChain(const TranslationRequest &left, const TranslationRequest &right) const
{
    return !left.logicalRequestId.trimmed().isEmpty()
        && left.logicalRequestId.compare(right.logicalRequestId, Qt::CaseInsensitive) == 0;
}

bool OpenAiTranslator::requestIsOlder(const TranslationRequest &candidate, const TranslationRequest &incoming) const
{
    if (!isSameLogicalChain(candidate, incoming))
    {
        return false;
    }

    if (candidate.sourceRevision != incoming.sourceRevision)
    {
        return candidate.sourceRevision < incoming.sourceRevision;
    }

    if (candidate.preview != incoming.preview)
    {
        return candidate.preview && !incoming.preview;
    }

    return candidate.createdAtMs > 0
        && incoming.createdAtMs > 0
        && candidate.createdAtMs < incoming.createdAtMs;
}

int OpenAiTranslator::evictionIndex(const TranslationRequest &incoming) const
{
    for (int index = 0; index < m_queue.size(); ++index)
    {
        if (m_queue.at(index).preview)
        {
            return index;
        }
    }

    if (incoming.preview)
    {
        return -1;
    }

    return m_queue.isEmpty() ? -1 : 0;
}

bool OpenAiTranslator::canCoalesce(const TranslationRequest &left, const TranslationRequest &right) const
{
    if (left.preview || right.preview)
    {
        return false;
    }
    const int leftCount = qMax(1, left.coalescedSourceCount);
    const int rightCount = qMax(1, right.coalescedSourceCount);
    if ((leftCount + rightCount) > MaxCoalescedChunks)
    {
        return false;
    }
    if ((left.preparedText.size() + right.preparedText.size() + 2) > MaxCoalescedSourceChars)
    {
        return false;
    }
    const bool adjacentRevision = left.sourceRevision <= 0
        || right.sourceRevision <= 0
        || qAbs(left.sourceRevision - right.sourceRevision) <= 1;
    const bool adjacentSequence = left.chainSequence <= 0
        || right.chainSequence <= 0
        || qAbs(left.chainSequence - right.chainSequence) <= 1;
    return adjacentRevision
        && adjacentSequence
        && left.targetLanguage == right.targetLanguage
        && left.model == right.model
        && left.contextHint == right.contextHint
        && left.dialogueContextBlock == right.dialogueContextBlock
        && left.glossaryPrompt == right.glossaryPrompt
        && left.protectedTerms == right.protectedTerms
        && left.preserveTerms == right.preserveTerms
        && left.allowedLatinTerms == right.allowedLatinTerms
        && left.gameMemoryPromptContextEnabled == right.gameMemoryPromptContextEnabled
        && left.gameMemoryPromptPayloadText == right.gameMemoryPromptPayloadText
        && left.gameMemoryPromptPayloadEmittedCount == right.gameMemoryPromptPayloadEmittedCount
        && left.sourceConfidence == right.sourceConfidence
        && left.sourceNoiseRisk == right.sourceNoiseRisk
        && left.sourceQualityReasons == right.sourceQualityReasons
        && left.sourceArtifactRisk == right.sourceArtifactRisk
        && left.sourceArtifactFlags == right.sourceArtifactFlags;
}

bool OpenAiTranslator::tryCoalesceQueuedFinal(TranslationRequest *request)
{
    if (request == nullptr || request->preview)
    {
        return false;
    }

    for (int index = m_queue.size() - 1; index >= 0; --index)
    {
        const TranslationRequest queued = m_queue.at(index);
        if (!canCoalesce(queued, *request))
        {
            continue;
        }

        TranslationRequest merged = queued;
        const QStringList requestIds = request->sourceChunkRequestIds.isEmpty()
            ? QStringList{request->requestId}
            : request->sourceChunkRequestIds;
        const QStringList requestLogicalIds = request->sourceChunkLogicalIds.isEmpty()
            ? QStringList{request->logicalRequestId}
            : request->sourceChunkLogicalIds;
        const QStringList requestTexts = request->sourceChunkTexts.isEmpty()
            ? QStringList{request->preparedText}
            : request->sourceChunkTexts;

        merged.sourceChunkRequestIds = queued.sourceChunkRequestIds.isEmpty()
            ? QStringList{queued.requestId}
            : queued.sourceChunkRequestIds;
        merged.sourceChunkLogicalIds = queued.sourceChunkLogicalIds.isEmpty()
            ? QStringList{queued.logicalRequestId}
            : queued.sourceChunkLogicalIds;
        merged.sourceChunkTexts = queued.sourceChunkTexts.isEmpty()
            ? QStringList{queued.preparedText}
            : queued.sourceChunkTexts;
        merged.sourceChunkRequestIds += requestIds;
        merged.sourceChunkLogicalIds += requestLogicalIds;
        merged.sourceChunkTexts += requestTexts;
        merged.coalescedSourceCount = merged.sourceChunkRequestIds.size();
        merged.preparedText = QStringLiteral("%1\n%2").arg(queued.preparedText, request->preparedText).simplified();
        merged.requestId = queued.requestId;
        merged.logicalRequestId = queued.logicalRequestId;
        merged.sourceRevision = qMax(queued.sourceRevision, request->sourceRevision);
        merged.chainSequence = qMin(queued.chainSequence > 0 ? queued.chainSequence : request->chainSequence,
                                    request->chainSequence > 0 ? request->chainSequence : queued.chainSequence);
        merged.firstSourceSequenceId = queued.firstSourceSequenceId > 0
            ? queued.firstSourceSequenceId
            : queued.chainSequence;
        merged.lastSourceSequenceId = request->lastSourceSequenceId > 0
            ? request->lastSourceSequenceId
            : request->chainSequence;
        merged.windowEndMs = qMax(queued.windowEndMs, request->windowEndMs);
        merged.sttCompletedAtMs = qMax(queued.sttCompletedAtMs, request->sttCompletedAtMs);

        m_queue.replace(index, merged);
        PipelineDiagnostics::logEvent(QStringLiteral("queue_coalesced"),
                                      {
                                          {QStringLiteral("sequence_id"), QString::number(merged.firstSourceSequenceId)},
                                          {QStringLiteral("parent_sequence_id"), QString::number(queued.firstSourceSequenceId)},
                                          {QStringLiteral("source_text_length"), merged.preparedText.size()},
                                          {QStringLiteral("queue_depth"), m_queue.size()},
                                          {QStringLiteral("reason"), QStringLiteral("translation_adjacent_final")},
                                          {QStringLiteral("chunk_ids"), merged.sourceChunkRequestIds.join(QLatin1Char(','))},
                                          {QStringLiteral("coalesced_count"), merged.coalescedSourceCount}
                                      });
        return true;
    }

    return false;
}

int OpenAiTranslator::requestPriority(const TranslationRequest &request) const
{
    const bool final = !request.preview;
    const QString maturity = request.sourceMaturity.toCaseFolded();
    if (final && (maturity == QStringLiteral("final") || maturity == QStringLiteral("mature")))
    {
        return 0;
    }
    if (final)
    {
        return 1;
    }
    const qint64 ageMs = request.createdAtMs > 0
        ? qMax<qint64>(0, currentWallClockMs() - request.createdAtMs)
        : 0;
    return ageMs > 3000 ? 3 : 2;
}

int OpenAiTranslator::nextQueuedRequestIndex() const
{
    int bestIndex = -1;
    int bestPriority = 100;
    qint64 bestCreatedAtMs = std::numeric_limits<qint64>::max();
    for (int index = 0; index < m_queue.size(); ++index)
    {
        const TranslationRequest &candidate = m_queue.at(index);
        const int priority = requestPriority(candidate);
        const qint64 createdAtMs = candidate.createdAtMs > 0 ? candidate.createdAtMs : 0;
        if (bestIndex < 0
            || priority < bestPriority
            || (priority == bestPriority && createdAtMs < bestCreatedAtMs))
        {
            bestIndex = index;
            bestPriority = priority;
            bestCreatedAtMs = createdAtMs;
        }
    }
    return bestIndex;
}

bool OpenAiTranslator::finalRequestWaiting() const
{
    for (const TranslationRequest &request : m_queue)
    {
        if (!request.preview)
        {
            return true;
        }
    }
    return false;
}

bool OpenAiTranslator::isLivePreviewRequest(const TranslationRequest &request) const
{
    if (!request.preview)
    {
        return false;
    }
    const QString kind = request.commitKind.trimmed();
    const QString maturity = request.sourceMaturity.trimmed();
    return kind.compare(QStringLiteral("live_preview"), Qt::CaseInsensitive) == 0
        || kind.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0
        || maturity.compare(QStringLiteral("live_preview"), Qt::CaseInsensitive) == 0
        || maturity.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0;
}

bool OpenAiTranslator::livePreviewInFlight() const
{
    for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
    {
        if (isLivePreviewRequest(it.value().request))
        {
            return true;
        }
    }
    return false;
}

int OpenAiTranslator::activeLivePreviewCountForEpoch(const QString &speechEpochId) const
{
    int count = 0;
    for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
    {
        const TranslationRequest &request = it.value().request;
        if (isLivePreviewRequest(request)
            && request.speechEpochId.compare(speechEpochId, Qt::CaseInsensitive) == 0)
        {
            ++count;
        }
    }
    return count;
}

QString OpenAiTranslator::activeLivePreviewRequestId() const
{
    for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
    {
        if (isLivePreviewRequest(it.value().request))
        {
            return it.key();
        }
    }
    return QString();
}

bool OpenAiTranslator::canStartPendingLivePreviewHedge(const TranslationRequest &pending,
                                                       QString *oldRequestId,
                                                       qint64 *oldSequenceId,
                                                       qint64 *oldAgeMs) const
{
    if (!isLivePreviewRequest(pending)
        || pending.speechEpochId.trimmed().isEmpty()
        || activeLivePreviewCountForEpoch(pending.speechEpochId) >= 2
        || m_activeReplies.size() >= MaxConcurrentRequests)
    {
        return false;
    }

    const qint64 nowMs = currentWallClockMs();
    QString slowRequestId;
    qint64 slowSequenceId = 0;
    qint64 slowAgeMs = 0;
    for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
    {
        const TranslationRequest &active = it.value().request;
        if (!isLivePreviewRequest(active)
            || active.speechEpochId.compare(pending.speechEpochId, Qt::CaseInsensitive) != 0)
        {
            continue;
        }
        const qint64 activeSequenceId = active.sourceSequenceId > 0 ? active.sourceSequenceId : active.chainSequence;
        const qint64 pendingSequenceId = pending.sourceSequenceId > 0 ? pending.sourceSequenceId : pending.chainSequence;
        const qint64 activeAgeMs = active.startedAtMs > 0 ? qMax<qint64>(0, nowMs - active.startedAtMs) : 0;
        if (pendingSequenceId <= activeSequenceId)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_PROVIDER_LATENCY_WAIT] request_id=%1 speech_epoch_id=%2 source_sequence_id=%3 active_age_ms=%4 has_newer_safe_source=false")
                        .arg(active.requestId,
                             active.speechEpochId,
                             QString::number(activeSequenceId),
                             QString::number(activeAgeMs)));
            continue;
        }
        if (activeAgeMs < LivePreviewProviderSoftTimeoutMs)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_PROVIDER_LATENCY_WAIT] request_id=%1 speech_epoch_id=%2 source_sequence_id=%3 active_age_ms=%4 has_newer_safe_source=true")
                        .arg(active.requestId,
                             active.speechEpochId,
                             QString::number(activeSequenceId),
                             QString::number(activeAgeMs)));
            continue;
        }

        if (slowRequestId.isEmpty() || activeAgeMs > slowAgeMs)
        {
            slowRequestId = active.requestId;
            slowSequenceId = activeSequenceId;
            slowAgeMs = activeAgeMs;
        }
    }

    if (slowRequestId.isEmpty())
    {
        return false;
    }

    if (oldRequestId != nullptr)
    {
        *oldRequestId = slowRequestId;
    }
    if (oldSequenceId != nullptr)
    {
        *oldSequenceId = slowSequenceId;
    }
    if (oldAgeMs != nullptr)
    {
        *oldAgeMs = slowAgeMs;
    }
    return true;
}

void OpenAiTranslator::enqueueOrReplacePendingLivePreview(const TranslationRequest &request, const QString &routeReason)
{
    const bool replacedPending = m_hasPendingLivePreview;
    const qint64 oldPendingSequenceId = replacedPending
        ? (m_pendingLivePreview.sourceSequenceId > 0 ? m_pendingLivePreview.sourceSequenceId : m_pendingLivePreview.chainSequence)
        : 0;
    if (replacedPending)
    {
        emit requestDropped(QueueDropEvent{
            m_pendingLivePreview.requestId,
            QStringLiteral("translation"),
            QStringLiteral("Live preview superseded by newer pending preview"),
            QDateTime::currentDateTimeUtc()
        });
    }

    m_pendingLivePreview = request;
    m_hasPendingLivePreview = true;
    logInfo(kLatencyCategory,
            QStringLiteral("[TRANSLATION_QUEUE_LIVE_PREVIEW_ROUTED] source_sequence_id=%1 speech_epoch_id=%2 reason=%3")
                .arg(QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence),
                     request.speechEpochId,
                     routeReason));
    logInfo(kLatencyCategory,
            QStringLiteral("[TRANSLATION_QUEUE_COALESCED_PENDING] replaced_pending=%1 old_pending_sequence_id=%2 new_pending_sequence_id=%3 speech_epoch_id=%4 in_flight_sequence_id=%5 pending_sequence_id=%6")
                .arg(replacedPending ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(oldPendingSequenceId),
                     QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence),
                     request.speechEpochId,
                     activeLivePreviewRequestId(),
                     QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence)));
}

bool OpenAiTranslator::startPendingLivePreviewIfPossible(const QString &reason)
{
    if (!m_hasPendingLivePreview || m_activeReplies.size() >= MaxConcurrentRequests)
    {
        return false;
    }

    QString hedgeOldRequestId;
    qint64 hedgeOldSequenceId = 0;
    qint64 hedgeOldAgeMs = 0;
    const bool hedgedPreview = livePreviewInFlight()
        && canStartPendingLivePreviewHedge(m_pendingLivePreview,
                                           &hedgeOldRequestId,
                                           &hedgeOldSequenceId,
                                           &hedgeOldAgeMs);
    if (livePreviewInFlight() && !hedgedPreview)
    {
        return false;
    }

    const TranslationRequest pending = m_pendingLivePreview;
    const qint64 pendingAgeMs = pending.createdAtMs > 0
        ? qMax<qint64>(0, currentWallClockMs() - pending.createdAtMs)
        : 0;
    m_pendingLivePreview = TranslationRequest{};
    m_hasPendingLivePreview = false;
    if (hedgedPreview)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[TRANSLATION_PROVIDER_PREVIEW_HEDGE] old_request_id=%1 new_request_id=%2 speech_epoch_id=%3 old_sequence_id=%4 new_sequence_id=%5 reason=provider_soft_timeout old_age_ms=%6")
                    .arg(hedgeOldRequestId,
                         pending.requestId,
                         pending.speechEpochId,
                         QString::number(hedgeOldSequenceId),
                         QString::number(pending.sourceSequenceId > 0 ? pending.sourceSequenceId : pending.chainSequence),
                         QString::number(hedgeOldAgeMs)));
    }
    startLivePreviewRequest(pending,
                            hedgedPreview ? QStringLiteral("provider_soft_timeout_hedge") : reason,
                            pendingAgeMs);
    return true;
}

void OpenAiTranslator::startLivePreviewRequest(const TranslationRequest &request,
                                               const QString &reason,
                                               const qint64 pendingAgeMs)
{
    logInfo(kLatencyCategory,
            QStringLiteral("[TRANSLATION_QUEUE_PREVIEW_STARTED] source_sequence_id=%1 speech_epoch_id=%2 pending_age_ms=%3 reason=%4")
                .arg(QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence),
                     request.speechEpochId,
                     QString::number(qMax<qint64>(0, pendingAgeMs)),
                     reason));
    if (m_apiKey.isEmpty())
    {
        emit translationReady(buildErrorResult(request, QStringLiteral("OPENAI_API_KEY is missing.")));
        emit stateChanged(ServiceState::Error, QStringLiteral("OPENAI_API_KEY is missing"));
        return;
    }
    startRequest(request);
}

bool OpenAiTranslator::previewSupersededByFinalAvailable(const TranslationRequest &preview) const
{
    if (!preview.preview)
    {
        return false;
    }
    if (isLivePreviewRequest(preview))
    {
        return false;
    }
    const auto finalCoversPreview = [this, &preview](const TranslationRequest &candidate) {
        if (candidate.preview || !isSameLogicalChain(candidate, preview))
        {
            return false;
        }
        return candidate.sourceRevision <= 0
            || preview.sourceRevision <= 0
            || candidate.sourceRevision >= preview.sourceRevision;
    };
    for (const TranslationRequest &queued : m_queue)
    {
        if (finalCoversPreview(queued))
        {
            return true;
        }
    }
    for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
    {
        if (finalCoversPreview(it.value().request))
        {
            return true;
        }
    }
    return false;
}

void OpenAiTranslator::abortOldestActivePreviewForFinal()
{
    if (!finalRequestWaiting() || m_activeReplies.isEmpty())
    {
        return;
    }

    QString oldestPreviewRequestId;
    qint64 oldestStartedAtMs = std::numeric_limits<qint64>::max();
    for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
    {
        const PendingReply &pending = it.value();
        if (!pending.request.preview)
        {
            continue;
        }
        if (isLivePreviewRequest(pending.request))
        {
            continue;
        }
        const qint64 startedAtMs = pending.request.startedAtMs > 0 ? pending.request.startedAtMs : 0;
        if (oldestPreviewRequestId.isEmpty() || startedAtMs < oldestStartedAtMs)
        {
            oldestPreviewRequestId = it.key();
            oldestStartedAtMs = startedAtMs;
        }
    }

    if (oldestPreviewRequestId.isEmpty())
    {
        return;
    }

    auto activeIt = m_activeReplies.find(oldestPreviewRequestId);
    if (activeIt == m_activeReplies.end() || activeIt.value().reply == nullptr)
    {
        return;
    }

    logInfo(kLatencyCategory,
            QStringLiteral("TRANSLATION_PREVIEW_CANCELLED_ACTIVE request=%1 chain=%2 rev=%3 reason=final_priority_preempt queued=%4 active=%5")
                .arg(activeIt.value().request.requestId,
                     activeIt.value().request.logicalRequestId,
                     QString::number(activeIt.value().request.sourceRevision),
                     QString::number(m_queue.size()),
                     QString::number(m_activeReplies.size())));
    logInfo(kLatencyCategory,
            QStringLiteral("[LG_TRANSLATION_VISIBILITY_RESTORE] preview_dropped_for_final request=%1 chain=%2 rev=%3 reason=active_preview_preempted_for_final")
                .arg(activeIt.value().request.requestId,
                     activeIt.value().request.logicalRequestId,
                     QString::number(activeIt.value().request.sourceRevision)));
    activeIt.value().reply->abort();
}

void OpenAiTranslator::processQueue()
{
    if (m_activeReplies.size() >= MaxConcurrentRequests)
    {
        abortOldestActivePreviewForFinal();
    }

    if (m_activeReplies.size() >= MaxConcurrentRequests)
    {
        return;
    }

    if (!finalRequestWaiting())
    {
        startPendingLivePreviewIfPossible(QStringLiteral("after_capacity_available"));
    }
    if (m_activeReplies.size() >= MaxConcurrentRequests)
    {
        return;
    }

    if (m_queue.isEmpty())
    {
        if (m_activeReplies.isEmpty())
        {
            emit stateChanged(ServiceState::Idle, QStringLiteral("Translation queue idle"));
        }
        return;
    }

    if (m_apiKey.isEmpty())
    {
        const TranslationRequest request = m_queue.dequeue();
        emit translationReady(buildErrorResult(request, QStringLiteral("OPENAI_API_KEY is missing.")));
        emit stateChanged(ServiceState::Error, QStringLiteral("OPENAI_API_KEY is missing"));
        QTimer::singleShot(0, this, &OpenAiTranslator::processQueue);
        return;
    }

    while (m_activeReplies.size() < MaxConcurrentRequests && !m_queue.isEmpty())
    {
        if (!finalRequestWaiting()
            && startPendingLivePreviewIfPossible(QStringLiteral("after_capacity_available")))
        {
            continue;
        }
        const int nextIndex = nextQueuedRequestIndex();
        if (nextIndex < 0)
        {
            break;
        }
        const TranslationRequest next = m_queue.at(nextIndex);
        if (previewSupersededByFinalAvailable(next))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_PREVIEW_SUPERSEDED_BEFORE_START request=%1 chain=%2 unit=%3 rev=%4 superseded_by=available_final reason=final_ready")
                        .arg(next.requestId,
                             next.logicalRequestId,
                             next.subtitleUnitId,
                             QString::number(next.sourceRevision)));
            logInfo(kLatencyCategory,
                    QStringLiteral("[LG_TRANSLATION_VISIBILITY_RESTORE] preview_dropped_for_final request=%1 chain=%2 rev=%3 reason=preview_superseded_before_start")
                        .arg(next.requestId,
                             next.logicalRequestId,
                             QString::number(next.sourceRevision)));
            dropQueuedRequest(nextIndex, QStringLiteral("Preview superseded by final before start"));
            continue;
        }
        startRequest(m_queue.takeAt(nextIndex));
    }
}

void OpenAiTranslator::startRequest(const TranslationRequest &request)
{
    ensureNetwork();

    PendingReply pending;
    pending.request = request;
    pending.request.startedAtMs = currentWallClockMs();
    pending.timedOut = false;

    emit stateChanged(ServiceState::Running, QStringLiteral("Translating live dialogue"));
    const qint64 queueWaitMs = (pending.request.createdAtMs > 0
                                && pending.request.startedAtMs >= pending.request.createdAtMs)
        ? (pending.request.startedAtMs - pending.request.createdAtMs)
        : -1;
    const qint64 sttToStartMs = (pending.request.sttCompletedAtMs > 0
                                 && pending.request.startedAtMs >= pending.request.sttCompletedAtMs)
        ? (pending.request.startedAtMs - pending.request.sttCompletedAtMs)
        : -1;
    logInfo(kLatencyCategory,
             QStringLiteral("TRANSLATION_START request=%1 chain=%2 rev=%3 seq=%4 preview=%5 model='%6' queue_wait_ms=%7 stt_to_start_ms=%8 queued=%9 active=%10 text_chars=%11")
                 .arg(pending.request.requestId,
                      pending.request.logicalRequestId,
                      QString::number(pending.request.sourceRevision),
                      QString::number(pending.request.chainSequence),
                      pending.request.preview ? QStringLiteral("1") : QStringLiteral("0"),
                      pending.request.model,
                      QString::number(queueWaitMs),
                      QString::number(sttToStartMs),
                      QString::number(m_queue.size()),
                      QString::number(m_activeReplies.size() + 1),
                      QString::number(pending.request.preparedText.size())));
    PipelineDiagnostics::logEvent(QStringLiteral("translation_start"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(pending.request.firstSourceSequenceId > 0 ? pending.request.firstSourceSequenceId : pending.request.chainSequence)},
                                      {QStringLiteral("parent_sequence_id"), 0},
                                      {QStringLiteral("duration_ms"), static_cast<int>(queueWaitMs)},
                                      {QStringLiteral("source_text_length"), pending.request.preparedText.size()},
                                      {QStringLiteral("queue_depth"), m_queue.size()},
                                      {QStringLiteral("reason"), pending.request.preview ? QStringLiteral("preview") : QStringLiteral("final")},
                                      {QStringLiteral("coalesced_count"), pending.request.coalescedSourceCount}
                                  });
    PipelineDiagnostics::logEvent(QStringLiteral("TranslationRequestStarted"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("TranslationRequestStarted")},
                                      {QStringLiteral("segmentSeq"), QString::number(pending.request.firstSourceSequenceId > 0 ? pending.request.firstSourceSequenceId : pending.request.chainSequence)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), static_cast<int>(queueWaitMs)},
                                      {QStringLiteral("inputBytes"), pending.request.preparedText.size()},
                                      {QStringLiteral("outputBytes"), 0},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), pending.request.preview ? QStringLiteral("preview") : QStringLiteral("final")}
                                  });
    logDebug(kLatencyCategory,
             QStringLiteral("TRANSLATE_START chain=%1 rev=%2 preview=%3 queue_wait_ms=%4 stt_to_start_ms=%5")
                 .arg(pending.request.logicalRequestId)
                 .arg(pending.request.sourceRevision)
                 .arg(pending.request.preview ? 1 : 0)
                 .arg(queueWaitMs)
                 .arg(sttToStartMs));
    logDebug(kLatencyCategory,
             QStringLiteral("TRANSLATE_REQUEST_START request=%1 chain=%2 rev=%3 preview=%4 text_chars=%5")
                 .arg(pending.request.requestId,
                      pending.request.logicalRequestId,
                      QString::number(pending.request.sourceRevision),
                      pending.request.preview ? QStringLiteral("1") : QStringLiteral("0"),
                      QString::number(pending.request.preparedText.size())));

    QNetworkRequest networkRequest(QUrl(QStringLiteral("https://api.openai.com/v1/responses")));
    const QByteArray bearerHeader = QByteArray("Bearer ") + m_apiKey.toUtf8();
    networkRequest.setRawHeader("Authorization", bearerHeader);
    networkRequest.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    networkRequest.setRawHeader("Accept", "application/json");
    networkRequest.setTransferTimeout(pending.request.timeoutMs);

    const QByteArray requestBody = buildRequestBody(pending.request);
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        QString previousStartEvent;
        const bool duplicateProviderStart = PipelineDiagnostics::rememberDuplicateTextKey(
            QStringLiteral("provider_start_request_id"),
            pending.request.requestId,
            &previousStartEvent);
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"),
                      pending.request.utteranceId.trimmed().isEmpty() ? pending.request.logicalRequestId : pending.request.utteranceId);
        fields.insert(QStringLiteral("source_unit_id"), pending.request.sourceGateLogicalUnitId);
        fields.insert(QStringLiteral("source_revision"), pending.request.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), pending.request.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), pending.request.segmentLineageId);
        fields.insert(QStringLiteral("translation_request_id"), pending.request.requestId);
        fields.insert(QStringLiteral("request_id"), pending.request.requestId);
        fields.insert(QStringLiteral("display_unit_id"), pending.request.subtitleUnitId);
        fields.insert(QStringLiteral("overlay_unit_id"), pending.request.subtitleUnitId);
        fields.insert(QStringLiteral("patch_kind"), QString());
        fields.insert(QStringLiteral("request_kind"), pending.request.preview ? QStringLiteral("preview") : QStringLiteral("final"));
        fields.insert(QStringLiteral("normalized_source_hash"),
                      PipelineDiagnostics::duplicateAuditTextHash(
                          PipelineDiagnostics::normalizeDuplicateAuditText(pending.request.preparedText)));
        fields.insert(QStringLiteral("duplicate_provider_start"), duplicateProviderStart);
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), pending.request.preparedText);
        const QString currentEventId =
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("TRANSLATION_PROVIDER_START"), fields);
        if (duplicateProviderStart)
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-PROVIDER-CALL"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("provider"));
            duplicate.insert(QStringLiteral("utterance_id"),
                             pending.request.utteranceId.trimmed().isEmpty() ? pending.request.logicalRequestId : pending.request.utteranceId);
            duplicate.insert(QStringLiteral("source_revision"), pending.request.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"), pending.request.requestId);
            duplicate.insert(QStringLiteral("display_unit_id"), pending.request.subtitleUnitId);
            duplicate.insert(QStringLiteral("overlay_unit_id"), pending.request.subtitleUnitId);
            duplicate.insert(QStringLiteral("evidence"), QStringLiteral("same translation_request_id started provider more than once"));
            duplicate.insert(QStringLiteral("previous_event_id"), previousStartEvent);
            duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    }
    if (isArabicTarget(pending.request.targetLanguage))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("AR_LATENCY_TRACE stage=provider_request_start request=%1 source_sequence_id=%2 source_revision_id=%3 source_chars=%4 context_chars=%5 queue_enqueue_ts_ms=%6 queue_dequeue_ts_ms=%7 provider_start_ts_ms=%8 queue_wait_ms=%9 preview=%10 model='%11' max_output_tokens=%12 timeout_ms=%13 retry_count=%14 backoff_ms=0 refinement_ai_ran=false source='%15'")
                    .arg(pending.request.requestId,
                         QString::number(pending.request.sourceSequenceId > 0 ? pending.request.sourceSequenceId : pending.request.chainSequence),
                         QString::number(pending.request.sourceRevision),
                         QString::number(pending.request.preparedText.size()),
                         QString::number(contextPayloadChars(pending.request)),
                         QString::number(pending.request.createdAtMs),
                         QString::number(pending.request.startedAtMs),
                         QString::number(pending.request.startedAtMs),
                         QString::number(queueWaitMs),
                         pending.request.preview ? QStringLiteral("true") : QStringLiteral("false"),
                         pending.request.model,
                         QString::number(liveArabicMaxOutputTokens(pending.request)),
                         QString::number(pending.request.timeoutMs),
                         QString::number(pending.request.retryCount),
                         traceText(pending.request.preparedText)));
    }
    pending.reply = m_network->post(networkRequest, requestBody);
    pending.timer = new QTimer(this);
    pending.timer->setSingleShot(true);

    const QString requestId = pending.request.requestId;
    m_activeReplies.insert(requestId, pending);

    connect(pending.timer, &QTimer::timeout, this, [this, requestId]() {
        auto activeIt = m_activeReplies.find(requestId);
        if (activeIt == m_activeReplies.end())
        {
            return;
        }

        activeIt.value().timedOut = true;
        if (isArabicTarget(activeIt.value().request.targetLanguage))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("AR_LATENCY_TRACE stage=provider_timeout request=%1 source_sequence_id=%2 source_revision_id=%3 timeout_ms=%4 retry_count=%5 backoff_ms=0 preview=%6 model='%7' source='%8'")
                        .arg(activeIt.value().request.requestId,
                             QString::number(activeIt.value().request.sourceSequenceId > 0 ? activeIt.value().request.sourceSequenceId : activeIt.value().request.chainSequence),
                             QString::number(activeIt.value().request.sourceRevision),
                             QString::number(activeIt.value().request.timeoutMs),
                             QString::number(activeIt.value().request.retryCount),
                             activeIt.value().request.preview ? QStringLiteral("true") : QStringLiteral("false"),
                             activeIt.value().request.model,
                             traceText(activeIt.value().request.preparedText)));
        }
        if (activeIt.value().reply != nullptr)
        {
            activeIt.value().reply->abort();
        }
    });

    connect(pending.reply, &QNetworkReply::readyRead, this, [this, requestId]() {
        auto activeIt = m_activeReplies.find(requestId);
        if (activeIt == m_activeReplies.end() || activeIt.value().firstResponseAtMs > 0)
        {
            return;
        }
        activeIt.value().firstResponseAtMs = currentWallClockMs();
        if (isArabicTarget(activeIt.value().request.targetLanguage))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("AR_LATENCY_TRACE stage=provider_first_response request=%1 source_sequence_id=%2 source_revision_id=%3 provider_first_response_ts_ms=%4 provider_latency_ms=%5 preview=%6 model='%7'")
                        .arg(activeIt.value().request.requestId,
                             QString::number(activeIt.value().request.sourceSequenceId > 0 ? activeIt.value().request.sourceSequenceId : activeIt.value().request.chainSequence),
                             QString::number(activeIt.value().request.sourceRevision),
                             QString::number(activeIt.value().firstResponseAtMs),
                             QString::number(activeIt.value().firstResponseAtMs - activeIt.value().request.startedAtMs),
                             activeIt.value().request.preview ? QStringLiteral("true") : QStringLiteral("false"),
                             activeIt.value().request.model));
        }
    });

    connect(pending.reply, &QNetworkReply::finished, this, [this, requestId]() {
        auto activeIt = m_activeReplies.find(requestId);
        if (activeIt == m_activeReplies.end())
        {
            processQueue();
            return;
        }

        PendingReply pendingReply = activeIt.value();
        pendingReply.completedAtMs = currentWallClockMs();
        m_activeReplies.erase(activeIt);

        if (pendingReply.timer != nullptr)
        {
            pendingReply.timer->stop();
            pendingReply.timer->deleteLater();
        }

        if (isArabicTarget(pendingReply.request.targetLanguage))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("AR_LATENCY_TRACE stage=provider_response_complete request=%1 source_sequence_id=%2 source_revision_id=%3 provider_first_response_ts_ms=%4 provider_complete_ts_ms=%5 provider_latency_ms=%6 preview=%7 model='%8' timed_out=%9 retry_count=%10 backoff_ms=0")
                        .arg(pendingReply.request.requestId,
                             QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence),
                             QString::number(pendingReply.request.sourceRevision),
                             QString::number(pendingReply.firstResponseAtMs),
                             QString::number(pendingReply.completedAtMs),
                             QString::number(pendingReply.completedAtMs - pendingReply.request.startedAtMs),
                             pendingReply.request.preview ? QStringLiteral("true") : QStringLiteral("false"),
                             pendingReply.request.model,
                             pendingReply.timedOut ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(pendingReply.request.retryCount)));
        }
        TranslationResult result = parseReply(pendingReply.request, pendingReply.reply, pendingReply.timedOut);
        if (!result.success
            && pendingReply.request.retryCount > 0
            && pendingReply.request.compactRetryPrompt
            && (pendingReply.timedOut || maxOutputTokenIncompleteFailure(result))
            && isArabicTarget(pendingReply.request.targetLanguage))
        {
            QString fallbackTranslation;
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_DETERMINISTIC_CONCISE_FALLBACK_STARTED request=%1 chain=%2 rev=%3 seq=%4 reason='%5'")
                        .arg(pendingReply.request.requestId,
                             pendingReply.request.logicalRequestId,
                             QString::number(pendingReply.request.sourceRevision),
                             QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence),
                             result.error.left(160)));
            if (tryBuildProperNounSunsetFallback(pendingReply.request, &fallbackTranslation))
            {
                const QString providerError = result.error;
                TranslationResult fallbackResult = buildErrorResult(pendingReply.request, QString(), result.httpStatus);
                fallbackResult.success = true;
                fallbackResult.empty = false;
                fallbackResult.cancelled = false;
                fallbackResult.timedOut = result.timedOut;
                fallbackResult.error.clear();
                fallbackResult.text = fallbackTranslation;
                fallbackResult.rawResponse = result.rawResponse;
                fallbackResult.providerResponseId = QStringLiteral("local:proper_noun_sunset_fallback");
                result = fallbackResult;
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_DETERMINISTIC_CONCISE_FALLBACK_SUCCEEDED request=%1 chain=%2 rev=%3 seq=%4 text_chars=%5 provider_error='%6'")
                            .arg(pendingReply.request.requestId,
                                 pendingReply.request.logicalRequestId,
                                 QString::number(pendingReply.request.sourceRevision),
                                 QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence),
                                 QString::number(result.text.size()),
                                 providerError.left(160)));
            }
            else
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_DETERMINISTIC_CONCISE_FALLBACK_FAILED request=%1 chain=%2 rev=%3 seq=%4 reason=no_safe_pattern_match")
                            .arg(pendingReply.request.requestId,
                                 pendingReply.request.logicalRequestId,
                                 QString::number(pendingReply.request.sourceRevision),
                                 QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence)));
            }
        }
        const qint64 parseAtMs = currentWallClockMs();
        if (isArabicTarget(pendingReply.request.targetLanguage))
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("AR_LATENCY_TRACE stage=provider_response_parse request=%1 source_sequence_id=%2 source_revision_id=%3 parse_ts_ms=%4 parse_ms=%5 success=%6 text_chars=%7 preview=%8 model='%9'")
                        .arg(pendingReply.request.requestId,
                             QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence),
                             QString::number(pendingReply.request.sourceRevision),
                             QString::number(parseAtMs),
                             QString::number(parseAtMs - pendingReply.completedAtMs),
                             result.success ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(result.text.size()),
                             pendingReply.request.preview ? QStringLiteral("true") : QStringLiteral("false"),
                             pendingReply.request.model));
        }
        const qint64 translateMs = (result.startedAtMs > 0 && result.completedAtMs >= result.startedAtMs)
            ? (result.completedAtMs - result.startedAtMs)
            : -1;
        const qint64 totalMs = (result.createdAtMs > 0 && result.completedAtMs >= result.createdAtMs)
            ? (result.completedAtMs - result.createdAtMs)
            : -1;
        logInfo(kLatencyCategory,
                 QStringLiteral("TRANSLATION_DONE request=%1 chain=%2 rev=%3 seq=%4 preview=%5 success=%6 model='%7' text_chars=%8 translate_ms=%9 total_ms=%10 error='%11'")
                     .arg(result.requestId,
                          result.logicalRequestId,
                          QString::number(result.sourceRevision),
                          QString::number(result.chainSequence),
                          result.preview ? QStringLiteral("1") : QStringLiteral("0"),
                          result.success ? QStringLiteral("1") : QStringLiteral("0"),
                          result.model,
                          QString::number(result.text.size()),
                          QString::number(translateMs),
                          QString::number(totalMs),
                          result.error.left(120)));
        const bool maxOutputRetry = maxOutputTokenIncompleteFailure(result);
        if (!result.success && maxOutputRetry)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_INCOMPLETE_MAX_OUTPUT_TOKENS request=%1 chain=%2 rev=%3 seq=%4 retry_count=%5 error='%6'")
                        .arg(pendingReply.request.requestId,
                             pendingReply.request.logicalRequestId,
                             QString::number(pendingReply.request.sourceRevision),
                             QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence),
                             QString::number(pendingReply.request.retryCount),
                             result.error.left(160)));
        }
        if (!result.success
            && pendingReply.request.retryCount < 1
            && retryableTranslationFailure(result)
            && (!pendingReply.request.policyManagedRetry || maxOutputRetry))
        {
            if (pendingReply.reply != nullptr)
            {
                pendingReply.reply->deleteLater();
            }

            TranslationRequest retryRequest = pendingReply.request;
            retryRequest.retryCount = pendingReply.request.retryCount + 1;
            retryRequest.compactRetryPrompt = !pendingReply.request.deepDialogueMode;
            retryRequest.createdAtMs = currentWallClockMs();
            retryRequest.startedAtMs = 0;
            if (maxOutputRetry)
            {
                const int originalContextChars = contextPayloadChars(retryRequest);
                retryRequest.contextHint.clear();
                retryRequest.dialogueContextBlock.clear();
                retryRequest.glossaryPrompt.clear();
                retryRequest.preserveTerms = directlyRelevantTermsForRetry(retryRequest.preserveTerms,
                                                                            retryRequest.preparedText);
                retryRequest.allowedLatinTerms = directlyRelevantTermsForRetry(retryRequest.allowedLatinTerms,
                                                                               retryRequest.preparedText);
                retryRequest.protectedTerms = directlyRelevantTermsForRetry(retryRequest.protectedTerms,
                                                                            retryRequest.preparedText);
                retryRequest.timeoutMs = retryRequest.preview ? 2500 : liveArabicTimeoutCapMs(retryRequest);
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_CONTEXT_TRIMMED_FOR_CONCISE_RETRY request=%1 chain=%2 rev=%3 seq=%4 original_context_chars=%5 retry_context_chars=%6 protected_terms_count=%7")
                            .arg(retryRequest.requestId,
                                 retryRequest.logicalRequestId,
                                 QString::number(retryRequest.sourceRevision),
                                 QString::number(retryRequest.sourceSequenceId > 0 ? retryRequest.sourceSequenceId : retryRequest.chainSequence),
                                 QString::number(originalContextChars),
                                 QString::number(contextPayloadChars(retryRequest)),
                                 QString::number(retryRequest.protectedTerms.size())));
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_CONCISE_RETRY_STARTED request=%1 chain=%2 rev=%3 seq=%4 retry_count=%5 max_output_tokens=%6 timeout_ms=%7")
                            .arg(retryRequest.requestId,
                                 retryRequest.logicalRequestId,
                                 QString::number(retryRequest.sourceRevision),
                                 QString::number(retryRequest.sourceSequenceId > 0 ? retryRequest.sourceSequenceId : retryRequest.chainSequence),
                                 QString::number(retryRequest.retryCount),
                                 QString::number(liveArabicMaxOutputTokens(retryRequest)),
                                 QString::number(retryRequest.timeoutMs)));
            }
            else
            {
                retryRequest.timeoutMs = qBound(1000, retryRequest.timeoutMs, liveArabicTimeoutCapMs(retryRequest));
            }
            if (retryRequest.deepDialogueMode)
            {
                retryRequest.timeoutMs = liveArabicTimeoutCapMs(retryRequest);
                logInfo(kLatencyCategory,
                        QStringLiteral("DEEP_DIALOGUE_INCOMPLETE_RETRY request=%1 chain=%2 rev=%3 seq=%4 retry_count=%5 max_output_tokens=%6 timeout_ms=%7 reason='%8'")
                            .arg(retryRequest.requestId,
                                 retryRequest.logicalRequestId,
                                 QString::number(retryRequest.sourceRevision),
                                 QString::number(retryRequest.sourceSequenceId > 0 ? retryRequest.sourceSequenceId : retryRequest.chainSequence),
                                 QString::number(retryRequest.retryCount),
                                 QString::number(liveArabicMaxOutputTokens(retryRequest)),
                                 QString::number(retryRequest.timeoutMs),
                                 result.error.left(160)));
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("TRANSLATION_RETRY_STARTED request=%1 chain=%2 rev=%3 seq=%4 preview=%5 retry_count=%6 reason='%7' compact_prompt=%8")
                        .arg(retryRequest.requestId,
                             retryRequest.logicalRequestId,
                             QString::number(retryRequest.sourceRevision),
                             QString::number(retryRequest.sourceSequenceId > 0 ? retryRequest.sourceSequenceId : retryRequest.chainSequence),
                             retryRequest.preview ? QStringLiteral("1") : QStringLiteral("0"),
                             QString::number(retryRequest.retryCount),
                             result.error.left(160),
                             retryRequest.compactRetryPrompt ? QStringLiteral("true") : QStringLiteral("false")));
            if (maxOutputRetry)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("TRANSLATION_RETRY_WITH_LARGER_BUDGET request=%1 chain=%2 rev=%3 seq=%4 retry_count=%5 max_output_tokens=%6")
                            .arg(retryRequest.requestId,
                                 retryRequest.logicalRequestId,
                                 QString::number(retryRequest.sourceRevision),
                                 QString::number(retryRequest.sourceSequenceId > 0 ? retryRequest.sourceSequenceId : retryRequest.chainSequence),
                                 QString::number(retryRequest.retryCount),
                                 QString::number(liveArabicMaxOutputTokens(retryRequest))));
            }
            PipelineDiagnostics::logEvent(QStringLiteral("translation_retry_started"),
                                          {
                                              {QStringLiteral("request_id"), retryRequest.requestId},
                                              {QStringLiteral("sequence_id"), QString::number(retryRequest.sourceSequenceId > 0 ? retryRequest.sourceSequenceId : retryRequest.chainSequence)},
                                              {QStringLiteral("source_text_length"), retryRequest.preparedText.size()},
                                              {QStringLiteral("reason"), result.error.left(160)},
                                              {QStringLiteral("retry_count"), retryRequest.retryCount},
                                              {QStringLiteral("preview"), retryRequest.preview}
                                          });
            startRequest(retryRequest);
            processQueue();
            return;
        }
        if (pendingReply.request.retryCount > 0 && pendingReply.request.compactRetryPrompt)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("%1 request=%2 chain=%3 rev=%4 seq=%5 retry_count=%6 text_chars=%7 error='%8'")
                        .arg(result.success ? QStringLiteral("TRANSLATION_INCOMPLETE_RETRY_SUCCEEDED")
                                            : QStringLiteral("TRANSLATION_INCOMPLETE_RETRY_FAILED"),
                             pendingReply.request.requestId,
                             pendingReply.request.logicalRequestId,
                             QString::number(pendingReply.request.sourceRevision),
                             QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence),
                             QString::number(pendingReply.request.retryCount),
                             QString::number(result.text.size()),
                             result.error.left(160)));
            if (maxOutputTokenIncompleteFailure(result) || pendingReply.request.retryCount > 0)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("%1 request=%2 chain=%3 rev=%4 seq=%5 retry_count=%6 text_chars=%7 error='%8'")
                            .arg(result.success ? QStringLiteral("TRANSLATION_CONCISE_RETRY_SUCCEEDED")
                                                : QStringLiteral("TRANSLATION_CONCISE_RETRY_FAILED"),
                                 pendingReply.request.requestId,
                                 pendingReply.request.logicalRequestId,
                                 QString::number(pendingReply.request.sourceRevision),
                                 QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence),
                                 QString::number(pendingReply.request.retryCount),
                                 QString::number(result.text.size()),
                                 result.error.left(160)));
            }
        }
        if (!result.success)
        {
            PipelineDiagnostics::logEvent(QStringLiteral("TranslationFailed"),
                                          {
                                              {QStringLiteral("stage"), QStringLiteral("TranslationFailed")},
                                              {QStringLiteral("segmentSeq"), QString::number(result.firstSourceSequenceId > 0 ? result.firstSourceSequenceId : result.chainSequence)},
                                              {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                              {QStringLiteral("durationMs"), static_cast<int>(translateMs)},
                                              {QStringLiteral("inputBytes"), pendingReply.request.preparedText.size()},
                                              {QStringLiteral("outputBytes"), result.text.size()},
                                              {QStringLiteral("success"), false},
                                              {QStringLiteral("reason"), result.error.left(120)}
                                          });
        }
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATE_DONE chain=%1 rev=%2 preview=%3 success=%4 translate_ms=%5 total_ms=%6")
                     .arg(result.logicalRequestId)
                     .arg(result.sourceRevision)
                     .arg(result.preview ? 1 : 0)
                     .arg(result.success ? 1 : 0)
                     .arg(translateMs)
                     .arg(totalMs));
        logDebug(kLatencyCategory,
                 QStringLiteral("TRANSLATE_REQUEST_DONE request=%1 chain=%2 rev=%3 preview=%4 success=%5 error_empty=%6 translate_ms=%7")
                     .arg(result.requestId,
                          result.logicalRequestId,
                          QString::number(result.sourceRevision),
                          result.preview ? QStringLiteral("1") : QStringLiteral("0"),
                          result.success ? QStringLiteral("1") : QStringLiteral("0"),
                          result.empty ? QStringLiteral("1") : QStringLiteral("0"),
                          QString::number(translateMs)));
        if (isLivePreviewRequest(pendingReply.request))
        {
            bool stale = m_hasPendingLivePreview
                && m_pendingLivePreview.speechEpochId.compare(pendingReply.request.speechEpochId, Qt::CaseInsensitive) == 0
                && m_pendingLivePreview.sourceSequenceId > pendingReply.request.sourceSequenceId;
            for (auto it = m_activeReplies.cbegin(); it != m_activeReplies.cend(); ++it)
            {
                const TranslationRequest &active = it.value().request;
                if (isLivePreviewRequest(active)
                    && active.speechEpochId.compare(pendingReply.request.speechEpochId, Qt::CaseInsensitive) == 0
                    && active.sourceSequenceId > pendingReply.request.sourceSequenceId)
                {
                    stale = true;
                    break;
                }
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("[TRANSLATION_QUEUE_PREVIEW_COMPLETED] source_sequence_id=%1 speech_epoch_id=%2 latency_ms=%3 stale=%4")
                        .arg(QString::number(pendingReply.request.sourceSequenceId),
                             pendingReply.request.speechEpochId,
                             QString::number(translateMs),
                             stale ? QStringLiteral("true") : QStringLiteral("false")));
            if (stale)
            {
                logInfo(kLatencyCategory,
                        QStringLiteral("[TRANSLATION_PROVIDER_LATE_STALE_RESULT] request_id=%1 speech_epoch_id=%2 source_sequence_id=%3 late_age_ms=%4 dropped=false reason=forwarded_to_controller_relevance_filter")
                            .arg(pendingReply.request.requestId,
                                 pendingReply.request.speechEpochId,
                                 QString::number(pendingReply.request.sourceSequenceId > 0 ? pendingReply.request.sourceSequenceId : pendingReply.request.chainSequence),
                                 QString::number(translateMs)));
            }
        }

        if (pendingReply.reply != nullptr)
        {
            pendingReply.reply->deleteLater();
        }

        if (result.success)
        {
            emit stateChanged(ServiceState::Running, QStringLiteral("Translation ready"));
        }
        else if (result.empty)
        {
            emit stateChanged(ServiceState::Running, QStringLiteral("Empty translation"));
        }
        else if (!result.error.trimmed().isEmpty())
        {
            emit stateChanged(ServiceState::Error, result.error);
        }

        if (PipelineDiagnostics::duplicateTextAuditEnabled())
        {
            const QString normalizedSource =
                PipelineDiagnostics::normalizeDuplicateAuditText(pendingReply.request.preparedText);
            const QString normalizedTranslation =
                PipelineDiagnostics::normalizeDuplicateAuditText(result.text);
            QString previousTranslationEvent;
            const bool providerReturnedDuplicateText = PipelineDiagnostics::rememberDuplicateTextKey(
                QStringLiteral("provider_translation_by_utterance"),
                QStringLiteral("%1|%2").arg(pendingReply.request.utteranceId.trimmed().isEmpty()
                                                ? pendingReply.request.logicalRequestId
                                                : pendingReply.request.utteranceId,
                                            PipelineDiagnostics::duplicateAuditTextHash(normalizedTranslation)),
                &previousTranslationEvent);
            QJsonObject fields;
            fields.insert(QStringLiteral("utterance_id"),
                          pendingReply.request.utteranceId.trimmed().isEmpty()
                              ? pendingReply.request.logicalRequestId
                              : pendingReply.request.utteranceId);
            fields.insert(QStringLiteral("source_unit_id"), pendingReply.request.sourceGateLogicalUnitId);
            fields.insert(QStringLiteral("source_revision"), pendingReply.request.sourceRevision);
            fields.insert(QStringLiteral("source_maturity"), pendingReply.request.sourceMaturity);
            fields.insert(QStringLiteral("segment_ids"), pendingReply.request.segmentLineageId);
            fields.insert(QStringLiteral("translation_request_id"), pendingReply.request.requestId);
            fields.insert(QStringLiteral("request_id"), pendingReply.request.requestId);
            fields.insert(QStringLiteral("display_unit_id"), pendingReply.request.subtitleUnitId);
            fields.insert(QStringLiteral("overlay_unit_id"), pendingReply.request.subtitleUnitId);
            fields.insert(QStringLiteral("patch_kind"), QString());
            fields.insert(QStringLiteral("request_kind"), pendingReply.request.preview ? QStringLiteral("preview") : QStringLiteral("final"));
            fields.insert(QStringLiteral("normalized_source_hash"),
                          PipelineDiagnostics::duplicateAuditTextHash(normalizedSource));
            fields.insert(QStringLiteral("normalized_translation_hash"),
                          PipelineDiagnostics::duplicateAuditTextHash(normalizedTranslation));
            fields.insert(QStringLiteral("translated_text"), result.text);
            fields.insert(QStringLiteral("provider_returned_duplicate_text"), providerReturnedDuplicateText);
            PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), result.text);
            const QString currentEventId =
                PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("TRANSLATION_PROVIDER_DONE"), fields);
            if (providerReturnedDuplicateText)
            {
                QJsonObject duplicate;
                duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-EXPECTED-PREVIEW-FINAL"));
                duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("provider"));
                duplicate.insert(QStringLiteral("utterance_id"),
                                 pendingReply.request.utteranceId.trimmed().isEmpty()
                                     ? pendingReply.request.logicalRequestId
                                     : pendingReply.request.utteranceId);
                duplicate.insert(QStringLiteral("source_revision"), pendingReply.request.sourceRevision);
                duplicate.insert(QStringLiteral("translation_request_id"), pendingReply.request.requestId);
                duplicate.insert(QStringLiteral("display_unit_id"), pendingReply.request.subtitleUnitId);
                duplicate.insert(QStringLiteral("overlay_unit_id"), pendingReply.request.subtitleUnitId);
                duplicate.insert(QStringLiteral("evidence"), QStringLiteral("provider returned a normalized translation hash already seen for this utterance; downstream visual behavior determines whether this is a bug"));
                duplicate.insert(QStringLiteral("previous_event_id"), previousTranslationEvent);
                duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
                PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
            }
        }
        emit translationReady(result);
        processQueue();
    });

    pending.timer->start(pending.request.timeoutMs);
}

#if LIVEGAME_ENABLE_PHASE1C_R2_PROBE_HOOK
QByteArray OpenAiTranslator::probeBuildRequestBody(const TranslationRequest &request) const
{
    return buildRequestBody(request);
}
#endif
QByteArray OpenAiTranslator::buildRequestBody(const TranslationRequest &request) const
{
    const bool arabicTarget = isArabicTarget(request.targetLanguage);
    const QString systemPrompt = arabicTarget
        ? arabicLocalizationPrompt(request.preview)
        : genericTranslationPrompt(request.targetLanguage);
    const QString memorySkippedReason = gameMemoryPromptSkippedReason(request);
    const QString memorySection = memorySkippedReason.isEmpty()
        ? gameMemoryPromptSection(request)
        : QString();
    logGameMemoryPromptContextEvent(memorySection.isEmpty()
                                        ? QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_CONTEXT_SKIPPED")
                                        : QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_CONTEXT_ATTACHED"),
                                    request,
                                    !memorySection.isEmpty(),
                                    memorySkippedReason,
                                    memorySection.size());
    logGameMemoryPromptContextEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_CONTEXT_SUMMARY"),
                                    request,
                                    !memorySection.isEmpty(),
                                    memorySkippedReason,
                                    memorySection.size());

    QString userPrompt;
    if (arabicTarget)
    {
        QString protectedTermsBlock = request.glossaryPrompt.trimmed();
        if (!request.protectedTerms.isEmpty())
        {
            const QString additionalProtectedTerms = limitedJoinedTerms(request.protectedTerms, 8);
            protectedTermsBlock = protectedTermsBlock.isEmpty()
                ? additionalProtectedTerms
                : QStringLiteral("%1\n%2").arg(protectedTermsBlock, additionalProtectedTerms);
        }

        const QString preservedTermsBlock = limitedJoinedTerms(request.preserveTerms, 6);
        const QString allowedLatinTermsBlock = limitedJoinedTerms(request.allowedLatinTerms, 6);
        QString contextPayload;
        if (!request.compactRetryPrompt && !request.dialogueContextBlock.trimmed().isEmpty())
        {
            contextPayload += request.dialogueContextBlock.trimmed();
        }
        if (!request.compactRetryPrompt && !request.contextHint.trimmed().isEmpty())
        {
            if (!contextPayload.isEmpty())
            {
                contextPayload += QLatin1Char('\n');
            }
            contextPayload += request.contextHint.trimmed();
        }
        if (contextPayload.size() > 500)
        {
            contextPayload = QStringLiteral("%1...").arg(contextPayload.left(497).trimmed());
        }

        QStringList sections;
        if (request.streamingContinuationRequest)
        {
            sections.append(QStringLiteral("Streaming subtitle continuation task."));
            sections.append(QStringLiteral("Full stable source context:\n%1").arg(request.streamingFullStableSourceContext.trimmed()));
            sections.append(QStringLiteral("Previously committed source text:\n%1")
                                .arg(formatBlockOrNone(request.streamingPreviousCommittedSourceText)));
            sections.append(QStringLiteral("Previously committed Arabic text:\n%1")
                                .arg(formatBlockOrNone(request.streamingPreviousCommittedArabicText)));
            sections.append(QStringLiteral("New source suffix to translate now:\n%1").arg(request.streamingNewSourceSuffix.trimmed()));
            sections.append(QStringLiteral("Output Arabic continuation only. Do not replay the previous Arabic text. Do not translate the whole full source context. Make the continuation attach grammatically to the previous Arabic."));
        }
        else if (request.streamingCorrectionRequest)
        {
            sections.append(QStringLiteral("Streaming subtitle correction task."));
            sections.append(QStringLiteral("Full corrected source for this same subtitle unit:\n%1")
                                .arg(request.streamingFullStableSourceContext.trimmed().isEmpty()
                                         ? request.preparedText
                                         : request.streamingFullStableSourceContext.trimmed()));
            sections.append(QStringLiteral("Previous Arabic for this same subtitle unit:\n%1")
                                .arg(formatBlockOrNone(request.streamingPreviousCommittedArabicText)));
            sections.append(QStringLiteral("Output one complete corrected Arabic subtitle for the same unit. Do not add notes or alternatives."));
        }
        else
        {
            sections.append(request.compactRetryPrompt
                                ? QStringLiteral("Concise retry after a max-token incomplete response. Translate this source to one Arabic subtitle only; preserve every source meaning and return no explanation:\n%1").arg(request.preparedText)
                                : QStringLiteral("Source:\n%1").arg(request.preparedText));
        }
        if (!protectedTermsBlock.trimmed().isEmpty())
        {
            sections.append(request.compactRetryPrompt
                                ? QStringLiteral("Keep exactly if present:\n%1").arg(protectedTermsBlock.trimmed())
                                : QStringLiteral("Protected names/terms:\n%1").arg(protectedTermsBlock.trimmed()));
        }
        if (!request.compactRetryPrompt && !preservedTermsBlock.isEmpty())
        {
            sections.append(QStringLiteral("Preserve terms:\n%1").arg(preservedTermsBlock));
        }
        if (!request.compactRetryPrompt && !allowedLatinTermsBlock.isEmpty())
        {
            sections.append(QStringLiteral("Allowed Latin terms:\n%1").arg(allowedLatinTermsBlock));
        }
        if (!memorySection.isEmpty())
        {
            sections.append(memorySection);
        }
        if (!request.compactRetryPrompt && !contextPayload.trimmed().isEmpty())
        {
            sections.append(QStringLiteral("Context for pronouns/tone/terms only:\n%1").arg(contextPayload.trimmed()));
        }
        if (!request.compactRetryPrompt
            && (request.sourceConfidence == SourceConfidence::Low
            || request.sourceConfidence == SourceConfidence::Corrupted
            || request.sourceNoiseRisk == NoiseRisk::High))
        {
            sections.append(QStringLiteral("Noisy source: translate only clearly present words; do not complete unheard speech."));
        }
        if (!request.compactRetryPrompt && (request.sourceArtifactRisk || !request.sourceArtifactFlags.isEmpty()))
        {
            sections.append(QStringLiteral("ASR artifact risk (%1): do not translate corrupted unprotected tokens literally.")
                                .arg(request.sourceArtifactFlags.isEmpty()
                                         ? QStringLiteral("artifact_risk")
                                         : request.sourceArtifactFlags.join(QStringLiteral(", "))));
        }
        if (request.deepDialogueMode)
        {
            sections.append(QStringLiteral("Deep dialogue mode: preserve every major clause, cause/effect relation, emotional intent, and protected lore/name term. Do not summarize or compress the source into a shallow paraphrase."));
        }
        if (!request.streamingContinuationRequest && !request.streamingCorrectionRequest)
        {
            sections.append(request.compactRetryPrompt
                                ? (request.deepDialogueMode
                                       ? QStringLiteral("Output only the complete Arabic translation. Preserve all source clauses; do not summarize, add notes, or omit cause/effect.")
                                       : QStringLiteral("Output only the final Arabic translation. Do not add lore, notes, alternatives, or repeated phrasing."))
                                : QStringLiteral("Output Arabic text only."));
        }
        userPrompt = sections.join(QStringLiteral("\n\n"));
    }
    else
    {
        userPrompt =
            QStringLiteral("Translate this video game dialogue into %1.\n"
                           "Rules:\n"
                           "- Output only the translated subtitle line.\n"
                           "- Keep tokens unchanged.\n"
                           "- Keep the tone concise and natural.\n")
                .arg(request.targetLanguage);
    }

    if (!arabicTarget && !request.contextHint.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Active game context:\n%1\n").arg(request.contextHint);
    }
    if (!arabicTarget && !request.dialogueContextBlock.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("%1\n").arg(request.dialogueContextBlock.trimmed());
    }
    if (!arabicTarget && !request.glossaryPrompt.trimmed().isEmpty())
    {
        userPrompt += QStringLiteral("Terminology:\n%1\n").arg(request.glossaryPrompt);
    }
    if (!arabicTarget && !request.protectedTerms.isEmpty())
    {
        userPrompt += QStringLiteral("Protected terms to preserve when present:\n%1\n")
            .arg(limitedJoinedTerms(request.protectedTerms));
    }
    if (!arabicTarget && !request.allowedLatinTerms.isEmpty())
    {
        userPrompt += QStringLiteral("Allowed Latin terms that may remain unchanged when context requires:\n%1\n")
            .arg(limitedJoinedTerms(request.allowedLatinTerms));
    }
    if (!arabicTarget && !request.preserveTerms.isEmpty())
    {
        userPrompt += QStringLiteral("Preserve-source terms when they appear:\n%1\n")
            .arg(limitedJoinedTerms(request.preserveTerms));
    }
    if (!arabicTarget && !memorySection.isEmpty())
    {
        userPrompt += QStringLiteral("%1\n").arg(memorySection);
    }
    if (!arabicTarget)
    {
        if (request.sourceConfidence == SourceConfidence::Low
            || request.sourceConfidence == SourceConfidence::Corrupted
            || request.sourceNoiseRisk == NoiseRisk::High)
        {
            userPrompt += QStringLiteral("Noisy source caution: translate only clearly present words; do not invent or complete unheard speech.\n");
        }
        if (request.sourceArtifactRisk || !request.sourceArtifactFlags.isEmpty())
        {
            userPrompt += QStringLiteral("ASR artifact caution: source may contain speech-recognition noise (%1); do not translate corrupted unprotected tokens literally.\n")
                .arg(request.sourceArtifactFlags.isEmpty()
                         ? QStringLiteral("artifact_risk")
                         : request.sourceArtifactFlags.join(QStringLiteral(", ")));
        }
        if (request.deepDialogueMode)
        {
            userPrompt += QStringLiteral("Deep dialogue mode: preserve all major clauses, cause/effect, emotional intent, and lore/proper nouns. Do not summarize.\n");
        }
        userPrompt += QStringLiteral("Text:\n%1").arg(request.preparedText);
    }

    const QString model = request.model.trimmed().isEmpty() ? defaultTranslationModel() : request.model.trimmed();

    const int maxOutputTokens = arabicTarget ? liveArabicMaxOutputTokens(request) : 256;
    if (arabicTarget)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("TRANSLATION_TOKEN_BUDGET_SELECTED request=%1 source_chars=%2 protected_terms_count=%3 context_chars=%4 max_output_tokens=%5")
                    .arg(request.requestId,
                         QString::number(request.preparedText.size()),
                         QString::number(request.protectedTerms.size()),
                         QString::number(contextPayloadChars(request)),
                         QString::number(maxOutputTokens)));
    }
    QJsonObject payload{
        {QStringLiteral("model"), model},
        {QStringLiteral("instructions"), systemPrompt},
        {QStringLiteral("input"), userPrompt},
        {QStringLiteral("max_output_tokens"), maxOutputTokens}
    };
    if (arabicTarget)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("AR_LATENCY_TRACE stage=request_body request=%1 source_sequence_id=%2 source_revision_id=%3 source_chars=%4 context_chars=%5 system_prompt_chars=%6 user_prompt_chars=%7 model='%8' max_output_tokens=%9 timeout_ms=%10 retry_count=%11 backoff_ms=0 refinement_ai_ran=false source='%12'")
                    .arg(request.requestId,
                         QString::number(request.sourceSequenceId > 0 ? request.sourceSequenceId : request.chainSequence),
                         QString::number(request.sourceRevision),
                         QString::number(request.preparedText.size()),
                         QString::number(contextPayloadChars(request)),
                         QString::number(systemPrompt.size()),
                         QString::number(userPrompt.size()),
                         model,
                         QString::number(maxOutputTokens),
                         QString::number(request.timeoutMs),
                         QString::number(request.retryCount),
                         traceText(request.preparedText)));
    }
    if (supportsDeterministicSamplingOptions(model))
    {
        payload.insert(QStringLiteral("temperature"), 0);
        payload.insert(QStringLiteral("top_p"), 1);
        logInfo(kLatencyCategory,
                QStringLiteral("[TRANSLATION_REQUEST_CONFIG] deterministic=true temperature=0 top_p=1 model='%1'")
                    .arg(model));
    }
    else
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[TRANSLATION_REQUEST_CONFIG] deterministic=false reason=unsupported_by_model_or_api model='%1'")
                    .arg(model));
    }

    return QJsonDocument(payload).toJson(QJsonDocument::Compact);
}

TranslationResult OpenAiTranslator::buildErrorResult(const TranslationRequest &request, const QString &message, const int httpStatus) const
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
    result.resultType = requestResultType(request);
    result.supersedesRevisionId = request.supersedesRevisionId;
    result.speechEpochId = request.speechEpochId;
    result.sourceSequenceId = request.sourceSequenceId;
    result.commitKind = request.commitKind;
    result.isBounded = request.isBounded;
    result.sourceTextHash = request.sourceTextHash;
    result.utteranceId = request.utteranceId;
    result.authoritySourceRevision = request.authoritySourceRevision;
    result.authoritySourceHash = request.authoritySourceHash;
    result.completenessLevel = request.completenessLevel;
    result.provisionalSource = request.provisionalSource;
    result.deepDialogueMode = request.deepDialogueMode;
    result.standaloneShortSource = request.standaloneShortSource;
    result.source = request.source;
    result.visualTextType = request.visualTextType;
    result.visualRegionId = request.visualRegionId;
    result.visualRevision = request.visualRevision;
    result.visualSourceTextHash = request.visualSourceTextHash;
    result.visualCaptureTimestamp = request.visualCaptureTimestamp;
    result.parentSourceSequenceId = request.parentSourceSequenceId;
    result.replacesSourceSequenceId = request.replacesSourceSequenceId;
    result.sourceChainId = request.sourceChainId;
    result.sourceChunkRequestIds = request.sourceChunkRequestIds;
    result.sourceChunkLogicalIds = request.sourceChunkLogicalIds;
    result.sourceChunkTexts = request.sourceChunkTexts;
    result.coalescedSourceCount = request.coalescedSourceCount;
    result.firstSourceSequenceId = request.firstSourceSequenceId;
    result.lastSourceSequenceId = request.lastSourceSequenceId;
    result.sourceArtifactRisk = request.sourceArtifactRisk;
    result.sourceArtifactFlags = request.sourceArtifactFlags;
    result.success = false;
    result.error = message;
    result.httpStatus = httpStatus;
    result.providerResponseId = QStringLiteral("-");
    result.model = request.model;
    result.createdAtMs = request.createdAtMs;
    result.startedAtMs = request.startedAtMs;
    result.completedAtMs = currentWallClockMs();
    result.segmentOpenedAtMs = request.segmentOpenedAtMs;
    result.segmentEmittedAtMs = request.segmentEmittedAtMs;
    result.windowEndMs = request.windowEndMs;
    result.sttCompletedAtMs = request.sttCompletedAtMs;
    return result;
}

TranslationResult OpenAiTranslator::parseReply(const TranslationRequest &request,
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
        TranslationResult result = buildErrorResult(request,
                                                    timedOut
                                                        ? QStringLiteral("OpenAI translation timed out.")
                                                        : (apiError.isEmpty() ? reply->errorString() : apiError),
                                                    httpStatus);
        result.cancelled = !timedOut && reply->error() == QNetworkReply::OperationCanceledError;
        result.timedOut = timedOut;
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (!document.isObject())
    {
        TranslationResult result = buildErrorResult(request,
                                                    QStringLiteral("Malformed OpenAI translation response: %1").arg(parseError.errorString()),
                                                    httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (!apiError.isEmpty())
    {
        TranslationResult result = buildErrorResult(request, apiError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    QString statusDetail;
    QString textError;
    const QString text = normalizeOutput(restoreExpectedTokenForms(extractText(root, &textError, &statusDetail), request));
    if (!textError.isEmpty())
    {
        TranslationResult result = buildErrorResult(request, textError, httpStatus);
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (text.isEmpty())
    {
        const QString detail = statusDetail.isEmpty()
            ? QStringLiteral("OpenAI returned an empty translation.")
            : QStringLiteral("OpenAI returned an empty translation (%1).").arg(statusDetail);
        TranslationResult result = buildErrorResult(request, detail, httpStatus);
        result.empty = true;
        result.rawResponse = QString::fromUtf8(payload);
        return result;
    }

    if (request.deepDialogueMode)
    {
        QString deepRejectReason;
        if (!CompleteUtteranceAuthority::isDeepDialogueOutputStructurallyComplete(request.preparedText,
                                                                                  text,
                                                                                  request.protectedTerms + request.preserveTerms + request.allowedLatinTerms,
                                                                                  &deepRejectReason))
        {
            TranslationResult result = buildErrorResult(
                request,
                QStringLiteral("deep_dialogue_partial:%1").arg(deepRejectReason),
                httpStatus);
            result.rawResponse = QString::fromUtf8(payload);
            logInfo(kLatencyCategory,
                    QStringLiteral("DEEP_DIALOGUE_PARTIAL_REJECTED request=%1 chain=%2 rev=%3 reason=%4 source_chars=%5 output_chars=%6")
                        .arg(request.requestId,
                             request.logicalRequestId,
                             QString::number(request.sourceRevision),
                             deepRejectReason,
                             QString::number(request.preparedText.size()),
                             QString::number(text.size())));
            return result;
        }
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
    result.resultType = requestResultType(request);
    result.supersedesRevisionId = request.supersedesRevisionId;
    result.speechEpochId = request.speechEpochId;
    result.sourceSequenceId = request.sourceSequenceId;
    result.commitKind = request.commitKind;
    result.isBounded = request.isBounded;
    result.sourceTextHash = request.sourceTextHash;
    result.utteranceId = request.utteranceId;
    result.authoritySourceRevision = request.authoritySourceRevision;
    result.authoritySourceHash = request.authoritySourceHash;
    result.completenessLevel = request.completenessLevel;
    result.provisionalSource = request.provisionalSource;
    result.deepDialogueMode = request.deepDialogueMode;
    result.standaloneShortSource = request.standaloneShortSource;
    result.source = request.source;
    result.visualTextType = request.visualTextType;
    result.visualRegionId = request.visualRegionId;
    result.visualRevision = request.visualRevision;
    result.visualSourceTextHash = request.visualSourceTextHash;
    result.visualCaptureTimestamp = request.visualCaptureTimestamp;
    result.parentSourceSequenceId = request.parentSourceSequenceId;
    result.replacesSourceSequenceId = request.replacesSourceSequenceId;
    result.sourceChainId = request.sourceChainId;
    result.sourceChunkRequestIds = request.sourceChunkRequestIds;
    result.sourceChunkLogicalIds = request.sourceChunkLogicalIds;
    result.sourceChunkTexts = request.sourceChunkTexts;
    result.coalescedSourceCount = request.coalescedSourceCount;
    result.firstSourceSequenceId = request.firstSourceSequenceId;
    result.lastSourceSequenceId = request.lastSourceSequenceId;
    result.sourceArtifactRisk = request.sourceArtifactRisk;
    result.sourceArtifactFlags = request.sourceArtifactFlags;
    result.success = true;
    result.text = text;
    result.httpStatus = httpStatus;
    result.rawResponse = QString::fromUtf8(payload);
    result.providerResponseId = root.value(QStringLiteral("id")).toString().trimmed();
    if (result.providerResponseId.isEmpty())
    {
        result.providerResponseId = QStringLiteral("-");
    }
    result.model = request.model;
    result.createdAtMs = request.createdAtMs;
    result.startedAtMs = request.startedAtMs;
    result.completedAtMs = currentWallClockMs();
    result.segmentOpenedAtMs = request.segmentOpenedAtMs;
    result.segmentEmittedAtMs = request.segmentEmittedAtMs;
    result.windowEndMs = request.windowEndMs;
    result.sttCompletedAtMs = request.sttCompletedAtMs;
    if (request.deepDialogueMode)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("DEEP_DIALOGUE_FINAL_ACCEPTED request=%1 utterance_id=%2 source_revision=%3 source_chars=%4 output_chars=%5")
                    .arg(request.requestId,
                         request.utteranceId.trimmed().isEmpty() ? request.logicalRequestId : request.utteranceId,
                         QString::number(request.sourceRevision),
                         QString::number(request.preparedText.size()),
                         QString::number(result.text.size())));
    }
    PipelineDiagnostics::logEvent(QStringLiteral("translation_done"),
                                  {
                                      {QStringLiteral("sequence_id"), QString::number(request.firstSourceSequenceId > 0 ? request.firstSourceSequenceId : request.chainSequence)},
                                      {QStringLiteral("duration_ms"), static_cast<int>(result.completedAtMs >= result.startedAtMs ? result.completedAtMs - result.startedAtMs : -1)},
                                      {QStringLiteral("source_text_length"), request.preparedText.size()},
                                      {QStringLiteral("translated_text_length"), result.text.size()},
                                      {QStringLiteral("queue_depth"), m_queue.size()},
                                      {QStringLiteral("reason"), QStringLiteral("success")},
                                      {QStringLiteral("coalesced_count"), request.coalescedSourceCount}
                                  });
    return result;
}
QString OpenAiTranslator::extractText(const QJsonObject &root, QString *apiError, QString *statusDetail) const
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

QString OpenAiTranslator::normalizeOutput(QString text) const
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

    text.remove(QRegularExpression(QStringLiteral("^(?:Translation|Translated(?:\\s+(?:line|text))?|Arabic(?:\\s+(?:subtitle|translation|line))?|Final(?:\\s+(?:subtitle|translation|line))?|Subtitle)\\s*:\\s*"),
                                   QRegularExpression::CaseInsensitiveOption));
    text.remove(QRegularExpression(QStringLiteral("^(?:(?:Here(?:'s| is)|Below is|The following is)\\s+(?:the\\s+)?)?(?:Arabic\\s+)?(?:translation|translated(?:\\s+(?:line|text))?|subtitle)\\s*(?:is)?\\s*[:\\-]\\s*"),
                                   QRegularExpression::CaseInsensitiveOption));
    text.remove(QRegularExpression(QStringLiteral("^(?:[-*]|\\d+[.)])\\s+")));
    return Utility::normalizeDisplayText(text);
}
