#pragma once

#include <QObject>
#include <QUrl>

#include "core/types.h"
#include "streaming/AudioFrameNormalizer.hpp"
#include "streaming/OpenAIRealtimeTranscriptionClient.hpp"
#include "streaming/StreamingArabicTranslationScheduler.hpp"
#include "streaming/StreamingOverlaySubtitleModel.hpp"
#include "streaming/StreamingTranscriptAuthority.hpp"
#include "streaming/StreamingTransport.hpp"
#include "streaming/StreamingTypes.hpp"

class LiveStreamingEngine final : public QObject
{
    Q_OBJECT

public:
    explicit LiveStreamingEngine(QObject *parent = nullptr);

    static bool streamingTransportAvailable();
    static QString streamingTransportBackendName();
    StreamingDiagnostics diagnostics() const;
    bool enabled() const;

public slots:
    void configure(const OpenAIRealtimeTranscriptionConfig &config);
    void configureTranslation(const StreamingTranslationConfig &config);
    void configureOverlay(const StreamingOverlayConfig &config);
    void setEnabled(bool enabled);
    void acceptAudioChunk(const AudioChunk &chunk);
    void connectTransport(const QUrl &url);
    void disconnectTransport();

signals:
    void connected();
    void disconnected();
    void errorOccurred(StreamingErrorCode code, const QString &message);
    void providerErrorOccurred(const StreamingProviderError &error);
    void latencySample(const QString &stage, qint64 milliseconds);
    void transcriptUpdated(const StreamingTranscriptEvent &update);
    void streamingSttFinalized(const StreamingTranscriptEvent &update);
    void arabicPreviewUpdated(const StreamingArabicTranslationEvent &event);
    void arabicTranslationFinalized(const StreamingArabicTranslationEvent &event);
    void streamingOverlayLineReady(const StreamingOverlayLine &line);
    void diagnosticsChanged(const StreamingDiagnostics &diagnostics);
    void streamingTranscriptAuthorityDiagnosticsChanged(const StreamingTranscriptAuthorityDiagnostics &diagnostics);
    void streamingTranslationDiagnosticsChanged(const StreamingTranslationDiagnostics &diagnostics);
    void streamingOverlayDiagnosticsChanged(const StreamingOverlayDiagnostics &diagnostics);

private slots:
    void onTransportDiagnosticsChanged(const StreamingDiagnostics &diagnostics);
    void onClientError(StreamingErrorCode code, const QString &message);
    void onTranscriptUpdated(const StreamingTranscriptEvent &event);
    void onStreamingSttFinalized(const StreamingTranscriptEvent &event);

private:
    void emitDiagnostics();
    StreamingTranscriptEvent enrichTranscriptEvent(StreamingTranscriptEvent event);

    OpenAIRealtimeTranscriptionClient *m_client = nullptr;
    StreamingTranscriptAuthority *m_transcriptAuthority = nullptr;
    StreamingArabicTranslationScheduler *m_translationScheduler = nullptr;
    StreamingOverlaySubtitleModel *m_overlayModel = nullptr;
    AudioFrameNormalizer m_normalizer;
    StreamingDiagnostics m_diagnostics;
    OpenAIRealtimeTranscriptionConfig m_config;
    StreamingTranslationConfig m_translationConfig;
    StreamingOverlayConfig m_overlayConfig;
    QString m_pipelineSessionId;
    bool m_enabled = false;
    bool m_acceptingAudio = false;
};
