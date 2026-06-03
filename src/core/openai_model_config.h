#pragma once

#include <QString>
#include <QStringList>

struct OpenAiTextModelResolution
{
    QString desiredModel;
    QString availableModelUsed;
    bool desiredAvailable = false;
    bool fallbackUsed = false;
    QString fallbackReason;
    QString failureReason;
    QStringList availableModels;
};

QString desiredOpenAiTextModel();
QString openAiTranscriptionModel();
QStringList approvedOpenAiTextFallbackModels();
OpenAiTextModelResolution resolveOpenAiTextModel(const QStringList &availableModels,
                                                 bool approvedFallbackMode);
void setResolvedOpenAiTextModel(const OpenAiTextModelResolution &resolution);
OpenAiTextModelResolution currentOpenAiTextModelResolution();
QString activeOpenAiTextModelOrDesired();
bool activeOpenAiTextModelAvailable();
QString modelRouteLogLine(const QString &component,
                          const QString &endpoint,
                          const QString &exceptionReason = QString());
