#include "auth/backend_auth_client.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QUrl>
#include <QVariant>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dpapi.h>
#endif

namespace
{

const QString kDefaultBackendBaseUrl = QStringLiteral("https://livegame-server-production.up.railway.app");
const QString kLocalBackendBaseUrl = QStringLiteral("http://127.0.0.1:3001");
constexpr int kBackendAuthRequestTimeoutMs = 10000;
const QString kTransportErrorMessage =
    QStringLiteral("تعذر الوصول إلى خادم تسجيل الدخول. تأكد من تشغيل الخدمة ثم حاول مرة أخرى.");

QSettings authSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("LiveGame"), QStringLiteral("LiveGame"));
}

QString trimmedStringValue(const QJsonObject &object, const QString &key)
{
    const QJsonValue value = object.value(key);
    if (value.isString())
    {
        return value.toString().trimmed();
    }
    if (value.isDouble())
    {
        return QString::number(value.toDouble()).trimmed();
    }
    if (value.isBool())
    {
        return value.toBool() ? QStringLiteral("true") : QStringLiteral("false");
    }
    return QString();
}

QString firstNonEmptyString(const QJsonObject &object, const QStringList &keys)
{
    for (const QString &key : keys)
    {
        const QString value = trimmedStringValue(object, key);
        if (!value.isEmpty())
        {
            return value;
        }
    }
    return QString();
}

QString responseCodeFromObject(const QJsonObject &root)
{
    QString code = trimmedStringValue(root, QStringLiteral("code"));
    if (!code.isEmpty())
    {
        return code;
    }
    code = trimmedStringValue(root.value(QStringLiteral("error")).toObject(), QStringLiteral("code"));
    if (!code.isEmpty())
    {
        return code;
    }
    return trimmedStringValue(root.value(QStringLiteral("data")).toObject(), QStringLiteral("code"));
}

bool isDeadRailwayApplicationResponse(const int httpStatus, const QJsonObject &root)
{
    return httpStatus == 404
        && root.value(QStringLiteral("status")).toString().compare(QStringLiteral("error"), Qt::CaseInsensitive) == 0
        && root.value(QStringLiteral("message")).toString().compare(QStringLiteral("Application not found"), Qt::CaseInsensitive) == 0;
}

bool shouldClearStoredSessionForFailure(const QJsonObject &root)
{
    const QString code = responseCodeFromObject(root).trimmed().toUpper();
    return code == QStringLiteral("UNAUTHORIZED")
        || code == QStringLiteral("SESSION_EXPIRED")
        || code == QStringLiteral("INVALID_SESSION")
        || code == QStringLiteral("INVALID_TOKEN")
        || code == QStringLiteral("TOKEN_EXPIRED");
}

QString protectSecretForSettings(const QString &secret)
{
    const QByteArray plaintext = secret.trimmed().toUtf8();
    if (plaintext.isEmpty())
    {
        return {};
    }

#ifdef Q_OS_WIN
    DATA_BLOB input{};
    input.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(plaintext.constData()));
    input.cbData = static_cast<DWORD>(plaintext.size());

    DATA_BLOB output{};
    if (CryptProtectData(&input,
                         L"LiveGame session token",
                         nullptr,
                         nullptr,
                         nullptr,
                         CRYPTPROTECT_UI_FORBIDDEN,
                         &output) == FALSE)
    {
        return {};
    }

    const QByteArray protectedBytes(reinterpret_cast<const char *>(output.pbData),
                                    static_cast<qsizetype>(output.cbData));
    LocalFree(output.pbData);
    return QStringLiteral("dpapi:%1").arg(QString::fromLatin1(protectedBytes.toBase64()));
#else
    return {};
#endif
}

QString unprotectSecretFromSettings(const QString &encoded)
{
    const QString trimmed = encoded.trimmed();
    if (trimmed.isEmpty())
    {
        return {};
    }

#ifdef Q_OS_WIN
    const QString payload = trimmed.startsWith(QStringLiteral("dpapi:"), Qt::CaseInsensitive)
        ? trimmed.mid(6)
        : trimmed;
    const QByteArray protectedBytes = QByteArray::fromBase64(payload.toLatin1());
    if (protectedBytes.isEmpty())
    {
        return {};
    }

    DATA_BLOB input{};
    input.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(protectedBytes.constData()));
    input.cbData = static_cast<DWORD>(protectedBytes.size());

    DATA_BLOB output{};
    if (CryptUnprotectData(&input,
                           nullptr,
                           nullptr,
                           nullptr,
                           nullptr,
                           CRYPTPROTECT_UI_FORBIDDEN,
                           &output) == FALSE)
    {
        return {};
    }

    const QByteArray plaintext(reinterpret_cast<const char *>(output.pbData),
                               static_cast<qsizetype>(output.cbData));
    LocalFree(output.pbData);
    return QString::fromUtf8(plaintext).trimmed();
