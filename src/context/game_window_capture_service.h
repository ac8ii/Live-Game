#pragma once

#include <QObject>
#include <QThread>

#include "context/guide_types.h"

class GameWindowCaptureWorker final : public QObject
{
    Q_OBJECT

public:
    explicit GameWindowCaptureWorker(QObject *parent = nullptr);

public slots:
    void capture(const UiGuideCaptureRequest &request);

signals:
    void captured(const UiGuideCaptureResult &result);
};

class GameWindowCaptureService final : public QObject
{
    Q_OBJECT

public:
    explicit GameWindowCaptureService(QObject *parent = nullptr);
    ~GameWindowCaptureService() override;

    QString requestCapture(const UiGuideCaptureRequest &request);

public slots:
    void stop();

signals:
    void captureRequested(const UiGuideCaptureRequest &request);
    void captureReady(const UiGuideCaptureResult &result);

private slots:
    void handleCaptureReady(const UiGuideCaptureResult &result);

private:
    void ensureWorkerStarted();
    void dispatchRequest(const UiGuideCaptureRequest &request);

    QThread m_workerThread;
    GameWindowCaptureWorker *m_worker = nullptr;
    bool m_busy = false;
    bool m_hasQueuedRequest = false;
    UiGuideCaptureRequest m_queuedRequest;
};
