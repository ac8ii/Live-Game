#pragma once

#include <QObject>
#include <QString>

#include "auth/auth_token_store.h"

class QNetworkAccessManager;
class QNetworkReply;
class EmailSender;

class FirebaseAuth final : public QObject
{
    Q_OBJECT

public:
    explicit FirebaseAuth(QObject *parent = nullptr);

    void login(const QString &email, const QString &password);
    void signup(const QString &email, const QString &password);
    void resendVerificationEmail();
    void completeEmailVerification(const QString &email, const QString &code);
    void requestPasswordReset(const QString &email);
    void completePasswordReset(const QString &email, const QString &code, const QString &newPassword);
    bool canResendVerificationEmail() const;
    bool canEnterVerificationCode() const;
    void setVerificationRecoveryCredentials(const QString &email, const QString &password);

signals:
    void loginFinished(bool success, const QString &message, const QString &idToken);
    void signupFinished(bool success, const QString &message, const QString &idToken);
    void resendVerificationFinished(bool success, const QString &message);
    void signupVerificationNotice(const QString &message);
    void verificationCompleted(bool success, const QString &message);
    void passwordResetEmailFinished(bool success, const QString &message);
    void passwordResetCompleted(bool success, const QString &message);

private:
    enum class RequestType
    {
        Login,
        Signup,
        PasswordUpdate
    };

    void sendCredentialRequest(RequestType type, const QString &email, const QString &password);
    void handleAuthReply(RequestType type, QNetworkReply *reply);
    void sendVerificationEmail(const QString &email, bool resend);
    void sendPasswordResetEmail(const QString &email);
    void refreshIdTokenForPasswordReset(const QString &email, const QString &newPassword);
    void updatePasswordWithIdToken(const QString &email, const QString &idToken, const QString &newPassword);
    QString endpointFor(RequestType type) const;
    QString apiKey() const;
    QString extractErrorMessage(const QByteArray &payload) const;
    QString extractErrorCode(const QByteArray &payload) const;
    void clearPendingVerification();
    void rememberPendingVerification(const QString &email);

    QNetworkAccessManager *m_networkAccessManager = nullptr;
    EmailSender *m_emailSender = nullptr;
    AuthTokenStore m_tokenStore;
    QString m_pendingVerificationEmail;
    QString m_pendingVerificationPassword;
    QString m_passwordResetEmail;
    QString m_passwordResetNewPassword;
};