#else
    return {};
#endif
}

}

BackendAuthClient::BackendAuthClient(QObject *parent)
    : QObject(parent)
    , m_networkAccessManager(new QNetworkAccessManager(this))
{
}

void BackendAuthClient::login(const QString &email, const QString &password)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    qInfo() << "[BACKEND AUTH] login started" << "email=" << normalizedEmail;

    sendJsonRequest(QByteArrayLiteral("POST"),
                    QStringLiteral("/auth/login"),
                    QJsonObject{{QStringLiteral("email"), normalizedEmail}, {QStringLiteral("password"), password}},
                    [this](const int, const QJsonObject &root, const QString &transportError, const QByteArray &) {
                        if (!transportError.isEmpty())
                        {
                            emit loginFinished(false, kTransportErrorMessage, QString());
                            return;
                        }

                        const bool success = successFromResponse(root);
                        const QString message = messageFromResponse(root, QStringLiteral("تعذر تسجيل الدخول حاليًا."));

                        if (!success)
                        {
                            emit loginFinished(false, message, QString());
                            return;
                        }

                        const QString token = tokenFromResponse(root);
                        const QString responseEmail = emailFromUserResponse(root);
                        if (token.isEmpty() || responseEmail.isEmpty())
                        {
                            clearStoredSession();
                            emit loginFinished(false,
                                               QStringLiteral("استجابة الخادم غير مكتملة. حاول مرة أخرى."),
                                               QString());
                            return;
                        }

                        storeSession(responseEmail, token);
                        emit loginFinished(true, message, token);
                    });
}

void BackendAuthClient::signup(const QString &email, const QString &password)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    qInfo() << "[BACKEND AUTH] register started" << "email=" << normalizedEmail;

    sendJsonRequest(QByteArrayLiteral("POST"),
                    QStringLiteral("/auth/register"),
                    QJsonObject{{QStringLiteral("email"), normalizedEmail}, {QStringLiteral("password"), password}},
                    [this](const int, const QJsonObject &root, const QString &transportError, const QByteArray &) {
                        if (!transportError.isEmpty())
                        {
                            emit signupFinished(false, kTransportErrorMessage, QString());
                            return;
                        }

                        const bool success = successFromResponse(root);
                        const QString message = messageFromResponse(root, QStringLiteral("تعذر إنشاء الحساب حاليًا."));

                        if (!success)
                        {
                            emit signupFinished(false, message, QString());
                            return;
                        }

                        const QString token = tokenFromResponse(root);
                        const QString responseEmail = emailFromUserResponse(root);
                        if (token.isEmpty() || responseEmail.isEmpty())
                        {
                            clearStoredSession();
                            emit signupFinished(false,
                                                QStringLiteral("استجابة الخادم غير مكتملة. حاول مرة أخرى."),
                                                QString());
                            return;
                        }

                        storeSession(responseEmail, token);
                        emit signupFinished(true, message, token);
                    });
}

void BackendAuthClient::requestPasswordReset(const QString &email)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    qInfo() << "[BACKEND AUTH] request password reset started" << "email=" << normalizedEmail;

    sendJsonRequest(QByteArrayLiteral("POST"),
                    QStringLiteral("/auth/request-password-reset"),
                    QJsonObject{{QStringLiteral("email"), normalizedEmail}},
                    [this](const int, const QJsonObject &root, const QString &transportError, const QByteArray &) {
                        if (!transportError.isEmpty())
                        {
                            emit passwordResetEmailFinished(false, kTransportErrorMessage);
                            return;
                        }

                        emit passwordResetEmailFinished(
                            successFromResponse(root),
                            messageFromResponse(root, QStringLiteral("تعذر بدء إعادة تعيين كلمة المرور حاليًا.")));
                    });
}

