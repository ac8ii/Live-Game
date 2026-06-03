#pragma once

#include <QDateTime>
#include <QMetaType>
#include <QRect>
#include <QString>

struct GameDetectionResult
{
    quint32 processId = 0;
    QString processName;
    QString executablePath;
    QString windowTitle;
    QString normalizedSignature;
    QString rejectionReason;
    double confidence = 0.0;
    QDateTime detectedAt;
    qint64 processCreationTimeMs = 0;
    quintptr windowHandle = 0;
    QRect windowRect;
    bool visible = false;
    bool fullscreenLike = false;
    bool rejected = false;

    bool isValid() const;
};
Q_DECLARE_METATYPE(GameDetectionResult)

class GameDetector final
{
public:
    GameDetectionResult detectForegroundGame();
    void reset();

private:
    GameDetectionResult m_cachedResult;
    quintptr m_cachedWindowHandle = 0;
    qint64 m_lastQueryMs = 0;
    static constexpr qint64 MinimumQueryIntervalMs = 1200;
};
