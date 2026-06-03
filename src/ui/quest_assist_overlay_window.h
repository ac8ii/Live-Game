#pragma once

#include <QRect>
#include <QWidget>

#include "ui/quest_assist_card_state.h"

class QLabel;
class QFrame;

class QuestAssistOverlayWindow final : public QWidget
{
public:
    explicit QuestAssistOverlayWindow(QWidget *parent = nullptr);

    void setTargetWindow(quintptr hwnd, const QRect &rect);
    void setSubtitleOverlayActive(bool active);
    void showQuestCard(const QuestAssistCardState &state);
    void hideQuestCard(bool logHide = true);
    void setLoadingState(const QString &statusText,
                         const QString &requestId = QString(),
                         const QString &missionHash = QString());
    void setNoMissionState(const QString &statusText,
                           const QString &requestId = QString(),
                           const QString &missionHash = QString());
    void reposition();
    bool isQuestCardVisible() const;

protected:
    void showEvent(QShowEvent *event) override;

private:
    void buildUi();
    void applyNoFocusWindowStyles();
    void updateCardContent(const QuestAssistCardState &state);

    QFrame *m_card = nullptr;
    QFrame *m_accentRule = nullptr;
    QLabel *m_headerLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_titleCaptionLabel = nullptr;
    QLabel *m_titleValueLabel = nullptr;
    QLabel *m_objectiveCaptionLabel = nullptr;
    QLabel *m_objectiveValueLabel = nullptr;
    QLabel *m_nextStepCaptionLabel = nullptr;
    QLabel *m_nextStepValueLabel = nullptr;
    QLabel *m_destinationCaptionLabel = nullptr;
    QLabel *m_destinationValueLabel = nullptr;
    QLabel *m_hintCaptionLabel = nullptr;
    QLabel *m_hintValueLabel = nullptr;
    QLabel *m_originalCaptionLabel = nullptr;
    QLabel *m_originalValueLabel = nullptr;
    quintptr m_targetWindowHandle = 0;
    QRect m_targetWindowRect;
    QuestAssistCardState m_state;
    bool m_noFocusFlagsApplied = false;
    bool m_subtitleOverlayActive = false;
};
