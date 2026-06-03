#pragma once

#include <QDateTime>
#include <QHash>
#include <QJsonObject>
#include <QMap>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

namespace LocalizationPack
{

enum class EngineKind
{
    Unknown,
    Generic,
    Unity,
    Unreal
};

enum class EngineSupportStatus
{
    FullSupport,
    PartialSupport,
    DetectedUnsupported,
    Blocked
};

enum class RiskLevel
{
    SafeText,
    GameSpecificSupported,
    ReviewRequired,
    UnsupportedBinary,
    OnlineProtectedGame,
    Blocked
};

enum class LocalizationEntryType
{
    MenuLabel,
    Button,
    Quest,
    Dialogue,
    Item,
    Tooltip,
    System,
    Unknown
};

struct GameTranslationRecipe
{
    QString recipeId;
    QString gameName;
    QStringList supportedGameExecutables;
    QStringList supportedEngines;
    QStringList supportedVersions;
    QStringList folderIndicators;
    QStringList localizationFileRules;
    QStringList excludedPaths;
    QString applyStrategy;
    QString restoreStrategy;
    RiskLevel riskLevel = RiskLevel::ReviewRequired;
    QString notes;
    bool requiresManualConfirmation = true;
};

struct LocalizationEntry
{
    QString stableId;
    QString keyPath;
    QString sourceText;
    QString translatedText;
    QString context;
    LocalizationEntryType entryType = LocalizationEntryType::Unknown;
    bool shouldTranslate = true;
    QString skipReason;
    QStringList placeholders;
};

struct LocalizationDocument
{
    QString sourceFilePath;
    QString relativePath;
    QString format;
    QString encoding = QStringLiteral("utf-8");
    QString newlineStyle = QStringLiteral("\n");
    QVector<LocalizationEntry> entries;
    QString originalChecksum;
    QString adapterName;
    QString recipeId;
    QJsonObject adapterState;
};

struct ValidationResult
{
    bool success = false;
    QStringList errors;
    QStringList warnings;
};

struct WriteResult
{
    bool success = false;
    QString outputPath;
    QString checksum;
    QString error;
};

struct EngineSupportReport
{
    EngineKind engine = EngineKind::Unknown;
    double confidence = 0.0;
    QStringList supportedPaths;
    QStringList unsupportedPaths;
    QStringList binaryAssetsDetected;
    QStringList packedResourcesDetected;
    bool looseLocalizationDetected = false;
    bool packedLocalizationDetected = false;
    bool canBuild = false;
    bool canApply = false;
    EngineSupportStatus supportStatus = EngineSupportStatus::DetectedUnsupported;
    QStringList warnings;
    QString requiredRecipeId;
};

struct EngineLocalizationScanResult
{
    QString gameRoot;
    EngineSupportReport support;
    QVector<LocalizationDocument> documents;
    QStringList supportedFiles;
    QStringList unsupportedFiles;
    QStringList skippedFiles;
    QStringList warnings;
};

struct ApplyPlan
{
    QStringList filesToReplace;
    QStringList filesToAdd;
    QStringList filesToBackup;
    RiskLevel riskLevel = RiskLevel::ReviewRequired;
    bool requiresUserConfirmation = true;
    QString reason;
    QString blockedReason;
};

struct TranslationPackManifest
{
    QString recipeId;
    QString gameName;
    EngineKind detectedEngine = EngineKind::Unknown;
    QString gamePathHash;
    QString targetLanguage = QStringLiteral("Arabic");
    QString sourceLanguage = QStringLiteral("English");
    QDateTime createdAt;
    QStringList sourceFiles;
    QStringList translatedFiles;
    QMap<QString, QString> originalChecksums;
    QMap<QString, QString> translatedChecksums;
    QMap<QString, QString> adapterPerFile;
    QStringList skippedFiles;
    QStringList failedEntries;
    QStringList warnings;
    QString applyStatus = QStringLiteral("not_applied");
    QString backupPath;
    QString restoreStatus = QStringLiteral("not_restored");
    QString engineAdapterName;
    EngineSupportStatus engineSupportStatus = EngineSupportStatus::DetectedUnsupported;
    QString applyStrategy;
    QStringList addedFiles;
    QStringList replacedFiles;
    QStringList unsupportedEngineFiles;
    QStringList binaryFilesDetected;
    QStringList packedFilesDetected;
    QString cultureCode = QStringLiteral("ar");
    QMap<QString, QString> adapterVersions;
    QString translationProvider = QStringLiteral("None");
    bool translationProviderConfigured = false;
    QString lastTranslationRequestStatus = QStringLiteral("not attempted");
    QString lastProviderError;
    QString lastModelUsed;
    QString packRootPath;
    QString manifestPath;
};

struct PackBuildResult
{
    bool success = false;
    QString packRootPath;
    QString manifestPath;
    TranslationPackManifest manifest;
    QStringList warnings;
    QString error;
    QString translationProvider = QStringLiteral("None");
    bool translationProviderConfigured = false;
    QString lastTranslationRequestStatus = QStringLiteral("not attempted");
    QString lastProviderError;
    QString lastModelUsed;
};

struct ApplyResult
{
    bool success = false;
    QString backupPath;
    QStringList appliedFiles;
    QStringList errors;
};

struct RestoreResult
{
    bool success = false;
    QStringList restoredFiles;
    QStringList errors;
};

QString engineKindLabel(EngineKind engine);
QString supportStatusLabel(EngineSupportStatus status);
QString riskLevelLabel(RiskLevel risk);
QString checksumForFile(const QString &path);
QString relativePathForRoot(const QString &root, const QString &path);
QString appDataPackRoot();
QString appDataBackupRoot();

class LocalizationStringFilter
{
public:
    static QStringList placeholders(const QString &text);
    static bool shouldTranslate(const QString &text, QString *skipReason = nullptr);
    static bool placeholdersPreserved(const QString &source, const QString &translation, QStringList *missing = nullptr);
};

class ArabicGameGlossary
{
public:
    static QString version();
    static QHash<QString, QString> entries();
    static QString translateIfKnown(const QString &source);
};

class ILocalizationFormatAdapter
{
public:
    virtual ~ILocalizationFormatAdapter() = default;
    virtual QString formatName() const = 0;
    virtual bool canRead(const QString &path) const = 0;
    virtual bool isSafeToApply() const = 0;
    virtual LocalizationDocument read(const QString &path, const QString &root, const QString &recipeId) const = 0;
    virtual WriteResult writeTranslated(const LocalizationDocument &document, const QString &outputPath) const = 0;
    virtual ValidationResult validate(const LocalizationDocument &document) const = 0;
};

class JsonLocalizationAdapter final : public ILocalizationFormatAdapter
{
public:
    QString formatName() const override;
    bool canRead(const QString &path) const override;
    bool isSafeToApply() const override;
    LocalizationDocument read(const QString &path, const QString &root, const QString &recipeId) const override;
    WriteResult writeTranslated(const LocalizationDocument &document, const QString &outputPath) const override;
    ValidationResult validate(const LocalizationDocument &document) const override;
};

class CsvLocalizationAdapter final : public ILocalizationFormatAdapter
{
public:
    QString formatName() const override;
    bool canRead(const QString &path) const override;
    bool isSafeToApply() const override;
    LocalizationDocument read(const QString &path, const QString &root, const QString &recipeId) const override;
    WriteResult writeTranslated(const LocalizationDocument &document, const QString &outputPath) const override;
    ValidationResult validate(const LocalizationDocument &document) const override;
};

class IniLocalizationAdapter final : public ILocalizationFormatAdapter
{
public:
    QString formatName() const override;
    bool canRead(const QString &path) const override;
    bool isSafeToApply() const override;
    LocalizationDocument read(const QString &path, const QString &root, const QString &recipeId) const override;
    WriteResult writeTranslated(const LocalizationDocument &document, const QString &outputPath) const override;
    ValidationResult validate(const LocalizationDocument &document) const override;
};

class PlainTextLocalizationAdapter final : public ILocalizationFormatAdapter
{
public:
    QString formatName() const override;
    bool canRead(const QString &path) const override;
    bool isSafeToApply() const override;
    LocalizationDocument read(const QString &path, const QString &root, const QString &recipeId) const override;
    WriteResult writeTranslated(const LocalizationDocument &document, const QString &outputPath) const override;
    ValidationResult validate(const LocalizationDocument &document) const override;
};

class PoLocalizationAdapter final : public ILocalizationFormatAdapter
{
public:
    QString formatName() const override;
    bool canRead(const QString &path) const override;
    bool isSafeToApply() const override;
    LocalizationDocument read(const QString &path, const QString &root, const QString &recipeId) const override;
    WriteResult writeTranslated(const LocalizationDocument &document, const QString &outputPath) const override;
    ValidationResult validate(const LocalizationDocument &document) const override;
};

class UnrealLocResAdapter final : public ILocalizationFormatAdapter
{
public:
    QString formatName() const override;
    bool canRead(const QString &path) const override;
    bool isSafeToApply() const override;
    LocalizationDocument read(const QString &path, const QString &root, const QString &recipeId) const override;
    WriteResult writeTranslated(const LocalizationDocument &document, const QString &outputPath) const override;
    ValidationResult validate(const LocalizationDocument &document) const override;

