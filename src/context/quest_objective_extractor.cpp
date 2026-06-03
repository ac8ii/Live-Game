#include "context/quest_objective_extractor.h"

#include <QHash>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

#include "core/utility.h"

namespace
{

struct QuestFamilyAggregate
{
    QString familyId;
    QString profileId;
    QuestScreenMode screenMode = QuestScreenMode::Unknown;
    QuestTextFieldCandidate title;
    QuestTextFieldCandidate objective;
    QuestTextFieldCandidate location;
    QuestTextFieldCandidate description;
    QuestTextFieldCandidate selection;
    QStringList scoreBreakdown;
    int totalScore = 0;
    bool acceptable = false;
    QString rejectionReason;
};

QRect boundedRect(const QRect &bounds, const qreal xRatio, const qreal yRatio, const qreal widthRatio, const qreal heightRatio)
{
    if (!bounds.isValid())
    {
        return {};
    }

    const int width = qBound(180, qRound(bounds.width() * widthRatio), qMax(180, bounds.width()));
    const int height = qBound(60, qRound(bounds.height() * heightRatio), qMax(60, bounds.height()));
    const int x = qBound(bounds.left(), bounds.left() + qRound(bounds.width() * xRatio), qMax(bounds.left(), bounds.right() - width + 1));
    const int y = qBound(bounds.top(), bounds.top() + qRound(bounds.height() * yRatio), qMax(bounds.top(), bounds.bottom() - height + 1));
    return QRect(x, y, width, height).intersected(bounds);
}

QString normalizedDisplay(QString text)
{
    text = text.normalized(QString::NormalizationForm_KC);
    text.replace(QRegularExpression(QStringLiteral("[\r\t]+")), QStringLiteral(" "));
    const QStringList pieces = text.split(QRegularExpression(QStringLiteral("\n+")), Qt::SkipEmptyParts);
    QStringList normalizedPieces;
    for (QString piece : pieces)
    {
        piece = Utility::normalizeDisplayText(piece);
        piece.remove(QRegularExpression(QStringLiteral("^[\\p{P}\\p{S}\\s]+")));
        piece.remove(QRegularExpression(QStringLiteral("[\\p{P}\\p{S}\\s]+$")));
        if (!piece.isEmpty())
        {
            normalizedPieces.append(piece);
        }
    }
    return normalizedPieces.join(QStringLiteral("\n"));
}

QString comparableText(QString text)
{
    return Utility::normalizeComparableText(text);
}

QStringList cleanedLines(const QString &rawText)
{
    const QString normalizedRaw = rawText.normalized(QString::NormalizationForm_KC);
    const QStringList rawLines = normalizedRaw.split(QRegularExpression(QStringLiteral("[\r\n]+")), Qt::SkipEmptyParts);
    QStringList lines;
    QStringList comparables;
    for (const QString &rawLine : rawLines)
    {
        const QString display = normalizedDisplay(rawLine);
        const QString comparable = comparableText(display);
        if (display.isEmpty() || comparable.size() < 3 || comparables.contains(comparable))
        {
            continue;
        }
        lines.append(display);
        comparables.append(comparable);
    }
    return lines;
}

int wordCount(const QString &displayText)
{
    const QString simplified = Utility::normalizeDisplayText(displayText);
    return simplified.isEmpty() ? 0 : simplified.count(QLatin1Char(' ')) + 1;
}

int textCleanlinessScore(const QString &text)
{
    if (text.isEmpty())
    {
        return 0;
    }

    int usefulCharacters = 0;
    int strangeCharacters = 0;
    for (const QChar ch : text)
    {
        if (ch.isLetterOrNumber() || ch.isSpace())
        {
            ++usefulCharacters;
        }
        else if (!ch.isPunct() && !ch.isSymbol())
        {
            ++strangeCharacters;
        }
    }

    const int ratio = (usefulCharacters * 100) / qMax(1, text.size());
    int score = 0;
    if (ratio >= 84)
    {
        score += 10;
    }
    if (ratio >= 92)
    {
        score += 6;
    }
    score -= strangeCharacters * 2;
    return score;
}

bool hasLetterLikeText(const QString &text)
{
    static const QRegularExpression pattern(QStringLiteral("[\\p{L}]"));
    return pattern.match(text).hasMatch();
}

bool containsActionKeyword(const QString &comparable)
{
    static const QStringList phrases{QStringLiteral("go to"), QStringLiteral("talk to"), QStringLiteral("speak to"), QStringLiteral("return to"), QStringLiteral("report to"), QStringLiteral("look for"), QStringLiteral("head to"), QStringLiteral("find"), QStringLiteral("meet"), QStringLiteral("reach"), QStringLiteral("investigate"), QStringLiteral("collect"), QStringLiteral("deliver"), QStringLiteral("follow"), QStringLiteral("search"), QStringLiteral("enter"), QStringLiteral("defeat"), QStringLiteral("obtain"), QStringLiteral("escort"), QStringLiteral("bring"), QStringLiteral("use"), QStringLiteral("ask"), QStringLiteral("activate"), QStringLiteral("open"), QStringLiteral("explore"), QStringLiteral("destroy"), QStringLiteral("seek"), QStringLiteral("locate"), QStringLiteral("track"), QStringLiteral("watch"), QStringLiteral("inspect"), QStringLiteral("sneak"), QStringLiteral("unlock"), QStringLiteral("complete"), QStringLiteral("win"), QStringLiteral("survive"), QStringLiteral("rescue"), QStringLiteral("assist"), QStringLiteral("interact"), QStringLiteral("visit"), QStringLiteral("continue"), QStringLiteral("proceed")};
    for (const QString &phrase : phrases)
    {
        if (comparable.contains(phrase))
        {
            return true;
        }
    }
    return false;
}

bool startsWithActionKeyword(const QString &comparable)
{
    static const QStringList prefixes{
        QStringLiteral("go"),
        QStringLiteral("go to"),
        QStringLiteral("talk"),
        QStringLiteral("talk to"),
        QStringLiteral("speak"),
        QStringLiteral("speak to"),
        QStringLiteral("return"),
        QStringLiteral("return to"),
        QStringLiteral("report"),
        QStringLiteral("report to"),
        QStringLiteral("look"),
        QStringLiteral("look for"),
        QStringLiteral("head"),
        QStringLiteral("head to"),
        QStringLiteral("find"),
        QStringLiteral("meet"),
        QStringLiteral("reach"),
        QStringLiteral("investigate"),
        QStringLiteral("collect"),
        QStringLiteral("deliver"),
        QStringLiteral("follow"),
        QStringLiteral("search"),
        QStringLiteral("enter"),
        QStringLiteral("defeat"),
        QStringLiteral("obtain"),
        QStringLiteral("escort"),
        QStringLiteral("bring"),
        QStringLiteral("use"),
        QStringLiteral("ask"),
        QStringLiteral("activate"),
        QStringLiteral("open"),
        QStringLiteral("explore"),
        QStringLiteral("destroy"),
        QStringLiteral("seek"),
        QStringLiteral("locate"),
        QStringLiteral("track"),
        QStringLiteral("watch"),
        QStringLiteral("inspect"),
        QStringLiteral("sneak"),
        QStringLiteral("unlock"),
        QStringLiteral("complete"),
        QStringLiteral("win"),
        QStringLiteral("survive"),
        QStringLiteral("rescue"),
        QStringLiteral("assist"),
        QStringLiteral("interact"),
        QStringLiteral("visit"),
        QStringLiteral("continue"),
        QStringLiteral("continue on"),
        QStringLiteral("continue to"),
        QStringLiteral("proceed"),
        QStringLiteral("proceed to")
    };
    for (const QString &prefix : prefixes)
    {
        if (comparable == prefix || comparable.startsWith(prefix + QLatin1Char(' ')))
        {
            return true;
        }
    }
    return false;
}

bool looksLikeUiNoise(const QString &text)
{
    const QString comparable = comparableText(text);
    if (comparable.isEmpty())
    {
        return true;
    }

    static const QStringList noisePatterns{QStringLiteral("quest updated"), QStringLiteral("objective updated"), QStringLiteral("new objective"), QStringLiteral("mission updated"), QStringLiteral("reward"), QStringLiteral("rewards"), QStringLiteral("map"), QStringLiteral("navigate"), QStringLiteral("navigation"), QStringLiteral("track"), QStringLiteral("tracked"), QStringLiteral("reputation"), QStringLiteral("commissions"), QStringLiteral("cancel navigation"), QStringLiteral("event details"), QStringLiteral("accept"), QStringLiteral("abandon"), QStringLiteral("pin"), QStringLiteral("teleport")};
    for (const QString &noise : noisePatterns)
    {
        if (comparable == noise || comparable.startsWith(noise + QLatin1Char(' ')))
        {
            return true;
        }
    }
    return false;
}

bool looksDialogueLike(const QString &text)
{
    const QString comparable = comparableText(text);
    const bool pronounHeavy = comparable.contains(QStringLiteral(" i ")) || comparable.startsWith(QStringLiteral("i ")) || comparable.contains(QStringLiteral(" we ")) || comparable.contains(QStringLiteral(" you ")) || comparable.contains(QStringLiteral(" my ")) || comparable.contains(QStringLiteral(" our "));
    const bool hasSentencePunctuation = text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('.')) || text.contains(QLatin1Char('!')) || text.contains(QLatin1Char('?'));
    return pronounHeavy && wordCount(text) >= 10 && hasSentencePunctuation;
}

