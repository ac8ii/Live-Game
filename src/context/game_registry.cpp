#include "context/game_registry.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace
{

QString normalizeText(QString text)
{
    text = text.toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    return text.simplified();
}

QString normalizeExecutable(QString text)
{
    text = QFileInfo(text.trimmed()).fileName();
    if (text.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
    {
        text.chop(4);
    }

    return normalizeText(text);
}

QStringList parseStringList(const QJsonObject &object, const QString &key)
{
    QStringList values;
    const QJsonArray array = object.value(key).toArray();
    values.reserve(array.size());

    for (const QJsonValue &value : array)
    {
        const QString stringValue = value.toString().trimmed();
        if (!stringValue.isEmpty())
        {
            values.append(stringValue);
        }
    }

    values.removeDuplicates();
    return values;
}

bool containsNormalizedFragment(const QString &normalizedHaystack, const QString &value)
{
    const QString normalizedNeedle = normalizeText(value);
    if (normalizedNeedle.isEmpty() || normalizedHaystack.isEmpty())
    {
        return false;
    }

    const QString paddedHaystack = QStringLiteral(" %1 ").arg(normalizedHaystack);
    return paddedHaystack.contains(QStringLiteral(" %1 ").arg(normalizedNeedle));
}

bool exactNormalizedMatch(const QString &normalizedHaystack, const QString &value)
{
    const QString normalizedNeedle = normalizeText(value);
    return !normalizedNeedle.isEmpty() && normalizedHaystack == normalizedNeedle;
}

bool isGenericExecutableName(const QString &normalizedExecutable)
{
    static const QStringList genericExecutables{
        QStringLiteral("client"),
        QStringLiteral("client shipping"),
        QStringLiteral("client win64 shipping"),
        QStringLiteral("game"),
        QStringLiteral("game shipping"),
        QStringLiteral("game win64 shipping"),
        QStringLiteral("launcher"),
        QStringLiteral("shipping"),
        QStringLiteral("start"),
        QStringLiteral("start protected game")
    };

    if (normalizedExecutable.isEmpty())
    {
        return false;
    }

    if (genericExecutables.contains(normalizedExecutable))
    {
        return true;
    }

    return normalizedExecutable.contains(QStringLiteral("shipping"))
        && (normalizedExecutable.contains(QStringLiteral("client"))
            || normalizedExecutable.contains(QStringLiteral("game"))
            || normalizedExecutable.contains(QStringLiteral("launcher"))
            || normalizedExecutable.contains(QStringLiteral("start")));
}

bool containsAllAliasTokens(const QString &normalizedHaystack, const QString &value)
{
    const QString normalizedNeedle = normalizeText(value);
    if (normalizedNeedle.isEmpty())
    {
        return false;
    }

    const QStringList tokens = normalizedNeedle.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (tokens.size() < 2)
    {
        return false;
    }

    const QString paddedHaystack = QStringLiteral(" %1 ").arg(normalizedHaystack);
    for (const QString &token : tokens)
    {
        if (!paddedHaystack.contains(QStringLiteral(" %1 ").arg(token)))
        {
            return false;
        }
    }

    return true;
}

QStringList uniqueSortedTerms(QStringList terms)
{
    for (QString &term : terms)
    {
        term = term.trimmed();
    }

    terms.removeAll(QString());
    terms.removeDuplicates();
    terms.sort(Qt::CaseInsensitive);
    return terms;
}

}

bool GameRegistryEntry::isValid() const
{
    return !gameId.trimmed().isEmpty() && !displayName.trimmed().isEmpty();
}

bool GameRegistryMatch::isValid() const
{
    return !gameId.trimmed().isEmpty();
}

bool GameRegistry::loadFromFile(const QString &path, QString *errorMessage)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to open game registry: %1").arg(path);
        }
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!document.isObject())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Invalid game registry JSON: %1").arg(parseError.errorString());
        }
        return false;
    }

    QVector<GameRegistryEntry> entries;
    const QJsonArray games = document.object().value(QStringLiteral("games")).toArray();
    entries.reserve(games.size());

    for (const QJsonValue &gameValue : games)
    {
        const QJsonObject object = gameValue.toObject();
        GameRegistryEntry entry;
        entry.gameId = object.value(QStringLiteral("game_id")).toString().trimmed();
        entry.displayName = object.value(QStringLiteral("display_name")).toString().trimmed();
        entry.profilePath = object.value(QStringLiteral("profile_path")).toString().trimmed();
        entry.aliases = uniqueSortedTerms(parseStringList(object, QStringLiteral("aliases")));
        entry.executableNames = uniqueSortedTerms(parseStringList(object, QStringLiteral("executable_names")));
        entry.titleFragments = uniqueSortedTerms(parseStringList(object, QStringLiteral("title_fragments")));

        if (entry.isValid())
        {
            entries.append(entry);
        }
    }

    if (entries.isEmpty())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Game registry does not contain any valid entries.");
        }
        return false;
    }

    m_entries = entries;
    return true;
}

bool GameRegistry::isEmpty() const
{
    return m_entries.isEmpty();
}

const QVector<GameRegistryEntry> &GameRegistry::entries() const
{
    return m_entries;
}

