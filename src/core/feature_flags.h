#pragma once

#include <QList>
#include <QMetaType>
#include <QString>

enum class CompanionFeatureFlag
{
    ProgressiveSubtitlesV2,
    TranslationFeed,
    UserCorrections,
    GameMemory,
    GameMemoryPromptContext,
    GameMemoryRuntimePipeline,
    OverlayWidgets,
    OverlayShadowDiagnostics,
    QuestAssistV2,
    NyraLight
};
Q_DECLARE_METATYPE(CompanionFeatureFlag)

struct CompanionFeatureFlags
{
    bool progressiveSubtitlesV2 = false;
    bool translationFeed = false;
    bool userCorrections = false;
    bool gameMemory = false;
    bool gameMemoryPromptContext = false;
    bool gameMemoryRuntimePipeline = false;
    bool overlayWidgets = false;
    bool overlayShadowDiagnostics = false;
    bool questAssistV2 = false;
    bool nyraLight = false;

    bool isEnabled(CompanionFeatureFlag flag) const;
};
Q_DECLARE_METATYPE(CompanionFeatureFlags)

struct Phase0OwnerDeclaration
{
    QString domain;
    QString owner;
    QString mode;
    QString flagName;
    bool enabled = false;
    bool conflict = false;
    QString note;
};

QList<CompanionFeatureFlag> allCompanionFeatureFlags();
QString companionFeatureFlagName(CompanionFeatureFlag flag);
QString companionFeatureFlagStorageKey(CompanionFeatureFlag flag);
bool companionFeatureFlagValue(const CompanionFeatureFlags &flags, CompanionFeatureFlag flag);
void setCompanionFeatureFlagValue(CompanionFeatureFlags *flags, CompanionFeatureFlag flag, bool enabled);
QString companionFeatureFlagsSummary(const CompanionFeatureFlags &flags);

QList<Phase0OwnerDeclaration> phase0OwnerDeclarations(const CompanionFeatureFlags &flags,
                                                      const QString &pipelineModeLabel);
void logPhase0Guardrails(const CompanionFeatureFlags &flags, const QString &pipelineModeLabel);
