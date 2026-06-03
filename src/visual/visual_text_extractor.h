#pragma once

#include <QObject>
#include <QDateTime>

#include "visual/visual_region.h"

struct VisualTextExtractionOptions
{
    QString model;
    int timeoutMs = 18000;
    bool highDetail = true;
};
Q_DECLARE_METATYPE(VisualTextExtractionOptions)

struct VisualTextExtractionRequest
{
    QString requestId;
    VisualRegionCrop crop;
    VisualTextExtractionOptions options;
};
Q_DECLARE_METATYPE(VisualTextExtractionRequest)

struct VisualTextExtractionResult
{
    QString requestId;
    VisualRegionCrop crop;
    bool hasText = false;
    QString rawText;
    QString speakerName;
    QString sourceLanguage;
    VisualTextType textType = VisualTextType::Unknown;
    double confidence = 0.0;
    bool shouldTranslate = false;
    QString failureReason;
    QString rawResponse;
    QDateTime completedAt;
};
Q_DECLARE_METATYPE(VisualTextExtractionResult)

class IVisualTextExtractor : public QObject
{
    Q_OBJECT

public:
    explicit IVisualTextExtractor(QObject *parent = nullptr) : QObject(parent) {}
    ~IVisualTextExtractor() override = default;

public slots:
    virtual void setApiKey(const QString &apiKey) = 0;
    virtual void extractText(const VisualTextExtractionRequest &request) = 0;

signals:
    void extractionReady(const VisualTextExtractionResult &result);
};