    static bool writeFixtureLocRes(const QString &path, const QMap<QString, QString> &entries);
};

class GameRecipeRegistry
{
public:
    GameRecipeRegistry();
    QVector<GameTranslationRecipe> recipes() const;
    GameTranslationRecipe matchRecipe(const QString &gameRoot, EngineKind engine) const;

private:
    QVector<GameTranslationRecipe> m_recipes;
};

class GameEngineDetector
{
public:
    EngineSupportReport detect(const QString &gameRoot) const;
};

class IEngineLocalizationAdapter
{
public:
    virtual ~IEngineLocalizationAdapter() = default;
    virtual QString engineName() const = 0;
    virtual EngineSupportReport detectSupport(const QString &gameRoot) const = 0;
    virtual EngineLocalizationScanResult scanLocalization(const QString &gameRoot,
                                                          const GameTranslationRecipe &recipe) const = 0;
    virtual PackBuildResult buildTranslatedPack(const EngineLocalizationScanResult &scan,
                                                const QString &targetLanguage) const = 0;
    virtual ValidationResult validatePack(const QString &packPath) const = 0;
    virtual ApplyPlan getApplyPlan(const TranslationPackManifest &manifest, const QString &gameRoot) const = 0;
};

class UnityEngineLocalizationAdapter final : public IEngineLocalizationAdapter
{
public:
    QString engineName() const override;
    EngineSupportReport detectSupport(const QString &gameRoot) const override;
    EngineLocalizationScanResult scanLocalization(const QString &gameRoot,
                                                  const GameTranslationRecipe &recipe) const override;
    PackBuildResult buildTranslatedPack(const EngineLocalizationScanResult &scan,
                                        const QString &targetLanguage) const override;
    ValidationResult validatePack(const QString &packPath) const override;
    ApplyPlan getApplyPlan(const TranslationPackManifest &manifest, const QString &gameRoot) const override;
};

class UnrealEngineLocalizationAdapter final : public IEngineLocalizationAdapter
{
public:
    QString engineName() const override;
    EngineSupportReport detectSupport(const QString &gameRoot) const override;
    EngineLocalizationScanResult scanLocalization(const QString &gameRoot,
                                                  const GameTranslationRecipe &recipe) const override;
    PackBuildResult buildTranslatedPack(const EngineLocalizationScanResult &scan,
                                        const QString &targetLanguage) const override;
    ValidationResult validatePack(const QString &packPath) const override;
    ApplyPlan getApplyPlan(const TranslationPackManifest &manifest, const QString &gameRoot) const override;
};

class GenericEngineLocalizationAdapter final : public IEngineLocalizationAdapter
{
public:
    QString engineName() const override;
    EngineSupportReport detectSupport(const QString &gameRoot) const override;
    EngineLocalizationScanResult scanLocalization(const QString &gameRoot,
                                                  const GameTranslationRecipe &recipe) const override;
    PackBuildResult buildTranslatedPack(const EngineLocalizationScanResult &scan,
                                        const QString &targetLanguage) const override;
    ValidationResult validatePack(const QString &packPath) const override;
    ApplyPlan getApplyPlan(const TranslationPackManifest &manifest, const QString &gameRoot) const override;
};

class EngineAdapterRegistry
{
public:
    EngineAdapterRegistry();
    const IEngineLocalizationAdapter *bestAdapter(const QString &gameRoot, EngineKind detectedEngine) const;

private:
    UnityEngineLocalizationAdapter m_unity;
    UnrealEngineLocalizationAdapter m_unreal;
    GenericEngineLocalizationAdapter m_generic;
};

class LocalizationTranslationBatcher
{
public:
    struct ProviderBatchResult
    {
        bool success = false;
        QString providerName = QStringLiteral("None");
        bool providerConfigured = false;
        QString requestStatus = QStringLiteral("not attempted");
        QString errorCategory;
        QString safeErrorMessage;
        QString modelUsed;
        QMap<QString, QString> translations;
    };

    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    QString providerName() const;
    bool providerConfigured() const;
    QString modelUsed() const;
    ProviderBatchResult lastProviderResult() const;
    QVector<LocalizationDocument> translateDocuments(QVector<LocalizationDocument> documents,
                                                      QStringList *failedEntries = nullptr) const;

private:
    QString translateEntry(const LocalizationEntry &entry) const;