bool looksLoreOnly(const QString &text)
{
    const QString comparable = comparableText(text);
    static const QStringList storyTerms{QStringLiteral("once"), QStringLiteral("legend"), QStringLiteral("ancient"), QStringLiteral("history"), QStringLiteral("prophecy"), QStringLiteral("responsibility"), QStringLiteral("unable to return"), QStringLiteral("because"), QStringLiteral("when the"), QStringLiteral("who are"), QStringLiteral("residual"), QStringLiteral("sacred"), QStringLiteral("oasis")};
    bool hasStoryTerm = false;
    for (const QString &term : storyTerms)
    {
        if (comparable.contains(term))
        {
            hasStoryTerm = true;
            break;
        }
    }
    return hasStoryTerm && !containsActionKeyword(comparable) && wordCount(text) >= 8;
}

bool isShortTitleLike(const QString &text)
{
    const QString display = Utility::normalizeDisplayText(text);
    const QString comparable = comparableText(display);
    const int words = wordCount(display);
    return !display.isEmpty()
        && !looksLikeUiNoise(display)
        && !looksDialogueLike(display)
        && hasLetterLikeText(display)
        && words >= 1
        && words <= 9
        && !startsWithActionKeyword(comparable)
        && !display.contains(QLatin1Char('.'))
        && !display.contains(QLatin1Char(','))
        && display.size() >= 3
        && display.size() <= 96;
}

bool isObjectiveLike(const QString &text)
{
    const QString display = Utility::normalizeDisplayText(text);
    const QString comparable = comparableText(display);
    const int words = wordCount(display);
    const bool imperativeish = containsActionKeyword(comparable)
        || comparable.startsWith(QStringLiteral("go "))
        || comparable.startsWith(QStringLiteral("talk "))
        || comparable.startsWith(QStringLiteral("look "))
        || comparable.startsWith(QStringLiteral("find "))
        || comparable.startsWith(QStringLiteral("meet "))
        || comparable.startsWith(QStringLiteral("return "))
        || comparable.startsWith(QStringLiteral("reach "))
        || comparable.startsWith(QStringLiteral("head "));
    return !display.isEmpty()
        && !looksLikeUiNoise(display)
        && !looksDialogueLike(display)
        && !looksLoreOnly(display)
        && hasLetterLikeText(display)
        && words >= 2
        && words <= 22
        && display.size() >= 6
        && display.size() <= 180
        && imperativeish;
}

