#include "context/quest_search_query_builder.h"

#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

#include "core/utility.h"

namespace
{

const QRegularExpression kLatinLetterPattern(QStringLiteral("[A-Za-z]"));
const QRegularExpression kArabicLetterPattern(QStringLiteral("[\\p{Script=Arabic}]"));
const QRegularExpression kWhitespacePattern(QStringLiteral("\\s+"));
const QRegularExpression kNonSearchPunctuationPattern(QStringLiteral("[^A-Za-z0-9'&:\\-/ ]+"));
const QRegularExpression kQuestPrefixPattern(
    QStringLiteral("^(?:main|side|current|tracked)?\\s*(?:quest|objective|mission)(?:\\s+updated)?\\s*[:\\-]?\\s*"),
    QRegularExpression::CaseInsensitiveOption);

bool containsPattern(const QString &text, const QRegularExpression &pattern)
{
    return pattern.match(text).hasMatch();
}

QString cleanedSearchText(QString text, const int maxWords)
{
    text = Utility::normalizeDisplayText(text);
    text.replace(QLatin1Char('\n'), QLatin1Char(' '));
    text.remove(kQuestPrefixPattern);
    text.replace(kNonSearchPunctuationPattern, QStringLiteral(" "));
    text.replace(kWhitespacePattern, QStringLiteral(" "));
    text = text.trimmed();

    const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (words.isEmpty())
    {
        return {};
    }

    return words.mid(0, maxWords).join(QLatin1Char(' '));
}

bool isLatinSearchCandidate(const QString &text)
{
    const QString normalized = cleanedSearchText(text, 8);
    if (normalized.isEmpty())
    {
        return false;
    }

    const int wordCount = normalized.count(QLatin1Char(' ')) + 1;
    return containsPattern(normalized, kLatinLetterPattern)
        && !containsPattern(normalized, kArabicLetterPattern)
        && wordCount >= 1
        && wordCount <= 8
        && normalized.size() <= 80;
}

QString titleCaseFromGameId(const QString &gameId)
{
    const QStringList parts = gameId.trimmed().split(QRegularExpression(QStringLiteral("[_-]+")),
                                                     Qt::SkipEmptyParts);
    QStringList titled;
    titled.reserve(parts.size());
    for (QString part : parts)
    {
        part = part.toLower();
        if (!part.isEmpty())
        {
            part[0] = part.front().toUpper();
            titled.append(part);
        }
    }
    return titled.join(QLatin1Char(' '));
}

QHash<QString, QString> loadCanonicalTitles()
{
    QHash<QString, QString> titles;

    QFile file(QStringLiteral(":/games/game_registry.json"));
    if (!file.open(QIODevice::ReadOnly))
    {
        return titles;
    }

    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
    {
        return titles;
    }

    const QJsonArray games = document.object().value(QStringLiteral("games")).toArray();
    for (const QJsonValue &gameValue : games)
    {
        const QJsonObject object = gameValue.toObject();
        const QString gameId = object.value(QStringLiteral("game_id")).toString().trimmed();
        const QString displayName = object.value(QStringLiteral("display_name")).toString().trimmed();
        if (!gameId.isEmpty() && !displayName.isEmpty())
        {
            titles.insert(Utility::normalizeComparableText(gameId), displayName);
        }
    }

    return titles;
}

bool comparableContains(const QString &haystack, const QString &needle)
{
    const QString normalizedHaystack = Utility::normalizeComparableText(haystack);
    const QString normalizedNeedle = Utility::normalizeComparableText(needle);
    return !normalizedHaystack.isEmpty()
        && !normalizedNeedle.isEmpty()
        && normalizedHaystack.contains(normalizedNeedle);
}

} // namespace

QString QuestSearchQueryBuilder::canonicalGameTitle(const QString &gameId, const QString &fallbackTitle)
{
    static const QHash<QString, QString> kCanonicalTitles = loadCanonicalTitles();

    const QString normalizedGameId = Utility::normalizeComparableText(gameId);
    const auto titleIt = kCanonicalTitles.constFind(normalizedGameId);
    if (titleIt != kCanonicalTitles.cend())
    {
        return titleIt.value();
    }

    if (isLatinSearchCandidate(fallbackTitle))
    {
        return cleanedSearchText(fallbackTitle, 6);
    }

    return titleCaseFromGameId(gameId);
}

QString QuestSearchQueryBuilder::bestQuestPhrase(const QuestSearchQueryInput &input)
{
    if (isLatinSearchCandidate(input.questTitle))
    {
        return cleanedSearchText(input.questTitle, 8);
    }

    if (isLatinSearchCandidate(input.fallbackQuestTitle))
    {
        return cleanedSearchText(input.fallbackQuestTitle, 8);
    }

    if (isLatinSearchCandidate(input.ocrObjectiveTitle))
    {
        return cleanedSearchText(input.ocrObjectiveTitle, 8);
    }

    if (isLatinSearchCandidate(input.searchPhraseEnglish))
    {
        return cleanedSearchText(input.searchPhraseEnglish, 8);
    }

    return {};
}

QString QuestSearchQueryBuilder::buildYouTubeSearchQuery(const QuestSearchQueryInput &input)
{
    const QString gameTitle = canonicalGameTitle(input.gameId, input.gameTitle);
    if (gameTitle.isEmpty())
    {
        return {};
    }

    const QString questPhrase = bestQuestPhrase(input);
    if (questPhrase.isEmpty())
    {
        return {};
    }

    const QString queryPrefix = comparableContains(questPhrase, gameTitle)
        ? questPhrase
        : QStringLiteral("%1 %2").arg(gameTitle, questPhrase);
    return queryPrefix;
}
