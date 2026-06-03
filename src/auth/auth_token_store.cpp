#include "auth/auth_token_store.h"

#include <QCryptographicHash>
#include <QRandomGenerator>

namespace
{

QString applicationOrganization()
{
    return QStringLiteral("LiveGame");
}

QString applicationName()
{
    return QStringLiteral("LiveGame");
}

QString currentTimestampValue()
{
    return QString::number(QDateTime::currentDateTimeUtc().toMSecsSinceEpoch());
}

} // namespace

AuthTokenStore::AuthTokenStore()
    : m_settings(QSettings::IniFormat, QSettings::UserScope, applicationOrganization(), applicationName())
{
}

AuthTokenStore::IssuedToken AuthTokenStore::issueToken(const Purpose purpose, const QString &email, const int lifetimeMinutes)
{
    IssuedToken issued;
    issued.plainCode = randomCode();
    issued.expiresAtUtc = QDateTime::currentDateTimeUtc().addSecs(qMax(1, lifetimeMinutes) * 60);

    const QString normalized = normalizedEmail(email);
    const QString salt = randomSalt();

    m_settings.beginGroup(QStringLiteral("auth_tokens"));
    m_settings.beginGroup(purposeKey(purpose));
    m_settings.beginGroup(emailKey(normalized));
    m_settings.setValue(QStringLiteral("salt"), salt);
    m_settings.setValue(QStringLiteral("hash"), hashWithSalt(salt, issued.plainCode));
    m_settings.setValue(QStringLiteral("expires_at_ms"), issued.expiresAtUtc.toMSecsSinceEpoch());
    m_settings.setValue(QStringLiteral("issued_at_ms"), currentTimestampValue());
    m_settings.endGroup();
    m_settings.endGroup();
    m_settings.endGroup();
    m_settings.sync();

    return issued;
}

AuthTokenStore::ValidationResult AuthTokenStore::validateToken(const Purpose purpose,
                                                               const QString &email,
                                                               const QString &code) const
{
    const QString normalized = normalizedEmail(email);
    m_settings.beginGroup(QStringLiteral("auth_tokens"));
    m_settings.beginGroup(purposeKey(purpose));
    m_settings.beginGroup(emailKey(normalized));
    const QString salt = m_settings.value(QStringLiteral("salt")).toString().trimmed();
    const QString storedHash = m_settings.value(QStringLiteral("hash")).toString().trimmed();
    const qint64 expiresAtMs = m_settings.value(QStringLiteral("expires_at_ms")).toLongLong();
    m_settings.endGroup();
    m_settings.endGroup();
    m_settings.endGroup();

    if (salt.isEmpty() || storedHash.isEmpty() || expiresAtMs <= 0)
    {
        return ValidationResult::Missing;
    }

    if (QDateTime::currentDateTimeUtc().toMSecsSinceEpoch() > expiresAtMs)
    {
        return ValidationResult::Expired;
    }

    return hashWithSalt(salt, code) == storedHash
        ? ValidationResult::Valid
        : ValidationResult::Invalid;
}

bool AuthTokenStore::hasPendingToken(const Purpose purpose, const QString &email) const
{
    const ValidationResult result = validateToken(purpose, email, QStringLiteral("__probe__"));
    return result == ValidationResult::Valid || result == ValidationResult::Invalid;
}

void AuthTokenStore::consumeToken(const Purpose purpose, const QString &email)
{
    const QString normalized = normalizedEmail(email);
    m_settings.beginGroup(QStringLiteral("auth_tokens"));
    m_settings.beginGroup(purposeKey(purpose));
    m_settings.remove(emailKey(normalized));
    m_settings.endGroup();
    m_settings.endGroup();
    m_settings.sync();
}

bool AuthTokenStore::isEmailVerified(const QString &email) const
{
    const QString normalized = normalizedEmail(email);
    m_settings.beginGroup(QStringLiteral("auth_state"));
    m_settings.beginGroup(emailKey(normalized));
    const bool verified = m_settings.value(QStringLiteral("email_verified"), false).toBool();
    m_settings.endGroup();
    m_settings.endGroup();
    return verified;
}

void AuthTokenStore::setEmailVerified(const QString &email, const bool verified)
{
    const QString normalized = normalizedEmail(email);
    m_settings.beginGroup(QStringLiteral("auth_state"));
    m_settings.beginGroup(emailKey(normalized));
    m_settings.setValue(QStringLiteral("email_verified"), verified);
    m_settings.endGroup();
    m_settings.endGroup();
    m_settings.sync();
}

QString AuthTokenStore::refreshToken(const QString &email) const
{
    const QString normalized = normalizedEmail(email);
    m_settings.beginGroup(QStringLiteral("auth_state"));
    m_settings.beginGroup(emailKey(normalized));
    const QString value = m_settings.value(QStringLiteral("refresh_token")).toString().trimmed();
    m_settings.endGroup();
    m_settings.endGroup();
    return value;
}

void AuthTokenStore::storeRefreshToken(const QString &email, const QString &refreshToken)
{
    const QString normalized = normalizedEmail(email);
    m_settings.beginGroup(QStringLiteral("auth_state"));
    m_settings.beginGroup(emailKey(normalized));
    m_settings.setValue(QStringLiteral("refresh_token"), refreshToken.trimmed());
    m_settings.endGroup();
    m_settings.endGroup();
    m_settings.sync();
}

void AuthTokenStore::clearRefreshToken(const QString &email)
{
    const QString normalized = normalizedEmail(email);
    m_settings.beginGroup(QStringLiteral("auth_state"));
    m_settings.beginGroup(emailKey(normalized));
    m_settings.remove(QStringLiteral("refresh_token"));
    m_settings.endGroup();
    m_settings.endGroup();
    m_settings.sync();
}

QString AuthTokenStore::normalizedEmail(const QString &email) const
{
    return email.trimmed().toCaseFolded();
}

QString AuthTokenStore::emailKey(const QString &email) const
{
    return QString::fromLatin1(QCryptographicHash::hash(email.toUtf8(), QCryptographicHash::Sha256).toHex());
}

QString AuthTokenStore::purposeKey(const Purpose purpose) const
{
    switch (purpose)
    {
    case Purpose::Verification:
        return QStringLiteral("verification");
    case Purpose::PasswordReset:
        return QStringLiteral("password_reset");
    }

    return QStringLiteral("unknown");
}

QString AuthTokenStore::randomCode() const
{
    static const QString alphabet = QStringLiteral("ABCDEFGHJKLMNPQRSTUVWXYZ23456789");
    QString value;
    value.reserve(9);
    for (int index = 0; index < 8; ++index)
    {
        if (index == 4)
        {
            value.append(QLatin1Char('-'));
        }
        const int offset = QRandomGenerator::global()->bounded(alphabet.size());
        value.append(alphabet.at(offset));
    }
    return value;
}

QString AuthTokenStore::randomSalt() const
{
    QByteArray bytes(16, Qt::Uninitialized);
    QRandomGenerator::global()->fillRange(reinterpret_cast<quint32 *>(bytes.data()),
                                          static_cast<qsizetype>((bytes.size() + 3) / 4));
    return QString::fromLatin1(bytes.toHex());
}

QString AuthTokenStore::hashWithSalt(const QString &salt, const QString &code) const
{
    return QString::fromLatin1(QCryptographicHash::hash((salt + code.trimmed().toUpper()).toUtf8(),
                                                        QCryptographicHash::Sha256)
                                   .toHex());
}
