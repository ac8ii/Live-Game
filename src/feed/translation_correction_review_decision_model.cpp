#include "feed/translation_correction_review_decision_model.h"

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonObject>

namespace
{
bool sameId(const QString &left, const QString &right)
{
    return !left.trimmed().isEmpty()
        && !right.trimmed().isEmpty()
        && left.compare(right, Qt::CaseInsensitive) == 0;
}

QString sha256Hex(const QString &value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString firstIdentityFor(const TranslationCorrectionReviewDecision &decision)
{
    if (!decision.reviewItemId.trimmed().isEmpty())
    {
        return decision.reviewItemId.trimmed();
    }
    if (!decision.correctionId.trimmed().isEmpty())
    {
        return decision.correctionId.trimmed();
    }
    if (!decision.feedEntryId.trimmed().isEmpty())
    {
        return decision.feedEntryId.trimmed();
    }
    if (!decision.subtitleUnitId.trimmed().isEmpty())
    {
        return decision.subtitleUnitId.trimmed();
    }
    return decision.logicalRequestId.trimmed();
}
}

TranslationCorrectionReviewDecisionResult TranslationCorrectionReviewDecisionModel::addOrUpdateDecision(
    TranslationCorrectionReviewDecision decision,
    const bool enabled)
{
    TranslationCorrectionReviewDecisionResult result;
    normalizeDecision(&decision);

    const QString validationError = validateDecision(decision, enabled);
    if (!validationError.isEmpty())
    {
        result.rejected = true;
        result.reason = validationError;
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_REJECTED"),
                       decision,
                       result,
                       enabled,
                       result.reason);
        return result;
    }

    const int existingIndex = findDecisionIndex(decision);
    if (existingIndex >= 0)
    {
        TranslationCorrectionReviewDecision updated = decision;
        if (updated.decisionId.trimmed().isEmpty())
        {
            updated.decisionId = m_decisions.at(existingIndex).decisionId;
        }
        if (updated.createdAtMs <= 0)
        {
            updated.createdAtMs = m_decisions.at(existingIndex).createdAtMs;
        }
        if (updated.updatedAtMs < updated.createdAtMs)
        {
            updated.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
        }
        m_decisions[existingIndex] = updated;
        result.accepted = true;
        result.decisionId = updated.decisionId;
        result.reason = QStringLiteral("updated_existing_decision");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_ACCEPTED"),
                       updated,
                       result,
                       enabled,
                       result.reason);
        return result;
    }

    decision.decisionId = makeDecisionId(decision);
    m_decisions.append(decision);
    result.accepted = true;
    result.decisionId = decision.decisionId;
    result.reason = QStringLiteral("added_new_decision");
    emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_ACCEPTED"),
                   decision,
                   result,
                   enabled,
                   result.reason);
    return result;
}

QVector<TranslationCorrectionReviewDecision> TranslationCorrectionReviewDecisionModel::decisions() const
{
    return m_decisions;
}

TranslationCorrectionReviewDecision TranslationCorrectionReviewDecisionModel::decisionForReviewItem(
    const QString &reviewItemId) const
{
    for (const TranslationCorrectionReviewDecision &decision : m_decisions)
    {
        if (sameId(decision.reviewItemId, reviewItemId))
        {
            return decision;
        }
    }
    return {};
}

TranslationCorrectionReviewDecision TranslationCorrectionReviewDecisionModel::decisionForCorrection(
    const QString &correctionId) const
{
    for (const TranslationCorrectionReviewDecision &decision : m_decisions)
    {
        if (sameId(decision.correctionId, correctionId))
        {
            return decision;
        }
    }
    return {};
}

int TranslationCorrectionReviewDecisionModel::size() const
{
    return m_decisions.size();
}

bool TranslationCorrectionReviewDecisionModel::isEmpty() const
{
    return m_decisions.isEmpty();
}

