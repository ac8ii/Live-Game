#include "character_intelligence/uid_account_builder/uid_account_types.h"

#include <QRegularExpression>

namespace CharacterIntelligence
{

bool DetectedGameContext::usableForUid() const
{
    return detected && supported && !gameId.trimmed().isEmpty();
}

bool RetainedGameContext::hasGame() const
{
    return !gameId.trimmed().isEmpty() || !gameDisplayName.trimmed().isEmpty();
}

QString accountVisibilityStateId(const AccountVisibilityState state)
{
    switch (state)
    {
    case AccountVisibilityState::Unknown:
        return QStringLiteral("unknown");
    case AccountVisibilityState::Public:
        return QStringLiteral("public");
    case AccountVisibilityState::Partial:
        return QStringLiteral("partial");
    case AccountVisibilityState::Private:
        return QStringLiteral("private");
    case AccountVisibilityState::NotFound:
        return QStringLiteral("not_found");
    case AccountVisibilityState::UnsupportedGame:
        return QStringLiteral("unsupported_game");
    case AccountVisibilityState::ResolverUnavailable:
        return QStringLiteral("resolver_unavailable");
    case AccountVisibilityState::RateLimited:
        return QStringLiteral("rate_limited");
    case AccountVisibilityState::Error:
        return QStringLiteral("error");
    }
    return QStringLiteral("unknown");
}

QString accountCoverageStateId(const AccountCoverageState state)
{
    switch (state)
    {
    case AccountCoverageState::Unknown:
        return QStringLiteral("unknown");
    case AccountCoverageState::PublicShowcase:
        return QStringLiteral("public_showcase");
    case AccountCoverageState::Partial:
        return QStringLiteral("partial");
    case AccountCoverageState::Complete:
        return QStringLiteral("complete");
    case AccountCoverageState::DevFixture:
        return QStringLiteral("dev_fixture");
    }
    return QStringLiteral("unknown");
}

QString retainedGameContextStateId(const RetainedGameContextState state)
{
    switch (state)
    {
    case RetainedGameContextState::NoGameDetected:
        return QStringLiteral("NoGameDetected");
    case RetainedGameContextState::GameForeground:
        return QStringLiteral("GameForeground");
    case RetainedGameContextState::GameRunningInBackground:
        return QStringLiteral("GameRunningInBackground");
    case RetainedGameContextState::GameLostPendingGrace:
        return QStringLiteral("GameLostPendingGrace");
    case RetainedGameContextState::GameClosed:
        return QStringLiteral("GameClosed");
    case RetainedGameContextState::UnsupportedGame:
        return QStringLiteral("UnsupportedGame");
    }
    return QStringLiteral("NoGameDetected");
}

QString accountVisibilityMessageAr(const AccountVisibilityState state)
{
    switch (state)
    {
    case AccountVisibilityState::Public:
        return QString::fromUtf8(u8"تم جلب البيانات المتاحة من الحساب بنجاح.");
    case AccountVisibilityState::Partial:
        return QString::fromUtf8(u8"تم جلب الشخصيات المعروضة للعامة فقط. البيانات المتاحة غير كاملة، لذلك التقييم تقريبي.");
    case AccountVisibilityState::Private:
        return QString::fromUtf8(u8"هذا الحساب خاص أو لا يعرض تفاصيل الشخصيات للعامة.");
    case AccountVisibilityState::NotFound:
        return QString::fromUtf8(u8"لم يتم العثور على الحساب. تحقق من UID واللعبة.");
    case AccountVisibilityState::UnsupportedGame:
        return QString::fromUtf8(u8"هذه اللعبة لا تدعم جلب الحساب عبر UID حاليًا.");
    case AccountVisibilityState::ResolverUnavailable:
        return QString::fromUtf8(u8"خدمة جلب الحساب غير مفعّلة بعد.");
    case AccountVisibilityState::RateLimited:
        return QString::fromUtf8(u8"تم تجاوز حد الطلبات مؤقتًا. حاول لاحقًا.");
    case AccountVisibilityState::Error:
        return QString::fromUtf8(u8"تعذر جلب بيانات الحساب حاليًا.");
    case AccountVisibilityState::Unknown:
        break;
    }
    return QString::fromUtf8(u8"حالة الحساب غير معروفة.");
}

QString normalizeUid(QString uid)
{
    uid = uid.trimmed();
    uid.remove(QRegularExpression(QStringLiteral("\\s+")));
    return uid;
}

bool isValidUidFormat(const QString &uid)
{
    static const QRegularExpression pattern(QStringLiteral("^[A-Za-z0-9_-]{4,32}$"));
    return pattern.match(normalizeUid(uid)).hasMatch();
}

QString displayNameForCharacter(const ResolvedAccountCharacter &character)
{
    if (!character.localizedDisplayName.trimmed().isEmpty())
    {
        return character.localizedDisplayName.trimmed();
    }
    if (!character.displayName.trimmed().isEmpty())
    {
        return character.displayName.trimmed();
    }
    return character.characterId.trimmed();
}

} // namespace CharacterIntelligence
