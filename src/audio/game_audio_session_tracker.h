#pragma once

#include <QString>
#include <QVector>

struct GameAudioSessionInfo
{
    quint32 processId = 0;
    QString executablePath;
    QString sessionIdentifier;
    QString sessionInstanceIdentifier;
    bool active = false;
    bool systemSounds = false;
    bool disconnected = false;
    QString disconnectReason;
};

struct GameAudioSessionEvent
{
    QString marker;
    quint32 processId = 0;
    QString executablePath;
    QString detail;
};

struct GameAudioSessionTrackerPrivate;

class GameAudioSessionTracker final
{
public:
    GameAudioSessionTracker();
    ~GameAudioSessionTracker();

    bool start(QString *errorMessage = nullptr);
    bool refresh(QString *errorMessage = nullptr);
    void stop();

    QVector<GameAudioSessionInfo> sessions() const;
    QVector<GameAudioSessionEvent> takeEvents();
    bool takeDeviceRefreshRequested();
    QString deviceName() const;

private:
    GameAudioSessionTrackerPrivate *d = nullptr;
};
