#pragma once

#include <QString>
#include <QWidget>

#include "context/guide_types.h"

class QResizeEvent;

class UiGuideView final : public QWidget
{
    Q_OBJECT

public:
    explicit UiGuideView(QWidget *parent = nullptr);
    ~UiGuideView() override;

public slots:
    void openTopic(const QString &topicId);
    void setCaptureLoading(const QString &message = QString());
    void setCaptureResult(const UiGuideCaptureResult &result);
    void setAnalysisLoading(const QString &message = QString());
    void setAnalysisResult(const UiGuideAnalysisResult &result);
    void setInteractionPerformanceMode(bool enabled);
    void reset();

protected:
    void resizeEvent(QResizeEvent *event) override;

signals:
    void refreshRequested();

private:
    class Private;
    Private *d = nullptr;
};
