#include "ui/game_packs_view.h"

#include <QDesktopServices>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QUrl>
#include <QVBoxLayout>

namespace
{

QFrame *panel(QWidget *parent)
{
    auto *frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("gamePacksPanel"));
    frame->setFrameShape(QFrame::StyledPanel);
    return frame;
}

QLabel *valueLabel(const QString &text, QWidget *parent)
{
    auto *label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return label;
}

void addRow(QGridLayout *layout, int row, const QString &name, QLabel *value)
{
    auto *label = new QLabel(name, value->parentWidget());
    label->setObjectName(QStringLiteral("hudSectionCaption"));
    layout->addWidget(label, row, 0, Qt::AlignTop);
    layout->addWidget(value, row, 1);
}

QString yesNo(const bool value)
{
    return value ? QStringLiteral("yes") : QStringLiteral("no");
}

QString supportMessage(const LocalizationPack::EngineLocalizationScanResult &scan)
{
    using namespace LocalizationPack;
    if (scan.support.engine == EngineKind::Unity)
    {
        return QStringLiteral("Unity detected. LiveGame will translate safe readable localization files only. Binary Unity assets are detected but not modified in this build.");
    }
    if (scan.support.engine == EngineKind::Unreal)
    {
        return QStringLiteral("Unreal detected. LiveGame supports loose .locres/.po localization files when readable and writable. Packed/encrypted archives are detected but not modified.");
    }
    if (scan.support.supportStatus == EngineSupportStatus::FullSupport)
    {
        return QStringLiteral("Native Arabic pack can be built. The game itself should display translated text after applying the pack.");
    }
    if (scan.support.supportStatus == EngineSupportStatus::PartialSupport)
    {
        return QStringLiteral("Partial native translation is possible. Some resources are unsupported or packed.");
    }
    return QStringLiteral("Native translation is not safely supported for this game in this build. No files were modified.");
}

} // namespace

