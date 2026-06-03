#pragma once

#include <QNetworkReply>
#include <QObject>

#include "core/types.h"

class QHttpMultiPart;
class QNetworkAccessManager;
class QTimer;

class OpenAiSpeechProvider final : public QObject
{
    Q_OBJECT

public:
    explicit OpenAiSpeechProvider(QObject *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey);
    void transcribe(const SttRequest &request);
    void abortAll();

signals:
    void transcriptionFinished(const SttResult &result);

private:
    void ensureNetwork();
    QHttpMultiPart *buildRequestBody(const SttRequest &request, const QByteArray &audioPayload) const;
    SttResult buildErrorResult(const SttRequest &request, SttOutcome outcome, const QString &message, int httpStatus = 0) const;
    SttResult parseReply(const SttRequest &request, QNetworkReply *reply, bool timedOut) const;
    QString normalizeTranscript(QString text) const;

    QString m_apiKey;
    QNetworkAccessManager *m_network = nullptr;
    QNetworkReply *m_reply = nullptr;
    QTimer *m_timeoutTimer = nullptr;
    bool m_requestTimedOut = false;
};
