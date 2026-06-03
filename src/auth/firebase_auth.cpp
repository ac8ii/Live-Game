#include "auth/firebase_auth.h"

#include "auth/email_sender.h"

#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QUrlQuery>

namespace
{

const QString kFirebaseAccountsBaseUrl = QStringLiteral("https://identitytoolkit.googleapis.com/v1/accounts");
const QString kFirebaseSecureTokenUrl = QStringLiteral("https://securetoken.googleapis.com/v1/token");
const QString kVerifyEmailRequiredMessage =
    QStringLiteral("يجب تأكيد بريدك الإلكتروني قبل استخدام التطبيق. تحقق من بريدك وأدخل رمز التفعيل.");
constexpr int kVerificationTokenLifetimeMinutes = 30;
constexpr int kPasswordResetTokenLifetimeMinutes = 15;
constexpr int kFirebaseAuthRequestTimeoutMs = 12000;

QString humanReadableFirebaseError(const QString &code)
{
    const QString normalized = code.trimmed().toUpper();
    if (normalized == QStringLiteral("EMAIL_EXISTS"))
    {
        return QStringLiteral("هذا البريد الإلكتروني مستخدم بالفعل.");
    }
    if (normalized == QStringLiteral("INVALID_PASSWORD"))
    {
        return QStringLiteral("كلمة المرور غير صحيحة.");
    }
    if (normalized == QStringLiteral("EMAIL_NOT_FOUND"))
    {
        return QStringLiteral("لا يوجد حساب مرتبط بهذا البريد الإلكتروني.");
    }
    if (normalized == QStringLiteral("OPERATION_NOT_ALLOWED"))
    {
        return QStringLiteral("تسجيل الدخول بالبريد الإلكتروني وكلمة المرور غير مفعّل.");
    }
    if (normalized == QStringLiteral("TOO_MANY_ATTEMPTS_TRY_LATER"))
    {
        return QStringLiteral("تم حظر المحاولة مؤقتاً. حاول مرة أخرى لاحقاً.");
    }
    if (normalized == QStringLiteral("USER_DISABLED"))
    {
        return QStringLiteral("تم تعطيل هذا الحساب.");
    }
    if (normalized == QStringLiteral("INVALID_EMAIL"))
    {
        return QStringLiteral("صيغة البريد الإلكتروني غير صحيحة.");
    }
    if (normalized.startsWith(QStringLiteral("WEAK_PASSWORD")))
    {
        return QStringLiteral("كلمة المرور ضعيفة جداً.");
    }
    if (normalized == QStringLiteral("MISSING_PASSWORD"))
    {
        return QStringLiteral("أدخل كلمة المرور.");
    }
    if (normalized == QStringLiteral("MISSING_EMAIL"))
    {
        return QStringLiteral("أدخل البريد الإلكتروني.");
    }

    return QStringLiteral("فشلت المصادقة. رمز الخطأ: %1")
        .arg(code.trimmed().isEmpty() ? QStringLiteral("UNKNOWN") : code.trimmed());
}

QByteArray buildJsonPayload(const QJsonObject &body)
{
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

QString verificationEmailSubject()
{
    return QStringLiteral("رمز التحقق من حساب LiveGame");
}

QString passwordResetEmailSubject()
{
    return QStringLiteral("رمز إعادة تعيين كلمة مرور LiveGame");
}

QString verificationPlainText(const QString &code)
{
    return QStringLiteral(
               "مرحباً،\n\n"
               "استخدم رمز التحقق التالي لتفعيل حساب LiveGame:\n\n"
               "%1\n\n"
               "تنتهي صلاحية هذا الرمز خلال 30 دقيقة.\n")
        .arg(code);
}

QString verificationHtml(const QString &code)
{
    return QStringLiteral(
               "<p>مرحباً،</p>"
               "<p>استخدم رمز التحقق التالي لتفعيل حساب <strong>LiveGame</strong>:</p>"
               "<p style=\"font-size:24px;font-weight:700;letter-spacing:2px;\">%1</p>"
               "<p>تنتهي صلاحية هذا الرمز خلال 30 دقيقة.</p>")
        .arg(code);
}

QString passwordResetPlainText(const QString &code)
{
    return QStringLiteral(
               "مرحباً،\n\n"
               "استخدم رمز إعادة التعيين التالي لتحديث كلمة مرور LiveGame على هذا الجهاز:\n\n"
               "%1\n\n"
               "تنتهي صلاحية هذا الرمز خلال 15 دقيقة.\n")
        .arg(code);
}

QString passwordResetHtml(const QString &code)
{
    return QStringLiteral(
               "<p>مرحباً،</p>"
               "<p>استخدم رمز إعادة التعيين التالي لتحديث كلمة مرور <strong>LiveGame</strong> على هذا الجهاز:</p>"
               "<p style=\"font-size:24px;font-weight:700;letter-spacing:2px;\">%1</p>"
               "<p>تنتهي صلاحية هذا الرمز خلال 15 دقيقة.</p>")
        .arg(code);
}

QString normalizedEmailValue(const QString &email)
{
    return email.trimmed().toCaseFolded();
}

} // namespace

FirebaseAuth::FirebaseAuth(QObject *parent)
    : QObject(parent)
    , m_networkAccessManager(new QNetworkAccessManager(this))
    , m_emailSender(new EmailSender(this))
{
}

void FirebaseAuth::login(const QString &email, const QString &password)
{
    clearPendingVerification();
    setVerificationRecoveryCredentials(email, password);
    sendCredentialRequest(RequestType::Login, email, password);
}

void FirebaseAuth::signup(const QString &email, const QString &password)
{
    qInfo() << "[AUTH TRACE] FirebaseAuth::signup entered"
            << "email=" << normalizedEmailValue(email)
            << "passwordEmpty=" << password.trimmed().isEmpty();
    clearPendingVerification();
    m_tokenStore.setEmailVerified(email, false);
    setVerificationRecoveryCredentials(email, password);
    qInfo() << "[AUTH TRACE] FirebaseAuth::signup prepared pending verification"
            << "pendingEmail=" << normalizedEmailValue(m_pendingVerificationEmail);
    sendCredentialRequest(RequestType::Signup, email, password);
}

void FirebaseAuth::resendVerificationEmail()
{
    if (m_pendingVerificationEmail.trimmed().isEmpty())
    {
        qWarning() << "Resend verification requested without a pending email";
        emit resendVerificationFinished(false, QStringLiteral("لا يوجد طلب تحقق متاح لإعادة الإرسال حالياً."));
        return;
    }

    if (m_tokenStore.isEmailVerified(m_pendingVerificationEmail))
    {
        emit resendVerificationFinished(false, QStringLiteral("تم التحقق من هذا البريد الإلكتروني بالفعل."));
        return;
    }

    qInfo() << "Resend verification started" << "email=" << m_pendingVerificationEmail.trimmed();
    sendVerificationEmail(m_pendingVerificationEmail, true);
}

void FirebaseAuth::completeEmailVerification(const QString &email, const QString &code)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    qInfo() << "Verification code submission started" << "email=" << normalizedEmail;

