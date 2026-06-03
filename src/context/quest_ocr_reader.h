#pragma once

#include <QMetaType>
#include <QImage>
#include <QObject>
#include <QRect>
#include <QString>

#include "context/quest_objective_extractor.h"

class QImage;

struct CapturedQuestFrame
{
    QImage image;
    QRect contentRect;
    QString backend;
    QString sourceMethod;
    QString failureReason;
    bool trusted = false;
    bool fallback = false;
};

struct QuestOcrRequest
{
    QString requestId;
    QString gameId;
    QString gameTitle;
    quintptr windowHandle = 0;
    QRect windowRect;
    QString targetExecutablePath;
    qint64 generation = 0;
    QuestOcrScanPurpose purpose = QuestOcrScanPurpose::InitialSemanticCapture;
    QuestOcrRequestPriority priority = QuestOcrRequestPriority::UserInitiated;
    qint64 enqueuedAtMs = 0;
    qint64 dispatchedAtMs = 0;
    qint64 queueWaitMs = 0;
    QString previousVisualFingerprint;
};
Q_DECLARE_METATYPE(QuestOcrRequest)
Q_DECLARE_METATYPE(QuestOcrEvidence)
Q_DECLARE_METATYPE(QuestOcrRequestPriority)
Q_DECLARE_METATYPE(QuestOcrLifecycleState)

class QuestOcrReader final : public QObject
{
    Q_OBJECT

public:
    explicit QuestOcrReader(QObject *parent = nullptr);
    ~QuestOcrReader() override;

public slots:
    void scan(const QuestOcrRequest &request);

signals:
    void evidenceReady(const QuestOcrEvidence &evidence);

private:
    quintptr resolveTargetWindow(const QuestOcrRequest &request, QString *reason) const;
    QRect resolveClientRect(quintptr windowHandle, const QRect &fallbackWindowRect) const;
    bool isLiveTargetWindow(quintptr windowHandle, QString *reason) const;
    bool isRejectedCaptureWindow(quintptr windowHandle,
                                 const QString &targetExecutablePath,
                                 const QString &gameTitle,
                                 QString *reason) const;
    CapturedQuestFrame captureGameWindowFrame(quintptr windowHandle,
                                              const QRect &clientRect,
                                              const QString &requestId,
                                              const QString &gameId,
                                              QuestOcrRequestPriority priority) const;
    QList<QPair<QString, QImage>> prepareForOcrVariants(const QImage &image,
                                                        QuestPreprocessProfile profile) const;
    QString recognizeText(const QImage &image) const;
    QString saveDebugArtifact(const QString &requestId,
                              const QString &regionId,
                              const QString &variantId,
                              const QImage &image) const;
};
