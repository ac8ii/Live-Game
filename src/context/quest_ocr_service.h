#pragma once

#include <QObject>
#include <QThread>

#include "context/quest_ocr_reader.h"

class QuestOcrService final : public QObject
{
    Q_OBJECT

public:
    explicit QuestOcrService(QObject *parent = nullptr);
    ~QuestOcrService() override;

    QString requestFreshScan(const QString &gameId,
                             const QString &gameTitle,
                             quintptr windowHandle,
                             const QRect &windowRect,
                             const QString &requestId = QString(),
                             QuestOcrScanPurpose purpose = QuestOcrScanPurpose::InitialSemanticCapture,
                             const QString &previousVisualFingerprint = QString(),
                             const QString &targetExecutablePath = QString());

public slots:
    void stop();

signals:
    void scanRequested(const QuestOcrRequest &request);
    void scanQueued(const QString &requestId, QuestOcrRequestPriority priority, qint64 enqueuedAtMs);
    void scanDispatched(const QString &requestId,
                        QuestOcrRequestPriority priority,
                        qint64 enqueuedAtMs,
                        qint64 dispatchedAtMs,
                        qint64 queueWaitMs);
    void scanDropped(const QString &requestId, QuestOcrRequestPriority priority, const QString &reason);
    void freshEvidenceReady(const QuestOcrEvidence &evidence);

private slots:
    void handleEvidence(const QuestOcrEvidence &evidence);

private:
    void ensureWorkerStarted();
    void dispatchRequest(const QuestOcrRequest &request);
    void queueRequest(const QuestOcrRequest &request);

    QThread m_workerThread;
    QuestOcrReader *m_reader = nullptr;
    bool m_busy = false;
    QString m_activeRequestId;
    QuestOcrRequestPriority m_activePriority = QuestOcrRequestPriority::Background;
    qint64 m_generationCounter = 0;
    bool m_hasQueuedRequest = false;
    QuestOcrRequest m_queuedRequest;
};