bool isLocationLike(const QString &text)
{
    const QString display = Utility::normalizeDisplayText(text);
    const QString comparable = comparableText(display);
    const int words = wordCount(display);
    return !display.isEmpty()
        && !looksLikeUiNoise(display)
        && !looksDialogueLike(display)
        && hasLetterLikeText(display)
        && !containsActionKeyword(comparable)
        && words >= 1
        && words <= 14
        && display.size() >= 3
        && display.size() <= 120;
}

bool isDescriptionLike(const QString &text)
{
    const QString display = Utility::normalizeDisplayText(text);
    return !display.isEmpty()
        && hasLetterLikeText(display)
        && !looksLikeUiNoise(display)
        && !looksDialogueLike(display)
        && wordCount(display) >= 5
        && display.size() >= 24
        && display.size() <= 900;
}

int titleScore(const QString &text, QStringList *breakdown)
{
    if (!isShortTitleLike(text))
    {
        return 0;
    }
    int score = 44;
    const int words = wordCount(text);
    if (words >= 2 && words <= 4)
    {
        score += 16;
        if (breakdown != nullptr) breakdown->append(QStringLiteral("title_word_span"));
    }
    if (text.size() <= 28)
    {
        score += 10;
        if (breakdown != nullptr) breakdown->append(QStringLiteral("title_compact"));
    }
    if (breakdown != nullptr) breakdown->append(QStringLiteral("title_shape"));
    score += textCleanlinessScore(text);
    return score;
}

int objectiveScore(const QString &text, QStringList *breakdown)
{
    if (!isObjectiveLike(text))
    {
        return 0;
    }
    int score = 56;
    const QString comparable = comparableText(text);
    if (comparable.contains(QStringLiteral("look for")) || comparable.contains(QStringLiteral("go to")) || comparable.contains(QStringLiteral("talk to")) || comparable.contains(QStringLiteral("return to")))
    {
        score += 18;
        if (breakdown != nullptr) breakdown->append(QStringLiteral("objective_strong_action"));
    }
    if (wordCount(text) >= 3)
    {
        score += 10;
        if (breakdown != nullptr) breakdown->append(QStringLiteral("objective_word_span"));
    }
    if (breakdown != nullptr) breakdown->append(QStringLiteral("objective_shape"));
    score += textCleanlinessScore(text);
    return score;
}

int locationScore(const QString &text, QStringList *breakdown)
{
    if (!isLocationLike(text))
    {
        return 0;
    }
    int score = 28;
    if (wordCount(text) >= 2)
    {
        score += 8;
        if (breakdown != nullptr) breakdown->append(QStringLiteral("location_word_span"));
    }
    if (breakdown != nullptr) breakdown->append(QStringLiteral("location_shape"));
    score += textCleanlinessScore(text);
    return score;
}

int descriptionScore(const QString &text, QStringList *breakdown)
{
    if (!isDescriptionLike(text))
    {
        return 0;
    }
    int score = 38;
    if (text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('.')))
    {
        score += 8;
        if (breakdown != nullptr) breakdown->append(QStringLiteral("description_sentence_like"));
    }
    if (wordCount(text) >= 14)
    {
        score += 8;
        if (breakdown != nullptr) breakdown->append(QStringLiteral("description_body_length"));
    }
    if (wordCount(text) >= 22 || text.size() >= 180)
    {
        score += 8;
        if (breakdown != nullptr) breakdown->append(QStringLiteral("description_extended_body"));
    }
    if (breakdown != nullptr) breakdown->append(QStringLiteral("description_shape"));
    score += textCleanlinessScore(text);
    return score;
}

QuestTextFieldCandidate makeRejectedCandidate(const QuestTextRegionSpec &region, const QString &rawText, const QString &reason)
{
    QuestTextFieldCandidate candidate;
    candidate.regionId = region.id;
    candidate.familyId = region.familyId;
    candidate.profileId = region.profileId;
    candidate.fieldRole = region.fieldRole;
    candidate.screenMode = region.screenMode;
    candidate.captureRect = region.captureRect;
    candidate.rawText = rawText;
    candidate.rejectionReason = reason;
    return candidate;
}

void maybePromote(QuestTextFieldCandidate &slot, const QuestTextFieldCandidate &candidate, QStringList *scoreBreakdown)
{
    if (!candidate.valid)
    {
        return;
    }
    if (!slot.valid || candidate.score > slot.score)
    {
        slot = candidate;
        if (scoreBreakdown != nullptr) scoreBreakdown->append(QStringLiteral("best_%1=%2").arg(candidate.regionId, QString::number(candidate.score)));
    }
}

void appendFamilyRegions(QList<QuestTextRegionSpec> &regions, const QRect &clientRect, const QString &familyId, const QString &profileId, const QuestScreenMode screenMode, const int priority, const qreal titleX, const qreal titleY, const qreal titleWidth, const qreal titleHeight, const qreal objectiveX, const qreal objectiveY, const qreal objectiveWidth, const qreal objectiveHeight, const qreal descriptionX, const qreal descriptionY, const qreal descriptionWidth, const qreal descriptionHeight, const bool includeDescription, const bool profileBoost)
{
    regions.append(QuestTextRegionSpec{QStringLiteral("%1_title").arg(familyId), familyId, profileId, QuestFieldRole::Title, screenMode, screenMode == QuestScreenMode::HudTracker ? QuestPreprocessProfile::StrongContrast : QuestPreprocessProfile::Balanced, boundedRect(clientRect, titleX, titleY, titleWidth, titleHeight), priority, profileBoost});
    regions.append(QuestTextRegionSpec{QStringLiteral("%1_objective").arg(familyId), familyId, profileId, QuestFieldRole::Objective, screenMode, screenMode == QuestScreenMode::HudTracker ? QuestPreprocessProfile::StrongContrast : QuestPreprocessProfile::Balanced, boundedRect(clientRect, objectiveX, objectiveY, objectiveWidth, objectiveHeight), priority + 4, profileBoost});
    if (includeDescription)
    {
        regions.append(QuestTextRegionSpec{QStringLiteral("%1_description").arg(familyId), familyId, profileId, QuestFieldRole::Description, screenMode, QuestPreprocessProfile::BodyText, boundedRect(clientRect, descriptionX, descriptionY, descriptionWidth, descriptionHeight), priority + 2, profileBoost});
    }
}