const GameRegistryEntry *GameRegistry::entryForGameId(const QString &gameId) const
{
    const QString normalizedId = gameId.trimmed();
    for (const GameRegistryEntry &entry : m_entries)
    {
        if (entry.gameId.compare(normalizedId, Qt::CaseInsensitive) == 0)
        {
            return &entry;
        }
    }

    return nullptr;
}

QStringList GameRegistry::knownGameIds() const
{
    QStringList gameIds;
    gameIds.reserve(m_entries.size());
    for (const GameRegistryEntry &entry : m_entries)
    {
        gameIds.append(entry.gameId);
    }

    return gameIds;
}

QVector<GameRegistryMatch> GameRegistry::candidateMatches(const GameDetectionResult &detection) const
{
    QVector<GameRegistryMatch> matches;
    if (!detection.isValid() || m_entries.isEmpty())
    {
        return matches;
    }

    const QString normalizedSignature = normalizeText(detection.normalizedSignature);
    const QString normalizedTitle = normalizeText(detection.windowTitle);
    const QString normalizedProcess = normalizeExecutable(detection.processName);

    for (const GameRegistryEntry &entry : m_entries)
    {
        GameRegistryMatch match;
        match.gameId = entry.gameId;
        match.displayName = entry.displayName;
        match.profilePath = entry.profilePath;

        QStringList reasons;

        for (const QString &executableName : entry.executableNames)
        {
            const QString normalizedExecutable = normalizeExecutable(executableName);
            if (!normalizedExecutable.isEmpty() && normalizedExecutable == normalizedProcess)
            {
                if (isGenericExecutableName(normalizedExecutable))
                {
                    match.genericExecutableMatch = true;
                    reasons.append(QStringLiteral("exe_generic"));
                }
                else
                {
                    match.strongExecutableMatch = true;
                    reasons.append(QStringLiteral("exe_strong"));
                }
                break;
            }
        }

        for (const QString &fragment : entry.titleFragments)
        {
            if (exactNormalizedMatch(normalizedTitle, fragment))
            {
                match.exactTitleMatch = true;
            }
            if (containsNormalizedFragment(normalizedTitle, fragment))
            {
                ++match.titleFragmentMatchCount;
            }
        }
        if (exactNormalizedMatch(normalizedTitle, entry.displayName))
        {
            match.exactTitleMatch = true;
        }
        if (match.exactTitleMatch)
        {
            reasons.append(QStringLiteral("title_exact"));
        }
        if (match.titleFragmentMatchCount > 0)
        {
            reasons.append(QStringLiteral("title_fragment_%1").arg(match.titleFragmentMatchCount));
        }

        for (const QString &alias : entry.aliases)
        {
            if (containsNormalizedFragment(normalizedSignature, alias))
            {
                match.aliasMatch = true;
                reasons.append(QStringLiteral("alias"));
                break;
            }
            if (containsAllAliasTokens(normalizedSignature, alias))
            {
                match.tokenAliasMatch = true;
                reasons.append(QStringLiteral("alias_tokens"));
                break;
            }
        }

        double score = 0.0;
        if (match.strongExecutableMatch)
        {
            score += 0.74;
        }
        else if (match.genericExecutableMatch)
        {
            score += 0.18;
        }

        if (match.exactTitleMatch)
        {
            score += 0.44;
        }
        else if (match.titleFragmentMatchCount > 0)
        {
            score += qMin(0.20, static_cast<double>(match.titleFragmentMatchCount) * 0.10);
        }

        if (match.aliasMatch)
        {
            score += 0.16;
        }
        else if (match.tokenAliasMatch)
        {
            score += 0.08;
        }

        if (match.strongExecutableMatch
            && (match.exactTitleMatch || match.titleFragmentMatchCount > 0 || match.aliasMatch || match.tokenAliasMatch))
        {
            score += 0.08;
        }
        if (match.genericExecutableMatch && match.exactTitleMatch)
        {
            score += 0.10;
        }
        if (match.exactTitleMatch && (match.aliasMatch || match.titleFragmentMatchCount > 0))
        {
            score += 0.08;
        }
        if (match.titleFragmentMatchCount >= 2)
        {
            score += 0.08;
        }

        if (!(match.strongExecutableMatch
              || match.genericExecutableMatch
              || match.exactTitleMatch
              || match.titleFragmentMatchCount > 0
              || match.aliasMatch
              || match.tokenAliasMatch))
        {
            continue;
        }

        match.confidence = qMin(0.99, score);
        match.reason = reasons.join(QStringLiteral("+"));

        if (match.confidence < 0.30)
        {
            continue;
        }

        matches.append(match);
    }

    std::sort(matches.begin(), matches.end(), [](const GameRegistryMatch &left, const GameRegistryMatch &right) {
        if (qFuzzyCompare(left.confidence, right.confidence))
        {
            return left.displayName < right.displayName;
        }
        return left.confidence > right.confidence;
    });

    return matches;
}

GameRegistryMatch GameRegistry::resolve(const GameDetectionResult &detection) const
{
    const QVector<GameRegistryMatch> matches = candidateMatches(detection);
    return matches.isEmpty() ? GameRegistryMatch{} : matches.first();
}
