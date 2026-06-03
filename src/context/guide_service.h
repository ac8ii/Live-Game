#pragma once

#include <QObject>
#include <QThread>

#include "core/openai_model_config.h"
#include "context/game_window_capture_service.h"
#include "context/guide_client.h"

class QTimer;

class UiGuideService final : public QObject
{
    Q_OBJECT

public:
    explicit UiGuideService(QObject *parent = nullptr);
    ~UiGuideService() override;

    QString requestGuide(const UiGuideCaptureRequest &request);
    bool isAvailable() const;

public slots:
    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    void stop();

signals:
    void setApiKeyRequested(const QString &apiKey);
    void setModelRequested(const QString &model);
    void analysisRequested(const UiGuideAnalysisRequest &request);
    void abortAllRequested();

    void captureStarted(const QString &requestId);
    void captureReady(const UiGuideCaptureResult &result);
    void analysisStarted(const QString &requestId);
    void analysisReady(const UiGuideAnalysisResult &result);

private slots:
    void handleCaptureReady(const UiGuideCaptureResult &result);
    void handleAnalysisReady(const UiGuideAnalysisResult &result);
    void handleRequestTimedOut();

private:
    void ensureAnalysisWorkerStarted();
    void startRequestGuard(const QString &requestId, int timeoutMs);
    void stopRequestGuard(const QString &requestId);
    void emitTerminalFailure(const QString &requestId,
                             const QString &gameId,
                             const QString &gameTitle,
                             const QString &reason,
                             bool timedOut = false);

    GameWindowCaptureService *m_captureService = nullptr;
    QThread m_analysisThread;
    UiGuideClient *m_client = nullptr;
    QTimer *m_requestGuardTimer = nullptr;
    QString m_apiKey;
    QString m_model = desiredOpenAiTextModel();
    QString m_activeRequestId;
    QString m_activeGameId;
    QString m_activeGameTitle;
};