void TranslationCorrectionReviewDecisionModel::clear()
{
    m_decisions.clear();
    PipelineDiagnostics::logEvent(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_SUMMARY"),
                                  {
                                      {QStringLiteral("enabled"), true},
                                      {QStringLiteral("reason"), QStringLiteral("clear_decisions")},
                                      {QStringLiteral("decisionCount"), 0},
                                      {QStringLiteral("fullTextLogged"), false}
                                  });
    logInfo(QStringLiteral("TranslationCorrectionDecision"),
            QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_SUMMARY enabled=true reason=clear_decisions decisionCount=0 fullTextLogged=false"));
}

bool TranslationCorrectionReviewDecisionModel::isValidDecision(const QString &decision)
{
    const QString normalized = decision.trimmed().toCaseFolded();
    return normalized == QStringLiteral("none")
        || normalized == QStringLiteral("reviewed")
        || normalized == QStringLiteral("blocked")
        || normalized == QStringLiteral("memory_candidate_metadata")
        || normalized == QStringLiteral("memory_rejected")
        || normalized == QStringLiteral("archived")
        || normalized == QStringLiteral("deleted")
        || normalized == QStringLiteral("redacted");
}

TranslationCorrectionReviewDecisionResult TranslationCorrectionReviewDecisionModel::invalidateDecisionForPrivacyAction(
    const TranslationCorrectionPrivacyActionRequest &request,
    const bool enabled)
{
    TranslationCorrectionReviewDecision decision;
    decision.correctionId = request.correctionId;
    decision.feedEntryId = request.feedEntryId;
    decision.subtitleUnitId = request.subtitleUnitId;
    decision.logicalRequestId = request.logicalRequestId;

    const TranslationCorrectionReviewDecision existing = decisionForCorrection(request.correctionId);
    if (!existing.decisionId.trimmed().isEmpty() || !existing.decision.trimmed().isEmpty())
    {
        decision = existing;
    }

    const QString action = request.action.trimmed().toCaseFolded();
    if (action == QStringLiteral("delete"))
    {
        decision.decision = QStringLiteral("deleted");
        decision.reason = QStringLiteral("user_deleted_correction");
    }
    else if (action == QStringLiteral("redact"))
    {
        decision.decision = QStringLiteral("redacted");
        decision.reason = QStringLiteral("user_redacted_correction");
    }
    else if (action == QStringLiteral("archive"))
    {
        decision.decision = QStringLiteral("archived");
        decision.reason = QStringLiteral("user_archived_correction");
    }
    else
    {
        TranslationCorrectionReviewDecisionResult result;
        result.rejected = true;
        result.reason = QStringLiteral("invalid_privacy_action");
        emitDiagnostic(QStringLiteral("LIVEGAME_PHASE3_CORRECTION_REVIEW_DECISION_REJECTED"),
                       decision,
                       result,
                       enabled,
                       result.reason);
        return result;
    }

    if (decision.correctionId.trimmed().isEmpty())
    {
        decision.correctionId = request.correctionId.trimmed();
    }
    if (decision.feedEntryId.trimmed().isEmpty())
    {
        decision.feedEntryId = request.feedEntryId.trimmed();
    }
    if (decision.subtitleUnitId.trimmed().isEmpty())
    {
        decision.subtitleUnitId = request.subtitleUnitId.trimmed();
    }
    if (decision.logicalRequestId.trimmed().isEmpty())
    {
        decision.logicalRequestId = request.logicalRequestId.trimmed();
    }
    decision.conflictIds.clear();
    decision.blocksMemoryCandidate = true;
    decision.memoryCandidateMetadataOnly = true;
    decision.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
    if (decision.createdAtMs <= 0)
    {
        decision.createdAtMs = decision.updatedAtMs;
    }

    return addOrUpdateDecision(decision, enabled);
}

int TranslationCorrectionReviewDecisionModel::findDecisionIndex(
    const TranslationCorrectionReviewDecision &decision) const
{
    for (int index = 0; index < m_decisions.size(); ++index)
    {
        const TranslationCorrectionReviewDecision &existing = m_decisions.at(index);
        if (sameId(existing.decisionId, decision.decisionId)
            || sameId(existing.reviewItemId, decision.reviewItemId)
            || sameId(existing.correctionId, decision.correctionId))
        {
            return index;
        }
    }
    return -1;
}

void TranslationCorrectionReviewDecisionModel::normalizeDecision(
    TranslationCorrectionReviewDecision *decision) const
{
    if (decision == nullptr)
    {
        return;
    }
    decision->decisionId = decision->decisionId.trimmed();
    decision->reviewItemId = decision->reviewItemId.trimmed();
    decision->correctionId = decision->correctionId.trimmed();
    decision->feedEntryId = decision->feedEntryId.trimmed();
    decision->subtitleUnitId = decision->subtitleUnitId.trimmed();
    decision->logicalRequestId = decision->logicalRequestId.trimmed();
    decision->decision = decision->decision.trimmed().toCaseFolded();
    decision->reason = decision->reason.trimmed();
    decision->conflictIds.removeAll(QString());
    for (QString &conflictId : decision->conflictIds)
    {
        conflictId = conflictId.trimmed();
    }
    decision->gameId = decision->gameId.trimmed();
    decision->speakerId = decision->speakerId.trimmed();
    decision->sourceHash = decision->sourceHash.trimmed();
    decision->originalTranslationHash = decision->originalTranslationHash.trimmed();
    decision->correctedTranslationHash = decision->correctedTranslationHash.trimmed();

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (decision->createdAtMs <= 0)
    {
        decision->createdAtMs = nowMs;
    }
    if (decision->updatedAtMs <= 0)
    {
        decision->updatedAtMs = decision->createdAtMs;
    }
}

QString TranslationCorrectionReviewDecisionModel::makeDecisionId(
    const TranslationCorrectionReviewDecision &decision) const
{
    if (!decision.decisionId.trimmed().isEmpty())
    {
        return decision.decisionId.trimmed();
    }
    const QString identity = firstIdentityFor(decision);
    const QString seed = QStringLiteral("%1|%2|%3|%4|%5")
        .arg(identity.toCaseFolded(),
             decision.decision,
             decision.sourceHash,
             decision.correctedTranslationHash,
             QString::number(decision.createdAtMs));
    return QStringLiteral("correction-review-decision:%1:%2")
        .arg(decision.decision, sha256Hex(seed).left(16));
}

QString TranslationCorrectionReviewDecisionModel::validateDecision(
    const TranslationCorrectionReviewDecision &decision,
    const bool enabled) const
{
    if (!enabled)
    {
        return QStringLiteral("feature_flag_disabled");
    }
    if (firstIdentityFor(decision).isEmpty())
    {
        return QStringLiteral("missing_review_identity");
    }
    if (decision.decision.trimmed().isEmpty() || decision.decision == QStringLiteral("none"))
    {
        return QStringLiteral("empty_decision");
    }
    if (!isValidDecision(decision.decision))
    {
        return QStringLiteral("invalid_decision");
    }

    if (decision.decision == QStringLiteral("blocked"))
    {
        if (decision.reason.trimmed().isEmpty() && decision.conflictIds.isEmpty())
        {
            return QStringLiteral("missing_block_reason");
        }
        return {};
    }

    if (decision.decision == QStringLiteral("memory_candidate_metadata"))
    {
        if (decision.blocksMemoryCandidate || !decision.conflictIds.isEmpty())
        {
            return QStringLiteral("memory_candidate_blocked_by_conflict");
        }
        if (decision.gameId.trimmed().isEmpty())
        {
            return QStringLiteral("missing_game_scope");
        }
        if (decision.sourceHash.trimmed().isEmpty() && decision.logicalRequestId.trimmed().isEmpty())
        {
            return QStringLiteral("missing_source_identity");
        }
        if (!decision.memoryCandidateMetadataOnly)
        {
            return QStringLiteral("memory_candidate_must_be_metadata_only");
        }
    }

    return {};
}

void TranslationCorrectionReviewDecisionModel::emitDiagnostic(
    const QString &eventName,
    const TranslationCorrectionReviewDecision &decision,
    const TranslationCorrectionReviewDecisionResult &result,
    const bool enabled,
    const QString &reason) const
{
    QJsonObject fields;
    fields.insert(QStringLiteral("enabled"), enabled);
    fields.insert(QStringLiteral("decisionId"), result.decisionId.isEmpty() ? decision.decisionId : result.decisionId);
    fields.insert(QStringLiteral("reviewItemId"), decision.reviewItemId);
    fields.insert(QStringLiteral("correctionId"), decision.correctionId);
    fields.insert(QStringLiteral("feedEntryId"), decision.feedEntryId);
    fields.insert(QStringLiteral("decision"), decision.decision);
    fields.insert(QStringLiteral("reason"), reason);
    fields.insert(QStringLiteral("conflictCount"), decision.conflictIds.size());
    fields.insert(QStringLiteral("blocksMemoryCandidate"), decision.blocksMemoryCandidate);
    fields.insert(QStringLiteral("memoryCandidateMetadataOnly"), decision.memoryCandidateMetadataOnly);
    fields.insert(QStringLiteral("decisionCount"), m_decisions.size());
    fields.insert(QStringLiteral("success"), result.accepted);
    fields.insert(QStringLiteral("fullTextLogged"), false);
    PipelineDiagnostics::logEvent(eventName, fields);
    logInfo(QStringLiteral("TranslationCorrectionDecision"),
            QStringLiteral("%1 enabled=%2 decisionId=%3 reviewItemId=%4 correctionId=%5 feedEntryId=%6 decision=%7 reason=%8 conflictCount=%9 blocksMemoryCandidate=%10 memoryCandidateMetadataOnly=%11 decisionCount=%12 success=%13 fullTextLogged=false")
                .arg(eventName,
                     enabled ? QStringLiteral("true") : QStringLiteral("false"),
                     result.decisionId.isEmpty()
                         ? (decision.decisionId.isEmpty() ? QStringLiteral("-") : decision.decisionId)
                         : result.decisionId,
                     decision.reviewItemId.isEmpty() ? QStringLiteral("-") : decision.reviewItemId,
                     decision.correctionId.isEmpty() ? QStringLiteral("-") : decision.correctionId,
                     decision.feedEntryId.isEmpty() ? QStringLiteral("-") : decision.feedEntryId,
                     decision.decision.isEmpty() ? QStringLiteral("-") : decision.decision,
                     reason,
                     QString::number(decision.conflictIds.size()),
                     decision.blocksMemoryCandidate ? QStringLiteral("true") : QStringLiteral("false"),
                     decision.memoryCandidateMetadataOnly ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(m_decisions.size()),
                     result.accepted ? QStringLiteral("true") : QStringLiteral("false")));
}