void appendJournalFamilyRegions(QList<QuestTextRegionSpec> &regions,
                                const QRect &clientRect,
                                const QString &familyId,
                                const QString &profileId,
                                const int priority,
                                const qreal titleX,
                                const qreal titleY,
                                const qreal titleWidth,
                                const qreal titleHeight,
                                const qreal objectiveX,
                                const qreal objectiveY,
                                const qreal objectiveWidth,
                                const qreal objectiveHeight,
                                const qreal locationX,
                                const qreal locationY,
                                const qreal locationWidth,
                                const qreal locationHeight,
                                const qreal descriptionX,
                                const qreal descriptionY,
                                const qreal descriptionWidth,
                                const qreal descriptionHeight,
                                const qreal selectionX,
                                const qreal selectionY,
                                const qreal selectionWidth,
                                const qreal selectionHeight)
{
    regions.append(QuestTextRegionSpec{QStringLiteral("%1_title").arg(familyId), familyId, profileId, QuestFieldRole::Title, QuestScreenMode::QuestJournal, QuestPreprocessProfile::Balanced, boundedRect(clientRect, titleX, titleY, titleWidth, titleHeight), priority, true});
    regions.append(QuestTextRegionSpec{QStringLiteral("%1_objective").arg(familyId), familyId, profileId, QuestFieldRole::Objective, QuestScreenMode::QuestJournal, QuestPreprocessProfile::Balanced, boundedRect(clientRect, objectiveX, objectiveY, objectiveWidth, objectiveHeight), priority + 6, true});
    regions.append(QuestTextRegionSpec{QStringLiteral("%1_location").arg(familyId), familyId, profileId, QuestFieldRole::Location, QuestScreenMode::QuestJournal, QuestPreprocessProfile::Balanced, boundedRect(clientRect, locationX, locationY, locationWidth, locationHeight), priority + 4, true});
    regions.append(QuestTextRegionSpec{QStringLiteral("%1_description").arg(familyId), familyId, profileId, QuestFieldRole::Description, QuestScreenMode::QuestJournal, QuestPreprocessProfile::BodyText, boundedRect(clientRect, descriptionX, descriptionY, descriptionWidth, descriptionHeight), priority + 3, true});
    regions.append(QuestTextRegionSpec{QStringLiteral("%1_selection").arg(familyId), familyId, profileId, QuestFieldRole::Selection, QuestScreenMode::QuestJournal, QuestPreprocessProfile::Balanced, boundedRect(clientRect, selectionX, selectionY, selectionWidth, selectionHeight), priority + 1, true});
}

QuestFamilyAggregate aggregateFamily(const QString &familyId, const QString &profileId, const QuestScreenMode mode, const QList<QuestTextFieldCandidate> &candidates)
{
    QuestFamilyAggregate aggregate;
    aggregate.familyId = familyId;
    aggregate.profileId = profileId;
    aggregate.screenMode = mode;
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (!candidate.valid || candidate.familyId != familyId || candidate.profileId != profileId || candidate.screenMode != mode)
        {
            continue;
        }
        switch (candidate.fieldRole)
        {
        case QuestFieldRole::Title: maybePromote(aggregate.title, candidate, &aggregate.scoreBreakdown); break;
        case QuestFieldRole::Objective: maybePromote(aggregate.objective, candidate, &aggregate.scoreBreakdown); break;
        case QuestFieldRole::Location: maybePromote(aggregate.location, candidate, &aggregate.scoreBreakdown); break;
        case QuestFieldRole::Description: maybePromote(aggregate.description, candidate, &aggregate.scoreBreakdown); break;
        case QuestFieldRole::Selection: maybePromote(aggregate.selection, candidate, &aggregate.scoreBreakdown); break;
        case QuestFieldRole::Combined:
        case QuestFieldRole::Unknown: break;
        }
    }
    aggregate.totalScore = aggregate.title.score + aggregate.objective.score + aggregate.location.score + aggregate.description.score;
    if (aggregate.title.valid && aggregate.objective.valid)
    {
        aggregate.totalScore += 28;
        aggregate.scoreBreakdown.append(QStringLiteral("pair_bonus=28"));
    }
    if (aggregate.location.valid)
    {
        aggregate.totalScore += 6;
        aggregate.scoreBreakdown.append(QStringLiteral("location_bonus=6"));
    }
    if (aggregate.screenMode == QuestScreenMode::HudTracker && aggregate.objective.valid)
    {
        aggregate.totalScore += 12;
        aggregate.scoreBreakdown.append(QStringLiteral("tracker_bonus=12"));
    }
    if (aggregate.screenMode != QuestScreenMode::HudTracker && aggregate.description.valid)
    {
        aggregate.totalScore += 16;
        aggregate.scoreBreakdown.append(QStringLiteral("panel_description_bonus=16"));
    }
    if (!aggregate.profileId.isEmpty())
    {
        aggregate.totalScore += 8;
        aggregate.scoreBreakdown.append(QStringLiteral("profile_bonus=8"));
    }
    if (aggregate.selection.valid)
    {
        if (QuestObjectiveExtractor::looksEquivalent(aggregate.selection.comparableText,
                                                     aggregate.title.comparableText))
        {
            aggregate.totalScore += 12;
            aggregate.scoreBreakdown.append(QStringLiteral("selection_confirmed=12"));
        }
        else
        {
            aggregate.totalScore -= 48;
            aggregate.scoreBreakdown.append(QStringLiteral("selection_mismatch_penalty=48"));
            if (aggregate.screenMode == QuestScreenMode::QuestJournal)
            {
                aggregate.rejectionReason = QStringLiteral("selection_title_mismatch");
            }
        }
    }
    if (aggregate.screenMode == QuestScreenMode::QuestJournal
        && aggregate.title.valid
        && aggregate.location.valid
        && QuestObjectiveExtractor::looksEquivalent(aggregate.title.comparableText,
                                                    aggregate.location.comparableText))
    {
        aggregate.rejectionReason = QStringLiteral("title_matches_location");
        aggregate.scoreBreakdown.append(QStringLiteral("title_location_conflict"));
    }
    if (aggregate.screenMode == QuestScreenMode::QuestJournal
        && aggregate.title.valid
        && aggregate.objective.valid
        && QuestObjectiveExtractor::looksEquivalent(aggregate.title.comparableText,
                                                    aggregate.objective.comparableText))
    {
        aggregate.rejectionReason = QStringLiteral("title_matches_objective");
        aggregate.scoreBreakdown.append(QStringLiteral("title_objective_conflict"));
    }
    const bool journalSelectionConfirmed = aggregate.screenMode == QuestScreenMode::QuestJournal
        && aggregate.selection.valid
        && aggregate.title.valid
        && QuestObjectiveExtractor::looksEquivalent(aggregate.selection.comparableText,
                                                    aggregate.title.comparableText);
    const bool questJournalBundle = aggregate.screenMode == QuestScreenMode::QuestJournal
        && aggregate.title.valid
        && aggregate.objective.valid
        && aggregate.totalScore >= 124
        && (!aggregate.selection.valid || journalSelectionConfirmed)
        && aggregate.rejectionReason.isEmpty();
    const bool strongTrackerObjective = aggregate.objective.valid && aggregate.objective.score >= 106 && aggregate.screenMode == QuestScreenMode::HudTracker;
    const bool titledPanel = aggregate.title.valid
        && aggregate.objective.valid
        && aggregate.totalScore >= (aggregate.screenMode == QuestScreenMode::HudTracker ? 116 : 122)
        && (aggregate.screenMode != QuestScreenMode::QuestJournal
            || !aggregate.selection.valid
            || journalSelectionConfirmed)
        && aggregate.rejectionReason.isEmpty();
    const bool detailsBundle = aggregate.screenMode != QuestScreenMode::HudTracker && aggregate.title.valid && aggregate.objective.valid && aggregate.description.valid && aggregate.totalScore >= 134;
    const bool descriptivePanel = aggregate.screenMode != QuestScreenMode::HudTracker
        && aggregate.description.valid
        && ((aggregate.objective.valid && aggregate.totalScore >= 116)
            || (aggregate.title.valid && aggregate.totalScore >= 108))
        && (aggregate.screenMode != QuestScreenMode::QuestJournal
            || !aggregate.selection.valid
            || journalSelectionConfirmed)
        && aggregate.rejectionReason.isEmpty();
    aggregate.acceptable = questJournalBundle || titledPanel || strongTrackerObjective || detailsBundle || descriptivePanel;
    if (!aggregate.acceptable)
    {
        aggregate.rejectionReason = aggregate.rejectionReason.isEmpty()
            ? QStringLiteral("insufficient_grounded_fields")
            : aggregate.rejectionReason;
    }
    return aggregate;
}

