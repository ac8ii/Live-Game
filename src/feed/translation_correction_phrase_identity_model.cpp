#include "feed/translation_correction_phrase_identity_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"
#include "feed/translation_correction_model.h"

#include <QCryptographicHash>
#include <QJsonObject>
#include <QRegularExpression>

namespace
{
constexpr int kShortSourceThreshold = 4;

QString sha256Hex(const QString &value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString normalizedLanguage(const QString &language)
{
    return Utility::normalizeComparableText(language);
}

QString normalizedScope(const QString &value)
{
    return Utility::normalizeComparableText(value);
}

QString normalizedSourceText(const QString &text)
{
    return Utility::normalizeComparableText(text);
}

bool isPunctuationOnly(const QString &text)
{
    const QString normalized = normalizedSourceText(text);
    if (normalized.isEmpty())
    {
        return false;
    }
    static const QRegularExpression contentPattern(QStringLiteral("[\\p{L}\\p{N}]"));
    return !contentPattern.match(normalized).hasMatch();
}

bool isDeletedOrRedacted(const TranslationCorrectionEntry &correction)
{
    return TranslationCorrectionModel::isDeleted(correction)
        || TranslationCorrectionModel::isRedacted(correction);
}

bool isDeletedOrRedacted(const TranslationCorrectionReviewQueueItem &item)
{
    return item.reviewStateLabel == QStringLiteral("deleted_current")
        || item.reviewStateLabel == QStringLiteral("redacted_current")
        || item.latestEventType == QStringLiteral("deleted")
        || item.latestEventType == QStringLiteral("redacted")
        || item.memoryCandidateBlockedReason == QStringLiteral("user_deleted_correction")
        || item.memoryCandidateBlockedReason == QStringLiteral("user_redacted_correction")
        || item.reviewDecision == QStringLiteral("deleted")
        || item.reviewDecision == QStringLiteral("redacted");
}

void setInvalid(TranslationCorrectionPhraseIdentity *identity, const QString &reason)
{
    if (identity == nullptr)
    {
        return;
    }
    identity->valid = false;
    identity->reason = reason;
}

void finalizeIdentity(TranslationCorrectionPhraseIdentity *identity)
{
    if (identity == nullptr)
    {
        return;
    }
    identity->gameScopeKey = normalizedScope(identity->gameId);
    identity->speakerScopeKey = normalizedScope(identity->speakerId);
    identity->profileScopeKey = !identity->profileKey.trimmed().isEmpty()
        ? normalizedScope(identity->profileKey)
        : normalizedScope(identity->profileId);
    identity->languagePairKey = QStringLiteral("%1>%2")
        .arg(normalizedLanguage(identity->sourceLanguage),
             normalizedLanguage(identity->targetLanguage));
    identity->hasGameScope = !identity->gameScopeKey.isEmpty();
    identity->hasProfileScope = !identity->profileScopeKey.isEmpty();
    identity->profileScopeKnown = identity->hasProfileScope;
    identity->hasLanguagePair = !normalizedLanguage(identity->targetLanguage).isEmpty();
    identity->sourceHashAvailable = !identity->normalizedSourceHash.trimmed().isEmpty();
    identity->hasStableSource = !identity->sourceIdentityHash.trimmed().isEmpty();
    if (identity->valid)
    {
        identity->phraseScopeKey = QStringLiteral("%1|%2|%3")
            .arg(identity->gameScopeKey,
                 identity->languagePairKey,
                 identity->sourceIdentityHash);
        identity->phraseIdentityId = QStringLiteral("correction-phrase:%1")
            .arg(sha256Hex(QStringLiteral("phrase|%1").arg(identity->phraseScopeKey)).left(24));
        identity->reason = QStringLiteral("phrase_identity_valid");
    }
}

void emitIdentityDiagnostic(const QString &eventName,
                            const TranslationCorrectionPhraseIdentity &identity)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), identity.enabled);
    fields.insert(QStringLiteral("valid"), identity.valid);
    fields.insert(QStringLiteral("reason"), identity.reason);
    fields.insert(QStringLiteral("phraseIdentityId"), identity.phraseIdentityId);
    fields.insert(QStringLiteral("phraseScopeKeyHash"),
                  identity.phraseScopeKey.isEmpty() ? QString() : sha256Hex(identity.phraseScopeKey).left(16));
    fields.insert(QStringLiteral("correctionId"), identity.correctionId);
    fields.insert(QStringLiteral("feedEntryId"), identity.feedEntryId);
    fields.insert(QStringLiteral("logicalRequestId"), identity.logicalRequestId);
    fields.insert(QStringLiteral("gameId"), identity.gameId);
    fields.insert(QStringLiteral("profileId"), identity.profileId);
    fields.insert(QStringLiteral("profileKey"), identity.profileKey);
    fields.insert(QStringLiteral("profileScopeKnown"), identity.profileScopeKnown);
    fields.insert(QStringLiteral("hasProfileScope"), identity.hasProfileScope);
    fields.insert(QStringLiteral("sourceLanguage"), identity.sourceLanguage);
    fields.insert(QStringLiteral("targetLanguage"), identity.targetLanguage);
    fields.insert(QStringLiteral("hasStableSource"), identity.hasStableSource);
    fields.insert(QStringLiteral("hasGameScope"), identity.hasGameScope);
    fields.insert(QStringLiteral("hasLanguagePair"), identity.hasLanguagePair);
    fields.insert(QStringLiteral("tooShortForMemory"), identity.tooShortForMemory);
    fields.insert(QStringLiteral("unstableRuntimeIdentity"), identity.unstableRuntimeIdentity);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);

    logInfo(QStringLiteral("TranslationCorrectionPhraseIdentity"),
            QStringLiteral("%1 enabled=%2 valid=%3 reason=%4 phraseIdentityId=%5 phraseScopeKeyHash=%6 correctionId=%7 feedEntryId=%8 logicalRequestId=%9 gameId=%10 sourceLanguage=%11 targetLanguage=%12 hasStableSource=%13 hasGameScope=%14 hasLanguagePair=%15 tooShortForMemory=%16 unstableRuntimeIdentity=%17 fullTextLogged=false")
                .arg(eventName,
                     identity.enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     identity.valid ? QStringLiteral("true") : QStringLiteral("false"),
                     identity.reason.isEmpty() ? QStringLiteral("-") : identity.reason,
                     identity.phraseIdentityId.isEmpty() ? QStringLiteral("-") : identity.phraseIdentityId,
                     identity.phraseScopeKey.isEmpty() ? QStringLiteral("-") : sha256Hex(identity.phraseScopeKey).left(16),
                     identity.correctionId.isEmpty() ? QStringLiteral("-") : identity.correctionId,
                     identity.feedEntryId.isEmpty() ? QStringLiteral("-") : identity.feedEntryId,
                     identity.logicalRequestId.isEmpty() ? QStringLiteral("-") : identity.logicalRequestId,
                     identity.gameId.isEmpty() ? QStringLiteral("-") : identity.gameId,
                     identity.sourceLanguage.isEmpty() ? QStringLiteral("-") : identity.sourceLanguage,
                     identity.targetLanguage.isEmpty() ? QStringLiteral("-") : identity.targetLanguage,
                     identity.hasStableSource ? QStringLiteral("true") : QStringLiteral("false"),
                     identity.hasGameScope ? QStringLiteral("true") : QStringLiteral("false"),
                     identity.hasLanguagePair ? QStringLiteral("true") : QStringLiteral("false"),
                     identity.tooShortForMemory ? QStringLiteral("true") : QStringLiteral("false"),
                     identity.unstableRuntimeIdentity ? QStringLiteral("true") : QStringLiteral("false")));
}

