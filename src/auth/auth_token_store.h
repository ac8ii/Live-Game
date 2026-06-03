#pragma once

#include <QDateTime>
#include <QSettings>
#include <QString>

class AuthTokenStore
{
public:
    enum class Purpose
    {
        Verification,
        PasswordReset
    };

    enum class ValidationResult
    {
        Valid,
        Missing,
        Expired,
        Invalid
    };

    struct IssuedToken
    {
        QString plainCode;
        QDateTime expiresAtUtc;
    };

    AuthTokenStore();

    IssuedToken issueToken(Purpose purpose, const QString &email, int lifetimeMinutes);
    ValidationResult validateToken(Purpose purpose, const QString &email, const QString &code) const;
    bool hasPendingToken(Purpose purpose, const QString &email) const;
    void consumeToken(Purpose purpose, const QString &email);

    bool isEmailVerified(const QString &email) const;
    void setEmailVerified(const QString &email, bool verified);

    QString refreshToken(const QString &email) const;
    void storeRefreshToken(const QString &email, const QString &refreshToken);
    void clearRefreshToken(const QString &email);

private:
    QString normalizedEmail(const QString &email) const;
    QString emailKey(const QString &email) const;
    QString purposeKey(Purpose purpose) const;
    QString randomCode() const;
    QString randomSalt() const;
    QString hashWithSalt(const QString &salt, const QString &code) const;

    mutable QSettings m_settings;
};