    QString m_apiKey;
    QString m_model;
    mutable ProviderBatchResult m_lastProviderResult;
};

class TranslationPackApplier
{
public:
    ApplyResult apply(const TranslationPackManifest &manifest, const QString &gameRoot) const;
};

class TranslationPackRestorer
{
public:
    RestoreResult restore(const QString &backupManifestPath, const QString &gameRoot) const;
};

class LocalizationPackService
{
public:
    void setApiKey(const QString &apiKey);
    void setModel(const QString &model);
    EngineLocalizationScanResult scanGame(const QString &gameRoot) const;
    PackBuildResult buildArabicPack(const EngineLocalizationScanResult &scan) const;
    ApplyResult applyPack(const TranslationPackManifest &manifest, const QString &gameRoot) const;
    RestoreResult restoreLatest(const QString &gameRoot, const QString &recipeId) const;
    QString writeDiagnostics(const EngineLocalizationScanResult &scan,
                             const PackBuildResult *build,
                             const ApplyResult *apply,
                             const RestoreResult *restore) const;

private:
    GameRecipeRegistry m_recipes;
    EngineAdapterRegistry m_engines;
    LocalizationTranslationBatcher m_batcher;
};

bool writeManifest(const TranslationPackManifest &manifest, const QString &path);
TranslationPackManifest readManifest(const QString &path, bool *ok = nullptr);

} // namespace LocalizationPack

Q_DECLARE_METATYPE(LocalizationPack::EngineKind)
Q_DECLARE_METATYPE(LocalizationPack::EngineSupportStatus)