void BackendAuthClient::completePasswordReset(const QString &email, const QString &code, const QString &newPassword)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    qInfo() << "[BACKEND AUTH] reset password started" << "email=" << normalizedEmail;

    sendJsonRequest(QByteArrayLiteral("POST"),
                    QStringLiteral("/auth/reset-password"),
                    QJsonObject{{QStringLiteral("email"), normalizedEmail},
                                {QStringLiteral("otp"), code.trimmed()},
                                {QStringLiteral("newPassword"), newPassword}},
                    [this](const int, const QJsonObject &root, const QString &transportError, const QByteArray &) {
                        if (!transportError.isEmpty())
                        {
                            emit passwordResetCompleted(false, kTransportErrorMessage);
                            return;
                        }

                        emit passwordResetCompleted(
                            successFromResponse(root),
                            messageFromResponse(root, QStringLiteral("تعذر تحديث كلمة المرور حاليًا.")));
                    });
}

void BackendAuthClient::restoreSession()
{
    const QString token = storedSessionToken();
    if (token.isEmpty())
    {
        emit sessionRestored(false, QString(), QString(), QString());
        return;
    }

    qInfo() << "[BACKEND AUTH] restore session started";
    sendJsonRequest(QByteArrayLiteral("GET"),
                    QStringLiteral("/auth/me"),
                    QJsonObject(),
                    [this, token](const int, const QJsonObject &root, const QString &transportError, const QByteArray &) {
                        if (!transportError.isEmpty())
                        {
                            emit sessionRestored(false, kTransportErrorMessage, QString(), QString());
                            return;
                        }

                        const bool success = successFromResponse(root);
                        if (!success)
                        {
                            if (shouldClearStoredSessionForFailure(root))
                            {
                                clearStoredSession();
                            }
                            emit sessionRestored(false,
                                                 messageFromResponse(root, QStringLiteral("انتهت صلاحية الجلسة.")),
                                                 QString(),
                                                 QString());
                            return;
                        }

                        const QString email = emailFromUserResponse(root);
                        if (email.isEmpty())
                        {
                            clearStoredSession();
                            emit sessionRestored(false,
                                                 QStringLiteral("تعذر استعادة الجلسة الحالية."),
                                                 QString(),
                                                 QString());
                            return;
                        }

                        storeSession(email, token);
                        emit sessionRestored(true, QString(), email, token);
                    },
                    token);
}

void BackendAuthClient::logout()
{
    const QString token = storedSessionToken();
    clearStoredSession();

    if (token.isEmpty())
    {
        emit logoutFinished(true, QStringLiteral("تم تسجيل الخروج بنجاح."));
        return;
    }

    qInfo() << "[BACKEND AUTH] logout started";
    sendJsonRequest(QByteArrayLiteral("POST"),
                    QStringLiteral("/auth/logout"),
                    QJsonObject(),
                    [this](const int, const QJsonObject &root, const QString &transportError, const QByteArray &) {
                        const QString message = !transportError.isEmpty()
                            ? QStringLiteral("تم مسح الجلسة المحلية، لكن تعذر الوصول إلى الخادم لإغلاق الجلسة البعيدة.")
                            : messageFromResponse(root, QStringLiteral("تم تسجيل الخروج بنجاح."));
                        emit logoutFinished(true, message);
                    },
                    token);
}

bool BackendAuthClient::hasStoredSessionToken() const
{
    return !storedSessionToken().isEmpty();
}

QString BackendAuthClient::storedSessionToken() const
{
    QSettings settings = authSettings();
    const QString protectedValue = settings.value(protectedSessionTokenSettingsKey()).toString().trimmed();
    const QString protectedToken = unprotectSecretFromSettings(protectedValue);
    if (!protectedToken.isEmpty())
    {
        return protectedToken;
    }

    const QString legacyPlaintextToken = settings.value(sessionTokenSettingsKey()).toString().trimmed();
    if (!legacyPlaintextToken.isEmpty())
    {
        const QString migrated = protectSecretForSettings(legacyPlaintextToken);
        if (!migrated.isEmpty())
        {
            settings.setValue(protectedSessionTokenSettingsKey(), migrated);
            settings.remove(sessionTokenSettingsKey());
            settings.sync();
        }
        return legacyPlaintextToken;
    }

    return {};
}