QString unitedRawText(const QStringList &parts)
{
    QStringList kept;
    for (const QString &part : parts)
    {
        const QString normalized = Utility::normalizeDisplayText(part);
        if (!normalized.isEmpty()) kept.append(normalized);
    }
    return kept.join(QStringLiteral("\n"));
}

QString dominantRejectionReason(const QList<QuestTextFieldCandidate> &candidates)
{
    QHash<QString, int> counts;
    bool sawValidCandidate = false;
    bool sawJournalCandidate = false;
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (candidate.valid) sawValidCandidate = true;
        if (candidate.screenMode == QuestScreenMode::QuestJournal) sawJournalCandidate = true;
        if (!candidate.rejectionReason.isEmpty()) counts[candidate.rejectionReason] += 1;
    }
    if (counts.value(QStringLiteral("ambiguous_quest_selection")) > 0) return QStringLiteral("ambiguous_quest_selection");
    if (sawJournalCandidate && !sawValidCandidate) return QStringLiteral("unsupported_layout_requires_quest_screen");
    if (sawValidCandidate) return QStringLiteral("insufficient_grounded_fields");
    const QStringList priorityReasons{QStringLiteral("capture_not_trusted"), QStringLiteral("region_occluded"), QStringLiteral("field_shape_rejected"), QStringLiteral("quest_text_not_found")};
    for (const QString &reason : priorityReasons)
    {
        if (counts.value(reason) > 0) return reason;
    }
    QString bestReason;
    int bestCount = 0;
    for (auto it = counts.cbegin(); it != counts.cend(); ++it)
    {
        if (it.value() > bestCount)
        {
            bestCount = it.value();
            bestReason = it.key();
        }
    }
    return bestReason.isEmpty() ? QStringLiteral("quest_text_not_found") : bestReason;
}

} // namespace

bool QuestObjectiveExtractor::supportsGame(const QString &gameId)
{
    const QString normalizedGameId = comparableText(gameId);
    return normalizedGameId == QStringLiteral("genshin impact")
        || normalizedGameId == QStringLiteral("genshin_impact")
        || normalizedGameId == QStringLiteral("wuthering waves")
        || normalizedGameId == QStringLiteral("wuthering_waves");
}

QRect QuestObjectiveExtractor::recommendedQuestCaptureRect(const QString &gameId, const QRect &clientRect)
{
    if (!clientRect.isValid())
    {
        return {};
    }

    QRect unionRect;
    const QList<QuestTextRegionSpec> regions = candidateRegions(gameId, clientRect);
    for (const QuestTextRegionSpec &region : regions)
    {
        if (!region.captureRect.isValid() || region.screenMode == QuestScreenMode::HudTracker)
        {
            continue;
        }

        unionRect = unionRect.isValid() ? unionRect.united(region.captureRect) : region.captureRect;
    }

    if (!unionRect.isValid())
    {
        return clientRect;
    }

    const int horizontalPad = qMax(24, clientRect.width() / 40);
    const int verticalPad = qMax(24, clientRect.height() / 40);
    unionRect.adjust(-horizontalPad, -verticalPad, horizontalPad, verticalPad);
    unionRect = unionRect.intersected(clientRect);
    return unionRect.isValid() ? unionRect : clientRect;
}

