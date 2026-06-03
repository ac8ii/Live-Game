#include "core/feature_flags.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QJsonObject>
#include <QStringList>

namespace
{

QString boolLabel(const bool value)
{
    return value ? QStringLiteral("true") : QStringLiteral("false");
}

void logPhase0Event(const QString &eventName, QJsonObject fields, const QString &message)
{
    logInfo(QStringLiteral("Phase0Guardrails"), message);
    PipelineDiagnostics::logEvent(eventName, fields);
}

Phase0OwnerDeclaration ownerDeclaration(const QString &domain,
                                        const QString &owner,
                                        const QString &mode,
                                        const QString &flagName,
                                        const bool enabled,
                                        const bool conflict,
                                        const QString &note)
{
    Phase0OwnerDeclaration declaration;
    declaration.domain = domain;
    declaration.owner = owner;
    declaration.mode = mode;
    declaration.flagName = flagName;
    declaration.enabled = enabled;
    declaration.conflict = conflict;
    declaration.note = note;
    return declaration;
}

QJsonObject ownerFields(const Phase0OwnerDeclaration &declaration)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("domain"), declaration.domain);
    fields.insert(QStringLiteral("owner"), declaration.owner);
    fields.insert(QStringLiteral("mode"), declaration.mode);
    fields.insert(QStringLiteral("enabled"), declaration.enabled);
    fields.insert(QStringLiteral("conflict"), declaration.conflict);
    fields.insert(QStringLiteral("note"), declaration.note);
    if (!declaration.flagName.isEmpty())
    {
        fields.insert(QStringLiteral("flag"), declaration.flagName);
    }
    return fields;
}

} // namespace

bool CompanionFeatureFlags::isEnabled(const CompanionFeatureFlag flag) const
{
    return companionFeatureFlagValue(*this, flag);
}

QList<CompanionFeatureFlag> allCompanionFeatureFlags()
{
    return {
        CompanionFeatureFlag::ProgressiveSubtitlesV2,
        CompanionFeatureFlag::TranslationFeed,
        CompanionFeatureFlag::UserCorrections,
        CompanionFeatureFlag::GameMemory,
        CompanionFeatureFlag::GameMemoryPromptContext,
        CompanionFeatureFlag::GameMemoryRuntimePipeline,
        CompanionFeatureFlag::OverlayWidgets,
        CompanionFeatureFlag::OverlayShadowDiagnostics,
        CompanionFeatureFlag::QuestAssistV2,
        CompanionFeatureFlag::NyraLight
    };
}

QString companionFeatureFlagName(const CompanionFeatureFlag flag)
{
    switch (flag)
    {
    case CompanionFeatureFlag::ProgressiveSubtitlesV2:
        return QStringLiteral("LIVEGAME_ENABLE_PROGRESSIVE_SUBTITLES_V2");
    case CompanionFeatureFlag::TranslationFeed:
        return QStringLiteral("LIVEGAME_ENABLE_TRANSLATION_FEED");
    case CompanionFeatureFlag::UserCorrections:
        return QStringLiteral("LIVEGAME_ENABLE_USER_CORRECTIONS");
    case CompanionFeatureFlag::GameMemory:
        return QStringLiteral("LIVEGAME_ENABLE_GAME_MEMORY");
    case CompanionFeatureFlag::GameMemoryPromptContext:
        return QStringLiteral("LIVEGAME_ENABLE_GAME_MEMORY_PROMPT_CONTEXT");
    case CompanionFeatureFlag::GameMemoryRuntimePipeline:
        return QStringLiteral("LIVEGAME_ENABLE_GAME_MEMORY_RUNTIME_PIPELINE");
    case CompanionFeatureFlag::OverlayWidgets:
        return QStringLiteral("LIVEGAME_ENABLE_OVERLAY_WIDGETS");
    case CompanionFeatureFlag::OverlayShadowDiagnostics:
        return QStringLiteral("LIVEGAME_ENABLE_OVERLAY_SHADOW_DIAGNOSTICS");
    case CompanionFeatureFlag::QuestAssistV2:
        return QStringLiteral("LIVEGAME_ENABLE_QUEST_ASSIST_V2");
    case CompanionFeatureFlag::NyraLight:
        return QStringLiteral("LIVEGAME_ENABLE_NYRA_LIGHT");
    }

    return QStringLiteral("LIVEGAME_ENABLE_UNKNOWN");
}