QString BackendAuthClient::storedSessionEmail() const
{
    QSettings settings = authSettings();
    return normalizedEmailValue(settings.value(sessionEmailSettingsKey()).toString());
}

void BackendAuthClient::clearStoredSession()
{
    QSettings settings = authSettings();
    settings.remove(sessionTokenSettingsKey());
    settings.remove(protectedSessionTokenSettingsKey());
    settings.remove(sessionEmailSettingsKey());
    settings.sync();
}

void BackendAuthClient::sendJsonRequest(const QByteArray &method,
                                        const QString &path,
                                        const QJsonObject &body,
                                        ResponseHandler handler,
                                        const QString &authToken)
{
    sendJsonRequestWithCandidates(method,
                                  path,
                                  body,
                                  std::move(handler),
                                  authToken,
                                  backendBaseUrlCandidates(),
                                  0);
}

void BackendAuthClient::sendJsonRequestWithCandidates(const QByteArray &method,
                                                      const QString &path,
                                                      const QJsonObject &body,
                                                      ResponseHandler handler,
                                                      const QString &authToken,
                                                      const QStringList &baseUrlCandidates,
                                                      const int candidateIndex)
{
    QString baseUrl = backendBaseUrl().trimmed();
    if (candidateIndex >= 0 && candidateIndex < baseUrlCandidates.size())
    {
        baseUrl = baseUrlCandidates.at(candidateIndex).trimmed();
    }
    if (baseUrl.isEmpty())
    {
        baseUrl = kDefaultBackendBaseUrl;
    }

    if (baseUrl.endsWith(QLatin1Char('/')))
    {
        baseUrl.chop(1);
    }

    const QUrl url(baseUrl + path);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(kBackendAuthRequestTimeoutMs);
    if (!authToken.trimmed().isEmpty())
    {
        request.setRawHeader(QByteArrayLiteral("Authorization"), QByteArrayLiteral("Bearer ") + authToken.trimmed().toUtf8());
    }

    qInfo() << "[BACKEND AUTH] request" << "method=" << method << "url=" << url.toString();

    const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    QNetworkReply *reply = nullptr;
    if (method == QByteArrayLiteral("GET"))
    {
        reply = m_networkAccessManager->get(request);
    }
    else
    {
        reply = m_networkAccessManager->sendCustomRequest(request, method, payload);
    }

    connect(reply,
            &QNetworkReply::finished,
            this,
            [this,
             reply,
             method,
             path,
             body,
             handler,
             authToken,
             baseUrlCandidates,
             candidateIndex]() mutable {
        const QByteArray rawPayload = reply != nullptr ? reply->readAll() : QByteArray();
        const int httpStatus = reply != nullptr
            ? reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            : 0;
        const QString networkError = reply != nullptr ? reply->errorString().trimmed() : QStringLiteral("reply_null");

        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(rawPayload, &parseError);
        const QJsonObject root = document.isObject() ? document.object() : QJsonObject();
        const QString transportError =
            (reply != nullptr && reply->error() != QNetworkReply::NoError && rawPayload.isEmpty()) ? networkError : QString();

        qInfo() << "[BACKEND AUTH] response"
                << "httpStatus=" << httpStatus
                << "networkError=" << networkError
                << "parseError=" << (rawPayload.isEmpty() ? QString() : parseError.errorString());

        qInfo() << "[BACKEND AUTH] response payload"
                << "bytes=" << rawPayload.size()
                << "body_logged=" << false;

        if (isDeadRailwayApplicationResponse(httpStatus, root)
            && candidateIndex + 1 < baseUrlCandidates.size())
        {
            qWarning() << "[BACKEND AUTH] backend candidate unavailable; retrying next candidate";
            if (reply != nullptr)
            {
                reply->deleteLater();
            }
            sendJsonRequestWithCandidates(method,
                                          path,
                                          body,
                                          std::move(handler),
                                          authToken,
                                          baseUrlCandidates,
                                          candidateIndex + 1);
            return;
        }

        handler(httpStatus, root, transportError, rawPayload);

        if (reply != nullptr)
        {
            reply->deleteLater();
        }
    });
}