QList<QuestTextRegionSpec> QuestObjectiveExtractor::candidateRegions(const QString &gameId, const QRect &clientRect)
{
    QList<QuestTextRegionSpec> regions;
    if (!clientRect.isValid()) return regions;

    const QString normalizedGameId = comparableText(gameId);
    const bool isGenshin = normalizedGameId == QStringLiteral("genshin impact") || normalizedGameId == QStringLiteral("genshin_impact");
    const bool isWuthering = normalizedGameId == QStringLiteral("wuthering waves") || normalizedGameId == QStringLiteral("wuthering_waves");
    if (isGenshin)
    {
        appendJournalFamilyRegions(regions,
                                   clientRect,
                                   QStringLiteral("genshin_journal_primary"),
                                   QStringLiteral("genshin_journal"),
                                   96,
                                   0.43, 0.12, 0.24, 0.07,
                                   0.43, 0.22, 0.29, 0.09,
                                   0.43, 0.30, 0.29, 0.05,
                                   0.43, 0.36, 0.34, 0.24,
                                   0.07, 0.17, 0.24, 0.10);
        appendJournalFamilyRegions(regions,
                                   clientRect,
                                   QStringLiteral("genshin_journal_wide"),
                                   QStringLiteral("genshin_journal"),
                                   92,
                                   0.41, 0.11, 0.27, 0.07,
                                   0.41, 0.21, 0.31, 0.10,
                                   0.41, 0.30, 0.31, 0.05,
                                   0.41, 0.36, 0.36, 0.26,
                                   0.06, 0.16, 0.28, 0.11);
        appendJournalFamilyRegions(regions,
                                   clientRect,
                                   QStringLiteral("genshin_journal_compact"),
                                   QStringLiteral("genshin_journal"),
                                   88,
                                   0.44, 0.13, 0.22, 0.07,
                                   0.44, 0.23, 0.26, 0.09,
                                   0.44, 0.31, 0.26, 0.05,
                                   0.43, 0.36, 0.30, 0.22,
                                   0.08, 0.18, 0.22, 0.09);
        appendFamilyRegions(regions, clientRect, QStringLiteral("genshin_details_right"), QStringLiteral("genshin_journal"), QuestScreenMode::QuestDetailsPanel, 84, 0.58, 0.12, 0.23, 0.07, 0.56, 0.22, 0.28, 0.10, 0.54, 0.33, 0.31, 0.28, true, true);
        appendFamilyRegions(regions, clientRect, QStringLiteral("genshin_details_right_wide"), QStringLiteral("genshin_journal"), QuestScreenMode::QuestDetailsPanel, 80, 0.55, 0.11, 0.27, 0.07, 0.54, 0.21, 0.31, 0.10, 0.52, 0.33, 0.34, 0.30, true, true);
    }
    else if (isWuthering)
    {
        appendJournalFamilyRegions(regions,
                                   clientRect,
                                   QStringLiteral("wuthering_journal_primary"),
                                   QStringLiteral("wuthering_journal"),
                                   96,
                                   0.55, 0.12, 0.28, 0.07,
                                   0.54, 0.21, 0.31, 0.09,
                                   0.54, 0.29, 0.31, 0.06,
                                   0.52, 0.35, 0.36, 0.24,
                                   0.08, 0.16, 0.30, 0.10);
        appendJournalFamilyRegions(regions,
                                   clientRect,
                                   QStringLiteral("wuthering_journal_wide"),
                                   QStringLiteral("wuthering_journal"),
                                   92,
                                   0.51, 0.11, 0.34, 0.08,
                                   0.50, 0.20, 0.36, 0.10,
                                   0.50, 0.29, 0.34, 0.06,
                                   0.48, 0.35, 0.40, 0.28,
                                   0.06, 0.15, 0.35, 0.11);
        appendJournalFamilyRegions(regions,
                                   clientRect,
                                   QStringLiteral("wuthering_journal_compact"),
                                   QStringLiteral("wuthering_journal"),
                                   88,
                                   0.58, 0.13, 0.24, 0.07,
                                   0.57, 0.22, 0.28, 0.09,
                                   0.57, 0.30, 0.28, 0.05,
                                   0.54, 0.36, 0.32, 0.22,
                                   0.09, 0.17, 0.27, 0.10);
        appendFamilyRegions(regions, clientRect, QStringLiteral("wuthering_details_right"), QStringLiteral("wuthering_journal"), QuestScreenMode::QuestDetailsPanel, 84, 0.55, 0.12, 0.28, 0.08, 0.54, 0.21, 0.32, 0.10, 0.52, 0.34, 0.36, 0.28, true, true);
        appendFamilyRegions(regions, clientRect, QStringLiteral("wuthering_details_right_wide"), QStringLiteral("wuthering_journal"), QuestScreenMode::QuestDetailsPanel, 80, 0.50, 0.11, 0.34, 0.08, 0.50, 0.20, 0.36, 0.10, 0.48, 0.34, 0.40, 0.30, true, true);
    }

    appendFamilyRegions(regions, clientRect, QStringLiteral("tracker_upper_left"), {}, QuestScreenMode::HudTracker, 58, 0.02, 0.05, 0.28, 0.06, 0.02, 0.10, 0.31, 0.14, 0.0, 0.0, 0.0, 0.0, false, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("tracker_upper_left_wide"), {}, QuestScreenMode::HudTracker, 56, 0.02, 0.05, 0.34, 0.06, 0.02, 0.10, 0.36, 0.15, 0.0, 0.0, 0.0, 0.0, false, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("tracker_upper_right"), {}, QuestScreenMode::HudTracker, 52, 0.66, 0.05, 0.26, 0.06, 0.64, 0.10, 0.30, 0.15, 0.0, 0.0, 0.0, 0.0, false, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("tracker_mid_left"), {}, QuestScreenMode::HudTracker, 50, 0.03, 0.13, 0.28, 0.06, 0.03, 0.18, 0.32, 0.14, 0.0, 0.0, 0.0, 0.0, false, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("tracker_mid_right"), {}, QuestScreenMode::HudTracker, 48, 0.63, 0.13, 0.29, 0.06, 0.62, 0.18, 0.31, 0.14, 0.0, 0.0, 0.0, 0.0, false, false);

    appendFamilyRegions(regions, clientRect, QStringLiteral("panel_right_details"), {}, QuestScreenMode::QuestDetailsPanel, 72, 0.54, 0.12, 0.30, 0.08, 0.53, 0.23, 0.34, 0.10, 0.50, 0.33, 0.38, 0.28, true, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("panel_right_details_wide"), {}, QuestScreenMode::QuestDetailsPanel, 70, 0.50, 0.12, 0.36, 0.08, 0.50, 0.23, 0.38, 0.10, 0.48, 0.33, 0.40, 0.30, true, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("panel_left_menu"), {}, QuestScreenMode::MenuSidePanel, 68, 0.10, 0.12, 0.28, 0.08, 0.08, 0.24, 0.32, 0.10, 0.08, 0.34, 0.35, 0.24, true, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("panel_left_menu_wide"), {}, QuestScreenMode::MenuSidePanel, 66, 0.08, 0.12, 0.34, 0.08, 0.08, 0.24, 0.36, 0.10, 0.08, 0.34, 0.37, 0.28, true, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("panel_center_card"), {}, QuestScreenMode::GenericTextPanel, 64, 0.31, 0.14, 0.38, 0.08, 0.31, 0.24, 0.38, 0.10, 0.28, 0.35, 0.44, 0.24, true, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("panel_center_tall"), {}, QuestScreenMode::GenericTextPanel, 62, 0.28, 0.10, 0.42, 0.08, 0.28, 0.22, 0.42, 0.10, 0.24, 0.34, 0.48, 0.30, true, false);
    appendFamilyRegions(regions, clientRect, QStringLiteral("panel_full_primary"), {}, QuestScreenMode::GenericTextPanel, 60, 0.22, 0.12, 0.50, 0.08, 0.22, 0.22, 0.52, 0.10, 0.20, 0.33, 0.56, 0.28, true, false);

    return regions;
}

