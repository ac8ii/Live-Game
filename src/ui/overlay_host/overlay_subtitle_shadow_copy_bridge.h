#pragma once

#include "core/dialogue_display_commit_gate.h"
#include "ui/overlay_host/overlay_subtitle_widget_shell.h"

class OverlaySubtitleShadowCopyBridge final
{
public:
    OverlayStagedCommittedSubtitleCopy createShadowCopy(const DialogueDisplayCandidate &candidate);

    int shadowCopyCreatedCount() const;
    int runtimePublisherForwardCount() const;
    bool rewiredCommitGate() const;
    bool sourceMutationDetected() const;

private:
    static QString candidateSignature(const DialogueDisplayCandidate &candidate);

    int m_shadowCopyCreatedCount = 0;
    int m_runtimePublisherForwardCount = 0;
    bool m_rewiredCommitGate = false;
    bool m_sourceMutationDetected = false;
};