QString BackendAuthClient::backendBaseUrl() const
{
    const QString environmentValue = qEnvironmentVariable("LIVEGAME_AUTH_BASE_URL").trimmed();
    if (!environmentValue.isEmpty())
    {
        return environmentValue;
    }

    QSettings settings = authSettings();
    return settings.value(QStringLiteral("auth/backend_base_url"), kDefaultBackendBaseUrl).toString().trimmed();
}

QStringList BackendAuthClient::backendBaseUrlCandidates() const
{
    const QString environmentValue = qEnvironmentVariable("LIVEGAME_AUTH_BASE_URL").trimmed();
    if (!environmentValue.isEmpty())
    {
        return {environmentValue};
    }

    QSettings settings = authSettings();
    const QVariant configuredValue = settings.value(QStringLiteral("auth/backend_base_url"));
    const QString configuredBaseUrl = configuredValue.toString().trimmed();
    if (configuredValue.isValid() && !configuredBaseUrl.isEmpty())
    {
        return {configuredBaseUrl};
    }

    return {kDefaultBackendBaseUrl, kLocalBackendBaseUrl};
}

void BackendAuthClient::storeSession(const QString &email, const QString &token)
{
    QSettings settings = authSettings();
    const QString protectedToken = protectSecretForSettings(token);
    if (protectedToken.isEmpty())
    {
        qWarning() << "[BACKEND AUTH] session token was not persisted because platform protection failed";
        settings.remove(protectedSessionTokenSettingsKey());
    }
    else
    {
        settings.setValue(protectedSessionTokenSettingsKey(), protectedToken);
    }
    settings.remove(sessionTokenSettingsKey());
    settings.setValue(sessionEmailSettingsKey(), normalizedEmailValue(email));
    settings.sync();
}

QString BackendAuthClient::tokenFromResponse(const QJsonObject &root) const
{
    const QString directToken = firstNonEmptyString(root,
                                                   {QStringLiteral("token"),
                                                    QStringLiteral("sessionToken"),
                                                    QStringLiteral("accessToken"),
                                                    QStringLiteral("authToken"),
                                                    QStringLiteral("idToken")});
    if (!directToken.isEmpty())
    {
        return directToken;
    }

    const QJsonObject data = root.value(QStringLiteral("data")).toObject();
    const QString dataToken = firstNonEmptyString(data,
                                                 {QStringLiteral("token"),
                                                  QStringLiteral("sessionToken"),
                                                  QStringLiteral("accessToken"),
                                                  QStringLiteral("authToken"),
                                                  QStringLiteral("idToken")});
    if (!dataToken.isEmpty())
    {
        return dataToken;
    }

    const QJsonObject auth = root.value(QStringLiteral("auth")).toObject();
    return firstNonEmptyString(auth,
                               {QStringLiteral("token"),
                                QStringLiteral("sessionToken"),
                                QStringLiteral("accessToken"),
                                QStringLiteral("authToken"),
                                QStringLiteral("idToken")});
}

QString BackendAuthClient::emailFromUserResponse(const QJsonObject &root) const
{
    QString email = firstNonEmptyString(root, {QStringLiteral("email"), QStringLiteral("userEmail")});
    if (!email.isEmpty())
    {
        return normalizedEmailValue(email);
    }

    const QJsonObject user = root.value(QStringLiteral("user")).toObject();
    email = firstNonEmptyString(user, {QStringLiteral("email"), QStringLiteral("userEmail")});
    if (!email.isEmpty())
    {
        return normalizedEmailValue(email);
    }

    const QJsonObject data = root.value(QStringLiteral("data")).toObject();
    email = firstNonEmptyString(data, {QStringLiteral("email"), QStringLiteral("userEmail")});
    if (!email.isEmpty())
    {
        return normalizedEmailValue(email);
    }

    const QJsonObject dataUser = data.value(QStringLiteral("user")).toObject();
    email = firstNonEmptyString(dataUser, {QStringLiteral("email"), QStringLiteral("userEmail")});
    if (!email.isEmpty())
    {
        return normalizedEmailValue(email);
    }

    const QJsonObject account = root.value(QStringLiteral("account")).toObject();
    return normalizedEmailValue(firstNonEmptyString(account, {QStringLiteral("email"), QStringLiteral("userEmail")}));
}

QString BackendAuthClient::sessionTokenSettingsKey() const
{
    return QStringLiteral("auth/session_token");
}

