#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include "streaming/StreamingTypes.hpp"

struct StreamingOverlayConfig
{
    bool enabled = false;
    QString pipelineMode = QStringLiteral("LegacyBatch");
    QString pipelineSessionId;
    int minPreviewDwellMs = 800;
    int minFinalDwellMs = 1500;
    int maxFinalDwellMs = 4200;
    bool replacePreviewWithFinal = true;
};
Q_DECLARE_METATYPE(StreamingOverlayConfig)

class StreamingOverlaySubtitleModel final : public QObject
{
    Q_OBJECT

public:
    explicit StreamingOverlaySubtitleModel(QObject *parent = nullptr);

    StreamingOverlayDiagnostics diagnostics() const;

public slots:
    void configure(const StreamingOverlayConfig &config);
    void setEnabled(bool enabled);
    void reset();
    void onArabicTranslationEvent(const StreamingArabicTranslationEvent &event);

signals:
    void streamingOverlayLineReady(const StreamingOverlayLine &line);
    void streamingOverlayDiagnosticsChanged(const StreamingOverlayDiagnostics &diagnostics);

private:
    struct ItemState
    {
        int activeRevision = 0;
        bool finalPublished = false;
        QString currentText;
    };

    bool activeForEvent(const StreamingArabicTranslationEvent &event, QString *reason) const;
    bool usefulArabicText(const QString &text) const;
    void recordStaleDrop(const QString &itemId, int eventRevision, int activeRevision, const QString &reason);
    void emitDiagnostics();
    static qint64 nowMs();
    static qint64 sessionNumericId(const QString &sessionId);

    StreamingOverlayConfig m_config;
    StreamingOverlayDiagnostics m_diagnostics;
    QHash<QString, ItemState> m_items;
    bool m_enabled = false;
};
