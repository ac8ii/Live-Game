#include "feed/game_memory_prompt_payload_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QJsonObject>

#include <algorithm>

namespace
{
constexpr int kDefaultMaxRecords = 3;
constexpr int kDefaultMaxSourcePhraseChars = 80;
constexpr int kDefaultMaxCorrectedTextChars = 100;
constexpr int kDefaultMaxTotalChars = 600;
constexpr int kDefaultMaxPromptTokens = 160;

struct EffectiveOptions
{
    int maxRecords = kDefaultMaxRecords;
    int maxSourcePhraseChars = kDefaultMaxSourcePhraseChars;
    int maxCorrectedTextChars = kDefaultMaxCorrectedTextChars;
    int maxTotalChars = kDefaultMaxTotalChars;
    int maxPromptTokens = kDefaultMaxPromptTokens;
    bool allowPayloadText = false;
};

struct RankedSelectedEntry
{
    GameMemoryRetrievalSelectedEntry entry;
    int inputIndex = 0;
};

int positiveOrDefault(const int value, const int defaultValue)
{
    return value > 0 ? value : defaultValue;
}

EffectiveOptions effectiveOptionsFor(const GameMemoryPromptPayloadOptions &options)
{
    EffectiveOptions effective;
    effective.maxRecords = positiveOrDefault(options.maxRecords, kDefaultMaxRecords);
    effective.maxSourcePhraseChars =
        positiveOrDefault(options.maxSourcePhraseChars, kDefaultMaxSourcePhraseChars);
    effective.maxCorrectedTextChars =
        positiveOrDefault(options.maxCorrectedTextChars, kDefaultMaxCorrectedTextChars);
    effective.maxTotalChars = positiveOrDefault(options.maxTotalChars, kDefaultMaxTotalChars);
    effective.maxPromptTokens = positiveOrDefault(options.maxPromptTokens, kDefaultMaxPromptTokens);
    effective.allowPayloadText = options.allowPayloadText;
    return effective;
}

bool isBidiControl(const QChar ch)
{
    const ushort unicode = ch.unicode();
    return unicode == 0x202A
        || unicode == 0x202B
        || unicode == 0x202C
        || unicode == 0x202D
        || unicode == 0x202E
        || unicode == 0x2066
        || unicode == 0x2067
        || unicode == 0x2068
        || unicode == 0x2069
        || unicode == 0x200E
        || unicode == 0x200F;
}

QString sanitizeMemoryText(const QString &text)
{
    QString sanitized;
    sanitized.reserve(text.size());
    bool previousSpace = false;
    for (const QChar ch : text)
    {
        if (isBidiControl(ch))
        {
            continue;
        }

        const ushort unicode = ch.unicode();
        const bool safeWhitespace = ch == QLatin1Char('\r')
            || ch == QLatin1Char('\n')
            || ch == QLatin1Char('\t');
        if (safeWhitespace)
        {
            if (!previousSpace)
            {
                sanitized.append(QLatin1Char(' '));
                previousSpace = true;
            }
            continue;
        }
        if (unicode < 0x20 || unicode == 0x7F)
        {
            continue;
        }
        if (ch.isSpace())
        {
            if (!previousSpace)
            {
                sanitized.append(QLatin1Char(' '));
                previousSpace = true;
            }
            continue;
        }

        sanitized.append(ch);
        previousSpace = false;
    }
    return sanitized.trimmed();
}

QString escapedPayloadText(const QString &text)
{
    QString escaped = text;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return escaped;
}

QString renderPayload(const QVector<GameMemoryPromptPayloadEntry> &entries)
{
    if (entries.isEmpty())
    {
        return {};
    }

    QString payload = QStringLiteral("MEMORY REFERENCES:");
    for (const GameMemoryPromptPayloadEntry &entry : entries)
    {
        payload += QStringLiteral("\n- Source: \"%1\"\n  Preferred translation: \"%2\"\n  Scope: current game/profile/language only\n  Rule: use only if relevant to the current source phrase")
            .arg(escapedPayloadText(entry.sanitizedSource),
                 escapedPayloadText(entry.sanitizedPreferredTranslation));
    }
    return payload;
}

int estimatedPromptTokensFor(const QString &payload)
{
    return (payload.size() + 3) / 4;
}

bool compareRankedEntries(const RankedSelectedEntry &left, const RankedSelectedEntry &right)
{
    if (left.entry.rank != right.entry.rank)
    {
        if (left.entry.rank <= 0)
        {
            return false;
        }
        if (right.entry.rank <= 0)
        {
            return true;
        }
        return left.entry.rank < right.entry.rank;
    }
    return left.inputIndex < right.inputIndex;
}

void logPayloadEvent(const QString &eventName,
                     const GameMemoryPromptPayloadResult &result,
                     const GameMemoryPromptPayloadBlockedEntry *blockedEntry = nullptr)
{
    if (!result.diagnosticsEnabled)
    {
        return;
    }

    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), result.enabled);
    fields.insert(QStringLiteral("produced"), result.produced);
    fields.insert(QStringLiteral("reason"), blockedEntry == nullptr ? result.reason : blockedEntry->reason);
    fields.insert(QStringLiteral("selectedInputCount"), result.selectedInputCount);
    fields.insert(QStringLiteral("emittedCount"), result.emittedCount);
    fields.insert(QStringLiteral("skippedCount"), result.skippedCount);
    fields.insert(QStringLiteral("budgetBlockedCount"), result.budgetBlockedCount);
    fields.insert(QStringLiteral("sanitizedEmptyCount"), result.sanitizedEmptyCount);
    fields.insert(QStringLiteral("promptReadyCount"), result.promptReadyCount);
    fields.insert(QStringLiteral("totalChars"), result.totalChars);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    if (blockedEntry != nullptr)
    {
        fields.insert(QStringLiteral("memoryRecordId"), blockedEntry->memoryRecordId);
        fields.insert(QStringLiteral("phraseIdentityId"), blockedEntry->phraseIdentityId);
    }
    PipelineDiagnostics::logEvent(eventName, fields);

    QString message = QStringLiteral("%1 enabled=%2 produced=%3 reason=%4 selectedInputCount=%5 emittedCount=%6 skippedCount=%7 budgetBlockedCount=%8 sanitizedEmptyCount=%9 promptReadyCount=%10 totalChars=%11 fullTextLogged=false")
        .arg(eventName,
             result.enabled ? QStringLiteral("true") : QStringLiteral("false"),
             result.produced ? QStringLiteral("true") : QStringLiteral("false"),
             (blockedEntry == nullptr ? result.reason : blockedEntry->reason).isEmpty()
                 ? QStringLiteral("-")
                 : (blockedEntry == nullptr ? result.reason : blockedEntry->reason),
             QString::number(result.selectedInputCount),
             QString::number(result.emittedCount),
             QString::number(result.skippedCount),
             QString::number(result.budgetBlockedCount),
             QString::number(result.sanitizedEmptyCount),
             QString::number(result.promptReadyCount),
             QString::number(result.totalChars));
    if (blockedEntry != nullptr)
    {
        message += QStringLiteral(" memoryRecordId=%1 phraseIdentityId=%2")
            .arg(blockedEntry->memoryRecordId.isEmpty() ? QStringLiteral("-") : blockedEntry->memoryRecordId,
                 blockedEntry->phraseIdentityId.isEmpty() ? QStringLiteral("-") : blockedEntry->phraseIdentityId);
    }
    logInfo(QStringLiteral("GameMemoryPromptPayload"), message);
}