QuestTextFieldCandidate QuestObjectiveExtractor::evaluateRegionText(const QuestTextRegionSpec &region, const QString &rawText)
{
    const QStringList lines = cleanedLines(rawText);
    if (lines.isEmpty()) return makeRejectedCandidate(region, rawText, QStringLiteral("empty_ocr_text"));

    QString selectedText;
    int bestScore = 0;
    QStringList bestBreakdown;

    switch (region.fieldRole)
    {
    case QuestFieldRole::Title:
        for (int index = 0; index < qMin(3, lines.size()); ++index)
        {
            QStringList breakdown;
            const int score = titleScore(lines.at(index), &breakdown);
            if (score > bestScore)
            {
                bestScore = score;
                selectedText = lines.at(index);
                bestBreakdown = breakdown;
            }
        }
        break;
    case QuestFieldRole::Objective:
        for (int index = 0; index < qMin(4, lines.size()); ++index)
        {
            QStringList breakdown;
            const int score = objectiveScore(lines.at(index), &breakdown);
            if (score > bestScore)
            {
                bestScore = score;
                selectedText = lines.at(index);
                bestBreakdown = breakdown;
            }
        }
        break;
    case QuestFieldRole::Location:
        for (int index = 0; index < qMin(3, lines.size()); ++index)
        {
            QStringList breakdown;
            const int score = locationScore(lines.at(index), &breakdown);
            if (score > bestScore)
            {
                bestScore = score;
                selectedText = lines.at(index);
                bestBreakdown = breakdown;
            }
        }
        break;
    case QuestFieldRole::Description:
    {
        const QString joined = Utility::normalizeDisplayText(lines.join(QStringLiteral(" ")));
        QStringList breakdown;
        bestScore = descriptionScore(joined, &breakdown);
        selectedText = joined;
        bestBreakdown = breakdown;
        break;
    }
    case QuestFieldRole::Selection:
        for (int index = 0; index < qMin(5, lines.size()); ++index)
        {
            QStringList breakdown;
            const int score = titleScore(lines.at(index), &breakdown);
            if (score > bestScore)
            {
                bestScore = score;
                selectedText = lines.at(index);
                bestBreakdown = breakdown;
            }
        }
        break;
    case QuestFieldRole::Combined:
    case QuestFieldRole::Unknown:
        break;
    }

    if (bestScore <= 0)
    {
        return makeRejectedCandidate(region, rawText, looksLoreOnly(lines.constFirst()) ? QStringLiteral("lore_only_fragment") : QStringLiteral("field_shape_rejected"));
    }

    QuestTextFieldCandidate candidate;
    candidate.regionId = region.id;
    candidate.familyId = region.familyId;
    candidate.profileId = region.profileId;
    candidate.fieldRole = region.fieldRole;
    candidate.screenMode = region.screenMode;
    candidate.captureRect = region.captureRect;
    candidate.rawText = rawText;
    candidate.normalizedText = selectedText;
    candidate.comparableText = comparableText(selectedText);
    candidate.baseScore = bestScore;
    candidate.score = bestScore + region.priority;
    candidate.scoreBreakdown = bestBreakdown;
    candidate.scoreBreakdown.append(QStringLiteral("family_priority=%1").arg(region.priority));
    if (region.profileBoost) candidate.scoreBreakdown.append(QStringLiteral("profile_boost_region"));
    candidate.valid = true;
    return candidate;
}

