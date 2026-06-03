#pragma once

#include <QWidget>

#include "localization_pack/localization_pack.h"

class QLabel;
class QPlainTextEdit;
class QPushButton;

class GamePacksView final : public QWidget
{
    Q_OBJECT

public:
    explicit GamePacksView(QWidget *parent = nullptr);

public slots:
    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    void setDetectedGamePath(const QString &path);

private:
    void selectFolder();
    void scanGame();
    void buildPack();
    void applyPack();
    void restoreOriginal();
    void openDiagnosticsReport();
    void refreshSummary();
    void appendLog(const QString &line);

    LocalizationPack::LocalizationPackService m_service;
    LocalizationPack::EngineLocalizationScanResult m_scan;
    LocalizationPack::PackBuildResult m_build;
    LocalizationPack::ApplyResult m_apply;
    LocalizationPack::RestoreResult m_restore;
    QString m_gameRoot;
    QString m_diagnosticsPath;

    QLabel *m_folderLabel = nullptr;
    QLabel *m_engineLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QLabel *m_confidenceLabel = nullptr;
    QLabel *m_canBuildLabel = nullptr;
    QLabel *m_canApplyLabel = nullptr;
    QLabel *m_supportedLabel = nullptr;
    QLabel *m_unsupportedLabel = nullptr;
    QLabel *m_binaryLabel = nullptr;
    QLabel *m_packedLabel = nullptr;
    QLabel *m_manifestLabel = nullptr;
    QLabel *m_backupLabel = nullptr;
    QLabel *m_warningLabel = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QPushButton *m_scanButton = nullptr;
    QPushButton *m_advancedScanButton = nullptr;
    QPushButton *m_buildButton = nullptr;
    QPushButton *m_applyButton = nullptr;
    QPushButton *m_restoreButton = nullptr;
    QPushButton *m_openDiagnosticsButton = nullptr;
};

