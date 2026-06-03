#include "feed/game_memory_runtime_pipeline.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "feed/game_memory_prompt_payload_model.h"
#include "feed/game_memory_read_model.h"
#include "feed/game_memory_retrieval_policy_model.h"
#include "feed/game_memory_runtime_eligibility_model.h"

#include <QJsonObject>

namespace
{
void logPipelineEvent(const QString &eventName,
                      const GameMemoryRuntimePipelineRequest &request,
                      const GameMemoryRuntimePipelineResult &result)
{
    if (!request.diagnosticsEnabled)
    {
        return;
    }

    QJsonObject fields;
    fields.insert(QStringLiteral("pipelineEnabled"), result.enabled);
    fields.insert(QStringLiteral("promptContextEnabled"), request.promptContextEnabled);
    fields.insert(QStringLiteral("gameMemoryEnabled"), request.gameMemoryEnabled);
    fields.insert(QStringLiteral("translationFeedEnabled"), request.translationFeedEnabled);
    fields.insert(QStringLiteral("userCorrectionsEnabled"), request.userCorrectionsEnabled);
    fields.insert(QStringLiteral("gameId"), request.gameId);
    fields.insert(QStringLiteral("profileId"), request.profileId);
    fields.insert(QStringLiteral("sourceLanguage"), request.sourceLanguage);
    fields.insert(QStringLiteral("targetLanguage"), request.targetLanguage);
    fields.insert(QStringLiteral("readbackCount"), result.readbackCount);
    fields.insert(QStringLiteral("eligibleCount"), result.eligibleCount);
    fields.insert(QStringLiteral("selectedCount"), result.selectedCount);
    fields.insert(QStringLiteral("blockedCount"), result.blockedCount);
    fields.insert(QStringLiteral("emittedCount"), result.emittedCount);
    fields.insert(QStringLiteral("reason"), result.reason);
    fields.insert(QStringLiteral("payloadProduced"), result.payloadProduced);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);

    logInfo(QStringLiteral("GameMemoryRuntimePipeline"),
            QStringLiteral("%1 pipelineEnabled=%2 promptContextEnabled=%3 gameMemoryEnabled=%4 translationFeedEnabled=%5 userCorrectionsEnabled=%6 gameId=%7 profileId=%8 sourceLanguage=%9 targetLanguage=%10 readbackCount=%11 eligibleCount=%12 selectedCount=%13 blockedCount=%14 emittedCount=%15 reason=%16 payloadProduced=%17 fullTextLogged=false")
                .arg(eventName,
                     result.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     request.promptContextEnabled ? QStringLiteral("true") : QStringLiteral("false"),
                     request.gameMemoryEnabled ? QStringLiteral("true") : QStringLiteral("false"),
                     request.translationFeedEnabled ? QStringLiteral("true") : QStringLiteral("false"),
                     request.userCorrectionsEnabled ? QStringLiteral("true") : QStringLiteral("false"),
                     request.gameId.isEmpty() ? QStringLiteral("-") : request.gameId,
                     request.profileId.isEmpty() ? QStringLiteral("-") : request.profileId,
                     request.sourceLanguage.isEmpty() ? QStringLiteral("-") : request.sourceLanguage,
                     request.targetLanguage.isEmpty() ? QStringLiteral("-") : request.targetLanguage,
                     QString::number(result.readbackCount),
                     QString::number(result.eligibleCount),
                     QString::number(result.selectedCount),
                     QString::number(result.blockedCount),
                     QString::number(result.emittedCount),
                     result.reason.isEmpty() ? QStringLiteral("-") : result.reason,
                     result.payloadProduced ? QStringLiteral("true") : QStringLiteral("false")));
}

GameMemoryRuntimePipelineResult skippedResult(const GameMemoryRuntimePipelineRequest &request,
                                              const QString &reason,
                                              const bool enabled)
{
    GameMemoryRuntimePipelineResult result;
    result.enabled = enabled;
    result.reason = reason;
    logPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_PIPELINE_SKIPPED"),
                     request,
                     result);
    logPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_PIPELINE_SUMMARY"),
                     request,
                     result);
    return result;
}

GameMemoryRuntimePipelineResult blockedResult(const GameMemoryRuntimePipelineRequest &request,
                                              GameMemoryRuntimePipelineResult result,
                                              const QString &reason)
{
    result.payloadProduced = false;
    result.payloadText.clear();
    result.emittedCount = 0;
    result.reason = reason;
    logPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_PIPELINE_BLOCKED"),
                     request,
                     result);
    logPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_PIPELINE_SUMMARY"),
                     request,
                     result);
    return result;
}

QString firstGateBlocker(const GameMemoryRuntimePipelineRequest &request)
{
    if (!request.translationFeedEnabled)
    {
        return QStringLiteral("translation_feed_disabled");
    }
    if (!request.userCorrectionsEnabled)
    {
        return QStringLiteral("user_corrections_disabled");
    }
    if (!request.gameMemoryEnabled)
    {
        return QStringLiteral("game_memory_disabled");
    }
    if (!request.promptContextEnabled)
    {
        return QStringLiteral("prompt_context_disabled");
    }
    return {};
}
}