GamePacksView::GamePacksView(QWidget *parent)
    : QWidget(parent)
{
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(12, 12, 12, 12);
    root->setSpacing(12);

    auto *left = panel(this);
    left->setMinimumWidth(210);
    left->setMaximumWidth(260);
    auto *leftLayout = new QVBoxLayout(left);
    leftLayout->setContentsMargins(12, 12, 12, 12);
    leftLayout->setSpacing(8);
    auto *title = new QLabel(QStringLiteral("Arabic Game Packs"), left);
    title->setObjectName(QStringLiteral("contentTitle"));
    title->setWordWrap(true);
    leftLayout->addWidget(title);
    m_folderLabel = valueLabel(QStringLiteral("No game folder selected"), left);
    leftLayout->addWidget(m_folderLabel);
    auto *selectButton = new QPushButton(QStringLiteral("Select Game Folder"), left);
    auto *detectButton = new QPushButton(QStringLiteral("Detect Running Game"), left);
    m_scanButton = new QPushButton(QStringLiteral("Scan Game"), left);
    m_advancedScanButton = new QPushButton(QStringLiteral("Advanced Engine Scan"), left);
    m_buildButton = new QPushButton(QStringLiteral("Build Arabic Pack"), left);
    m_applyButton = new QPushButton(QStringLiteral("Apply Pack"), left);
    m_restoreButton = new QPushButton(QStringLiteral("Restore Original"), left);
    m_openDiagnosticsButton = new QPushButton(QStringLiteral("Open Diagnostics Report"), left);
    for (QPushButton *button : {selectButton, detectButton, m_scanButton, m_advancedScanButton, m_buildButton, m_applyButton, m_restoreButton, m_openDiagnosticsButton})
    {
        button->setMinimumHeight(38);
        button->setCursor(Qt::PointingHandCursor);
        leftLayout->addWidget(button);
    }
    leftLayout->addStretch(1);

    auto *center = panel(this);
    auto *centerLayout = new QVBoxLayout(center);
    centerLayout->setContentsMargins(14, 14, 14, 14);
    centerLayout->setSpacing(10);
    auto *centerTitle = new QLabel(QStringLiteral("Advanced Engine Support"), center);
    centerTitle->setObjectName(QStringLiteral("contentTitle"));
    centerLayout->addWidget(centerTitle);
    auto *grid = new QGridLayout;
    grid->setColumnStretch(1, 1);
    m_engineLabel = valueLabel(QStringLiteral("Unknown"), center);
    m_confidenceLabel = valueLabel(QStringLiteral("0.00"), center);
    m_statusLabel = valueLabel(QStringLiteral("DETECTED_UNSUPPORTED"), center);
    m_canBuildLabel = valueLabel(QStringLiteral("no"), center);
    m_canApplyLabel = valueLabel(QStringLiteral("no"), center);
    m_supportedLabel = valueLabel(QStringLiteral("0"), center);
    m_unsupportedLabel = valueLabel(QStringLiteral("0"), center);
    m_binaryLabel = valueLabel(QStringLiteral("0"), center);
    m_packedLabel = valueLabel(QStringLiteral("0"), center);
    addRow(grid, 0, QStringLiteral("Engine detected"), m_engineLabel);
    addRow(grid, 1, QStringLiteral("Engine confidence"), m_confidenceLabel);
    addRow(grid, 2, QStringLiteral("Native support status"), m_statusLabel);
    addRow(grid, 3, QStringLiteral("Can build pack"), m_canBuildLabel);
    addRow(grid, 4, QStringLiteral("Can apply pack"), m_canApplyLabel);
    addRow(grid, 5, QStringLiteral("Supported localization files"), m_supportedLabel);
    addRow(grid, 6, QStringLiteral("Unsupported binary resources"), m_unsupportedLabel);
    addRow(grid, 7, QStringLiteral("Binary resources detected"), m_binaryLabel);
    addRow(grid, 8, QStringLiteral("Packed resources detected"), m_packedLabel);
    centerLayout->addLayout(grid);
    m_warningLabel = valueLabel(QStringLiteral("Unsupported game for native translation packs. LiveGame can only build native packs for games with supported recipes or safe text localization files."), center);
    m_warningLabel->setObjectName(QStringLiteral("contentSubtitle"));
    centerLayout->addWidget(m_warningLabel);

    auto *right = panel(this);
    right->setMinimumWidth(280);
    auto *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(14, 14, 14, 14);
    rightLayout->setSpacing(10);
    auto *rightTitle = new QLabel(QStringLiteral("Pack History"), right);
    rightTitle->setObjectName(QStringLiteral("contentTitle"));
    rightLayout->addWidget(rightTitle);
    m_manifestLabel = valueLabel(QStringLiteral("Latest manifest: none"), right);
    m_backupLabel = valueLabel(QStringLiteral("Backup/restore: none"), right);
    rightLayout->addWidget(m_manifestLabel);
    rightLayout->addWidget(m_backupLabel);
    m_log = new QPlainTextEdit(right);
    m_log->setReadOnly(true);
    m_log->setPlaceholderText(QStringLiteral("Scan and pack operations will appear here."));
    rightLayout->addWidget(m_log, 1);

    root->addWidget(left);
    root->addWidget(center, 1);
    root->addWidget(right);

    connect(selectButton, &QPushButton::clicked, this, &GamePacksView::selectFolder);
    connect(detectButton, &QPushButton::clicked, this, [this]() {
        appendLog(QStringLiteral("Use the running-game path from LiveGame runtime detection when available."));
        if (m_gameRoot.isEmpty())
        {
            appendLog(QStringLiteral("No running game path has been provided to this page yet."));
        }
    });
    connect(m_scanButton, &QPushButton::clicked, this, &GamePacksView::scanGame);
    connect(m_advancedScanButton, &QPushButton::clicked, this, &GamePacksView::scanGame);
    connect(m_buildButton, &QPushButton::clicked, this, &GamePacksView::buildPack);
    connect(m_applyButton, &QPushButton::clicked, this, &GamePacksView::applyPack);
    connect(m_restoreButton, &QPushButton::clicked, this, &GamePacksView::restoreOriginal);
    connect(m_openDiagnosticsButton, &QPushButton::clicked, this, &GamePacksView::openDiagnosticsReport);
    refreshSummary();
}

void GamePacksView::setApiKey(const QString &apiKey)
{
    m_service.setApiKey(apiKey);
}

void GamePacksView::setModel(const QString &model)
{
    m_service.setModel(model);
}

void GamePacksView::setDetectedGamePath(const QString &path)
{
    if (!path.trimmed().isEmpty())
    {
        m_gameRoot = QFileInfo(path).isDir() ? path : QFileInfo(path).absolutePath();
        refreshSummary();
    }
}

void GamePacksView::selectFolder()
{
    const QString selected = QFileDialog::getExistingDirectory(this, QStringLiteral("Select game folder"), m_gameRoot);
    if (selected.isEmpty())
    {
        return;
    }
    m_gameRoot = selected;
    m_scan = {};
    m_build = {};
    refreshSummary();
}

void GamePacksView::scanGame()
{
    if (m_gameRoot.trimmed().isEmpty())
    {
        appendLog(QStringLiteral("Select a game folder first."));
        return;
    }
    m_scan = m_service.scanGame(m_gameRoot);
    m_build = {};
    m_apply = {};
    m_restore = {};
    m_diagnosticsPath = m_service.writeDiagnostics(m_scan, nullptr, nullptr, nullptr);
    appendLog(QStringLiteral("Scan complete: %1, %2 supported files.")
                  .arg(LocalizationPack::engineKindLabel(m_scan.support.engine),
                       QString::number(m_scan.supportedFiles.size())));
    refreshSummary();
}

