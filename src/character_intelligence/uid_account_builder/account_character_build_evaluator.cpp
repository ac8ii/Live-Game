#include "character_intelligence/uid_account_builder/account_character_build_evaluator.h"

#include <QtMath>

#include <algorithm>

namespace CharacterIntelligence
{

namespace
{

double statValue(const ResolvedStatBlock &stats, const QStringList &ids, const double fallback = -1.0)
{
    for (const QString &id : ids)
    {
        const auto found = stats.values.constFind(id);
        if (found != stats.values.cend())
        {
            return found.value();
        }
    }
    return fallback;
}

bool containsAny(const QStringList &values, const QStringList &needles)
{
    const QString joined = values.join(QLatin1Char(' ')).toCaseFolded();
    for (const QString &needle : needles)
    {
        if (joined.contains(needle.toCaseFolded()))
        {
            return true;
        }
    }
    return false;
}

QString statLabelAr(const QString &id)
{
    static const QHash<QString, QString> labels = {
        {QStringLiteral("crit_rate"), QString::fromUtf8(u8"نسبة الضربة الحرجة")},
        {QStringLiteral("crit_damage"), QString::fromUtf8(u8"ضرر الضربة الحرجة")},
        {QStringLiteral("energy_recharge"), QString::fromUtf8(u8"استقرار الطاقة")},
        {QStringLiteral("speed"), QString::fromUtf8(u8"السرعة")},
        {QStringLiteral("break_effect"), QString::fromUtf8(u8"تأثير الكسر")},
        {QStringLiteral("attack_percent"), QString::fromUtf8(u8"الهجوم")},
        {QStringLiteral("hp_percent"), QString::fromUtf8(u8"الصحة")},
        {QStringLiteral("defense_percent"), QString::fromUtf8(u8"الدفاع")},
        {QStringLiteral("elemental_damage"), QString::fromUtf8(u8"ضرر النوع")},
        {QStringLiteral("healing_bonus"), QString::fromUtf8(u8"قوة العلاج")},
        {QStringLiteral("rotation_stability"), QString::fromUtf8(u8"ثبات الدوران")},
        {QStringLiteral("team_synergy"), QString::fromUtf8(u8"توافق الفريق")},
        {QStringLiteral("investment_value"), QString::fromUtf8(u8"قيمة الاستثمار")},
    };
    const auto found = labels.constFind(id.trimmed());
    if (found != labels.cend())
    {
        return found.value();
    }
    QString readable = id.trimmed();
    readable.replace(QLatin1Char('_'), QLatin1Char(' '));
    return readable;
}

QString scoreAr(const double value)
{
    return value < 0.0 ? QString::fromUtf8(u8"غير متاح") : QString::number(qRound(value));
}

double clampScore(const double value)
{
    return std::clamp(value, 0.0, 100.0);
}

double scoreFromThreshold(const double value, const double weak, const double strong)
{
    if (value < 0.0)
    {
        return -1.0;
    }
    if (strong <= weak)
    {
        return 50.0;
    }
    return clampScore(((value - weak) / (strong - weak)) * 100.0);
}

QStringList currentStatLines(const ResolvedStatBlock &stats)
{
    QStringList lines;
    const QList<QString> keys = stats.values.keys();
    for (const QString &key : keys)
    {
        lines.append(QString::fromUtf8(u8"%1: %2").arg(statLabelAr(key), QString::number(stats.values.value(key), 'f', 1)));
    }
    if (lines.isEmpty())
    {
        lines.append(QString::fromUtf8(u8"لا توجد إحصائيات كافية معروضة للعامة."));
    }
    return lines;
}

QStringList equipmentLines(const QVector<ResolvedEquipmentItem> &equipment)
{
    QStringList lines;
    for (const ResolvedEquipmentItem &item : equipment)
    {
        const QString name = item.name.trimmed().isEmpty() ? QString::fromUtf8(u8"قطعة غير مسماة") : item.name.trimmed();
        const QString slot = item.slot.trimmed().isEmpty() ? QString::fromUtf8(u8"خانة غير محددة") : item.slot.trimmed();
        const QString level = item.level.has_value() ? QString::number(item.level.value()) : QString::fromUtf8(u8"غير متاح");
        lines.append(QString::fromUtf8(u8"%1 - %2 - المستوى %3").arg(slot, name, level));
    }
    if (lines.isEmpty())
    {
        lines.append(QString::fromUtf8(u8"لا توجد معدات كافية معروضة للعامة."));
    }
    return lines;
}

double equipmentQuality(const QVector<ResolvedEquipmentItem> &equipment)
{
    if (equipment.isEmpty())
    {
        return 20.0;
    }
    double total = 0.0;
    for (const ResolvedEquipmentItem &item : equipment)
    {
        double score = 45.0;
        if (item.level.has_value())
        {
            score += std::clamp(static_cast<double>(item.level.value()) * 2.0, 0.0, 35.0);
        }
        if (item.rarity.has_value())
        {
            score += std::clamp(static_cast<double>(item.rarity.value()) * 4.0, 0.0, 20.0);
        }
        if (!item.mainStat.trimmed().isEmpty())
        {
            score += 5.0;
        }
        total += clampScore(score);
    }
    return clampScore(total / static_cast<double>(equipment.size()));
}

} // namespace

CharacterBuildEvaluation AccountCharacterBuildEvaluator::evaluate(const ResolvedGameAccount &account,
                                                                  const ResolvedAccountCharacter &character) const
{
    CharacterBuildEvaluation evaluation;
    evaluation.success = true;
    evaluation.accountId = account.accountId;
    evaluation.characterId = character.characterId;
    evaluation.characterDisplayName = displayNameForCharacter(character);
    evaluation.currentStatsAr = currentStatLines(character.stats);
    evaluation.currentEquipmentAr = equipmentLines(character.equipment);

    const bool incompleteData = account.coverageState != AccountCoverageState::Complete
        || account.visibilityState == AccountVisibilityState::Partial
        || character.stats.values.isEmpty()
        || character.equipment.isEmpty();
    const bool critRole = containsAny(character.roleTags + character.elementOrTypeTags,
                                      {QStringLiteral("dps"), QStringLiteral("carry"), QStringLiteral("crit"), QStringLiteral("damage")});
    const bool resourceRole = containsAny(character.roleTags,
                                          {QStringLiteral("support"), QStringLiteral("healer"), QStringLiteral("buffer"), QStringLiteral("burst")});

    const double critRate = statValue(character.stats, {QStringLiteral("crit_rate"), QStringLiteral("critical_rate")});
    const double critDamage = statValue(character.stats, {QStringLiteral("crit_damage"), QStringLiteral("critical_damage")});
    const double energy = statValue(character.stats,
                                    {QStringLiteral("energy_recharge"), QStringLiteral("resource_stability"), QStringLiteral("rotation_stability")});
    const double speed = statValue(character.stats, {QStringLiteral("speed")});
    const double teamSynergy = character.teamInfo.has_value()
        ? character.teamInfo->synergyScore
        : statValue(character.stats, {QStringLiteral("team_synergy")});

    QVector<double> statScores;
    const double critRateScore = scoreFromThreshold(critRate, critRole ? 35.0 : 20.0, critRole ? 70.0 : 50.0);
    const double critDamageScore = scoreFromThreshold(critDamage, critRole ? 90.0 : 60.0, critRole ? 180.0 : 130.0);
    const double energyScore = scoreFromThreshold(energy, resourceRole ? 100.0 : 80.0, resourceRole ? 150.0 : 130.0);
    const double speedScore = scoreFromThreshold(speed, 90.0, 130.0);
    for (const double score : {critRateScore, critDamageScore, energyScore, speedScore})
    {
        if (score >= 0.0)
        {
            statScores.append(score);
        }
    }

    double statBalance = 45.0;
    if (!statScores.isEmpty())
    {
        double total = 0.0;
        for (const double score : statScores)
        {
            total += score;
        }
        statBalance = clampScore(total / static_cast<double>(statScores.size()));
    }

    evaluation.score.statBalanceScore = statBalance;
    evaluation.score.equipmentQualityScore = equipmentQuality(character.equipment);
    evaluation.score.investmentEfficiencyScore = character.level.has_value()
        ? clampScore(35.0 + std::clamp(static_cast<double>(character.level.value()), 0.0, 65.0))
        : (incompleteData ? 45.0 : 60.0);
    evaluation.score.teamFitScore = teamSynergy >= 0.0 ? clampScore(teamSynergy) : -1.0;

    QVector<double> availableScores{evaluation.score.statBalanceScore,
                                    evaluation.score.equipmentQualityScore,
                                    evaluation.score.investmentEfficiencyScore};
    if (evaluation.score.teamFitScore >= 0.0)
    {
        availableScores.append(evaluation.score.teamFitScore);
    }
    double overall = 0.0;
    for (const double score : availableScores)
    {
        overall += score;
    }
    evaluation.score.overallScore = availableScores.isEmpty()
        ? 0.0
        : clampScore(overall / static_cast<double>(availableScores.size()));

    QStringList issueCandidates;
    if (incompleteData)
    {
        issueCandidates.append(QString::fromUtf8(u8"البيانات المتاحة غير كاملة، لذلك التقييم تقريبي."));
        evaluation.warningsAr.append(QString::fromUtf8(u8"البيانات المتاحة غير كاملة، لذلك التقييم تقريبي."));
    }
    if (critRole && critRate >= 0.0 && critRate < 45.0)
    {
        issueCandidates.append(QString::fromUtf8(u8"نسبة الضربة الحرجة منخفضة مقارنة بدور الشخصية."));
    }
    if (resourceRole && energy >= 0.0 && energy < 110.0)
    {
        issueCandidates.append(QString::fromUtf8(u8"ثبات الطاقة أو المورد يحتاج تحسينًا قبل رفع الضرر."));
    }
    if (character.equipment.isEmpty())
    {
        issueCandidates.append(QString::fromUtf8(u8"المعدات المعروضة غير كافية لتقييم البناء بثقة."));
    }
    else if (evaluation.score.equipmentQualityScore < 55.0)
    {
        issueCandidates.append(QString::fromUtf8(u8"جودة المعدات الحالية تقلل جاهزية الشخصية."));
    }
    if (evaluation.score.teamFitScore < 0.0)
    {
        issueCandidates.append(QString::fromUtf8(u8"توافق الفريق غير معروف من البيانات المتاحة."));
    }

    evaluation.mainIssueAr = issueCandidates.isEmpty()
        ? QString::fromUtf8(u8"لا توجد مشكلة أساسية واضحة من البيانات المتاحة.")
        : issueCandidates.first();
    evaluation.bestNextActionAr = QString::fromUtf8(u8"ابدأ بتحسين أضعف جانب ظاهر في الإحصائيات أو المعدات.");
    if (critRole && critRate >= 0.0 && critRate < 45.0)
    {
        evaluation.bestNextActionAr = QString::fromUtf8(u8"ارفع نسبة الضربة الحرجة قبل مطاردة زيادات ضرر إضافية.");
    }
    else if (resourceRole && energy >= 0.0 && energy < 110.0)
    {
        evaluation.bestNextActionAr = QString::fromUtf8(u8"حسّن استقرار الطاقة أو المورد لضمان دوران ثابت.");
    }
    else if (character.equipment.isEmpty() || evaluation.score.equipmentQualityScore < 55.0)
    {
        evaluation.bestNextActionAr = QString::fromUtf8(u8"ابدأ بترقية أو استبدال أضعف قطع المعدات الظاهرة.");
    }

    if (evaluation.score.overallScore >= 80.0)
    {
        evaluation.readinessAr = QString::fromUtf8(u8"جاهزة لمعظم المحتوى من البيانات المتاحة.");
    }
    else if (evaluation.score.overallScore >= 60.0)
    {
        evaluation.readinessAr = QString::fromUtf8(u8"جاهزة جزئيًا وتحتاج ضبطًا واضحًا.");
    }
    else
    {
        evaluation.readinessAr = QString::fromUtf8(u8"تحتاج تطويرًا قبل الاعتماد عليها.");
    }

    evaluation.recommendedBuild.titleAr = QString::fromUtf8(u8"البناء المقترح");
    evaluation.recommendedBuild.summaryAr = QString::fromUtf8(u8"وازن بين الإحصائيات الأساسية، جودة المعدات، وثبات الدوران حسب البيانات المتاحة من الحساب.");
    evaluation.recommendedBuild.recommendedStatsAr = {
        QString::fromUtf8(u8"الإحصائيات الحالية"),
        QString::fromUtf8(u8"الإحصائيات المطلوبة"),
    };
    evaluation.recommendedBuild.statPrioritiesAr = {
        QString::fromUtf8(u8"ثبّت الإحصائية التي تخدم الدور الأساسي أولًا."),
        QString::fromUtf8(u8"ارفع جودة المعدات التي تحمل الإحصائية الرئيسية المناسبة."),
        QString::fromUtf8(u8"وازن بين الضرر، الاستقرار، والفريق بدل ملاحقة رقم واحد."),
    };
    evaluation.recommendedBuild.upgradePriorities = {
        {1, QString::fromUtf8(u8"أولوية التطوير"), evaluation.bestNextActionAr, QStringLiteral("primary_issue")},
        {2, QString::fromUtf8(u8"تحسين الإحصائيات"), QString::fromUtf8(u8"راجع الإحصائيات الأضعف وادعمها بالمعدات المناسبة."), QStringLiteral("stats")},
        {3, QString::fromUtf8(u8"مراجعة الفريق"), QString::fromUtf8(u8"اختبر توافق الفريق عندما تكون بيانات الفريق متاحة."), QStringLiteral("team")},
    };

    evaluation.teamFit.available = evaluation.score.teamFitScore >= 0.0;
    evaluation.teamFit.score = evaluation.score.teamFitScore;
    evaluation.teamFit.summaryAr = evaluation.teamFit.available
        ? QString::fromUtf8(u8"الفريق المناسب متاح للتقييم من البيانات المعروضة.")
        : QString::fromUtf8(u8"الفريق المناسب غير مؤكد من البيانات المتاحة.");
    evaluation.teamFit.roleNotesAr = character.teamInfo.has_value()
        ? character.teamInfo->roleTags
        : QStringList{QString::fromUtf8(u8"توافق الفريق غير معروف")};
    evaluation.confidence = incompleteData ? 0.48 : std::max(0.65, character.confidence);
    evaluation.warningsAr.removeDuplicates();
    return evaluation;
}

} // namespace CharacterIntelligence