void emitProfileScopeDiagnostic(const QString &eventName,
                                const TranslationCorrectionPhraseIdentity &identity,
                                const QString &reason)
{
    QJsonObject fields;
    fields.insert(QStringLiteral("correctionId"), identity.correctionId);
    fields.insert(QStringLiteral("feedEntryId"), identity.feedEntryId);
    fields.insert(QStringLiteral("gameId"), identity.gameId);
    fields.insert(QStringLiteral("profileId"), identity.profileId);
    fields.insert(QStringLiteral("profileKey"), identity.profileKey);
    fields.insert(QStringLiteral("profileScopeKnown"), identity.profileScopeKnown);
    fields.insert(QStringLiteral("profileRequired"), false);
    fields.insert(QStringLiteral("hasProfileScope"), identity.hasProfileScope);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);

    logInfo(QStringLiteral("TranslationCorrectionProfileScope"),
            QStringLiteral("%1 correctionId=%2 feedEntryId=%3 gameId=%4 profileId=%5 profileKey=%6 profileScopeKnown=%7 profileRequired=false hasProfileScope=%8 reason=%9 fullTextLogged=false")
                .arg(eventName,
                     identity.correctionId.isEmpty() ? QStringLiteral("-") : identity.correctionId,
                     identity.feedEntryId.isEmpty() ? QStringLiteral("-") : identity.feedEntryId,
                     identity.gameId.isEmpty() ? QStringLiteral("-") : identity.gameId,
                     identity.profileId.isEmpty() ? QStringLiteral("-") : identity.profileId,
                     identity.profileKey.isEmpty() ? QStringLiteral("-") : identity.profileKey,
                     identity.profileScopeKnown ? QStringLiteral("true") : QStringLiteral("false"),
                     identity.hasProfileScope ? QStringLiteral("true") : QStringLiteral("false"),
                     reason.isEmpty() ? QStringLiteral("-") : reason));
}