    switch (m_tokenStore.validateToken(AuthTokenStore::Purpose::Verification, normalizedEmail, code))
    {
    case AuthTokenStore::ValidationResult::Valid:
        m_tokenStore.consumeToken(AuthTokenStore::Purpose::Verification, normalizedEmail);
        m_tokenStore.setEmailVerified(normalizedEmail, true);
        qInfo() << "Verification code accepted" << "email=" << normalizedEmail;
        emit verificationCompleted(true, QStringLiteral("تم تفعيل البريد الإلكتروني بنجاح. يمكنك تسجيل الدخول الآن."));
        return;
    case AuthTokenStore::ValidationResult::Expired:
        emit verificationCompleted(false, QStringLiteral("انتهت صلاحية رمز التحقق. اطلب إعادة الإرسال."));
        return;
    case AuthTokenStore::ValidationResult::Missing:
        emit verificationCompleted(false, QStringLiteral("لا يوجد رمز تحقق نشط لهذا البريد الإلكتروني."));
        return;
    case AuthTokenStore::ValidationResult::Invalid:
        emit verificationCompleted(false, QStringLiteral("رمز التحقق غير صحيح."));
        return;
    }
}

void FirebaseAuth::requestPasswordReset(const QString &email)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    if (normalizedEmail.isEmpty())
    {
        emit passwordResetEmailFinished(false, QStringLiteral("أدخل البريد الإلكتروني أولاً."));
        return;
    }

    if (m_tokenStore.refreshToken(normalizedEmail).isEmpty())
    {
        qWarning() << "Password reset blocked because no cached refresh token exists for email" << normalizedEmail;
        emit passwordResetEmailFinished(
            false,
            QStringLiteral("لا يمكن إكمال إعادة تعيين كلمة المرور على هذا الجهاز لهذا الحساب حالياً."));
        return;
    }

    qInfo() << "Password reset started" << "email=" << normalizedEmail;
    sendPasswordResetEmail(normalizedEmail);
}

