#pragma once

#include <QObject>
#include <QTimer>

#include "context/game_window_capture_service.h"
#include "context/intelligence_context.h"
#include "visual/visual_frame.h"

class VisualCaptureService final : public QObject
{
    Q_OBJECT

public:
    explicit VisualCaptureService(QObject *parent = nullptr);
    ~VisualCaptureService() override;

    void setTarget(const GameContextSnapshot &snapshot);
    bool isRunning() const;

public slots:
    void start();
    void stop();

signals:
    void frameReady(const VisualFrame &frame);

private slots:
    void captureTick();
    void handleCaptureReady(const UiGuideCaptureResult &result);

private:
    bool hasValidTarget() const;
    void scheduleNextCapture(int delayMs);

    GameWindowCaptureService m_captureService;
    QTimer m_timer;
    GameContextSnapshot m_target;
    QString m_inFlightRequestId;
    bool m_running = false;
    quintptr m_lastLoggedWindowHandle = 0;
    int m_revision = 0;
};