QString companionFeatureFlagStorageKey(const CompanionFeatureFlag flag)
{
    switch (flag)
    {
    case CompanionFeatureFlag::ProgressiveSubtitlesV2:
        return QStringLiteral("features/progressive_subtitles_v2");
    case CompanionFeatureFlag::TranslationFeed:
        return QStringLiteral("features/translation_feed");
    case CompanionFeatureFlag::UserCorrections:
        return QStringLiteral("features/user_corrections");
    case CompanionFeatureFlag::GameMemory:
        return QStringLiteral("features/game_memory");
    case CompanionFeatureFlag::GameMemoryPromptContext:
        return QStringLiteral("features/game_memory_prompt_context");
    case CompanionFeatureFlag::GameMemoryRuntimePipeline:
        return QStringLiteral("features/game_memory_runtime_pipeline");
    case CompanionFeatureFlag::OverlayWidgets:
        return QStringLiteral("features/overlay_widgets");
    case CompanionFeatureFlag::OverlayShadowDiagnostics:
        return QStringLiteral("features/overlay_shadow_diagnostics");
    case CompanionFeatureFlag::QuestAssistV2:
        return QStringLiteral("features/quest_assist_v2");
    case CompanionFeatureFlag::NyraLight:
        return QStringLiteral("features/nyra_light");
    }

    return QStringLiteral("features/unknown");
}

bool companionFeatureFlagValue(const CompanionFeatureFlags &flags, const CompanionFeatureFlag flag)
{
    switch (flag)
    {
    case CompanionFeatureFlag::ProgressiveSubtitlesV2:
        return flags.progressiveSubtitlesV2;
    case CompanionFeatureFlag::TranslationFeed:
        return flags.translationFeed;
    case CompanionFeatureFlag::UserCorrections:
        return flags.userCorrections;
    case CompanionFeatureFlag::GameMemory:
        return flags.gameMemory;
    case CompanionFeatureFlag::GameMemoryPromptContext:
        return flags.gameMemoryPromptContext;
    case CompanionFeatureFlag::GameMemoryRuntimePipeline:
        return flags.gameMemoryRuntimePipeline;
    case CompanionFeatureFlag::OverlayWidgets:
        return flags.overlayWidgets;
    case CompanionFeatureFlag::OverlayShadowDiagnostics:
        return flags.overlayShadowDiagnostics;
    case CompanionFeatureFlag::QuestAssistV2:
        return flags.questAssistV2;
    case CompanionFeatureFlag::NyraLight:
        return flags.nyraLight;
    }

    return false;
}

void setCompanionFeatureFlagValue(CompanionFeatureFlags *flags, const CompanionFeatureFlag flag, const bool enabled)
{
    if (flags == nullptr)
    {
        return;
    }

    switch (flag)
    {
    case CompanionFeatureFlag::ProgressiveSubtitlesV2:
        flags->progressiveSubtitlesV2 = enabled;
        break;
    case CompanionFeatureFlag::TranslationFeed:
        flags->translationFeed = enabled;
        break;
    case CompanionFeatureFlag::UserCorrections:
        flags->userCorrections = enabled;
        break;
    case CompanionFeatureFlag::GameMemory:
        flags->gameMemory = enabled;
        break;
    case CompanionFeatureFlag::GameMemoryPromptContext:
        flags->gameMemoryPromptContext = enabled;
        break;
    case CompanionFeatureFlag::GameMemoryRuntimePipeline:
        flags->gameMemoryRuntimePipeline = enabled;
        break;
    case CompanionFeatureFlag::OverlayWidgets:
        flags->overlayWidgets = enabled;
        break;
    case CompanionFeatureFlag::OverlayShadowDiagnostics:
        flags->overlayShadowDiagnostics = enabled;
        break;
    case CompanionFeatureFlag::QuestAssistV2:
        flags->questAssistV2 = enabled;
        break;
    case CompanionFeatureFlag::NyraLight:
        flags->nyraLight = enabled;
        break;
    }
}