void FirebaseAuth::completePasswordReset(const QString &email, const QString &code, const QString &newPassword)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    if (newPassword.trimmed().isEmpty())
    {
        emit passwordResetCompleted(false, QStringLiteral("أدخل كلمة مرور جديدة."));
        return;
    }

    switch (m_tokenStore.validateToken(AuthTokenStore::Purpose::PasswordReset, normalizedEmail, code))
    {
    case AuthTokenStore::ValidationResult::Expired:
        emit passwordResetCompleted(false, QStringLiteral("انتهت صلاحية رمز إعادة التعيين. اطلب رمزاً جديداً."));
        return;
    case AuthTokenStore::ValidationResult::Missing:
        emit passwordResetCompleted(false, QStringLiteral("لا يوجد رمز إعادة تعيين نشط لهذا البريد الإلكتروني."));
        return;
    case AuthTokenStore::ValidationResult::Invalid:
        emit passwordResetCompleted(false, QStringLiteral("رمز إعادة التعيين غير صحيح."));
        return;
    case AuthTokenStore::ValidationResult::Valid:
        break;
    }

    m_passwordResetEmail = normalizedEmail;
    m_passwordResetNewPassword = newPassword;
    refreshIdTokenForPasswordReset(normalizedEmail, newPassword);
}

bool FirebaseAuth::canResendVerificationEmail() const
{
    return !m_pendingVerificationEmail.trimmed().isEmpty() && !m_tokenStore.isEmailVerified(m_pendingVerificationEmail);
}

bool FirebaseAuth::canEnterVerificationCode() const
{
    return canResendVerificationEmail();
}

void FirebaseAuth::setVerificationRecoveryCredentials(const QString &email, const QString &password)
{
    m_pendingVerificationEmail = email.trimmed();
    m_pendingVerificationPassword = password;
}

void FirebaseAuth::sendCredentialRequest(RequestType type, const QString &email, const QString &password)
{
    const QString resolvedApiKey = apiKey();
    const QString requestType = type == RequestType::Login
        ? QStringLiteral("login")
        : (type == RequestType::Signup ? QStringLiteral("signup") : QStringLiteral("password_update"));
    qInfo() << "[AUTH TRACE] sendCredentialRequest"
            << "type=" << requestType
            << "email=" << normalizedEmailValue(email)
            << "firebaseApiKeyPresent=" << !resolvedApiKey.isEmpty();
    if (resolvedApiKey.isEmpty())
    {
        const QString message = QStringLiteral("متغير البيئة FIREBASE_API_KEY غير مضبوط.");
        qWarning() << "SKIP sendVerificationEmail: FIREBASE_API_KEY missing before signup request";
        qWarning() << "Signup/login request blocked because FIREBASE_API_KEY is empty";
        if (type == RequestType::Login)
        {
            emit loginFinished(false, message, QString());
        }
        else if (false) // Legacy Firebase verification resend path disabled.
        {
            emit passwordResetCompleted(false, message);
        }
        else
        {
            emit signupFinished(false, message, QString());
        }
        return;
    }

    QUrl url(endpointFor(type));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("key"), resolvedApiKey);
    url.setQuery(query);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(kFirebaseAuthRequestTimeoutMs);

    QJsonObject body;
    if (type == RequestType::PasswordUpdate)
    {
        body.insert(QStringLiteral("idToken"), email);
        body.insert(QStringLiteral("password"), password);
        body.insert(QStringLiteral("returnSecureToken"), true);
    }
    else
    {
        body.insert(QStringLiteral("email"), email.trimmed());
        body.insert(QStringLiteral("password"), password);
        body.insert(QStringLiteral("returnSecureToken"), true);
    }

    if (type == RequestType::Signup)
    {
        qInfo() << "Signup started" << "email=" << email.trimmed();
    }

    QNetworkReply *reply = m_networkAccessManager->post(request, buildJsonPayload(body));
    connect(reply, &QNetworkReply::finished, this, [this, type, reply]() {
        handleAuthReply(type, reply);
    });
}

