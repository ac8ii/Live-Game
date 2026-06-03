#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QImage>
#include <QList>
#include <QMetaType>
#include <QRect>
#include <QString>
#include <QStringList>

#include "core/openai_model_config.h"

struct UiGuideCaptureRequest
{
    QString requestId;
    QString gameId;
    QString gameTitle;
    quintptr windowHandle = 0;
    QRect windowRect;
    QString targetExecutablePath;
    qint64 enqueuedAtMs = 0;
};
Q_DECLARE_METATYPE(UiGuideCaptureRequest)

struct UiGuideCaptureResult
{
    QString requestId;
    QString gameId;
    QString gameTitle;
    bool success = false;
    QImage image;
    QByteArray imagePng;
    QString imageHash;
    QString visualFingerprint;
    QString backend;
    QString failureReason;
    bool trusted = false;
    QRect captureRect;
    QDateTime capturedAt;
};
Q_DECLARE_METATYPE(UiGuideCaptureResult)

struct UiGuideAnalysisRequest
{
    QString requestId;
    QString gameId;
    QString gameTitle;
    QByteArray screenshotPng;
    QString screenshotHash;
    QString visualFingerprint;
    QString model = desiredOpenAiTextModel();
    int timeoutMs = 18000;
};
Q_DECLARE_METATYPE(UiGuideAnalysisRequest)

struct UiGuidePresentationElement
{
    QString originalTerm;
    QString arabicExplanation;
    QString visibleValue;
    QString gameplaySignificance;
};
Q_DECLARE_METATYPE(UiGuidePresentationElement)

struct UiGuidePresentationAction
{
    QString actionLabelOriginal;
    QString arabicMeaning;
    QString effectNote;
};
Q_DECLARE_METATYPE(UiGuidePresentationAction)

struct UiGuidePresentationModel
{
    QString screenTitle;
    QString screenType;
    QString shortSummary;
    QString whatThisScreenShows;
    QString highlightedSubject;
    QList<UiGuidePresentationElement> importantElements;
    QList<UiGuidePresentationAction> visibleActions;
    QString practicalNote;
    QString confidenceNote;
};
Q_DECLARE_METATYPE(UiGuidePresentationModel)

struct UiGuideAnalysisResult
{
    QString requestId;
    QString gameId;
    QString gameTitle;
    bool success = false;
    bool timedOut = false;
    QString error;
    QString rawModelText;
    UiGuidePresentationModel presentation;
    QDateTime completedAt;
};
Q_DECLARE_METATYPE(UiGuideAnalysisResult)