QString companionFeatureFlagsSummary(const CompanionFeatureFlags &flags)
{
    QStringList parts;
    for (const CompanionFeatureFlag flag : allCompanionFeatureFlags())
    {
        parts << QStringLiteral("%1=%2")
            .arg(companionFeatureFlagName(flag), boolLabel(companionFeatureFlagValue(flags, flag)));
    }
    return parts.join(QLatin1Char(' '));
}

QList<Phase0OwnerDeclaration> phase0OwnerDeclarations(const CompanionFeatureFlags &flags,
                                                      const QString &pipelineModeLabel)
{
    const bool streamingTranscriptAuthority = pipelineModeLabel == QStringLiteral("StreamingTranscriptAuthority");
    const QString sttOwner = streamingTranscriptAuthority
        ? QStringLiteral("StreamingTranscriptAuthority/OpenAIRealtimeTranscriptionClient")
        : QStringLiteral("SpeechSegmenter/SpeechToTextEngine");

    return {
        ownerDeclaration(QStringLiteral("AudioCapture"),
                         QStringLiteral("AppController/WasapiLoopbackCapture"),
                         pipelineModeLabel,
                         {},
                         false,
                         false,
                         QStringLiteral("canonical WASAPI loopback capture path")),
        ownerDeclaration(QStringLiteral("STT"),
                         sttOwner,
                         pipelineModeLabel,
                         {},
                         false,
                         false,
                         QStringLiteral("mode-selected STT owner; no companion owner added")),
        ownerDeclaration(QStringLiteral("Translation"),
                         QStringLiteral("AppController/TranslationContextBuilder/OpenAiTranslator"),
                         pipelineModeLabel,
                         {},
                         false,
                         false,
                         QStringLiteral("canonical translation request path")),
        ownerDeclaration(QStringLiteral("SubtitlePresentation"),
                         QStringLiteral("AppController::presentTranslationLine/DialogueDisplayCommitGate"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::ProgressiveSubtitlesV2),
                         flags.progressiveSubtitlesV2,
                         false,
                         QStringLiteral("existing subtitle presentation path remains canonical")),
        ownerDeclaration(QStringLiteral("OverlayRendering"),
                         QStringLiteral("OverlayWindow"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::OverlayWidgets),
                         flags.overlayWidgets,
                         false,
                         QStringLiteral("existing overlay runtime remains canonical")),
        ownerDeclaration(QStringLiteral("OverlayShadowDiagnostics"),
                         QStringLiteral("OverlayHost/OverlaySubtitleShadowObserver"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::OverlayShadowDiagnostics),
                         flags.overlayShadowDiagnostics,
                         false,
                         QStringLiteral("diagnostic-only shadow copies; OverlayWindow remains the production renderer")),
        ownerDeclaration(QStringLiteral("TranslationFeed"),
                         QStringLiteral("MainWindow in-memory feed"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::TranslationFeed),
                         flags.translationFeed,
                         false,
                         QStringLiteral("temporary UI-owned feed; no durable companion feed owner yet")),
        ownerDeclaration(QStringLiteral("UserCorrections"),
                         QStringLiteral("TranslationCorrectionModel/TranslationCorrectionStore"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::UserCorrections),
                         flags.userCorrections,
                         false,
                         QStringLiteral("local correction records only; no prompt injection or memory learning")),
        ownerDeclaration(QStringLiteral("GameMemory"),
                         QStringLiteral("GameProfile/Terminology/ProperNoun/RuntimeTermMemory"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::GameMemory),
                         flags.gameMemory,
                         false,
                         QStringLiteral("profile and term systems exist; no durable correction memory owner yet")),
        ownerDeclaration(QStringLiteral("GameMemoryPromptContext"),
                         QStringLiteral("TranslationContextBuilder/OpenAiTranslator"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::GameMemoryPromptContext),
                         flags.gameMemoryPromptContext,
                         false,
                         QStringLiteral("default-off prebuilt prompt-safe payload context only; no retrieval or store owner")),
        ownerDeclaration(QStringLiteral("GameMemoryRuntimePipeline"),
                         QStringLiteral("AppController/GameMemoryRuntimePipelineProvider/GameMemoryRuntimePipeline"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::GameMemoryRuntimePipeline),
                         flags.gameMemoryRuntimePipeline,
                         false,
                         QStringLiteral("default-off controlled AppController provider wiring only; no default runtime memory consumption")),
        ownerDeclaration(QStringLiteral("QuestAssist"),
                         QStringLiteral("QuestAssistController/QuestOcrService/QuestHelpService"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::QuestAssistV2),
                         flags.questAssistV2,
                         false,
                         QStringLiteral("split ownership risk with legacy MainWindow routines; no Phase0 conflict because no new owner is active")),
        ownerDeclaration(QStringLiteral("Nyra"),
                         QStringLiteral("NyraController/NyraPresenceWidget"),
                         pipelineModeLabel,
                         companionFeatureFlagName(CompanionFeatureFlag::NyraLight),
                         flags.nyraLight,
                         false,
                         QStringLiteral("status-only owner; no companion AI loop added"))
    };
}

