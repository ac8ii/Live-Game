#pragma once

#include <QString>

#include "context/intelligence_context.h"
#include "core/product_preferences.h"
#include "core/types.h"
#include "translation/gaming_context_engine.h"

class ProperNounEngine;

struct TranslationRequestBuildInput
{
    QString requestId;
    QString logicalRequestId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    PreparedTranslationContext context;
    TranslationIntelligenceSnapshot intelligence;
    int sourceRevision = 0;
    qint64 sequence = 0;
    bool earlyPreview = false;
    qint64 createdAtMs = 0;
    qint64 segmentOpenedAtMs = 0;
    qint64 segmentEmittedAtMs = 0;
    qint64 windowEndMs = 0;
    qint64 sttCompletedAtMs = 0;
    QString sourceGateUnitId;
    QString sourceGateCandidateId;
    QString sourceGateSupersededCandidateId;
    QString subtitleUnitId;
    QString sourceGateLogicalUnitId;
    QString revisionId;
    QString revisionKind;
    QString sourceMaturity;
    QString supersedesRevisionId;
    QString speechEpochId;
    qint64 sourceSequenceId = 0;
    QString commitKind;
    bool isBounded = false;
    QString sourceTextHash;
    QString utteranceId;
    int authoritySourceRevision = 0;
    QString authoritySourceHash;
    QString completenessLevel;
    bool provisionalSource = false;
    bool deepDialogueMode = false;
    bool standaloneShortSource = false;
    qint64 parentSourceSequenceId = 0;
    qint64 replacesSourceSequenceId = 0;
    SourceConfidence sourceConfidence = SourceConfidence::High;
    QStringList sourceQualityReasons;
    NoiseRisk sourceNoiseRisk = NoiseRisk::Low;
    bool sourceArtifactRisk = false;
    QStringList sourceArtifactFlags;
    QString gameMemoryPromptPayloadText;
    bool gameMemoryPromptContextEnabled = false;
    int gameMemoryPromptPayloadEmittedCount = 0;
    QString targetLanguage = QStringLiteral("Arabic");
    QString model = desiredOpenAiTextModel();
    bool modelExplicitlyProvided = false;
    int timeoutMs = 30000;
};

class TranslationContextBuilder final
{
public:
    TranslationContextBuilder(const GamingContextEngine *contextEngine = nullptr,
                              const ProperNounEngine *properNounEngine = nullptr);

    PreparedTranslationContext buildPreparedContext(const QString &transcript,
                                                    const GameContextSnapshot &gameContext) const;
    TranslationRequest buildTranslationRequest(const TranslationRequestBuildInput &input) const;
    QString buildConsistencyKey(const TranslationRequestBuildInput &input) const;
    QString buildTerminologyHint(const PreparedTranslationContext &context,
                                 const ProductBehaviorPolicy &policy) const;

private:
    QString buildPrimaryTranslationContextHint(const PreparedTranslationContext &context) const;
    QString buildRecentDialogueContextBlock(const PreparedTranslationContext &context,
                                           const SessionIntelligenceSnapshot &session) const;

    const GamingContextEngine *m_contextEngine = nullptr;
    const ProperNounEngine *m_properNounEngine = nullptr;
};