void addBlocked(GameMemoryPromptPayloadResult *result,
                const GameMemoryRetrievalSelectedEntry &entry,
                const QString &reason)
{
    if (result == nullptr)
    {
        return;
    }

    GameMemoryPromptPayloadBlockedEntry blocked;
    blocked.memoryRecordId = entry.memoryRecordId;
    blocked.phraseIdentityId = entry.phraseIdentityId;
    blocked.reason = reason;
    result->blocked.append(blocked);
    result->skippedCount = result->blocked.size();
    if (reason.contains(QStringLiteral("budget"))
        || reason.endsWith(QStringLiteral("_too_long"))
        || reason == QStringLiteral("max_records_exceeded"))
    {
        ++result->budgetBlockedCount;
    }
    if (reason.startsWith(QStringLiteral("sanitized_empty")))
    {
        ++result->sanitizedEmptyCount;
    }
    logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_BLOCKED"),
                    *result,
                    &result->blocked.last());
}

GameMemoryPromptPayloadEntry payloadEntryFor(const GameMemoryRetrievalSelectedEntry &selected,
                                             const QString &sanitizedSource,
                                             const QString &sanitizedTranslation)
{
    GameMemoryPromptPayloadEntry entry;
    entry.memoryRecordId = selected.memoryRecordId;
    entry.phraseIdentityId = selected.phraseIdentityId;
    entry.gameId = selected.gameId;
    entry.profileId = selected.profileId;
    entry.sourceLanguage = selected.sourceLanguage;
    entry.targetLanguage = selected.targetLanguage;
    entry.sanitizedSource = sanitizedSource;
    entry.sanitizedPreferredTranslation = sanitizedTranslation;
    entry.sourceLength = sanitizedSource.size();
    entry.preferredTranslationLength = sanitizedTranslation.size();
    entry.rank = selected.rank;
    entry.promptReady = true;
    entry.reason = QStringLiteral("prompt_safe_reference");
    return entry;
}
}

