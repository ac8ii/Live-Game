#include "core/openai_model_config.h"

#include <QMutex>
#include <QMutexLocker>

namespace
{

QMutex &resolutionMutex()
{
    static QMutex mutex;
    return mutex;
}

OpenAiTextModelResolution &storedResolution()
{
    static OpenAiTextModelResolution resolution;
    return resolution;
}

QStringList normalizedModelList(QStringList models)
{
    for (QString &model : models)
    {
        model = model.trimmed();
    }
    models.removeAll(QString());
    models.removeDuplicates();
    return models;
}

} // namespace

QString desiredOpenAiTextModel()
{
    return QStringLiteral("gpt-5.5");
}

QString openAiTranscriptionModel()
{
    return QStringLiteral("gpt-4o-mini-transcribe");
}

QStringList approvedOpenAiTextFallbackModels()
{
    return {QStringLiteral("gpt-5.2-pro"), QStringLiteral("gpt-5.2")};
}

OpenAiTextModelResolution resolveOpenAiTextModel(const QStringList &availableModels,
                                                 const bool approvedFallbackMode)
{
    OpenAiTextModelResolution resolution;
    resolution.desiredModel = desiredOpenAiTextModel();
    resolution.availableModels = normalizedModelList(availableModels);

    const auto containsModel = [&resolution](const QString &model) {
        return resolution.availableModels.contains(model, Qt::CaseInsensitive);
    };

    if (containsModel(resolution.desiredModel))
    {
        resolution.availableModelUsed = resolution.desiredModel;
        resolution.desiredAvailable = true;
        resolution.fallbackUsed = false;
        resolution.fallbackReason = QStringLiteral("none");
        return resolution;
    }

    if (!approvedFallbackMode)
    {
        resolution.failureReason =
            QStringLiteral("desired_model_unavailable_and_fallback_not_approved");
        resolution.fallbackReason = QStringLiteral("fallback_not_approved");
        return resolution;
    }

    for (const QString &fallback : approvedOpenAiTextFallbackModels())
    {
        if (containsModel(fallback))
        {
            resolution.availableModelUsed = fallback;
            resolution.fallbackUsed = true;
            resolution.fallbackReason =
                QStringLiteral("desired_model_unavailable_explicit_fallback_approved");
            return resolution;
        }
    }

    resolution.failureReason =
        QStringLiteral("no_approved_text_model_available");
    resolution.fallbackReason = QStringLiteral("approved_fallback_models_unavailable");
    return resolution;
}

void setResolvedOpenAiTextModel(const OpenAiTextModelResolution &resolution)
{
    QMutexLocker locker(&resolutionMutex());
    storedResolution() = resolution;
}

OpenAiTextModelResolution currentOpenAiTextModelResolution()
{
    QMutexLocker locker(&resolutionMutex());
    OpenAiTextModelResolution resolution = storedResolution();
    if (resolution.desiredModel.trimmed().isEmpty())
    {
        resolution.desiredModel = desiredOpenAiTextModel();
        resolution.fallbackReason = QStringLiteral("not_resolved");
    }
    return resolution;
}

QString activeOpenAiTextModelOrDesired()
{
    const OpenAiTextModelResolution resolution = currentOpenAiTextModelResolution();
    return resolution.availableModelUsed.trimmed().isEmpty()
        ? desiredOpenAiTextModel()
        : resolution.availableModelUsed.trimmed();
}

bool activeOpenAiTextModelAvailable()
{
    return !currentOpenAiTextModelResolution().availableModelUsed.trimmed().isEmpty();
}

QString modelRouteLogLine(const QString &component,
                          const QString &endpoint,
                          const QString &exceptionReason)
{
    const OpenAiTextModelResolution resolution = currentOpenAiTextModelResolution();
    return QStringLiteral("[GPT55_MODEL_ROUTE] component=%1 desiredModel=%2 availableModelUsed=%3 fallbackUsed=%4 fallbackReason=%5 endpoint=%6 exceptionReason=%7")
        .arg(component.trimmed(),
             resolution.desiredModel.trimmed().isEmpty() ? desiredOpenAiTextModel() : resolution.desiredModel.trimmed(),
             resolution.availableModelUsed.trimmed().isEmpty() ? QStringLiteral("none") : resolution.availableModelUsed.trimmed(),
             resolution.fallbackUsed ? QStringLiteral("true") : QStringLiteral("false"),
             resolution.fallbackReason.trimmed().isEmpty() ? QStringLiteral("none") : resolution.fallbackReason.trimmed(),
             endpoint.trimmed(),
             exceptionReason.trimmed().isEmpty() ? QStringLiteral("none") : exceptionReason.trimmed());
}