void GamePacksView::buildPack()
{
    if (m_scan.gameRoot.isEmpty())
    {
        scanGame();
    }
    if (!m_scan.support.canBuild)
    {
        appendLog(QStringLiteral("Build refused: native translation is not safely supported for this scan."));
        return;
    }
    m_build = m_service.buildArabicPack(m_scan);
    m_diagnosticsPath = m_service.writeDiagnostics(m_scan, &m_build, nullptr, nullptr);
    appendLog(m_build.success
                  ? QStringLiteral("Arabic pack built: manifest created.")
                  : QStringLiteral("Build failed: %1").arg(m_build.error));
    refreshSummary();
}

void GamePacksView::applyPack()
{
    if (!m_build.success)
    {
        appendLog(QStringLiteral("Build a pack before applying."));
        return;
    }
    const QMessageBox::StandardButton confirm = QMessageBox::question(
        this,
        QStringLiteral("Apply Arabic Pack"),
        QStringLiteral("LiveGame will create a backup first, then apply only the translated files listed in the manifest. Continue?"),
        QMessageBox::Yes | QMessageBox::No,
        QMessageBox::No);
    if (confirm != QMessageBox::Yes)
    {
        appendLog(QStringLiteral("Apply cancelled before any files were modified."));
        return;
    }
    m_apply = m_service.applyPack(m_build.manifest, m_gameRoot);
    m_diagnosticsPath = m_service.writeDiagnostics(m_scan, &m_build, &m_apply, nullptr);
    appendLog(m_apply.success
                  ? QStringLiteral("Pack applied after backup.")
                  : QStringLiteral("Apply failed: %1").arg(m_apply.errors.join(QStringLiteral("; "))));
    refreshSummary();
}

void GamePacksView::restoreOriginal()
{
    const QString recipeId = m_build.manifest.recipeId.isEmpty() ? QStringLiteral("generic_safe_text") : m_build.manifest.recipeId;
    m_restore = m_service.restoreLatest(m_gameRoot, recipeId);
    m_diagnosticsPath = m_service.writeDiagnostics(m_scan, m_build.success ? &m_build : nullptr, m_apply.success ? &m_apply : nullptr, &m_restore);
    appendLog(m_restore.success
                  ? QStringLiteral("Original files restored from backup.")
                  : QStringLiteral("Restore failed: %1").arg(m_restore.errors.join(QStringLiteral("; "))));
    refreshSummary();
}

void GamePacksView::openDiagnosticsReport()
{
    if (m_diagnosticsPath.isEmpty())
    {
        appendLog(QStringLiteral("No diagnostics report has been generated yet."));
        return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(m_diagnosticsPath).absoluteFilePath()));
}

void GamePacksView::refreshSummary()
{
    m_folderLabel->setText(m_gameRoot.isEmpty() ? QStringLiteral("No game folder selected") : m_gameRoot);
    m_engineLabel->setText(LocalizationPack::engineKindLabel(m_scan.support.engine));
    m_confidenceLabel->setText(QString::number(m_scan.support.confidence, 'f', 2));
    m_statusLabel->setText(LocalizationPack::supportStatusLabel(m_scan.support.supportStatus));
    m_canBuildLabel->setText(yesNo(m_scan.support.canBuild));
    m_canApplyLabel->setText(yesNo(m_scan.support.canApply));
    m_supportedLabel->setText(QString::number(m_scan.supportedFiles.size()));
    m_unsupportedLabel->setText(QString::number(m_scan.unsupportedFiles.size()));
    m_binaryLabel->setText(QString::number(m_scan.support.binaryAssetsDetected.size()));
    m_packedLabel->setText(QString::number(m_scan.support.packedResourcesDetected.size()));
    m_warningLabel->setText(m_scan.gameRoot.isEmpty()
                                ? QStringLiteral("Unsupported game for native translation packs. LiveGame can only build native packs for games with supported recipes or safe text localization files.")
                                : supportMessage(m_scan));
    m_manifestLabel->setText(m_build.manifestPath.isEmpty()
                                 ? QStringLiteral("Latest manifest: none")
                                 : QStringLiteral("Latest manifest: %1").arg(m_build.manifestPath));
    m_backupLabel->setText(m_apply.backupPath.isEmpty()
                               ? QStringLiteral("Backup/restore: none")
                               : QStringLiteral("Backup: %1").arg(m_apply.backupPath));
    m_buildButton->setEnabled(m_scan.support.canBuild);
    m_applyButton->setEnabled(m_build.success && m_scan.support.canApply);
    m_restoreButton->setEnabled(!m_gameRoot.isEmpty());
    m_openDiagnosticsButton->setEnabled(!m_diagnosticsPath.isEmpty());
}

void GamePacksView::appendLog(const QString &line)
{
    m_log->appendPlainText(QStringLiteral("%1  %2")
                               .arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), line));
}