void FirebaseAuth::handleAuthReply(RequestType type, QNetworkReply *reply)
{
    const QByteArray payload = reply != nullptr ? reply->readAll() : QByteArray();
    const QJsonDocument document = QJsonDocument::fromJson(payload);
    const QJsonObject root = document.object();
    const int httpStatus = reply != nullptr ? reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() : 0;
    const QString networkError = reply != nullptr ? reply->errorString().trimmed() : QStringLiteral("reply_null");
    const QString requestType = type == RequestType::Login
        ? QStringLiteral("login")
        : (type == RequestType::Signup ? QStringLiteral("signup") : QStringLiteral("password_update"));

    qInfo() << "[AUTH TRACE] handleAuthReply"
            << "type=" << requestType
            << "httpStatus=" << httpStatus
            << "networkErrorCode=" << (reply != nullptr ? static_cast<int>(reply->error()) : -1)
            << "networkError=" << networkError
            << "payloadBytes=" << payload.size();
    qInfo() << "[AUTH TRACE] handleAuthReply payload"
            << "bytes=" << payload.size()
            << "body_logged=" << false;

    if (reply != nullptr && reply->error() == QNetworkReply::NoError)
    {
        const QString idToken = root.value(QStringLiteral("idToken")).toString().trimmed();
        const QString refreshToken = root.value(QStringLiteral("refreshToken")).toString().trimmed();
        const QString returnedEmail = normalizedEmailValue(root.value(QStringLiteral("email")).toString());

        if (type == RequestType::PasswordUpdate)
        {
            if (!refreshToken.isEmpty())
            {
                m_tokenStore.storeRefreshToken(m_passwordResetEmail, refreshToken);
            }
            m_tokenStore.consumeToken(AuthTokenStore::Purpose::PasswordReset, m_passwordResetEmail);
            if (m_pendingVerificationEmail.compare(m_passwordResetEmail, Qt::CaseInsensitive) == 0)
            {
                m_pendingVerificationPassword = m_passwordResetNewPassword;
            }
            qInfo() << "Password reset completed" << "email=" << m_passwordResetEmail;
            m_passwordResetNewPassword.clear();
            emit passwordResetCompleted(true, QStringLiteral("تم تحديث كلمة المرور بنجاح. يمكنك تسجيل الدخول الآن."));
        }
        else if (idToken.isEmpty())
        {
            const QString message = QStringLiteral("تم استلام استجابة غير مكتملة من خدمة المصادقة.");
            qWarning() << "SKIP sendVerificationEmail: Firebase reply missing idToken";
            if (type == RequestType::Login)
            {
                emit loginFinished(false, message, QString());
            }
            else
            {
                emit signupFinished(false, message, QString());
            }
        }
        else if (type == RequestType::Signup)
        {
            const QString verificationEmail =
                returnedEmail.isEmpty() ? normalizedEmailValue(m_pendingVerificationEmail) : returnedEmail;
            if (!returnedEmail.isEmpty() && !refreshToken.isEmpty())
            {
                m_tokenStore.storeRefreshToken(returnedEmail, refreshToken);
            }
            rememberPendingVerification(verificationEmail);
            qInfo() << "[AUTH TRACE] Signup Firebase reply accepted"
                    << "returnedEmail=" << returnedEmail
                    << "pendingEmail=" << normalizedEmailValue(m_pendingVerificationEmail)
                    << "verificationEmail=" << verificationEmail
                    << "willCallSendVerificationEmail=" << !verificationEmail.isEmpty();
            sendVerificationEmail(verificationEmail, false);
        }
        else
        {
            const QString effectiveEmail =
                returnedEmail.isEmpty() ? normalizedEmailValue(m_pendingVerificationEmail) : returnedEmail;
            if (!effectiveEmail.isEmpty() && !refreshToken.isEmpty())
            {
                m_tokenStore.storeRefreshToken(effectiveEmail, refreshToken);
            }

            if (m_tokenStore.isEmailVerified(effectiveEmail))
            {
                clearPendingVerification();
                emit loginFinished(true, QStringLiteral("تمت المصادقة بنجاح."), idToken);
            }
            else
            {
                rememberPendingVerification(effectiveEmail);
                emit loginFinished(false, kVerifyEmailRequiredMessage, QString());
            }
        }
    }
    else
    {
        if (type == RequestType::Signup)
        {
            const QString errorCode = !payload.isEmpty() ? extractErrorCode(payload) : QString();
            if (errorCode == QStringLiteral("EMAIL_EXISTS"))
            {
                const QString verificationEmail = normalizedEmailValue(m_pendingVerificationEmail);
                if (!verificationEmail.isEmpty())
                {
                    rememberPendingVerification(verificationEmail);
                    qInfo() << "[AUTH TRACE] Signup failed with EMAIL_EXISTS; redirecting to verification resend"
                            << "email=" << verificationEmail;
                    sendVerificationEmail(verificationEmail, true);
                    if (reply != nullptr)
                    {
                        reply->deleteLater();
                    }
                    return;
                }
            }
            qWarning() << "SKIP sendVerificationEmail: Firebase signup failed before verification step"
                       << "errorCode=" << errorCode;
            if (!payload.isEmpty())
            {
                qWarning() << "Firebase signup failed payload omitted" << "bytes=" << payload.size();
            }
            else if (reply != nullptr)
            {
                qWarning() << "Firebase signup failed:" << reply->errorString().trimmed();
            }
        }

        const QString message = !payload.isEmpty() ? extractErrorMessage(payload)
                                                   : (reply != nullptr ? reply->errorString().trimmed() : QString());
        if (type == RequestType::Login)
        {
            emit loginFinished(false,
                               message.isEmpty() ? QStringLiteral("تعذر إكمال طلب تسجيل الدخول.") : message,
                               QString());
        }
        else if (false) // Legacy Firebase verification resend path disabled.
        {
            emit resendVerificationFinished(false,
                                            message.isEmpty() ? QStringLiteral("تعذر إعادة إرسال رمز التحقق.")
                                                              : message);
        }
        else if (type == RequestType::PasswordUpdate)
        {
            emit passwordResetCompleted(false,
                                        message.isEmpty() ? QStringLiteral("تعذر تحديث كلمة المرور.") : message);
        }
        else
        {
            emit signupFinished(false,
                                message.isEmpty() ? QStringLiteral("تعذر إكمال طلب إنشاء الحساب.") : message,
                                QString());
        }
    }

    if (reply != nullptr)
    {
        reply->deleteLater();
    }
}