void emitSummary(const TranslationCorrectionPhraseIdentity &identity)
{
    emitIdentityDiagnostic(identity.valid
                               ? QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PHRASE_IDENTITY_BUILT")
                               : QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PHRASE_IDENTITY_BLOCKED"),
                           identity);
    emitIdentityDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PHRASE_IDENTITY_SUMMARY"),
                           identity);
    emitProfileScopeDiagnostic(identity.hasProfileScope
                                   ? QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PROFILE_SCOPE_METADATA_BUILT")
                                   : QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PROFILE_SCOPE_METADATA_MISSING"),
                               identity,
                               identity.hasProfileScope
                                   ? QStringLiteral("profile_scope_present_metadata_only")
                                   : QStringLiteral("profile_scope_optional"));
    emitProfileScopeDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_PROFILE_SCOPE_METADATA_SUMMARY"),
                               identity,
                               identity.hasProfileScope
                                   ? QStringLiteral("profile_scope_present_metadata_only")
                                   : QStringLiteral("profile_scope_optional"));
}
}

TranslationCorrectionPhraseIdentity TranslationCorrectionPhraseIdentityModel::buildForCorrection(
    const TranslationCorrectionEntry &correction,
    const bool enabled) const
{
    TranslationCorrectionPhraseIdentity identity;
    identity.enabled = enabled;
    identity.correctionId = correction.correctionId;
    identity.feedEntryId = correction.feedEntryId;
    identity.subtitleUnitId = correction.subtitleUnitId;
    identity.logicalRequestId = correction.logicalRequestId;
    identity.progressiveUtteranceId = correction.progressiveUtteranceId;
    identity.gameId = correction.gameId;
    identity.speakerId = correction.speakerId;
    identity.profileId = correction.profileId;
    identity.profileKey = correction.profileKey;
    identity.profileName = correction.profileName;
    identity.sourceLanguage = correction.sourceLanguage;
    identity.targetLanguage = correction.targetLanguage;
    identity.normalizedSourceHash = correction.normalizedSourceHash.trimmed();
    identity.sourceTextAvailable = !correction.originalSourceText.trimmed().isEmpty();

    if (!enabled)
    {
        setInvalid(&identity, QStringLiteral("feature_flag_disabled"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (isDeletedOrRedacted(correction))
    {
        setInvalid(&identity, QStringLiteral("deleted_or_redacted"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (identity.correctionId.trimmed().isEmpty()
        && identity.feedEntryId.trimmed().isEmpty()
        && identity.logicalRequestId.trimmed().isEmpty()
        && identity.subtitleUnitId.trimmed().isEmpty())
    {
        setInvalid(&identity, QStringLiteral("missing_source_identity"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (identity.gameId.trimmed().isEmpty())
    {
        setInvalid(&identity, QStringLiteral("missing_game_scope"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (identity.targetLanguage.trimmed().isEmpty())
    {
        setInvalid(&identity, QStringLiteral("missing_target_language"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (identity.sourceTextAvailable)
    {
        const QString normalizedSource = normalizedSourceText(correction.originalSourceText);
        identity.sourceTextHash = TranslationCorrectionModel::normalizedTextHash(correction.originalSourceText);
        if (normalizedSource.size() < kShortSourceThreshold || isPunctuationOnly(correction.originalSourceText))
        {
            identity.tooShortForMemory = true;
            setInvalid(&identity, QStringLiteral("source_too_short_for_memory"));
            finalizeIdentity(&identity);
            emitSummary(identity);
            return identity;
        }
        identity.sourceIdentityHash = identity.sourceTextHash;
    }
    else if (identity.sourceHashAvailable)
    {
        identity.sourceIdentityHash = identity.normalizedSourceHash;
    }
    else
    {
        identity.unstableRuntimeIdentity = !identity.feedEntryId.trimmed().isEmpty()
            || !identity.logicalRequestId.trimmed().isEmpty()
            || !identity.subtitleUnitId.trimmed().isEmpty();
        setInvalid(&identity,
                   identity.unstableRuntimeIdentity
                       ? QStringLiteral("unstable_runtime_only_identity")
                       : QStringLiteral("missing_source_identity"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    identity.valid = true;
    finalizeIdentity(&identity);
    emitSummary(identity);
    return identity;
}

TranslationCorrectionPhraseIdentity TranslationCorrectionPhraseIdentityModel::buildForQueueItem(
    const TranslationCorrectionReviewQueueItem &item,
    const bool enabled) const
{
    TranslationCorrectionPhraseIdentity identity;
    identity.enabled = enabled;
    identity.correctionId = item.correctionId;
    identity.feedEntryId = item.feedEntryId;
    identity.subtitleUnitId = item.subtitleUnitId;
    identity.logicalRequestId = item.logicalRequestId;
    identity.gameId = item.gameId;
    identity.speakerId = item.speakerId;
    identity.profileId = item.profileId;
    identity.profileKey = item.profileKey;
    identity.profileName = item.profileName;
    identity.profileScopeKnown = item.profileScopeKnown;
    identity.sourceLanguage = item.sourceLanguage;
    identity.targetLanguage = item.targetLanguage;
    identity.normalizedSourceHash = item.sourceHash.trimmed();
    identity.sourceHashAvailable = !identity.normalizedSourceHash.isEmpty();

    if (!enabled)
    {
        setInvalid(&identity, QStringLiteral("feature_flag_disabled"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (isDeletedOrRedacted(item))
    {
        setInvalid(&identity, QStringLiteral("deleted_or_redacted"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (identity.correctionId.trimmed().isEmpty()
        && identity.feedEntryId.trimmed().isEmpty()
        && identity.logicalRequestId.trimmed().isEmpty()
        && identity.subtitleUnitId.trimmed().isEmpty())
    {
        setInvalid(&identity, QStringLiteral("missing_source_identity"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (identity.gameId.trimmed().isEmpty())
    {
        setInvalid(&identity, QStringLiteral("missing_game_scope"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (identity.targetLanguage.trimmed().isEmpty())
    {
        setInvalid(&identity, QStringLiteral("missing_target_language"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    if (identity.sourceHashAvailable)
    {
        identity.sourceIdentityHash = identity.normalizedSourceHash;
    }
    else
    {
        identity.unstableRuntimeIdentity = !identity.feedEntryId.trimmed().isEmpty()
            || !identity.logicalRequestId.trimmed().isEmpty()
            || !identity.subtitleUnitId.trimmed().isEmpty();
        setInvalid(&identity,
                   identity.unstableRuntimeIdentity
                       ? QStringLiteral("unstable_runtime_only_identity")
                       : QStringLiteral("missing_source_identity"));
        finalizeIdentity(&identity);
        emitSummary(identity);
        return identity;
    }

    identity.valid = true;
    finalizeIdentity(&identity);
    emitSummary(identity);
    return identity;
}
