#pragma once

#include <QDialog>

#include "context/game_story_brief_client.h"

class QLabel;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QWidget;
class GameStoryBriefService;

class GameStoryBriefDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit GameStoryBriefDialog(GameStoryBriefService *service, QWidget *parent = nullptr);

    void openForGame(const QString &gameId, const QString &gameTitle);

private slots:
    void handleBriefReady(const GameStoryBriefResult &result);
    void retryCurrentGame();

private:
    void buildUi();
    void showLoadingState();
    void showSuccessState(const QString &briefText);
    void showFailureState(const GameStoryBriefResult &result);
    QString userFacingErrorText(const GameStoryBriefResult &result) const;
    void presentWindow();
    bool matchesCurrentGame(const QString &gameId, const QString &gameTitle) const;

    GameStoryBriefService *m_service = nullptr;
    QString m_currentRequestId;
    QString m_currentGameId;
    QString m_currentGameTitle;

    QLabel *m_titleLabel = nullptr;
    QLabel *m_subtitleLabel = nullptr;
    QStackedWidget *m_stateStack = nullptr;
    QWidget *m_loadingPage = nullptr;
    QWidget *m_contentPage = nullptr;
    QWidget *m_errorPage = nullptr;
    QLabel *m_loadingLabel = nullptr;
    QProgressBar *m_loadingProgress = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QLabel *m_errorLabel = nullptr;
    QPushButton *m_retryButton = nullptr;
    QPushButton *m_closeButton = nullptr;
};