QString BackendAuthClient::protectedSessionTokenSettingsKey() const
{
    return QStringLiteral("auth/session_token_dpapi");
}

QString BackendAuthClient::sessionEmailSettingsKey() const
{
    return QStringLiteral("auth/session_email");
}

QString BackendAuthClient::normalizedEmailValue(const QString &email)
{
    return email.trimmed().toCaseFolded();
}

QString BackendAuthClient::messageFromResponse(const QJsonObject &root, const QString &fallback)
{
    const QString code = codeFromResponse(root);
    const QString mappedMessage = mappedMessageForCode(code);
    if (!mappedMessage.isEmpty())
    {
        return mappedMessage;
    }

    const QString message = root.value(QStringLiteral("message")).toString().trimmed();
    return message.isEmpty() ? fallback : message;
}

QString BackendAuthClient::codeFromResponse(const QJsonObject &root)
{
    return responseCodeFromObject(root);
}

QString BackendAuthClient::mappedMessageForCode(const QString &code)
{
    if (code == QStringLiteral("INVALID_EMAIL"))
    {
        return QStringLiteral("أدخل بريدًا إلكترونيًا صحيحًا.");
    }
    if (code == QStringLiteral("PASSWORD_TOO_SHORT"))
    {
        return QStringLiteral("يجب أن تتكون كلمة المرور من 8 أحرف على الأقل.");
    }
    if (code == QStringLiteral("EMAIL_ALREADY_IN_USE"))
    {
        return QStringLiteral("هذا البريد الإلكتروني مستخدم بالفعل.");
    }
    if (code == QStringLiteral("INVALID_CREDENTIALS"))
    {
        return QStringLiteral("البريد الإلكتروني أو كلمة المرور غير صحيحة.");
    }
    if (code == QStringLiteral("MISSING_CREDENTIALS"))
    {
        return QStringLiteral("أدخل البريد الإلكتروني وكلمة المرور.");
    }
    if (code == QStringLiteral("UNAUTHORIZED") || code == QStringLiteral("SESSION_EXPIRED"))
    {
        return QStringLiteral("انتهت صلاحية الجلسة. سجّل الدخول مرة أخرى.");
    }
    if (code == QStringLiteral("PASSWORD_RESET_SENT"))
    {
        return QStringLiteral("إذا كان الحساب موجودًا فسيصل رمز إعادة التعيين إلى البريد الإلكتروني.");
    }
    if (code == QStringLiteral("RESET_FIELDS_REQUIRED"))
    {
        return QStringLiteral("أدخل البريد الإلكتروني ورمز إعادة التعيين وكلمة المرور الجديدة.");
    }
    if (code == QStringLiteral("RESET_CODE_NOT_FOUND"))
    {
        return QStringLiteral("لا يوجد طلب إعادة تعيين نشط لهذا البريد الإلكتروني.");
    }
    if (code == QStringLiteral("RESET_CODE_EXPIRED"))
    {
        return QStringLiteral("انتهت صلاحية رمز إعادة التعيين. اطلب رمزًا جديدًا.");
    }
    if (code == QStringLiteral("RESET_CODE_LOCKED"))
    {
        return QStringLiteral("تم تجاوز عدد المحاولات المسموح. اطلب رمزًا جديدًا.");
    }
    if (code == QStringLiteral("RESET_CODE_INVALID"))
    {
        return QStringLiteral("رمز إعادة التعيين غير صحيح.");
    }
    if (code == QStringLiteral("PASSWORD_RESET_COMPLETED"))
    {
        return QStringLiteral("تم تحديث كلمة المرور بنجاح. يمكنك تسجيل الدخول الآن.");
    }

    return QString();
}

bool BackendAuthClient::successFromResponse(const QJsonObject &root)
{
    const QJsonValue successValue = root.value(QStringLiteral("success"));
    if (successValue.isBool())
    {
        return successValue.toBool(false);
    }
    if (successValue.isString())
    {
        const QString value = successValue.toString().trimmed().toCaseFolded();
        return value == QStringLiteral("true")
            || value == QStringLiteral("ok")
            || value == QStringLiteral("success");
    }

    const QString status = root.value(QStringLiteral("status")).toString().trimmed().toCaseFolded();
    return status == QStringLiteral("ok") || status == QStringLiteral("success");
}
