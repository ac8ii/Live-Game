#pragma once

#include "core/dialogue_display_commit_gate.h"

#include <QString>

class OverlayHost;

struct OverlaySubtitleShadowObserverResult
{
    bool observed = false;
    bool copied = false;
    bool delivered = false;
    bool droppedBecauseDisabled = false;
    bool sourceUnchanged = true;
    bool deliveryFailed = false;
};

class ICommittedSubtitleShadowObserver
{
public:
    virtual ~ICommittedSubtitleShadowObserver() = default;

    virtual OverlaySubtitleShadowObserverResult observeCommittedSubtitleCandidate(
        const DialogueDisplayCandidate &candidate) = 0;
};

class OverlaySubtitleShadowObserver final : public ICommittedSubtitleShadowObserver
{
public:
    void setDiagnosticShadowModeEnabled(bool enabled);
    bool diagnosticShadowModeEnabled() const;

    void setDeliveryTarget(OverlayHost *host, QString widgetId);
    void clearDeliveryTarget();

    OverlaySubtitleShadowObserverResult observeCommittedSubtitleCandidate(
        const DialogueDisplayCandidate &candidate) override;

    int observedCount() const;
    int copiedCount() const;
    int deliveredCount() const;
    int droppedBecauseDisabledCount() const;
    int deliveryFailureCount() const;
    bool sourceMutationDetected() const;
    int publisherForwardCount() const;
    bool rewiredCommitGate() const;
    QString lastObservedUtteranceId() const;
    int lastObservedRevision() const;
    QString lastObservedPatchKind() const;
    QString lastDeliveredText() const;

private:
    static QString candidateSignature(const DialogueDisplayCandidate &candidate);

    bool m_enabled = false;
    OverlayHost *m_host = nullptr;
    QString m_widgetId;
    int m_observedCount = 0;
    int m_copiedCount = 0;
    int m_deliveredCount = 0;
    int m_droppedBecauseDisabledCount = 0;
    int m_deliveryFailureCount = 0;
    bool m_sourceMutationDetected = false;
    int m_publisherForwardCount = 0;
    bool m_rewiredCommitGate = false;
    QString m_lastObservedUtteranceId;
    int m_lastObservedRevision = 0;
    QString m_lastObservedPatchKind;
    QString m_lastDeliveredText;
};
