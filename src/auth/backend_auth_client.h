#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>

class QJsonObject;
class QNetworkAccessManager;

class BackendAuthClient final : public QObject
{
    Q_OBJECT

public:
    explicit BackendAuthClient(QObject *parent = nullptr);

    void login(const QString &email, const QString &password);
    void signup(const QString &email, const QString &password);
    void requestPasswordReset(const QString &email);
    void completePasswordReset(const QString &email, const QString &code, const QString &newPassword);
    void restoreSession();
    void logout();
    bool hasStoredSessionToken() const;
    QString storedSessionToken() const;
    QString storedSessionEmail() const;
    void clearStoredSession();

signals:
    void loginFinished(bool success, const QString &message, const QString &idToken);
    void signupFinished(bool success, const QString &message, const QString &idToken);
    void passwordResetEmailFinished(bool success, const QString &message);
    void passwordResetCompleted(bool success, const QString &message);
    void sessionRestored(bool success, const QString &message, const QString &email, const QString &token);
    void logoutFinished(bool success, const QString &message);

private:
    using ResponseHandler = std::function<void(int httpStatus,
                                               const QJsonObject &root,
                                               const QString &transportError,
                                               const QByteArray &rawPayload)>;

    void sendJsonRequest(const QByteArray &method,
                         const QString &path,
                         const QJsonObject &body,
                         ResponseHandler handler,
                         const QString &authToken = QString());
    void sendJsonRequestWithCandidates(const QByteArray &method,
                                       const QString &path,
                                       const QJsonObject &body,
                                       ResponseHandler handler,
                                       const QString &authToken,
                                       const QStringList &baseUrlCandidates,
                                       int candidateIndex);
    QString backendBaseUrl() const;
    QStringList backendBaseUrlCandidates() const;
    void storeSession(const QString &email, const QString &token);
    QString tokenFromResponse(const QJsonObject &root) const;
    QString emailFromUserResponse(const QJsonObject &root) const;
    QString sessionTokenSettingsKey() const;
    QString protectedSessionTokenSettingsKey() const;
    QString sessionEmailSettingsKey() const;

    static QString normalizedEmailValue(const QString &email);
    static QString messageFromResponse(const QJsonObject &root, const QString &fallback);
    static QString codeFromResponse(const QJsonObject &root);
    static QString mappedMessageForCode(const QString &code);
    static bool successFromResponse(const QJsonObject &root);

    QNetworkAccessManager *m_networkAccessManager = nullptr;
};