GameMemoryRuntimePipelineResult GameMemoryRuntimePipeline::buildPayload(
    const GameMemoryModel *memoryModel,
    const GameMemoryRuntimePipelineRequest &request) const
{
    if (!request.enabled)
    {
        return skippedResult(request, QStringLiteral("runtime_memory_pipeline_disabled"), false);
    }

    const QString gateBlocker = firstGateBlocker(request);
    if (!gateBlocker.isEmpty())
    {
        return skippedResult(request, gateBlocker, true);
    }

    GameMemoryRuntimePipelineResult result;
    result.enabled = true;

    if (memoryModel == nullptr)
    {
        return blockedResult(request, result, QStringLiteral("memory_model_unavailable"));
    }

    const GameMemoryReadModel readModel(memoryModel);
    const GameMemoryReadbackResult readback = readModel.snapshot(true);
    result.readbackCount = readback.recordCount;
    if (!readback.published)
    {
        return blockedResult(request, result, QStringLiteral("readback_not_published"));
    }
    if (readback.recordCount <= 0)
    {
        return blockedResult(request, result, QStringLiteral("no_memory_records"));
    }

    GameMemoryRuntimeScope scope;
    scope.enabled = true;
    scope.gameId = request.gameId;
    scope.profileId = request.profileId;
    scope.profileKey = request.profileKey;
    scope.sourceLanguage = request.sourceLanguage;
    scope.targetLanguage = request.targetLanguage;
    scope.profileRequired = request.profileRequired;
    scope.diagnosticsEnabled = request.diagnosticsEnabled;

    const GameMemoryRuntimeEligibilitySnapshot eligibility =
        GameMemoryRuntimeEligibilityModel().evaluateSnapshot(readback, scope);
    result.eligibleCount = eligibility.eligibleCount;
    result.blockedCount = eligibility.blockedCount;
    if (!eligibility.published)
    {
        return blockedResult(request, result, QStringLiteral("no_eligible_memory"));
    }
    if (eligibility.eligibleCount <= 0)
    {
        return blockedResult(request, result, QStringLiteral("no_eligible_memory"));
    }

    GameMemoryRetrievalRequest retrievalRequest;
    retrievalRequest.enabled = true;
    retrievalRequest.gameId = request.gameId;
    retrievalRequest.profileId = request.profileId;
    retrievalRequest.profileKey = request.profileKey;
    retrievalRequest.sourceLanguage = request.sourceLanguage;
    retrievalRequest.targetLanguage = request.targetLanguage;
    retrievalRequest.phraseIdentityId = request.phraseIdentityId;
    retrievalRequest.sourceHash = request.sourceHash.trimmed().isEmpty()
        ? request.currentSourceTextHash
        : request.sourceHash;
    retrievalRequest.maxRecords = request.maxRecords;
    retrievalRequest.maxCharsPerRecord = request.maxCharsPerRecord;
    retrievalRequest.maxTotalChars = request.maxTotalChars;
    retrievalRequest.maxSourcePhraseChars = request.maxSourcePhraseChars;
    retrievalRequest.maxCorrectedTextChars = request.maxCorrectedTextChars;
    retrievalRequest.profileRequired = request.profileRequired;
    retrievalRequest.allowProbeText = true;
    retrievalRequest.diagnosticsEnabled = request.diagnosticsEnabled;

    const GameMemoryRetrievalResult retrieval =
        GameMemoryRetrievalPolicyModel().retrieve(memoryModel->records(),
                                                  eligibility.entries,
                                                  retrievalRequest);
    result.selectedCount = retrieval.selectedCount;
    result.blockedCount = retrieval.blockedCount;
    if (!retrieval.published)
    {
        return blockedResult(request, result, QStringLiteral("retrieval_not_published"));
    }
    if (retrieval.selectedCount <= 0)
    {
        return blockedResult(request,
                             result,
                             retrieval.budgetBlockedCount > 0
                                 ? QStringLiteral("payload_budget_blocked")
                                 : QStringLiteral("no_retrieved_memory"));
    }

    GameMemoryPromptPayloadOptions payloadOptions;
    payloadOptions.enabled = true;
    payloadOptions.maxRecords = request.maxRecords;
    payloadOptions.maxSourcePhraseChars = request.maxSourcePhraseChars;
    payloadOptions.maxCorrectedTextChars = request.maxCorrectedTextChars;
    payloadOptions.maxTotalChars = request.maxTotalChars;
    payloadOptions.maxPromptTokens = request.maxPromptTokens;
    payloadOptions.allowPayloadText = true;
    payloadOptions.diagnosticsEnabled = request.diagnosticsEnabled;

    const GameMemoryPromptPayloadResult payload =
        GameMemoryPromptPayloadModel().buildPayload(retrieval, payloadOptions);
    result.emittedCount = payload.emittedCount;
    result.blockedCount += payload.skippedCount;
    if (!payload.produced || payload.emittedCount <= 0)
    {
        return blockedResult(request,
                             result,
                             payload.budgetBlockedCount > 0
                                 ? QStringLiteral("payload_budget_blocked")
                                 : QStringLiteral("payload_not_produced"));
    }
    if (payload.payloadText.trimmed().isEmpty())
    {
        return blockedResult(request, result, QStringLiteral("payload_empty"));
    }

    result.payloadProduced = true;
    result.payloadText = payload.payloadText;
    result.reason = QStringLiteral("runtime_memory_payload_produced");
    logPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_PIPELINE_PRODUCED"),
                     request,
                     result);
    logPipelineEvent(QStringLiteral("LIVEGAME_PHASE4_GAME_MEMORY_RUNTIME_PIPELINE_SUMMARY"),
                     request,
                     result);
    return result;
}