void logPhase0Guardrails(const CompanionFeatureFlags &flags, const QString &pipelineModeLabel)
{
    QJsonObject flagFields;
    int enabledCount = 0;
    for (const CompanionFeatureFlag flag : allCompanionFeatureFlags())
    {
        const bool enabled = companionFeatureFlagValue(flags, flag);
        if (enabled)
        {
            ++enabledCount;
        }
        flagFields.insert(companionFeatureFlagName(flag), enabled);
        flagFields.insert(QStringLiteral("%1_storage_key").arg(companionFeatureFlagName(flag)),
                          companionFeatureFlagStorageKey(flag));
    }
    flagFields.insert(QStringLiteral("behavior_changed"), false);
    flagFields.insert(QStringLiteral("pipeline_mode"), pipelineModeLabel);

    logPhase0Event(QStringLiteral("LIVEGAME_PHASE0_FEATURE_FLAGS_RESOLVED"),
                   flagFields,
                   QStringLiteral("LIVEGAME_PHASE0_FEATURE_FLAGS_RESOLVED %1 behavior_changed=false pipeline_mode=%2")
                       .arg(companionFeatureFlagsSummary(flags), pipelineModeLabel));

    int conflictCount = 0;
    const QList<Phase0OwnerDeclaration> declarations = phase0OwnerDeclarations(flags, pipelineModeLabel);
    for (const Phase0OwnerDeclaration &declaration : declarations)
    {
        if (declaration.conflict)
        {
            ++conflictCount;
            logPhase0Event(QStringLiteral("LIVEGAME_PHASE0_OWNER_CONFLICT"),
                           ownerFields(declaration),
                           QStringLiteral("LIVEGAME_PHASE0_OWNER_CONFLICT domain=%1 owner='%2' mode=%3 enabled=%4 conflict=true note='%5'")
                               .arg(declaration.domain,
                                    declaration.owner,
                                    declaration.mode,
                                    boolLabel(declaration.enabled),
                                    declaration.note));
            continue;
        }

        logPhase0Event(QStringLiteral("LIVEGAME_PHASE0_OWNER_DECLARED"),
                       ownerFields(declaration),
                       QStringLiteral("LIVEGAME_PHASE0_OWNER_DECLARED domain=%1 owner='%2' mode=%3 enabled=%4 conflict=false note='%5'")
                           .arg(declaration.domain,
                                declaration.owner,
                                declaration.mode,
                                boolLabel(declaration.enabled),
                                declaration.note));
    }

    QJsonObject summaryFields;
    summaryFields.insert(QStringLiteral("domains"), declarations.size());
    summaryFields.insert(QStringLiteral("conflicts"), conflictCount);
    summaryFields.insert(QStringLiteral("flags_enabled_count"), enabledCount);
    summaryFields.insert(QStringLiteral("behavior_changed"), false);
    summaryFields.insert(QStringLiteral("pipeline_mode"), pipelineModeLabel);
    logPhase0Event(QStringLiteral("LIVEGAME_PHASE0_GUARDRAIL_SUMMARY"),
                   summaryFields,
                   QStringLiteral("LIVEGAME_PHASE0_GUARDRAIL_SUMMARY domains=%1 conflicts=%2 flags_enabled_count=%3 behavior_changed=false pipeline_mode=%4")
                       .arg(QString::number(declarations.size()),
                            QString::number(conflictCount),
                            QString::number(enabledCount),
                            pipelineModeLabel));
}