void FirebaseAuth::sendVerificationEmail(const QString &email, const bool resend)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    qInfo() << "ENTER sendVerificationEmail";
    qInfo() << "[AUTH TRACE] sendVerificationEmail entered"
            << "email=" << normalizedEmail
            << "resend=" << resend
            << "emailSenderPtr=" << static_cast<const void *>(m_emailSender);
    if (normalizedEmail.isEmpty())
    {
        qWarning() << "[AUTH TRACE] sendVerificationEmail aborted because normalized email is empty";
        if (resend)
        {
            emit resendVerificationFinished(false, QStringLiteral("تعذر تحديد البريد الإلكتروني لإعادة إرسال التحقق."));
        }
        else
        {
            emit signupFinished(false, QStringLiteral("تعذر تحديد البريد الإلكتروني لإرسال رسالة التحقق."), QString());
        }
        return;
    }
    if (m_emailSender == nullptr)
    {
        qWarning() << "[AUTH TRACE] sendVerificationEmail aborted because m_emailSender is null";
        if (resend)
        {
            emit resendVerificationFinished(false, QStringLiteral("خدمة البريد غير مهيأة حالياً."));
        }
        else
        {
            emit signupFinished(false, QStringLiteral("خدمة البريد غير مهيأة حالياً."), QString());
        }
        return;
    }
    const AuthTokenStore::IssuedToken token =
        m_tokenStore.issueToken(AuthTokenStore::Purpose::Verification, normalizedEmail, kVerificationTokenLifetimeMinutes);
    qInfo() << "Verification token created"
            << "email=" << normalizedEmail
            << "expiresAtUtc=" << token.expiresAtUtc.toString(Qt::ISODate);

    EmailMessage message;
    message.operationName = resend ? QStringLiteral("verification_resend") : QStringLiteral("verification_signup");
    message.recipientEmail = normalizedEmail;
    message.subject = verificationEmailSubject();
    message.plainTextBody = verificationPlainText(token.plainCode);
    message.htmlBody = verificationHtml(token.plainCode);

    qInfo() << "[AUTH TRACE] SendGrid verification email send starting"
            << "email=" << normalizedEmail
            << "operation=" << message.operationName;
    qInfo() << "CALLING EmailSender NOW";
    m_emailSender->sendEmail(message, [this, resend, normalizedEmail](const bool success,
                                                                      const QString &errorMessage,
                                                                      const int httpStatus) {
        qInfo() << "[AUTH TRACE] SendGrid verification email callback"
                << "email=" << normalizedEmail
                << "resend=" << resend
                << "success=" << success
                << "httpStatus=" << httpStatus;
        if (success)
        {
            qInfo() << "[AUTH TRACE] SendGrid verification email succeeded" << "email=" << normalizedEmail;
            if (resend)
            {
                emit resendVerificationFinished(true, QStringLiteral("تم إرسال رمز تحقق جديد إلى بريدك الإلكتروني."));
            }
            else
            {
                emit signupFinished(true,
                                    QStringLiteral("تم إنشاء الحساب وإرسال رمز التحقق إلى بريدك الإلكتروني."),
                                    QString());
            }
            return;
        }

        const QString message = QStringLiteral("تم إنشاء الحساب لكن تعذر إرسال رسالة التحقق عبر SendGrid.");
        qWarning().noquote() << QStringLiteral("[AUTH TRACE] SendGrid verification email failed email=%1 httpStatus=%2 error=%3")
                                    .arg(normalizedEmail, QString::number(httpStatus), errorMessage);
        if (resend)
        {
            emit resendVerificationFinished(
                false,
                errorMessage.isEmpty() ? QStringLiteral("تعذر إعادة إرسال رسالة التحقق عبر SendGrid.")
                                       : errorMessage);
        }
        else
        {
            emit signupFinished(false,
                                errorMessage.isEmpty() ? message : QStringLiteral("%1 %2").arg(message, errorMessage),
                                QString());
        }
    });
}

