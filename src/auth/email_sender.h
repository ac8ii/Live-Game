#pragma once

#include <QObject>
#include <QString>

#include <functional>

class QNetworkAccessManager;

struct EmailMessage
{
    QString operationName;
    QString recipientEmail;
    QString subject;
    QString plainTextBody;
    QString htmlBody;
};

class EmailSender final : public QObject
{
    Q_OBJECT

public:
    using Callback = std::function<void(bool success, const QString &message, int httpStatus)>;

    explicit EmailSender(QObject *parent = nullptr);

    void sendEmail(const QString &to, const QString &subject, const QString &body, Callback callback = {});
    void sendEmail(const EmailMessage &message, Callback callback);
    void sendTestEmail(Callback callback = {});

private:
    QString apiKey() const;
    QString fromEmail() const;
    QString fromName() const;

    QNetworkAccessManager *m_networkAccessManager = nullptr;
};
