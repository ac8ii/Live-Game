#include "context/game_profile.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QRegularExpression>
#include <QStringList>

namespace
{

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

    return values;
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

QString normalizedAliasKey(QString text)
{
    text = text.normalized(QString::NormalizationForm_KC).toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}\\s]")), QStringLiteral(" "));
    return text.simplified();
}

QHash<QString, QString> parseSpeakerAliases(const QJsonObject &object)
{
    QHash<QString, QString> aliases;
    const QJsonObject aliasObject = object.value(QStringLiteral("speaker_aliases")).toObject();
    for (auto it = aliasObject.constBegin(); it != aliasObject.constEnd(); ++it)
    {
        const QString key = normalizedAliasKey(it.key());
        const QString value = it.value().toString().trimmed();
        if (!key.isEmpty() && !value.isEmpty())
        {
            aliases.insert(key, value);
        }
    }
    return aliases;
}

bool isAllowedLatinShorthand(const QString &term)
{
    const QString trimmed = term.trimmed();
    if (trimmed.isEmpty() || trimmed.contains(QLatin1Char(' ')) || trimmed.size() > 8)
    {
        return false;
    }

    static const QRegularExpression allowedPattern(QStringLiteral("^[A-Za-z0-9_+-]+$"));
    static const QRegularExpression digitPattern(QStringLiteral("\\d"));
    if (!allowedPattern.match(trimmed).hasMatch())
    {
        return false;
    }

    return digitPattern.match(trimmed).hasMatch() || trimmed == trimmed.toUpper();
}

}

bool GameProfile::loadFromFile(const QString &path, QString *errorMessage)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Unable to open game profile: %1").arg(path);
        }
        return false;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    if (!document.isObject())
    {
        if (errorMessage != nullptr)
        {
            *errorMessage = QStringLiteral("Invalid game profile JSON: %1").arg(parseError.errorString());
        }
        return false;
    }

    const QJsonObject object = document.object();
    gameId = object.value(QStringLiteral("game_id")).toString().trimmed();
    displayName = object.value(QStringLiteral("display_name")).toString().trimmed();
    supportTier = object.value(QStringLiteral("support_tier")).toString(supportTier).trimmed();
    if (supportTier.isEmpty())
    {
        supportTier = QStringLiteral("unknown");
    }

    profileVersion = object.value(QStringLiteral("profile_version")).toString(profileVersion).trimmed();
    if (profileVersion.isEmpty())
    {
        profileVersion = QStringLiteral("1.0");
    }

    profileQualityLabel = object.value(QStringLiteral("profile_quality_label")).toString(profileQualityLabel).trimmed();
    if (profileQualityLabel.isEmpty())
    {
        profileQualityLabel = QStringLiteral("Game profile");
    }

    recommendedMode = object.value(QStringLiteral("recommended_mode")).toString().trimmed();
    gameCategory = object.value(QStringLiteral("game_category")).toString().trimmed();

    aliases = uniqueSortedTerms(parseStringList(object, QStringLiteral("aliases")));
    executableNames = uniqueSortedTerms(parseStringList(object, QStringLiteral("executable_names")));
    titleFragments = uniqueSortedTerms(parseStringList(object, QStringLiteral("title_fragments")));
    properNouns = uniqueSortedTerms(parseStringList(object, QStringLiteral("proper_nouns")));
    characterNames = uniqueSortedTerms(parseStringList(object, QStringLiteral("character_names")));
    locations = uniqueSortedTerms(parseStringList(object, QStringLiteral("locations")));
    factions = uniqueSortedTerms(parseStringList(object, QStringLiteral("factions")));
    bossNames = uniqueSortedTerms(parseStringList(object, QStringLiteral("boss_names")));
    items = uniqueSortedTerms(parseStringList(object, QStringLiteral("items")));
    skills = uniqueSortedTerms(parseStringList(object, QStringLiteral("skills")));
    abilities = uniqueSortedTerms(parseStringList(object, QStringLiteral("abilities")));
    preserveTerms = uniqueSortedTerms(parseStringList(object, QStringLiteral("preserve_terms")));
    allowedLatinTerms = uniqueSortedTerms(parseStringList(object, QStringLiteral("allowed_latin_terms")));
    abbreviations = uniqueSortedTerms(parseStringList(object, QStringLiteral("abbreviations")));
    arabicPreferences = uniqueSortedTerms(parseStringList(object, QStringLiteral("arabic_preferences")));
    doNotTranslateTerms = uniqueSortedTerms(parseStringList(object, QStringLiteral("do_not_translate_terms")));
    speakerAliases = parseSpeakerAliases(object);

    if (!isValid() && errorMessage != nullptr)
    {
        *errorMessage = QStringLiteral("Game profile is missing game_id or display_name.");
    }

    return isValid();
}

bool GameProfile::isValid() const
{
    return !gameId.trimmed().isEmpty() && !displayName.trimmed().isEmpty();
}

QStringList GameProfile::contextProtectedTerms() const
{
    return uniqueSortedTerms(properNouns
                             + characterNames
                             + locations
                             + factions
                             + bossNames
                             + items
                             + doNotTranslateTerms);
}

QStringList GameProfile::contextPreserveTerms() const
{
    return uniqueSortedTerms(preserveTerms);
}

QStringList GameProfile::mergedAllowedLatinTerms() const
{
    QStringList terms;
    const QStringList candidates = uniqueSortedTerms(allowedLatinTerms + abbreviations);
    for (const QString &term : candidates)
    {
        if (isAllowedLatinShorthand(term))
        {
            terms.append(term);
        }
    }

    return uniqueSortedTerms(terms);
}
