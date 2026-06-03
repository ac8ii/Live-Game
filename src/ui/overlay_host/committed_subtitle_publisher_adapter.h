#pragma once

#include "core/dialogue_display_commit_gate.h"

class CommittedSubtitlePublisherAdapter final : public CommittedSubtitlePublisher
{
public:
    explicit CommittedSubtitlePublisherAdapter(CommittedSubtitlePublisher *target = nullptr);

    void setTarget(CommittedSubtitlePublisher *target);
    CommittedSubtitlePublisher *target() const;

    void publishCommittedSubtitle(const DialogueDisplayCandidate &candidate) override;

    int forwardCount() const;
    int mutationCount() const;

private:
    static QString candidateSignature(const DialogueDisplayCandidate &candidate);

    CommittedSubtitlePublisher *m_target = nullptr;
    int m_forwardCount = 0;
    int m_mutationCount = 0;
};

