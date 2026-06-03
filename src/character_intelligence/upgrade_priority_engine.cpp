#include "character_intelligence/upgrade_priority_engine.h"

#include <QSet>

#include <algorithm>

namespace CharacterIntelligence
{

namespace
{

QString normalized(const QString &value)
{
    return value.trimmed().toCaseFolded();
}

SourceMetadata engineSource(const SourceMetadata &base, const QString &sourceId, const double confidence)
{
    SourceMetadata source = base;
    source.sourceType = base.sourceType.trimmed().isEmpty() ? QStringLiteral("LOCAL_PREVIEW_ENGINE") : base.sourceType;
    source.sourceId = sourceId;
    source.sourceVersion = QStringLiteral("engine-foundation-v1");
    source.schemaVersion = QStringLiteral("character-intelligence-engine-v1");
    source.syncRevision = QStringLiteral("local-preview");
    source.confidence = confidence;
    return source;
}

QString dataVersion(const SourceMetadata &source)
{
    return QStringLiteral("%1/%2")
        .arg(source.sourceVersion.trimmed().isEmpty() ? QStringLiteral("unknown-source-version") : source.sourceVersion,
             source.patchVersion.trimmed().isEmpty() ? QStringLiteral("unknown-patch") : source.patchVersion);
}

int priorityWeight(const QString &priorityId)
{
    const QString id = normalized(priorityId);
    if (id.contains(QStringLiteral("top")) || id.contains(QStringLiteral("core")))
    {
        return 0;
    }
    if (id.contains(QStringLiteral("high")))
    {
        return 1;
    }
    if (id.contains(QStringLiteral("medium")))
    {
        return 2;
    }
    if (id.contains(QStringLiteral("low")))
    {
        return 3;
    }
    return 2;
}

QString urgencyForPriority(const QString &priorityId)
{
    const int weight = priorityWeight(priorityId);
    if (weight == 0)
    {
        return QStringLiteral("immediate");
    }
    if (weight == 1)
    {
        return QStringLiteral("high");
    }
    if (weight == 2)
    {
        return QStringLiteral("medium");
    }
    return QStringLiteral("low");
}

QString impactLevelForPriority(const QString &priorityId)
{
    const int weight = priorityWeight(priorityId);
    if (weight == 0)
    {
        return QStringLiteral("very_high");
    }
    if (weight == 1)
    {
        return QStringLiteral("high");
    }
    if (weight == 2)
    {
        return QStringLiteral("medium");
    }
    return QStringLiteral("low");
}

double impactDeltaForPriority(const QString &priorityId)
{
    const int weight = priorityWeight(priorityId);
    if (weight == 0)
    {
        return 9.0;
    }
    if (weight == 1)
    {
        return 6.0;
    }
    if (weight == 2)
    {
        return 3.5;
    }
    return 1.5;
}

RecommendationImpact impact(const QString &impactId,
                            const QString &priorityId,
                            const LocalizedText &displayName,
                            const LocalizedText &explanation,
                            const double confidence,
                            const SourceMetadata &source)
{
    RecommendationImpact value;
    value.impactId = impactId;
    value.impactLevelId = impactLevelForPriority(priorityId);
    value.estimatedScoreDelta = impactDeltaForPriority(priorityId);
    value.displayName = displayName;
    value.explanation = explanation;
    value.confidence = confidence;
    value.source = source;
    return value;
}

UpgradePriorityPlanItem item(const QString &targetId,
                             const QString &targetTypeId,
                             const LocalizedText &displayName,
                             const LocalizedText &reason,
                             const RecommendationImpact &expectedImpact,
                             const QString &costLevelId,
                             const QString &urgencyId,
                             const LocalizedText &accountDependency,
                             const bool accountPersonalized,
                             const double confidence,
                             const SourceMetadata &source)
{
    UpgradePriorityPlanItem value;
    value.targetId = targetId;
    value.targetTypeId = targetTypeId;
    value.displayName = displayName;
    value.reason = reason;
    value.expectedImpact = expectedImpact;
    value.costLevelId = costLevelId;
    value.urgencyId = urgencyId;
    value.accountDependency = accountDependency;
    value.accountPersonalized = accountPersonalized;
    value.confidence = confidence;
    value.source = source;
    return value;
}

QString costForUpgradeOrder(const int order)
{
    if (order <= 1)
    {
        return QStringLiteral("medium");
    }
    if (order == 2)
    {
        return QStringLiteral("low_to_medium");
    }
    return QStringLiteral("account_dependent");
}

bool addUnique(QVector<UpgradePriorityPlanItem> &items, QSet<QString> &seen, UpgradePriorityPlanItem candidate)
{
    if (candidate.targetId.trimmed().isEmpty() || seen.contains(candidate.targetId))
    {
        return false;
    }
    seen.insert(candidate.targetId);
    items.append(candidate);
    return true;
}

QString priorityFromIssueSeverity(const QString &severityId)
{
    const QString severity = normalized(severityId);
    if (severity == QStringLiteral("critical") || severity == QStringLiteral("high"))
    {
        return QStringLiteral("top");
    }
    if (severity == QStringLiteral("medium"))
    {
        return QStringLiteral("high");
    }
    return QStringLiteral("medium");
}

} // namespace

UpgradePriorityPlan UpgradePriorityEngine::buildPlan(const UpgradePriorityInput &input) const
{
    UpgradePriorityPlan plan;
    plan.planId = QStringLiteral("local-preview-plan.%1").arg(input.profile.identity.characterId);
    plan.analysisScopeId = input.evaluation.evaluationScopeId;
    plan.accountPersonalized = input.accountSnapshot.has_value() || input.accountSnapshotDetail.has_value();
    plan.confidence = input.evaluation.confidence;
    plan.source = engineSource(input.evaluation.source,
                               QStringLiteral("local_preview.upgrade_priority_engine"),
                               input.evaluation.confidence);
    plan.dataVersionUsed = dataVersion(plan.source);

    QSet<QString> seenTargets;

    for (const DetectedBuildIssue &detected : input.evaluation.detectedIssues)
    {
        if (normalized(detected.severityId) == QStringLiteral("info"))
        {
            continue;
        }

        const QString priorityId = priorityFromIssueSeverity(detected.severityId);
        const QString targetId = QStringLiteral("metric:%1").arg(detected.metricId);
        const RecommendationImpact expected = impact(QStringLiteral("impact.%1").arg(detected.issueId),
                                                     priorityId,
                                                     localized(QStringLiteral("Resolve %1").arg(detected.metricId)),
                                                     detected.recommendation,
                                                     detected.confidence,
                                                     plan.source);
        addUnique(plan.items,
                  seenTargets,
                  item(targetId,
                       QStringLiteral("metric"),
                       localized(QStringLiteral("Stabilize %1").arg(detected.metricId)),
                       detected.summary,
                       expected,
                       QStringLiteral("account_dependent"),
                       urgencyForPriority(priorityId),
                       localized(plan.accountPersonalized
                                     ? QStringLiteral("Uses the provided account snapshot when available.")
                                     : QStringLiteral("Generic preview until the account scanner is connected.")),
                       plan.accountPersonalized,
                       detected.confidence,
                       plan.source));
    }

    QVector<StatRecommendation> stats = input.selectedVariant.statPriorities;
    std::sort(stats.begin(), stats.end(), [](const StatRecommendation &left, const StatRecommendation &right) {
        const int leftWeight = priorityWeight(left.priorityId);
        const int rightWeight = priorityWeight(right.priorityId);
        if (leftWeight == rightWeight)
        {
            return left.statId < right.statId;
        }
        return leftWeight < rightWeight;
    });
    for (const StatRecommendation &stat : stats)
    {
        const QString targetId = QStringLiteral("stat:%1").arg(stat.statId);
        const RecommendationImpact expected = impact(QStringLiteral("impact.%1").arg(stat.statId),
                                                     stat.priorityId,
                                                     localized(QStringLiteral("Improve %1").arg(stat.displayName.display())),
                                                     stat.reason,
                                                     stat.source.confidence > 0.0 ? stat.source.confidence : plan.confidence,
                                                     plan.source);
        addUnique(plan.items,
                  seenTargets,
                  item(targetId,
                       QStringLiteral("stat"),
                       localized(QStringLiteral("Improve %1").arg(stat.displayName.display())),
                       stat.reason,
                       expected,
                       plan.accountPersonalized ? QStringLiteral("account_dependent") : QStringLiteral("unknown_until_account_scan"),
                       urgencyForPriority(stat.priorityId),
                       localized(plan.accountPersonalized
                                     ? QStringLiteral("Compare against the provided account stat snapshot.")
                                     : QStringLiteral("Generic preview; exact stat gap requires account scanner data.")),
                       plan.accountPersonalized,
                       stat.source.confidence > 0.0 ? stat.source.confidence : plan.confidence,
                       plan.source));
    }

    QVector<UpgradePriority> upgrades = input.selectedVariant.upgradePriorities;
    std::sort(upgrades.begin(), upgrades.end(), [](const UpgradePriority &left, const UpgradePriority &right) {
        if (left.order == right.order)
        {
            return left.upgradeId < right.upgradeId;
        }
        return left.order < right.order;
    });
    for (const UpgradePriority &upgrade : upgrades)
    {
        const QString targetId = QStringLiteral("upgrade:%1:%2").arg(upgrade.upgradeSystemId, upgrade.upgradeId);
        const QString priorityId = upgrade.priorityId.trimmed().isEmpty() ? QStringLiteral("high") : upgrade.priorityId;
        const RecommendationImpact expected = impact(QStringLiteral("impact.%1").arg(upgrade.upgradeId),
                                                     priorityId,
                                                     localized(QStringLiteral("Upgrade %1").arg(upgrade.displayName.display())),
                                                     upgrade.reason,
                                                     upgrade.source.confidence > 0.0 ? upgrade.source.confidence : plan.confidence,
                                                     plan.source);
        addUnique(plan.items,
                  seenTargets,
                  item(targetId,
                       upgrade.upgradeSystemId,
                       upgrade.displayName,
                       upgrade.reason,
                       expected,
                       costForUpgradeOrder(upgrade.order),
                       urgencyForPriority(priorityId),
                       localized(QStringLiteral("Applies when the account has resources for this upgrade system.")),
                       plan.accountPersonalized,
                       upgrade.source.confidence > 0.0 ? upgrade.source.confidence : plan.confidence,
                       plan.source));
    }

    for (const TeamRecommendation &team : input.selectedVariant.teams)
    {
        const QString targetId = QStringLiteral("team:%1").arg(team.teamId);
        const RecommendationImpact expected = impact(QStringLiteral("impact.%1").arg(team.teamId),
                                                     QStringLiteral("medium"),
                                                     localized(QStringLiteral("Improve team compatibility")),
                                                     team.strategySummary,
                                                     team.source.confidence > 0.0 ? team.source.confidence : plan.confidence,
                                                     plan.source);
        addUnique(plan.items,
                  seenTargets,
                  item(targetId,
                       QStringLiteral("team"),
                       team.displayName,
                       team.strategySummary,
                       expected,
                       QStringLiteral("account_dependent"),
                       QStringLiteral("medium"),
                       localized(plan.accountPersonalized
                                     ? QStringLiteral("Use owned characters to choose replacements.")
                                     : QStringLiteral("Generic team path; replacement rules need account data.")),
                       plan.accountPersonalized,
                       team.source.confidence > 0.0 ? team.source.confidence : plan.confidence,
                       plan.source));
    }

    int rank = 1;
    for (UpgradePriorityPlanItem &planItem : plan.items)
    {
        planItem.rank = rank++;
    }

    return plan;
}

} // namespace CharacterIntelligence