GameMemoryPromptPayloadResult GameMemoryPromptPayloadModel::buildPayload(
    const GameMemoryRetrievalResult &retrieval,
    const GameMemoryPromptPayloadOptions &options) const
{
    GameMemoryPromptPayloadResult result;
    result.enabled = options.enabled;
    result.diagnosticsEnabled = options.diagnosticsEnabled;
    result.selectedInputCount = retrieval.selected.size();

    if (!options.enabled)
    {
        result.reason = QStringLiteral("prompt_payload_disabled");
        logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SKIPPED"),
                        result);
        logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SUMMARY"),
                        result);
        return result;
    }

    const EffectiveOptions effective = effectiveOptionsFor(options);
    if (!effective.allowPayloadText)
    {
        result.reason = QStringLiteral("payload_text_not_allowed");
        logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SKIPPED"),
                        result);
        logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SUMMARY"),
                        result);
        return result;
    }
    if (!retrieval.published)
    {
        result.reason = QStringLiteral("retrieval_not_published");
        logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SKIPPED"),
                        result);
        logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SUMMARY"),
                        result);
        return result;
    }
    if (retrieval.selected.isEmpty())
    {
        result.reason = QStringLiteral("no_selected_memory");
        logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SKIPPED"),
                        result);
        logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SUMMARY"),
                        result);
        return result;
    }

    QVector<RankedSelectedEntry> ranked;
    ranked.reserve(retrieval.selected.size());
    for (int i = 0; i < retrieval.selected.size(); ++i)
    {
        RankedSelectedEntry rankedEntry;
        rankedEntry.entry = retrieval.selected.at(i);
        rankedEntry.inputIndex = i;
        ranked.append(rankedEntry);
    }
    std::stable_sort(ranked.begin(), ranked.end(), compareRankedEntries);

    QVector<GameMemoryPromptPayloadEntry> pendingEntries;
    for (const RankedSelectedEntry &rankedEntry : std::as_const(ranked))
    {
        const GameMemoryRetrievalSelectedEntry &selected = rankedEntry.entry;
        if (pendingEntries.size() >= effective.maxRecords)
        {
            addBlocked(&result, selected, QStringLiteral("max_records_exceeded"));
            continue;
        }
        if (selected.promptReady)
        {
            addBlocked(&result, selected, QStringLiteral("retrieval_prompt_ready_unexpected"));
            continue;
        }
        if (!selected.probeTextIncluded
            && selected.probeSourceText.isEmpty()
            && selected.probeCorrectedTranslatedText.isEmpty())
        {
            addBlocked(&result, selected, QStringLiteral("probe_text_missing"));
            continue;
        }

        const QString sanitizedSource = sanitizeMemoryText(selected.probeSourceText);
        const QString sanitizedTranslation = sanitizeMemoryText(selected.probeCorrectedTranslatedText);
        if (sanitizedSource.isEmpty())
        {
            addBlocked(&result, selected, QStringLiteral("sanitized_empty_source"));
            continue;
        }
        if (sanitizedTranslation.isEmpty())
        {
            addBlocked(&result, selected, QStringLiteral("sanitized_empty_correction"));
            continue;
        }
        if (sanitizedSource.size() > effective.maxSourcePhraseChars)
        {
            addBlocked(&result, selected, QStringLiteral("source_text_too_long"));
            continue;
        }
        if (sanitizedTranslation.size() > effective.maxCorrectedTextChars)
        {
            addBlocked(&result, selected, QStringLiteral("corrected_text_too_long"));
            continue;
        }

        QVector<GameMemoryPromptPayloadEntry> candidateEntries = pendingEntries;
        candidateEntries.append(payloadEntryFor(selected, sanitizedSource, sanitizedTranslation));
        const QString candidatePayload = renderPayload(candidateEntries);
        if (candidatePayload.size() > effective.maxTotalChars)
        {
            addBlocked(&result, selected, QStringLiteral("total_budget_exceeded"));
            continue;
        }
        if (estimatedPromptTokensFor(candidatePayload) > effective.maxPromptTokens)
        {
            addBlocked(&result, selected, QStringLiteral("prompt_token_budget_exceeded"));
            continue;
        }

        pendingEntries = candidateEntries;
        result.payloadText = candidatePayload;
        result.totalChars = result.payloadText.size();
    }

    result.entries = pendingEntries;
    result.emittedCount = result.entries.size();
    result.promptReadyCount = 0;
    for (const GameMemoryPromptPayloadEntry &entry : std::as_const(result.entries))
    {
        if (entry.promptReady)
        {
            ++result.promptReadyCount;
        }
    }
    result.produced = result.emittedCount > 0;
    result.reason = result.produced
        ? QStringLiteral("prompt_payload_produced")
        : QStringLiteral("no_prompt_safe_entries");
    if (!result.produced)
    {
        result.payloadText.clear();
        result.totalChars = 0;
    }

    logPayloadEvent(result.produced
                        ? QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_PRODUCED")
                        : QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SKIPPED"),
                    result);
    logPayloadEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_PROMPT_PAYLOAD_SUMMARY"),
                    result);
    return result;
}