void FirebaseAuth::sendPasswordResetEmail(const QString &email)
{
    const QString normalizedEmail = normalizedEmailValue(email);
    const AuthTokenStore::IssuedToken token =
        m_tokenStore.issueToken(AuthTokenStore::Purpose::PasswordReset, normalizedEmail, kPasswordResetTokenLifetimeMinutes);
    qInfo() << "Password reset token created"
            << "email=" << normalizedEmail
            << "expiresAtUtc=" << token.expiresAtUtc.toString(Qt::ISODate);

    EmailMessage message;
    message.operationName = QStringLiteral("password_reset");
    message.recipientEmail = normalizedEmail;
    message.subject = passwordResetEmailSubject();
    message.plainTextBody = passwordResetPlainText(token.plainCode);
    message.htmlBody = passwordResetHtml(token.plainCode);

    qInfo() << "SendGrid reset email send started" << "email=" << normalizedEmail;
    m_emailSender->sendEmail(message, [this](const bool success, const QString &errorMessage, const int) {
        if (success)
        {
            emit passwordResetEmailFinished(
                true,
                QStringLiteral("تم إرسال رمز إعادة تعيين كلمة المرور إلى بريدك الإلكتروني."));
            return;
        }

        emit passwordResetEmailFinished(
            false,
            errorMessage.isEmpty() ? QStringLiteral("تعذر إرسال رسالة إعادة التعيين عبر SendGrid.") : errorMessage);
    });
}

