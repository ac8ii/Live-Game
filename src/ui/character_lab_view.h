#pragma once

#include "character_intelligence/uid_account_builder/uid_account_builder_service.h"

#include <QWidget>

#include <optional>

class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPlainTextEdit;
class QPushButton;

class CharacterLabView final : public QWidget
{
    Q_OBJECT

public:
    explicit CharacterLabView(QWidget *parent = nullptr);

private:
    void buildUi();
    void connectService();
    void updateContextCard(const CharacterIntelligence::DetectedGameContext &context);
    void updateResolveState(bool active);
    void showResolveResult(const CharacterIntelligence::AccountResolveResult &result);
    void showAccount(const CharacterIntelligence::ResolvedGameAccount &account);
    void clearAccountUi();
    void populateCharacters(const CharacterIntelligence::ResolvedGameAccount &account);
    void showSelectedCharacter(const CharacterIntelligence::ResolvedAccountCharacter &character);
    void showEvaluation(const CharacterIntelligence::CharacterBuildEvaluation &evaluation);
    void requestResolve();
    void setPanelText(QPlainTextEdit *panel, const QStringList &lines);

    CharacterIntelligence::UidAccountBuilderService m_service;
    std::optional<CharacterIntelligence::ResolvedGameAccount> m_account;
    std::optional<CharacterIntelligence::ResolvedAccountCharacter> m_selectedCharacter;

    QWidget *m_uidCard = nullptr;
    QWidget *m_accountCard = nullptr;
    QWidget *m_charactersCard = nullptr;
    QWidget *m_commandCard = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_contextTitleLabel = nullptr;
    QLabel *m_contextDetailLabel = nullptr;
    QLabel *m_uidMessageLabel = nullptr;
    QLabel *m_accountTitleLabel = nullptr;
    QLabel *m_accountDetailLabel = nullptr;
    QLabel *m_accountWarningLabel = nullptr;
    QLabel *m_selectedTitleLabel = nullptr;
    QLabel *m_selectedMetaLabel = nullptr;
    QLabel *m_scoreLabel = nullptr;
    QLabel *m_readinessLabel = nullptr;
    QLabel *m_mainIssueLabel = nullptr;
    QLabel *m_nextActionLabel = nullptr;
    QLineEdit *m_uidInput = nullptr;
    QPushButton *m_resolveButton = nullptr;
    QPushButton *m_evaluateButton = nullptr;
    QListWidget *m_characterList = nullptr;
    QPlainTextEdit *m_currentStatsPanel = nullptr;
    QPlainTextEdit *m_currentEquipmentPanel = nullptr;
    QPlainTextEdit *m_recommendedBuildPanel = nullptr;
    QPlainTextEdit *m_statPrioritiesPanel = nullptr;
    QPlainTextEdit *m_upgradePanel = nullptr;
    QPlainTextEdit *m_teamPanel = nullptr;
};
