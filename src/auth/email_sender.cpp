#include "auth/email_sender.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

namespace
{

const QString kSendGridEndpoint = QStringLiteral("https://api.sendgrid.com/v3/mail/send");
const QString kSendGridFromEmail = QStringLiteral("rayan499n@gmail.com");
const QString kSendGridFromName = QStringLiteral("LiveGame");
constexpr int kEmailRequestTimeoutMs = 12000;

QString maskSecret(const QString &value)
{
    if (value.isEmpty())
    {
        return QStringLiteral("<empty>");
    }
    if (value.size() <= 8)
    {
        return QStringLiteral("%1(len=%2)").arg(QString(value.size(), QChar('*')), QString::number(value.size()));
    }

    return QStringLiteral("%1...%2(len=%3)")
        .arg(value.left(4), value.right(4), QString::number(value.size()));
}

} // namespace

EmailSender::EmailSender(QObject *parent)
    : QObject(parent)
    , m_networkAccessManager(new QNetworkAccessManager(this))
{
}

void EmailSender::sendEmail(const QString &to, const QString &subject, const QString &body, Callback callback)
{
    EmailMessage message;
    message.operationName = QStringLiteral("generic_send");
    message.recipientEmail = to;
    message.subject = subject;
    message.plainTextBody = body;
    sendEmail(message, std::move(callback));
}

void EmailSender::sendEmail(const EmailMessage &message, Callback callback)
{
    qInfo() << "SENDGRID FUNCTION HIT";
    qInfo() << "[SENDGRID TRACE] sendEmail entered"
            << "to=" << message.recipientEmail.trimmed()
            << "operation=" << message.operationName
            << "networkManagerPtr=" << static_cast<const void *>(m_networkAccessManager);

    const QString resolvedApiKey = apiKey();
    qInfo() << "[SENDGRID TRACE] SENDGRID_API_KEY"
            << "present=" << !resolvedApiKey.isEmpty()
            << "masked=" << maskSecret(resolvedApiKey);
    if (resolvedApiKey.isEmpty())
    {
        qWarning() << "[SENDGRID TRACE] api key missing; SendGrid request will not be sent";
        if (callback)
        {
            callback(false, QStringLiteral("متغير البيئة SENDGRID_API_KEY غير مضبوط."), 0);
        }
        return;
    }

    QJsonObject root;
    QJsonArray personalizations;
    QJsonObject personalization;
    personalization.insert(QStringLiteral("to"),
                           QJsonArray{QJsonObject{{QStringLiteral("email"), message.recipientEmail.trimmed()}}});
    personalization.insert(QStringLiteral("subject"), message.subject.trimmed());
    personalizations.append(personalization);
    root.insert(QStringLiteral("personalizations"), personalizations);
    root.insert(QStringLiteral("from"),
                QJsonObject{{QStringLiteral("email"), fromEmail()},
                            {QStringLiteral("name"), fromName()}});
    root.insert(QStringLiteral("content"),
                QJsonArray{QJsonObject{{QStringLiteral("type"), QStringLiteral("text/plain")},
                                       {QStringLiteral("value"), message.plainTextBody}}});

    QNetworkRequest request{QUrl(kSendGridEndpoint)};
    request.setRawHeader("Authorization", QStringLiteral("Bearer %1").arg(resolvedApiKey).toUtf8());
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setTransferTimeout(kEmailRequestTimeoutMs);

    qInfo() << "[SENDGRID TRACE] posting request"
            << "url=" << kSendGridEndpoint
            << "to=" << message.recipientEmail.trimmed()
            << "subjectLength=" << message.subject.size()
            << "plainTextLength=" << message.plainTextBody.size()
            << "htmlLength=" << message.htmlBody.size();
    qInfo() << "SENDING REQUEST TO SENDGRID";
    QNetworkReply *reply = m_networkAccessManager->post(request,
                                                        QJsonDocument(root).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [reply, callback = std::move(callback)]() mutable {
        const QByteArray payload = reply != nullptr ? reply->readAll() : QByteArray();
        const int httpStatus = reply != nullptr
            ? reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
            : 0;
        const QString networkError = reply != nullptr ? reply->errorString().trimmed() : QStringLiteral("reply_null");
        const int networkErrorCode = reply != nullptr ? static_cast<int>(reply->error()) : -1;

        qInfo() << "[SENDGRID TRACE] response received"
                << "httpStatus=" << httpStatus
                << "networkErrorCode=" << networkErrorCode
                << "networkError=" << networkError
                << "payloadBytes=" << payload.size();
        qInfo() << "HTTP status" << httpStatus;
        qInfo() << "error string" << networkError;
        if (!payload.isEmpty())
        {
            qInfo() << "[SENDGRID TRACE] response payload"
                    << "bytes=" << payload.size()
                    << "body_logged=" << false;
        }
        else
        {
            qInfo() << "[SENDGRID TRACE] response payload bytes=0 body_logged=false";
        }

        if (reply != nullptr && reply->error() == QNetworkReply::NoError && httpStatus == 202)
        {
            qInfo() << "[SENDGRID TRACE] success";
            if (callback)
            {
                callback(true, QString(), httpStatus);
            }
        }
        else
        {
            QString failureMessage;
            if (!payload.isEmpty())
            {
                failureMessage = QString::fromUtf8(payload).trimmed();
            }
            else if (reply != nullptr)
            {
                failureMessage = reply->errorString().trimmed();
            }
            else
            {
                failureMessage = QStringLiteral("Unknown error");
            }

            qWarning().noquote() << QStringLiteral("[SENDGRID TRACE] failure httpStatus=%1 networkErrorCode=%2 networkError=%3")
                                        .arg(QString::number(httpStatus), QString::number(networkErrorCode), networkError);
            qWarning().noquote() << "[SENDGRID TRACE] failure body:" << failureMessage;
            if (callback)
            {
                callback(false, failureMessage, httpStatus);
            }
        }

        if (reply != nullptr)
        {
            reply->deleteLater();
        }
    });
}

void EmailSender::sendTestEmail(Callback callback)
{
    sendEmail(QStringLiteral("rayan499n@gmail.com"),
              QStringLiteral("LiveGame Test"),
              QStringLiteral("If you see this, SendGrid works"),
              std::move(callback));
}

QString EmailSender::apiKey() const
{
    return QString::fromUtf8(qgetenv("SENDGRID_API_KEY")).trimmed();
}

QString EmailSender::fromEmail() const
{
    return kSendGridFromEmail;
}

QString EmailSender::fromName() const
{
    return kSendGridFromName;
}