void FirebaseAuth::refreshIdTokenForPasswordReset(const QString &email, const QString &newPassword)
{
    Q_UNUSED(newPassword);

    const QString resolvedApiKey = apiKey();
    const QString refreshToken = m_tokenStore.refreshToken(email);
    if (resolvedApiKey.isEmpty())
    {
        emit passwordResetCompleted(false, QStringLiteral("متغير البيئة FIREBASE_API_KEY غير مضبوط."));
        return;
    }
    if (refreshToken.isEmpty())
    {
        emit passwordResetCompleted(false,
                                    QStringLiteral("لا توجد جلسة محفوظة تسمح بإكمال إعادة التعيين على هذا الجهاز."));
        return;
    }

    qInfo() << "Password reset token exchange started" << "email=" << email;

    QUrl url(kFirebaseSecureTokenUrl);
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("key"), resolvedApiKey);
    url.setQuery(query);

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    request.setTransferTimeout(kFirebaseAuthRequestTimeoutMs);

    const QByteArray body =
        QStringLiteral("grant_type=refresh_token&refresh_token=%1").arg(refreshToken).toUtf8();
    QNetworkReply *reply = m_networkAccessManager->post(request, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, email]() {
        const QByteArray payload = reply != nullptr ? reply->readAll() : QByteArray();
        const QJsonDocument document = QJsonDocument::fromJson(payload);
        const QJsonObject root = document.object();

        if (reply != nullptr && reply->error() == QNetworkReply::NoError)
        {
            const QString idToken = root.value(QStringLiteral("id_token")).toString().trimmed();
            const QString refreshToken = root.value(QStringLiteral("refresh_token")).toString().trimmed();
            if (!refreshToken.isEmpty())
            {
                m_tokenStore.storeRefreshToken(email, refreshToken);
            }
            if (idToken.isEmpty())
            {
                emit passwordResetCompleted(false,
                                            QStringLiteral("تعذر استعادة جلسة Firebase لإكمال إعادة التعيين."));
            }
            else
            {
                updatePasswordWithIdToken(email, idToken, m_passwordResetNewPassword);
            }
        }
        else
        {
            const QString message = !payload.isEmpty() ? extractErrorMessage(payload)
                                                       : (reply != nullptr ? reply->errorString().trimmed() : QString());
            emit passwordResetCompleted(
                false,
                message.isEmpty() ? QStringLiteral("تعذر استعادة جلسة Firebase لإكمال إعادة التعيين.") : message);
        }

        if (reply != nullptr)
        {
            reply->deleteLater();
        }
    });
}

void FirebaseAuth::updatePasswordWithIdToken(const QString &email, const QString &idToken, const QString &newPassword)
{
    qInfo() << "Password update started" << "email=" << email;
    sendCredentialRequest(RequestType::PasswordUpdate, idToken, newPassword);
}

QString FirebaseAuth::endpointFor(const RequestType type) const
{
    switch (type)
    {
    case RequestType::Login:
        return kFirebaseAccountsBaseUrl + QStringLiteral(":signInWithPassword");
    case RequestType::Signup:
        return kFirebaseAccountsBaseUrl + QStringLiteral(":signUp");
    case RequestType::PasswordUpdate:
        return kFirebaseAccountsBaseUrl + QStringLiteral(":update");
    }

    return QString();
}

QString FirebaseAuth::apiKey() const
{
    return qEnvironmentVariable("FIREBASE_API_KEY").trimmed();
}

QString FirebaseAuth::extractErrorMessage(const QByteArray &payload) const
{
    const QString code = extractErrorCode(payload);
    if (code.isEmpty())
    {
        return QStringLiteral("تعذر قراءة استجابة المصادقة.");
    }

    return humanReadableFirebaseError(code);
}

QString FirebaseAuth::extractErrorCode(const QByteArray &payload) const
{
    const QJsonDocument document = QJsonDocument::fromJson(payload);
    if (!document.isObject())
    {
        return QString();
    }

    const QJsonObject root = document.object();
    const QJsonObject errorObject = root.value(QStringLiteral("error")).toObject();
    return errorObject.value(QStringLiteral("message")).toString().trimmed();
}

void FirebaseAuth::clearPendingVerification()
{
    m_pendingVerificationEmail.clear();
}

void FirebaseAuth::rememberPendingVerification(const QString &email)
{
    m_pendingVerificationEmail = email.trimmed();
}