QuestOcrEvidence QuestObjectiveExtractor::buildEvidence(const QString &requestId, const QString &gameId, const QString &gameTitle, const qint64 generation, const QDateTime &capturedAt, const bool liveTargetValid, const bool captureTrusted, const QList<QuestTextFieldCandidate> &candidates, const QStringList &debugArtifactPaths)
{
    QuestOcrEvidence evidence;
    evidence.requestId = requestId;
    evidence.questHelpRequestId = requestId;
    evidence.gameId = gameId;
    evidence.gameTitle = gameTitle;
    evidence.generation = generation;
    evidence.ocrGenerationId = generation;
    evidence.capturedAt = capturedAt;
    evidence.liveTargetValid = liveTargetValid;
    evidence.captureTrusted = captureTrusted;
    evidence.debugArtifactPaths = debugArtifactPaths;
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        evidence.attemptedRegionIds.append(candidate.regionId);
        evidence.cropIdsTried.append(candidate.regionId);
    }
    if (!liveTargetValid)
    {
        evidence.rejectionReason = QStringLiteral("live_target_unavailable");
        return evidence;
    }
    if (!captureTrusted)
    {
        evidence.rejectionReason = QStringLiteral("capture_not_trusted");
        return evidence;
    }

    QList<QPair<int, QuestFamilyAggregate>> ranked;
    QStringList familyKeys;
    for (const QuestTextFieldCandidate &candidate : candidates)
    {
        if (candidate.familyId.isEmpty()) continue;
        const QString familyKey = QStringLiteral("%1|%2|%3").arg(candidate.familyId, candidate.profileId, QString::number(static_cast<int>(candidate.screenMode)));
        if (familyKeys.contains(familyKey)) continue;
        familyKeys.append(familyKey);
        const QuestFamilyAggregate aggregate = aggregateFamily(candidate.familyId, candidate.profileId, candidate.screenMode, candidates);
        ranked.append(qMakePair(aggregate.totalScore, aggregate));
    }
    std::sort(ranked.begin(), ranked.end(), [](const auto &left, const auto &right) { return left.first > right.first; });
    for (int index = 0; index < qMin(3, ranked.size()); ++index)
    {
        const QuestFamilyAggregate &aggregate = ranked.at(index).second;
        evidence.scoreBreakdown.append(QStringLiteral("candidate[%1]=family:%2 mode:%3 score:%4 acceptable:%5").arg(QString::number(index + 1), aggregate.familyId, QuestObjectiveExtractor::screenModeName(aggregate.screenMode), QString::number(aggregate.totalScore), aggregate.acceptable ? QStringLiteral("true") : QStringLiteral("false")));
        evidence.scoreBreakdown.append(aggregate.scoreBreakdown.join(QStringLiteral("|")));
    }

    QuestFamilyAggregate bestAggregate;
    for (const auto &entry : ranked)
    {
        if (entry.second.acceptable)
        {
            bestAggregate = entry.second;
            break;
        }
    }
    if (!bestAggregate.acceptable)
    {
        evidence.rejectionReason = dominantRejectionReason(candidates);
        return evidence;
    }

    evidence.valid = true;
    evidence.screenMode = bestAggregate.screenMode;
    evidence.regionFamilyId = bestAggregate.familyId;
    evidence.profileId = bestAggregate.profileId;
    evidence.questTitle = bestAggregate.title.normalizedText;
    evidence.objective = bestAggregate.objective.normalizedText;
    evidence.location = bestAggregate.location.normalizedText;
    evidence.description = bestAggregate.description.normalizedText;
    evidence.rawQuestTitle = bestAggregate.title.rawText;
    evidence.rawObjective = bestAggregate.objective.rawText;
    evidence.rawLocation = bestAggregate.location.rawText;
    evidence.rawDescription = bestAggregate.description.rawText;
    evidence.comparableQuestTitle = comparableText(evidence.questTitle);
    evidence.comparableObjective = comparableText(evidence.objective);
    evidence.comparableLocation = comparableText(evidence.location);
    evidence.comparableDescription = comparableText(evidence.description);
    evidence.qualityScore = bestAggregate.totalScore;
    evidence.acceptedRegionIds = QStringList{bestAggregate.title.regionId, bestAggregate.objective.regionId, bestAggregate.location.regionId, bestAggregate.description.regionId};
    evidence.acceptedRegionIds.removeAll(QString());
    evidence.rawCombinedText = unitedRawText({evidence.rawQuestTitle, evidence.rawObjective, evidence.rawLocation, evidence.rawDescription});
    evidence.captureRect = bestAggregate.title.captureRect.united(bestAggregate.objective.captureRect).united(bestAggregate.location.captureRect).united(bestAggregate.description.captureRect);
    evidence.scoreBreakdown.append(QStringLiteral("accepted_family=%1 accepted_mode=%2 accepted_score=%3").arg(evidence.regionFamilyId, screenModeName(evidence.screenMode), QString::number(evidence.qualityScore)));
    return evidence;
}

bool QuestObjectiveExtractor::looksEquivalent(const QString &leftComparable, const QString &rightComparable)
{
    const QString left = comparableText(leftComparable);
    const QString right = comparableText(rightComparable);
    if (left.isEmpty() || right.isEmpty()) return false;
    if (left == right) return true;
    if (left.startsWith(right) || right.startsWith(left))
    {
        const QString shorter = left.size() <= right.size() ? left : right;
        const QString longer = left.size() <= right.size() ? right : left;
        return shorter.size() >= 8 && (shorter.size() * 100) / qMax(1, longer.size()) >= 72;
    }
    const QStringList leftTokens = left.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const QStringList rightTokens = right.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (leftTokens.isEmpty() || rightTokens.isEmpty()) return false;
    int shared = 0;
    for (const QString &token : leftTokens)
    {
        if (rightTokens.contains(token)) ++shared;
    }
    return (shared * 100) / qMax(leftTokens.size(), rightTokens.size()) >= 72;
}

QString QuestObjectiveExtractor::screenModeName(const QuestScreenMode mode)
{
    switch (mode)
    {
    case QuestScreenMode::HudTracker: return QStringLiteral("hud_tracker");
    case QuestScreenMode::QuestJournal: return QStringLiteral("quest_journal");
    case QuestScreenMode::QuestDetailsPanel: return QStringLiteral("quest_details_panel");
    case QuestScreenMode::MenuSidePanel: return QStringLiteral("menu_side_panel");
    case QuestScreenMode::GenericTextPanel: return QStringLiteral("generic_text_panel");
    case QuestScreenMode::Unknown: break;
    }
    return QStringLiteral("unknown");
}
