#include "localization_pack/localization_pack.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QDataStream>
#include <QTextStream>

#include <algorithm>
#include <filesystem>
namespace LocalizationPack
{
namespace
{

const QByteArray kLocResMagic = QByteArray::fromHex("0E147475674A03FC4A15909DC3377F1B");

bool isMockLocalizationProviderKey(const QString &apiKey)
{
    const QString normalized = apiKey.trimmed().toLower();
    return normalized.startsWith(QStringLiteral("mock:"))
        || normalized.startsWith(QStringLiteral("fake:"))
        || normalized.startsWith(QStringLiteral("mock-fail"))
        || normalized == QStringLiteral("mock-openai")
        || normalized == QStringLiteral("fake-openai");
}

QHash<QString, QString> parseMockLocalizationMapping(const QString &apiKey)
{
    QHash<QString, QString> mapping;
    const int colon = apiKey.indexOf(QLatin1Char(':'));
    if (colon < 0)
    {
        return mapping;
    }
    const QString payload = apiKey.mid(colon + 1);
    for (const QString &pair : payload.split(QLatin1Char(';'), Qt::SkipEmptyParts))
    {
        const int eq = pair.indexOf(QLatin1Char('='));
        if (eq > 0)
        {
            mapping.insert(pair.left(eq).trimmed(), pair.mid(eq + 1).trimmed());
        }
    }
    return mapping;
}

QString mockLocalizationValueFor(const QString &source, const QHash<QString, QString> &mapping)
{
    const QString direct = mapping.value(source);
    if (!direct.isEmpty())
    {
        return direct;
    }
    if (source.compare(QStringLiteral("Shop"), Qt::CaseInsensitive) == 0)
    {
        return QString::fromUtf8(u8"المتجر");
    }
    if (source.compare(QStringLiteral("Inventory"), Qt::CaseInsensitive) == 0)
    {
        return QString::fromUtf8(u8"الجرد");
    }
    return source;
}

QString normalizedPath(QString path)
{
    return QDir::fromNativeSeparators(QDir::cleanPath(path));
}

QString normalizedRel(QString path)
{
    path = normalizedPath(path);
    while (path.startsWith(QLatin1Char('/')))
    {
        path.remove(0, 1);
    }
    return path;
}

QString lowerSuffix(const QString &path)
{
    return QFileInfo(path).suffix().toCaseFolded();
}

bool ensureParent(const QString &path)
{
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(QFileInfo(path).absolutePath().toStdWString()), error);
    return !error;
}

QByteArray readFileBytes(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    return file.readAll();
}

bool writeBytes(const QString &path, const QByteArray &bytes)
{
    if (!ensureParent(path))
    {
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
    {
        return false;
    }
    if (file.write(bytes) != bytes.size())
    {
        return false;
    }
    return file.commit();
}

QString readTextFile(const QString &path)
{
    const QByteArray bytes = readFileBytes(path);
    return QString::fromUtf8(bytes);
}

bool looksBinary(const QByteArray &bytes)
{
    if (bytes.isEmpty())
    {
        return false;
    }
    const int sample = qMin(bytes.size(), 4096);
    for (int i = 0; i < sample; ++i)
    {
        const unsigned char c = static_cast<unsigned char>(bytes.at(i));
        if (c == 0)
        {
            return true;
        }
        if (c < 0x08)
        {
            return true;
        }
    }
    return false;
}

QString detectNewline(const QByteArray &bytes)
{
    return bytes.contains("\r\n") ? QStringLiteral("\r\n") : QStringLiteral("\n");
}

QVector<const ILocalizationFormatAdapter *> textAdapters()
{
    static const JsonLocalizationAdapter json;
    static const CsvLocalizationAdapter csv;
    static const IniLocalizationAdapter ini;
    static const PoLocalizationAdapter po;
    static const PlainTextLocalizationAdapter plain;
    return {&json, &csv, &ini, &po, &plain};
}

const ILocalizationFormatAdapter *adapterForFile(const QString &path,
                                                 const QVector<const ILocalizationFormatAdapter *> &adapters)
{
    for (const ILocalizationFormatAdapter *adapter : adapters)
    {
        if (adapter != nullptr && adapter->canRead(path))
        {
            return adapter;
        }
    }
    return nullptr;
}

QString stableId(const QString &relativePath, const QString &key)
{
    return QStringLiteral("%1#%2").arg(relativePath, key);
}

LocalizationEntry makeEntry(const QString &relativePath, const QString &key, const QString &text)
{
    LocalizationEntry entry;
    entry.stableId = stableId(relativePath, key);
    entry.keyPath = key;
    entry.sourceText = text;
    entry.context = key;
    entry.placeholders = LocalizationStringFilter::placeholders(text);
    entry.shouldTranslate = LocalizationStringFilter::shouldTranslate(text, &entry.skipReason);
    return entry;
}

LocalizationDocument baseDocument(const QString &path,
                                  const QString &root,
                                  const QString &recipeId,
                                  const QString &format,
                                  const QString &adapterName)
{
    LocalizationDocument document;
    document.sourceFilePath = normalizedPath(path);
    document.relativePath = relativePathForRoot(root, path);
    document.format = format;
    document.originalChecksum = checksumForFile(path);
    document.adapterName = adapterName;
    document.recipeId = recipeId;
    const QByteArray bytes = readFileBytes(path);
    document.newlineStyle = detectNewline(bytes);
    return document;
}

void collectJsonEntries(const QJsonValue &value,
                        const QString &relativePath,
                        const QString &path,
                        QVector<LocalizationEntry> *entries)
{
    if (value.isString())
    {
        entries->append(makeEntry(relativePath, path, value.toString()));
        return;
    }
    if (value.isObject())
    {
        const QJsonObject object = value.toObject();
        for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        {
            collectJsonEntries(it.value(), relativePath, path.isEmpty() ? it.key() : path + QLatin1Char('/') + it.key(), entries);
        }
        return;
    }
    if (value.isArray())
    {
        const QJsonArray array = value.toArray();
        for (int i = 0; i < array.size(); ++i)
        {
            collectJsonEntries(array.at(i), relativePath, QStringLiteral("%1/%2").arg(path).arg(i), entries);
        }
    }
}

QJsonValue replaceJsonEntries(const QJsonValue &value,
                              const QString &relativePath,
                              const QString &path,
                              const QHash<QString, QString> &translations)
{
    if (value.isString())
    {
        const QString id = stableId(relativePath, path);
        return translations.value(id, value.toString());
    }
    if (value.isObject())
    {
        QJsonObject object = value.toObject();
        for (auto it = object.begin(); it != object.end(); ++it)
        {
            it.value() = replaceJsonEntries(it.value(), relativePath, path.isEmpty() ? it.key() : path + QLatin1Char('/') + it.key(), translations);
        }
        return object;
    }
    if (value.isArray())
    {
        QJsonArray array = value.toArray();
        for (int i = 0; i < array.size(); ++i)
        {
            array[i] = replaceJsonEntries(array.at(i), relativePath, QStringLiteral("%1/%2").arg(path).arg(i), translations);
        }
        return array;
    }
    return value;
}

QStringList splitCsvLine(const QString &line)
{
    QStringList columns;
    QString current;
    bool quoted = false;
    for (int i = 0; i < line.size(); ++i)
    {
        const QChar ch = line.at(i);
        if (ch == QLatin1Char('"'))
        {
            if (quoted && i + 1 < line.size() && line.at(i + 1) == QLatin1Char('"'))
            {
                current.append(ch);
                ++i;
            }
            else
            {
                quoted = !quoted;
            }
        }
        else if (ch == QLatin1Char(',') && !quoted)
        {
            columns.append(current);
            current.clear();
        }
        else
        {
            current.append(ch);
        }
    }
    columns.append(current);
    return columns;
}

QString csvEscape(QString value)
{
    if (value.contains(QLatin1Char(',')) || value.contains(QLatin1Char('"')) || value.contains(QLatin1Char('\n')))
    {
        value.replace(QStringLiteral("\""), QStringLiteral("\"\""));
        return QStringLiteral("\"%1\"").arg(value);
    }
    return value;
}

QByteArray writeCsvRows(const QVector<QStringList> &rows, const QString &newline)
{
    QString out;
    for (const QStringList &row : rows)
    {
        QStringList escaped;
        for (const QString &column : row)
        {
            escaped.append(csvEscape(column));
        }
        out += escaped.join(QLatin1Char(',')) + newline;
    }
    return out.toUtf8();
}

QStringList safeTextSuffixes()
{
    return {QStringLiteral("json"), QStringLiteral("csv"), QStringLiteral("txt"), QStringLiteral("ini"),
            QStringLiteral("cfg"), QStringLiteral("strings"), QStringLiteral("po"), QStringLiteral("manifest"),
            QStringLiteral("archive"), QStringLiteral("asset"), QStringLiteral("xml")};
}

QStringList unityBinarySuffixes()
{
    return {QStringLiteral("assets"), QStringLiteral("ress"), QStringLiteral("resource"), QStringLiteral("bundle"),
            QStringLiteral("ab"), QStringLiteral("unity3d"), QStringLiteral("bank"), QStringLiteral("bytes")};
}

QStringList unrealPackedSuffixes()
{
    return {QStringLiteral("pak"), QStringLiteral("ucas"), QStringLiteral("utoc")};
}

QStringList scanFiles(const QString &root, const QStringList &suffixes, const QStringList &nameContains = {})
{
    QStringList files;
    QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString path = normalizedPath(it.next());
        const QString suffix = lowerSuffix(path);
        if (!suffixes.isEmpty() && !suffixes.contains(suffix))
        {
            continue;
        }
        if (!nameContains.isEmpty())
        {
            const QString rel = relativePathForRoot(root, path).toCaseFolded();
            bool matched = false;
            for (const QString &needle : nameContains)
            {
                if (rel.contains(needle.toCaseFolded()))
                {
                    matched = true;
                    break;
                }
            }
            if (!matched)
            {
                continue;
            }
        }
        files.append(path);
    }
    files.sort(Qt::CaseInsensitive);
    return files;
}

bool isUnderLocalizationArea(const QString &root, const QString &path)
{
    const QString rel = relativePathForRoot(root, path).toCaseFolded();
    return rel.contains(QStringLiteral("localization"))
        || rel.contains(QStringLiteral("/lang/"))
        || rel.contains(QStringLiteral("/languages/"))
        || rel.contains(QStringLiteral("/i18n/"))
        || rel.contains(QStringLiteral("streamingassets"));
}

QString translatedRelativePath(const LocalizationDocument &document, EngineKind engine)
{
    QString rel = document.relativePath;
    if (engine == EngineKind::Unity || engine == EngineKind::Unreal)
    {
        rel.replace(QStringLiteral("/en/"), QStringLiteral("/ar/"), Qt::CaseInsensitive);
        rel.replace(QStringLiteral("/English/"), QStringLiteral("/Arabic/"), Qt::CaseInsensitive);
        rel.replace(QRegularExpression(QStringLiteral("(^|/)en(?=\\.)"), QRegularExpression::CaseInsensitiveOption),
                    QStringLiteral("\\1ar"));
    }
    return normalizedRel(rel);
}

QHash<QString, QString> translationsForDocument(const LocalizationDocument &document)
{
    QHash<QString, QString> translations;
    for (const LocalizationEntry &entry : document.entries)
    {
        translations.insert(entry.stableId, entry.translatedText.isEmpty() ? entry.sourceText : entry.translatedText);
    }
    return translations;
}

QJsonObject manifestToJson(const TranslationPackManifest &manifest)
{
    auto stringArray = [](const QStringList &values) {
        QJsonArray array;
        for (const QString &value : values)
        {
            array.append(value);
        }
        return array;
    };
    auto mapObject = [](const QMap<QString, QString> &values) {
        QJsonObject object;
        for (auto it = values.constBegin(); it != values.constEnd(); ++it)
        {
            object.insert(it.key(), it.value());
        }
        return object;
    };

    QJsonObject object;
    object.insert(QStringLiteral("recipeId"), manifest.recipeId);
    object.insert(QStringLiteral("gameName"), manifest.gameName);
    object.insert(QStringLiteral("detectedEngine"), engineKindLabel(manifest.detectedEngine));
    object.insert(QStringLiteral("gamePathHash"), manifest.gamePathHash);
    object.insert(QStringLiteral("targetLanguage"), manifest.targetLanguage);
    object.insert(QStringLiteral("sourceLanguage"), manifest.sourceLanguage);
    object.insert(QStringLiteral("createdAt"), manifest.createdAt.toString(Qt::ISODate));
    object.insert(QStringLiteral("sourceFiles"), stringArray(manifest.sourceFiles));
    object.insert(QStringLiteral("translatedFiles"), stringArray(manifest.translatedFiles));
    object.insert(QStringLiteral("originalChecksums"), mapObject(manifest.originalChecksums));
    object.insert(QStringLiteral("translatedChecksums"), mapObject(manifest.translatedChecksums));
    object.insert(QStringLiteral("adapterPerFile"), mapObject(manifest.adapterPerFile));
    object.insert(QStringLiteral("skippedFiles"), stringArray(manifest.skippedFiles));
    object.insert(QStringLiteral("failedEntries"), stringArray(manifest.failedEntries));
    object.insert(QStringLiteral("warnings"), stringArray(manifest.warnings));
    object.insert(QStringLiteral("applyStatus"), manifest.applyStatus);
    object.insert(QStringLiteral("backupPath"), manifest.backupPath);
    object.insert(QStringLiteral("restoreStatus"), manifest.restoreStatus);
    object.insert(QStringLiteral("engineAdapterName"), manifest.engineAdapterName);
    object.insert(QStringLiteral("engineSupportStatus"), supportStatusLabel(manifest.engineSupportStatus));
    object.insert(QStringLiteral("applyStrategy"), manifest.applyStrategy);
    object.insert(QStringLiteral("addedFiles"), stringArray(manifest.addedFiles));
    object.insert(QStringLiteral("replacedFiles"), stringArray(manifest.replacedFiles));
    object.insert(QStringLiteral("unsupportedEngineFiles"), stringArray(manifest.unsupportedEngineFiles));
    object.insert(QStringLiteral("binaryFilesDetected"), stringArray(manifest.binaryFilesDetected));
    object.insert(QStringLiteral("packedFilesDetected"), stringArray(manifest.packedFilesDetected));
    object.insert(QStringLiteral("cultureCode"), manifest.cultureCode);
    object.insert(QStringLiteral("adapterVersions"), mapObject(manifest.adapterVersions));
    object.insert(QStringLiteral("translationProvider"), manifest.translationProvider);
    object.insert(QStringLiteral("translationProviderConfigured"), manifest.translationProviderConfigured);
    object.insert(QStringLiteral("lastTranslationRequestStatus"), manifest.lastTranslationRequestStatus);
    object.insert(QStringLiteral("lastProviderError"), manifest.lastProviderError);
    object.insert(QStringLiteral("lastModelUsed"), manifest.lastModelUsed);
    object.insert(QStringLiteral("packRootPath"), manifest.packRootPath);
    object.insert(QStringLiteral("manifestPath"), manifest.manifestPath);
    return object;
}

EngineSupportStatus supportStatusFromLabel(const QString &label)
{
    if (label == QStringLiteral("FULL_SUPPORT"))
    {
        return EngineSupportStatus::FullSupport;
    }
    if (label == QStringLiteral("PARTIAL_SUPPORT"))
    {
        return EngineSupportStatus::PartialSupport;
    }
    if (label == QStringLiteral("BLOCKED"))
    {
        return EngineSupportStatus::Blocked;
    }
    return EngineSupportStatus::DetectedUnsupported;
}

EngineKind engineFromLabel(const QString &label)
{
    if (label == QStringLiteral("Unity"))
    {
        return EngineKind::Unity;
    }
    if (label == QStringLiteral("Unreal"))
    {
        return EngineKind::Unreal;
    }
    if (label == QStringLiteral("Generic"))
    {
        return EngineKind::Generic;
    }
    return EngineKind::Unknown;
}

QString pathHash(const QString &path)
{
    return QString::fromLatin1(QCryptographicHash::hash(normalizedPath(path).toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
}

QByteArray encodeUnrealString(const QString &text)
{
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    const QByteArray utf8 = text.toUtf8();
    stream << static_cast<qint32>(utf8.size() + 1);
    out.append(utf8);
    out.append('\0');
    return out;
}

bool readUnrealString(QDataStream &stream, QString *text)
{
    qint32 length = 0;
    stream >> length;
    if (stream.status() != QDataStream::Ok)
    {
        return false;
    }
    if (length == 0)
    {
        *text = QString();
        return true;
    }
    if (length > 0)
    {
        QByteArray bytes(length, '\0');
        if (stream.readRawData(bytes.data(), length) != length)
        {
            return false;
        }
        if (!bytes.isEmpty() && bytes.endsWith('\0'))
        {
            bytes.chop(1);
        }
        *text = QString::fromUtf8(bytes);
        return true;
    }
    const qint32 wcharCount = -length;
    QByteArray bytes(wcharCount * 2, '\0');
    if (stream.readRawData(bytes.data(), bytes.size()) != bytes.size())
    {
        return false;
    }
    if (bytes.size() >= 2 && bytes.endsWith(QByteArray(2, '\0')))
    {
        bytes.chop(2);
    }
    *text = QString::fromUtf16(reinterpret_cast<const char16_t *>(bytes.constData()), bytes.size() / 2);
    return true;
}

struct LocResEntryState
{
    quint32 keyHash = 0;
    QString key;
    quint32 sourceHash = 0;
    int stringIndex = -1;
    QString localized;
};

struct LocResNamespaceState
{
    quint32 namespaceHash = 0;
    QString name;
    QVector<LocResEntryState> entries;
};

struct LocResState
{
    int version = -1;
    QVector<LocResNamespaceState> namespaces;
};

bool parseLocResState(const QByteArray &bytes, LocResState *state, QString *error)
{
    if (bytes.size() < kLocResMagic.size() + 1 || bytes.left(kLocResMagic.size()) != kLocResMagic)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("locres missing supported versioned magic");
        }
        return false;
    }

    QDataStream stream(bytes);
    stream.setByteOrder(QDataStream::LittleEndian);
    QByteArray magic(kLocResMagic.size(), '\0');
    stream.readRawData(magic.data(), magic.size());
    quint8 version = 0;
    stream >> version;
    if (version < 1 || version > 3)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("unsupported locres version %1").arg(version);
        }
        return false;
    }
    state->version = version;

    qint64 stringTableOffset = 0;
    stream >> stringTableOffset;
    if (stream.status() != QDataStream::Ok || stringTableOffset <= 0 || stringTableOffset >= bytes.size())
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("invalid locres string table offset");
        }
        return false;
    }

    const qint64 afterOffsetPos = stream.device()->pos();
    QStringList localizedStrings;
    stream.device()->seek(stringTableOffset);
    qint32 localizedStringCount = 0;
    stream >> localizedStringCount;
    if (localizedStringCount < 0 || localizedStringCount > 500000)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("invalid locres string table count");
        }
        return false;
    }
    for (int i = 0; i < localizedStringCount; ++i)
    {
        QString value;
        if (!readUnrealString(stream, &value))
        {
            if (error != nullptr)
            {
                *error = QStringLiteral("failed to read locres localized string table");
            }
            return false;
        }
        if (version >= 2)
        {
            qint32 refCount = 0;
            stream >> refCount;
        }
        localizedStrings.append(value);
    }

    stream.device()->seek(afterOffsetPos);
    qint32 totalEntries = -1;
    if (version >= 2)
    {
        stream >> totalEntries;
    }
    Q_UNUSED(totalEntries)
    qint32 namespaceCount = 0;
    stream >> namespaceCount;
    if (namespaceCount < 0 || namespaceCount > 100000)
    {
        if (error != nullptr)
        {
            *error = QStringLiteral("invalid locres namespace count");
        }
        return false;
    }

    for (int i = 0; i < namespaceCount; ++i)
    {
        LocResNamespaceState ns;
        if (version >= 2)
        {
            stream >> ns.namespaceHash;
        }
        if (!readUnrealString(stream, &ns.name))
        {
            if (error != nullptr)
            {
                *error = QStringLiteral("failed to read locres namespace");
            }
            return false;
        }
        qint32 keyCount = 0;
        stream >> keyCount;
        if (keyCount < 0 || keyCount > 500000)
        {
            if (error != nullptr)
            {
                *error = QStringLiteral("invalid locres key count");
            }
            return false;
        }
        for (int j = 0; j < keyCount; ++j)
        {
            LocResEntryState entry;
            if (version >= 2)
            {
                stream >> entry.keyHash;
            }
            if (!readUnrealString(stream, &entry.key))
            {
                if (error != nullptr)
                {
                    *error = QStringLiteral("failed to read locres key");
                }
                return false;
            }
            stream >> entry.sourceHash;
            qint32 stringIndex = -1;
            stream >> stringIndex;
            if (stringIndex < 0 || stringIndex >= localizedStrings.size())
            {
                if (error != nullptr)
                {
                    *error = QStringLiteral("invalid locres string index");
                }
                return false;
            }
            entry.stringIndex = stringIndex;
            entry.localized = localizedStrings.at(stringIndex);
            ns.entries.append(entry);
        }
        state->namespaces.append(ns);
    }
    return stream.status() == QDataStream::Ok;
}

QByteArray writeLocResState(LocResState state, const QHash<QString, QString> &translations)
{
    QByteArray body;
    QDataStream stream(&body, QIODevice::WriteOnly);
    stream.setByteOrder(QDataStream::LittleEndian);
    body.append(kLocResMagic);
    stream.device()->seek(kLocResMagic.size());
    stream << static_cast<quint8>(state.version);
    const qint64 offsetPosition = stream.device()->pos();
    stream << static_cast<qint64>(0);
    const qint64 totalEntriesPosition = stream.device()->pos();
    int totalEntries = 0;
    if (state.version >= 2)
    {
        stream << static_cast<qint32>(0);
    }
    stream << static_cast<qint32>(state.namespaces.size());

    QStringList stringTable;
    QVector<int> refCounts;
    auto stringTableIndex = [&stringTable, &refCounts](const QString &text) -> int {
        const int existing = stringTable.indexOf(text);
        if (existing >= 0)
        {
            ++refCounts[existing];
            return existing;
        }
        stringTable.append(text);
        refCounts.append(1);
        return static_cast<int>(stringTable.size() - 1);
    };

    QVector<QVector<int>> resolvedIndexes;
    for (LocResNamespaceState &ns : state.namespaces)
    {
        QVector<int> nsIndexes;
        for (LocResEntryState &entry : ns.entries)
        {
            const QString id = QStringLiteral("%1/%2").arg(ns.name, entry.key);
            const QString localized = translations.value(id, entry.localized);
            nsIndexes.append(stringTableIndex(localized));
            ++totalEntries;
        }
        resolvedIndexes.append(nsIndexes);
    }

    for (int i = 0; i < state.namespaces.size(); ++i)
    {
        const LocResNamespaceState &ns = state.namespaces.at(i);
        if (state.version >= 2)
        {
            stream << ns.namespaceHash;
        }
        body.append(encodeUnrealString(ns.name));
        stream.device()->seek(body.size());
        stream << static_cast<qint32>(ns.entries.size());
        for (int j = 0; j < ns.entries.size(); ++j)
        {
            const LocResEntryState &entry = ns.entries.at(j);
            if (state.version >= 2)
            {
                stream << entry.keyHash;
            }
            body.append(encodeUnrealString(entry.key));
            stream.device()->seek(body.size());
            stream << entry.sourceHash;
            stream << static_cast<qint32>(resolvedIndexes.at(i).at(j));
        }
    }

    const qint64 stringTableOffset = body.size();
    stream.device()->seek(body.size());
    stream << static_cast<qint32>(stringTable.size());
    for (int i = 0; i < stringTable.size(); ++i)
    {
        body.append(encodeUnrealString(stringTable.at(i)));
        stream.device()->seek(body.size());
        if (state.version >= 2)
        {
            stream << static_cast<qint32>(refCounts.at(i));
        }
    }

    stream.device()->seek(offsetPosition);
    stream << stringTableOffset;
    if (state.version >= 2)
    {
        stream.device()->seek(totalEntriesPosition);
        stream << static_cast<qint32>(totalEntries);
    }
    return body;
}

QHash<QString, QString> locresTranslations(const LocalizationDocument &document)
{
    QHash<QString, QString> translations;
    for (const LocalizationEntry &entry : document.entries)
    {
        translations.insert(entry.keyPath, entry.translatedText.isEmpty() ? entry.sourceText : entry.translatedText);
    }
    return translations;
}

PackBuildResult buildPackCommon(const EngineLocalizationScanResult &scan,
                                const QString &adapterName,
                                EngineKind engine,
                                const QString &targetLanguage,
                                const LocalizationTranslationBatcher &batcher)
{
    PackBuildResult result;
    if (scan.documents.isEmpty())
    {
        result.error = QStringLiteral("no supported localization documents found");
        return result;
    }

    QStringList failedEntries;
    const QVector<LocalizationDocument> translatedDocuments = batcher.translateDocuments(scan.documents, &failedEntries);

    const QString recipeId = scan.support.requiredRecipeId.isEmpty()
        ? QStringLiteral("%1_auto").arg(engineKindLabel(engine).toCaseFolded())
        : scan.support.requiredRecipeId;
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString packRoot = QDir(appDataPackRoot()).filePath(QStringLiteral("%1/%2/%3").arg(recipeId, QStringLiteral("Arabic"), stamp));
    QDir(packRoot).mkpath(QStringLiteral("."));

    TranslationPackManifest manifest;
    manifest.recipeId = recipeId;
    manifest.gameName = engineKindLabel(engine);
    manifest.detectedEngine = engine;
    manifest.engineAdapterName = adapterName;
    manifest.engineSupportStatus = scan.support.supportStatus;
    manifest.targetLanguage = targetLanguage;
    manifest.createdAt = QDateTime::currentDateTimeUtc();
    manifest.gamePathHash = pathHash(scan.gameRoot);
    manifest.packRootPath = normalizedPath(packRoot);
    manifest.warnings = scan.warnings + scan.support.warnings;
    manifest.failedEntries = failedEntries;
    manifest.unsupportedEngineFiles = scan.unsupportedFiles;
    manifest.binaryFilesDetected = scan.support.binaryAssetsDetected;
    manifest.packedFilesDetected = scan.support.packedResourcesDetected;
    manifest.adapterVersions.insert(QStringLiteral("LocalizationPack"), QStringLiteral("2"));

    const auto adapters = textAdapters();
    UnrealLocResAdapter locresAdapter;
    for (const LocalizationDocument &document : translatedDocuments)
    {
        const QString translatedRel = translatedRelativePath(document, engine);
        const QString outPath = QDir(packRoot).filePath(translatedRel);
        const ILocalizationFormatAdapter *adapter = nullptr;
        if (document.adapterName == locresAdapter.formatName())
        {
            adapter = &locresAdapter;
        }
        else
        {
            adapter = adapterForFile(document.sourceFilePath, adapters);
        }
        if (adapter == nullptr)
        {
            manifest.skippedFiles.append(document.relativePath);
            manifest.warnings.append(QStringLiteral("No writer for %1").arg(document.relativePath));
            continue;
        }
        const WriteResult write = adapter->writeTranslated(document, outPath);
        if (!write.success)
        {
            manifest.skippedFiles.append(document.relativePath);
            manifest.warnings.append(QStringLiteral("Failed to write %1: %2").arg(document.relativePath, write.error));
            continue;
        }
        manifest.sourceFiles.append(document.relativePath);
        manifest.translatedFiles.append(translatedRel);
        manifest.originalChecksums.insert(document.relativePath, document.originalChecksum);
        manifest.translatedChecksums.insert(translatedRel, write.checksum);
        manifest.adapterPerFile.insert(document.relativePath, document.adapterName);
        if (translatedRel != document.relativePath)
        {
            manifest.addedFiles.append(translatedRel);
        }
        else
        {
            manifest.replacedFiles.append(translatedRel);
        }
    }

    manifest.applyStrategy = manifest.addedFiles.isEmpty()
        ? QStringLiteral("replace_supported_loose_files_after_backup")
        : QStringLiteral("add_arabic_culture_or_language_files");
    manifest.manifestPath = QDir(packRoot).filePath(QStringLiteral("manifest.json"));
    result.success = !manifest.translatedFiles.isEmpty() && writeManifest(manifest, manifest.manifestPath);
    result.packRootPath = packRoot;
    result.manifestPath = manifest.manifestPath;
    result.manifest = manifest;
    result.warnings = manifest.warnings;
    if (!result.success && result.error.isEmpty())
    {
        result.error = QStringLiteral("pack build produced no writable translated files");
    }
    return result;
}

EngineSupportReport mergeSupport(EngineSupportReport report)
{
    if (report.supportedPaths.isEmpty())
    {
        report.canBuild = false;
        report.canApply = false;
        report.supportStatus = report.packedLocalizationDetected || !report.binaryAssetsDetected.isEmpty()
            ? EngineSupportStatus::DetectedUnsupported
            : EngineSupportStatus::DetectedUnsupported;
    }
    else if (!report.unsupportedPaths.isEmpty() || !report.binaryAssetsDetected.isEmpty() || !report.packedResourcesDetected.isEmpty())
    {
        report.canBuild = true;
        report.canApply = true;
        report.supportStatus = EngineSupportStatus::PartialSupport;
    }
    else
    {
        report.canBuild = true;
        report.canApply = true;
        report.supportStatus = EngineSupportStatus::FullSupport;
    }
    return report;
}

} // namespace

QString engineKindLabel(const EngineKind engine)
{
    switch (engine)
    {
    case EngineKind::Unity:
        return QStringLiteral("Unity");
    case EngineKind::Unreal:
        return QStringLiteral("Unreal");
    case EngineKind::Generic:
        return QStringLiteral("Generic");
    case EngineKind::Unknown:
    default:
        return QStringLiteral("Unknown");
    }
}

QString supportStatusLabel(const EngineSupportStatus status)
{
    switch (status)
    {
    case EngineSupportStatus::FullSupport:
        return QStringLiteral("FULL_SUPPORT");
    case EngineSupportStatus::PartialSupport:
        return QStringLiteral("PARTIAL_SUPPORT");
    case EngineSupportStatus::Blocked:
        return QStringLiteral("BLOCKED");
    case EngineSupportStatus::DetectedUnsupported:
    default:
        return QStringLiteral("DETECTED_UNSUPPORTED");
    }
}

QString riskLevelLabel(const RiskLevel risk)
{
    switch (risk)
    {
    case RiskLevel::SafeText:
        return QStringLiteral("SAFE_TEXT");
    case RiskLevel::GameSpecificSupported:
        return QStringLiteral("GAME_SPECIFIC_SUPPORTED");
    case RiskLevel::UnsupportedBinary:
        return QStringLiteral("UNSUPPORTED_BINARY");
    case RiskLevel::OnlineProtectedGame:
        return QStringLiteral("ONLINE_PROTECTED_GAME");
    case RiskLevel::Blocked:
        return QStringLiteral("BLOCKED");
    case RiskLevel::ReviewRequired:
    default:
        return QStringLiteral("REVIEW_REQUIRED");
    }
}

QString checksumForFile(const QString &path)
{
    const QByteArray bytes = readFileBytes(path);
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QString relativePathForRoot(const QString &root, const QString &path)
{
    return normalizedRel(QDir(normalizedPath(root)).relativeFilePath(normalizedPath(path)));
}

QString appDataPackRoot()
{
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString root = QDir(appData).filePath(QStringLiteral("LiveGamePacks"));
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(root.toStdWString()), error);
    if (error || !QDir(root).exists())
    {
        const QString fallback = QDir::current().filePath(QStringLiteral("scratch/LiveGamePacks"));
        std::filesystem::create_directories(std::filesystem::path(fallback.toStdWString()), error);
        return fallback;
    }
    return root;
}

QString appDataBackupRoot()
{
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    const QString root = QDir(appData).filePath(QStringLiteral("backups/localization_packs"));
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::path(root.toStdWString()), error);
    if (error || !QDir(root).exists())
    {
        const QString fallback = QDir::current().filePath(QStringLiteral("scratch/backups/localization_packs"));
        std::filesystem::create_directories(std::filesystem::path(fallback.toStdWString()), error);
        return fallback;
    }
    return root;
}

QStringList LocalizationStringFilter::placeholders(const QString &text)
{
    QStringList tokens;
    static const QRegularExpression pattern(QStringLiteral(
        "(\\{[A-Za-z0-9_:.]+\\}|%[sdif]|<\\/?[A-Za-z][^>]*>|\\\\r\\\\n|\\\\n|\\[[A-Z][A-Z0-9_ ]*\\]|\\$\\{[A-Za-z0-9_]+\\})"));
    auto it = pattern.globalMatch(text);
    while (it.hasNext())
    {
        tokens.append(it.next().captured(0));
    }
    tokens.removeDuplicates();
    tokens.sort();
    return tokens;
}

bool LocalizationStringFilter::shouldTranslate(const QString &text, QString *skipReason)
{
    const QString trimmed = text.trimmed();
    auto skip = [skipReason](const QString &reason) {
        if (skipReason != nullptr)
        {
            *skipReason = reason;
        }
        return false;
    };
    if (trimmed.isEmpty())
    {
        return skip(QStringLiteral("empty"));
    }
    if (!trimmed.contains(QRegularExpression(QStringLiteral("[\\p{L}]"))))
    {
        return skip(QStringLiteral("no_letters"));
    }
    if (trimmed.contains(QRegularExpression(QStringLiteral("^(https?://|www\\.)"), QRegularExpression::CaseInsensitiveOption)))
    {
        return skip(QStringLiteral("url"));
    }
    if (trimmed.contains(QRegularExpression(QStringLiteral("^[A-Fa-f0-9]{16,}$"))))
    {
        return skip(QStringLiteral("hash"));
    }
    if (trimmed.contains(QRegularExpression(QStringLiteral("^[A-Za-z0-9_./\\\\:-]+\\.(png|jpg|jpeg|wav|bank|uasset|umap|prefab|mat|shader)$"),
                                            QRegularExpression::CaseInsensitiveOption)))
    {
        return skip(QStringLiteral("asset_or_file_path"));
    }
    if (placeholders(trimmed).join(QString()).size() == trimmed.size())
    {
        return skip(QStringLiteral("placeholders_only"));
    }
    return true;
}

bool LocalizationStringFilter::placeholdersPreserved(const QString &source, const QString &translation, QStringList *missing)
{
    const QStringList expected = placeholders(source);
    QStringList absent;
    for (const QString &token : expected)
    {
        if (!translation.contains(token))
        {
            absent.append(token);
        }
    }
    if (missing != nullptr)
    {
        *missing = absent;
    }
    return absent.isEmpty();
}

QString ArabicGameGlossary::version()
{
    return QStringLiteral("default-1");
}

QHash<QString, QString> ArabicGameGlossary::entries()
{
    return {
        {QStringLiteral("Shop"), QString::fromUtf8(u8"المتجر")},
        {QStringLiteral("Store"), QString::fromUtf8(u8"المتجر")},
        {QStringLiteral("Inventory"), QString::fromUtf8(u8"الجرد")},
        {QStringLiteral("Backpack"), QString::fromUtf8(u8"الحقيبة")},
        {QStringLiteral("Party"), QString::fromUtf8(u8"الفريق")},
        {QStringLiteral("Team"), QString::fromUtf8(u8"الفريق")},
        {QStringLiteral("Settings"), QString::fromUtf8(u8"الإعدادات")},
        {QStringLiteral("Quest"), QString::fromUtf8(u8"المهمة")},
        {QStringLiteral("Missions"), QString::fromUtf8(u8"المهام")},
        {QStringLiteral("Rewards"), QString::fromUtf8(u8"الجوائز")},
        {QStringLiteral("Events"), QString::fromUtf8(u8"الأحداث")},
        {QStringLiteral("Map"), QString::fromUtf8(u8"الخريطة")},
        {QStringLiteral("Mail"), QString::fromUtf8(u8"البريد")},
        {QStringLiteral("Skills"), QString::fromUtf8(u8"المهارات")},
        {QStringLiteral("Equipment"), QString::fromUtf8(u8"العتاد")},
        {QStringLiteral("Summon"), QString::fromUtf8(u8"استدعاء")},
        {QStringLiteral("Confirm"), QString::fromUtf8(u8"تأكيد")},
        {QStringLiteral("Cancel"), QString::fromUtf8(u8"إلغاء")},
        {QStringLiteral("Start"), QString::fromUtf8(u8"بدء")},
        {QStringLiteral("Continue"), QString::fromUtf8(u8"متابعة")}
    };
}

QString ArabicGameGlossary::translateIfKnown(const QString &source)
{
    return entries().value(source.trimmed());
}

QString JsonLocalizationAdapter::formatName() const { return QStringLiteral("JSON"); }
bool JsonLocalizationAdapter::canRead(const QString &path) const { return lowerSuffix(path) == QStringLiteral("json"); }
bool JsonLocalizationAdapter::isSafeToApply() const { return true; }

LocalizationDocument JsonLocalizationAdapter::read(const QString &path, const QString &root, const QString &recipeId) const
{
    LocalizationDocument document = baseDocument(path, root, recipeId, QStringLiteral("json"), formatName());
    QJsonParseError error;
    const QJsonDocument json = QJsonDocument::fromJson(readFileBytes(path), &error);
    if (error.error != QJsonParseError::NoError)
    {
        document.adapterState.insert(QStringLiteral("error"), error.errorString());
        return document;
    }
    collectJsonEntries(json.isArray() ? QJsonValue(json.array()) : QJsonValue(json.object()), document.relativePath, QString(), &document.entries);
    return document;
}

WriteResult JsonLocalizationAdapter::writeTranslated(const LocalizationDocument &document, const QString &outputPath) const
{
    WriteResult result;
    result.outputPath = outputPath;
    QJsonParseError error;
    const QJsonDocument source = QJsonDocument::fromJson(readFileBytes(document.sourceFilePath), &error);
    if (error.error != QJsonParseError::NoError)
    {
        result.error = error.errorString();
        return result;
    }
    const QHash<QString, QString> translations = translationsForDocument(document);
    const QJsonValue replaced = replaceJsonEntries(source.isArray() ? QJsonValue(source.array()) : QJsonValue(source.object()),
                                                   document.relativePath,
                                                   QString(),
                                                   translations);
    const QJsonDocument out(replaced.isArray() ? QJsonDocument(replaced.toArray()) : QJsonDocument(replaced.toObject()));
    result.success = writeBytes(outputPath, out.toJson(QJsonDocument::Indented));
    result.checksum = result.success ? checksumForFile(outputPath) : QString();
    return result;
}

ValidationResult JsonLocalizationAdapter::validate(const LocalizationDocument &document) const
{
    ValidationResult result;
    QJsonParseError error;
    QJsonDocument::fromJson(readFileBytes(document.sourceFilePath), &error);
    result.success = error.error == QJsonParseError::NoError;
    if (!result.success)
    {
        result.errors.append(error.errorString());
    }
    return result;
}

QString CsvLocalizationAdapter::formatName() const { return QStringLiteral("CSV"); }
bool CsvLocalizationAdapter::canRead(const QString &path) const { return lowerSuffix(path) == QStringLiteral("csv"); }
bool CsvLocalizationAdapter::isSafeToApply() const { return true; }

LocalizationDocument CsvLocalizationAdapter::read(const QString &path, const QString &root, const QString &recipeId) const
{
    LocalizationDocument document = baseDocument(path, root, recipeId, QStringLiteral("csv"), formatName());
    const QStringList lines = readTextFile(path).split(QRegularExpression(QStringLiteral("\\r?\\n")), Qt::SkipEmptyParts);
    if (lines.isEmpty())
    {
        return document;
    }
    const QStringList header = splitCsvLine(lines.first());
    int textColumn = header.indexOf(QStringLiteral("en"));
    if (textColumn < 0)
    {
        textColumn = header.size() > 1 ? 1 : 0;
    }
    int idColumn = header.indexOf(QStringLiteral("id"));
    if (idColumn < 0)
    {
        idColumn = 0;
    }
    document.adapterState.insert(QStringLiteral("textColumn"), textColumn);
    document.adapterState.insert(QStringLiteral("idColumn"), idColumn);
    for (int i = 1; i < lines.size(); ++i)
    {
        const QStringList columns = splitCsvLine(lines.at(i));
        if (textColumn >= columns.size())
        {
            continue;
        }
        const QString key = idColumn < columns.size() ? columns.at(idColumn) : QString::number(i);
        document.entries.append(makeEntry(document.relativePath, key, columns.at(textColumn)));
    }
    return document;
}

WriteResult CsvLocalizationAdapter::writeTranslated(const LocalizationDocument &document, const QString &outputPath) const
{
    WriteResult result;
    result.outputPath = outputPath;
    const QStringList lines = readTextFile(document.sourceFilePath).split(QRegularExpression(QStringLiteral("\\r?\\n")), Qt::SkipEmptyParts);
    QVector<QStringList> rows;
    for (const QString &line : lines)
    {
        rows.append(splitCsvLine(line));
    }
    if (rows.isEmpty())
    {
        result.error = QStringLiteral("empty csv");
        return result;
    }
    QStringList header = rows.first();
    int idColumn = document.adapterState.value(QStringLiteral("idColumn")).toInt(0);
    int arColumn = header.indexOf(QStringLiteral("ar"));
    if (arColumn < 0)
    {
        arColumn = header.size();
        header.append(QStringLiteral("ar"));
        rows[0] = header;
    }
    const QHash<QString, QString> translations = translationsForDocument(document);
    for (int i = 1; i < rows.size(); ++i)
    {
        QStringList row = rows.at(i);
        while (row.size() <= arColumn)
        {
            row.append(QString());
        }
        const QString key = idColumn < row.size() ? row.at(idColumn) : QString::number(i);
        row[arColumn] = translations.value(stableId(document.relativePath, key), row.value(arColumn));
        rows[i] = row;
    }
    result.success = writeBytes(outputPath, writeCsvRows(rows, document.newlineStyle));
    result.checksum = result.success ? checksumForFile(outputPath) : QString();
    return result;
}

ValidationResult CsvLocalizationAdapter::validate(const LocalizationDocument &document) const
{
    ValidationResult result;
    result.success = !readTextFile(document.sourceFilePath).trimmed().isEmpty();
    return result;
}

QString IniLocalizationAdapter::formatName() const { return QStringLiteral("INI"); }
bool IniLocalizationAdapter::canRead(const QString &path) const
{
    const QString suffix = lowerSuffix(path);
    return suffix == QStringLiteral("ini") || suffix == QStringLiteral("cfg");
}
bool IniLocalizationAdapter::isSafeToApply() const { return true; }

LocalizationDocument IniLocalizationAdapter::read(const QString &path, const QString &root, const QString &recipeId) const
{
    LocalizationDocument document = baseDocument(path, root, recipeId, QStringLiteral("ini"), formatName());
    QString section;
    const QStringList lines = readTextFile(path).split(QRegularExpression(QStringLiteral("\\r?\\n")));
    for (const QString &line : lines)
    {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']')))
        {
            section = trimmed.mid(1, trimmed.size() - 2);
            continue;
        }
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
        {
            continue;
        }
        const QString key = section.isEmpty() ? line.left(eq).trimmed() : section + QLatin1Char('/') + line.left(eq).trimmed();
        document.entries.append(makeEntry(document.relativePath, key, line.mid(eq + 1).trimmed()));
    }
    return document;
}

WriteResult IniLocalizationAdapter::writeTranslated(const LocalizationDocument &document, const QString &outputPath) const
{
    WriteResult result;
    result.outputPath = outputPath;
    QString section;
    QStringList out;
    const QHash<QString, QString> translations = translationsForDocument(document);
    const QStringList lines = readTextFile(document.sourceFilePath).split(QRegularExpression(QStringLiteral("\\r?\\n")));
    for (const QString &line : lines)
    {
        const QString trimmed = line.trimmed();
        if (trimmed.startsWith(QLatin1Char('[')) && trimmed.endsWith(QLatin1Char(']')))
        {
            section = trimmed.mid(1, trimmed.size() - 2);
            out.append(line);
            continue;
        }
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0)
        {
            out.append(line);
            continue;
        }
        const QString key = section.isEmpty() ? line.left(eq).trimmed() : section + QLatin1Char('/') + line.left(eq).trimmed();
        out.append(line.left(eq + 1) + translations.value(stableId(document.relativePath, key), line.mid(eq + 1).trimmed()));
    }
    result.success = writeBytes(outputPath, out.join(document.newlineStyle).toUtf8());
    result.checksum = result.success ? checksumForFile(outputPath) : QString();
    return result;
}

ValidationResult IniLocalizationAdapter::validate(const LocalizationDocument &document) const
{
    ValidationResult result;
    result.success = QFileInfo::exists(document.sourceFilePath);
    return result;
}

QString PlainTextLocalizationAdapter::formatName() const { return QStringLiteral("PlainText"); }
bool PlainTextLocalizationAdapter::canRead(const QString &path) const
{
    const QString suffix = lowerSuffix(path);
    return suffix == QStringLiteral("txt") || suffix == QStringLiteral("strings") || suffix == QStringLiteral("xml") || suffix == QStringLiteral("asset");
}
bool PlainTextLocalizationAdapter::isSafeToApply() const { return true; }

LocalizationDocument PlainTextLocalizationAdapter::read(const QString &path, const QString &root, const QString &recipeId) const
{
    LocalizationDocument document = baseDocument(path, root, recipeId, QStringLiteral("text"), formatName());
    const QByteArray bytes = readFileBytes(path);
    if (looksBinary(bytes))
    {
        document.adapterState.insert(QStringLiteral("error"), QStringLiteral("binary_text_candidate"));
        return document;
    }
    const QStringList lines = QString::fromUtf8(bytes).split(QRegularExpression(QStringLiteral("\\r?\\n")));
    for (int i = 0; i < lines.size(); ++i)
    {
        const QString line = lines.at(i).trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')) || line.startsWith(QStringLiteral("//")))
        {
            continue;
        }
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq > 0)
        {
            document.entries.append(makeEntry(document.relativePath, line.left(eq).trimmed(), line.mid(eq + 1).trimmed()));
        }
        else
        {
            document.entries.append(makeEntry(document.relativePath, QStringLiteral("line_%1").arg(i + 1), line));
        }
    }
    return document;
}

WriteResult PlainTextLocalizationAdapter::writeTranslated(const LocalizationDocument &document, const QString &outputPath) const
{
    WriteResult result;
    result.outputPath = outputPath;
    const QHash<QString, QString> translations = translationsForDocument(document);
    const QStringList lines = readTextFile(document.sourceFilePath).split(QRegularExpression(QStringLiteral("\\r?\\n")));
    QStringList out;
    for (int i = 0; i < lines.size(); ++i)
    {
        const QString line = lines.at(i);
        const QString trimmed = line.trimmed();
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq > 0)
        {
            const QString key = line.left(eq).trimmed();
            out.append(line.left(eq + 1) + translations.value(stableId(document.relativePath, key), line.mid(eq + 1).trimmed()));
        }
        else
        {
            const QString key = QStringLiteral("line_%1").arg(i + 1);
            out.append(translations.value(stableId(document.relativePath, key), trimmed));
        }
    }
    result.success = writeBytes(outputPath, out.join(document.newlineStyle).toUtf8());
    result.checksum = result.success ? checksumForFile(outputPath) : QString();
    return result;
}

ValidationResult PlainTextLocalizationAdapter::validate(const LocalizationDocument &document) const
{
    ValidationResult result;
    result.success = !looksBinary(readFileBytes(document.sourceFilePath));
    return result;
}

QString PoLocalizationAdapter::formatName() const { return QStringLiteral("PO"); }
bool PoLocalizationAdapter::canRead(const QString &path) const { return lowerSuffix(path) == QStringLiteral("po"); }
bool PoLocalizationAdapter::isSafeToApply() const { return true; }

LocalizationDocument PoLocalizationAdapter::read(const QString &path, const QString &root, const QString &recipeId) const
{
    LocalizationDocument document = baseDocument(path, root, recipeId, QStringLiteral("po"), formatName());
    const QStringList lines = readTextFile(path).split(QRegularExpression(QStringLiteral("\\r?\\n")));
    QString msgid;
    for (int i = 0; i < lines.size(); ++i)
    {
        const QString line = lines.at(i).trimmed();
        if (line.startsWith(QStringLiteral("msgid ")))
        {
            msgid = line.mid(6).trimmed();
            if (msgid.startsWith(QLatin1Char('"')) && msgid.endsWith(QLatin1Char('"')))
            {
                msgid = msgid.mid(1, msgid.size() - 2);
            }
        }
        else if (line.startsWith(QStringLiteral("msgstr ")) && !msgid.isEmpty())
        {
            document.entries.append(makeEntry(document.relativePath, QStringLiteral("msg_%1").arg(document.entries.size() + 1), msgid));
            msgid.clear();
        }
    }
    return document;
}

WriteResult PoLocalizationAdapter::writeTranslated(const LocalizationDocument &document, const QString &outputPath) const
{
    WriteResult result;
    result.outputPath = outputPath;
    const QStringList lines = readTextFile(document.sourceFilePath).split(QRegularExpression(QStringLiteral("\\r?\\n")));
    QStringList out;
    int msgIndex = 0;
    for (const QString &line : lines)
    {
        if (line.trimmed().startsWith(QStringLiteral("msgstr ")) && msgIndex < document.entries.size())
        {
            const LocalizationEntry &entry = document.entries.at(msgIndex++);
            const QString translated = entry.translatedText.isEmpty() ? entry.sourceText : entry.translatedText;
            out.append(QStringLiteral("msgstr \"%1\"").arg(translated));
        }
        else
        {
            out.append(line);
        }
    }
    result.success = writeBytes(outputPath, out.join(document.newlineStyle).toUtf8());
    result.checksum = result.success ? checksumForFile(outputPath) : QString();
    return result;
}

ValidationResult PoLocalizationAdapter::validate(const LocalizationDocument &document) const
{
    ValidationResult result;
    const QString text = readTextFile(document.sourceFilePath);
    result.success = text.contains(QStringLiteral("msgid")) && text.contains(QStringLiteral("msgstr"));
    return result;
}

QString UnrealLocResAdapter::formatName() const { return QStringLiteral("UnrealLocRes"); }
bool UnrealLocResAdapter::canRead(const QString &path) const { return lowerSuffix(path) == QStringLiteral("locres"); }
bool UnrealLocResAdapter::isSafeToApply() const { return true; }

LocalizationDocument UnrealLocResAdapter::read(const QString &path, const QString &root, const QString &recipeId) const
{
    LocalizationDocument document = baseDocument(path, root, recipeId, QStringLiteral("locres"), formatName());
    LocResState state;
    QString error;
    if (!parseLocResState(readFileBytes(path), &state, &error))
    {
        document.adapterState.insert(QStringLiteral("error"), error);
        return document;
    }
    document.adapterState.insert(QStringLiteral("version"), state.version);
    QJsonArray namespaces;
    for (const LocResNamespaceState &ns : state.namespaces)
    {
        QJsonObject nsObject;
        nsObject.insert(QStringLiteral("name"), ns.name);
        nsObject.insert(QStringLiteral("hash"), static_cast<int>(ns.namespaceHash));
        QJsonArray entries;
        for (const LocResEntryState &entryState : ns.entries)
        {
            const QString keyPath = QStringLiteral("%1/%2").arg(ns.name, entryState.key);
            LocalizationEntry entry = makeEntry(document.relativePath, keyPath, entryState.localized);
            entry.context = QStringLiteral("Unreal namespace=%1 key=%2 sourceHash=%3")
                                .arg(ns.name, entryState.key, QString::number(entryState.sourceHash));
            document.entries.append(entry);
            QJsonObject entryObject;
            entryObject.insert(QStringLiteral("key"), entryState.key);
            entryObject.insert(QStringLiteral("keyHash"), static_cast<int>(entryState.keyHash));
            entryObject.insert(QStringLiteral("sourceHash"), static_cast<int>(entryState.sourceHash));
            entryObject.insert(QStringLiteral("localized"), entryState.localized);
            entries.append(entryObject);
        }
        nsObject.insert(QStringLiteral("entries"), entries);
        namespaces.append(nsObject);
    }
    document.adapterState.insert(QStringLiteral("namespaces"), namespaces);
    return document;
}

WriteResult UnrealLocResAdapter::writeTranslated(const LocalizationDocument &document, const QString &outputPath) const
{
    WriteResult result;
    result.outputPath = outputPath;
    LocResState state;
    QString error;
    if (!parseLocResState(readFileBytes(document.sourceFilePath), &state, &error))
    {
        result.error = error;
        return result;
    }
    const QByteArray bytes = writeLocResState(state, locresTranslations(document));
    result.success = writeBytes(outputPath, bytes);
    if (result.success)
    {
        LocResState validateState;
        if (!parseLocResState(readFileBytes(outputPath), &validateState, &error))
        {
            result.success = false;
            result.error = QStringLiteral("written locres failed validation: %1").arg(error);
            return result;
        }
        result.checksum = checksumForFile(outputPath);
    }
    return result;
}

ValidationResult UnrealLocResAdapter::validate(const LocalizationDocument &document) const
{
    ValidationResult result;
    LocResState state;
    QString error;
    result.success = parseLocResState(readFileBytes(document.sourceFilePath), &state, &error);
    if (!result.success)
    {
        result.errors.append(error);
    }
    return result;
}

bool UnrealLocResAdapter::writeFixtureLocRes(const QString &path, const QMap<QString, QString> &entries)
{
    LocResState state;
    state.version = 1;
    LocResNamespaceState ns;
    ns.name = QStringLiteral("Game");
    for (auto it = entries.constBegin(); it != entries.constEnd(); ++it)
    {
        LocResEntryState entry;
        entry.key = it.key();
        entry.sourceHash = 0;
        entry.localized = it.value();
        ns.entries.append(entry);
    }
    state.namespaces.append(ns);
    return writeBytes(path, writeLocResState(state, {}));
}

GameRecipeRegistry::GameRecipeRegistry()
{
    GameTranslationRecipe generic;
    generic.recipeId = QStringLiteral("generic_safe_text");
    generic.gameName = QStringLiteral("Generic Safe Text Game");
    generic.supportedEngines = {QStringLiteral("Generic"), QStringLiteral("Unity"), QStringLiteral("Unreal")};
    generic.applyStrategy = QStringLiteral("safe_text_after_backup");
    generic.restoreStrategy = QStringLiteral("backup_manifest_restore");
    generic.riskLevel = RiskLevel::SafeText;
    generic.requiresManualConfirmation = true;
    m_recipes.append(generic);

    GameTranslationRecipe wuthering;
    wuthering.recipeId = QStringLiteral("wuthering_waves_template");
    wuthering.gameName = QStringLiteral("Wuthering Waves");
    wuthering.supportedGameExecutables = {QStringLiteral("Client-Win64-Shipping.exe"), QStringLiteral("Wuthering Waves.exe")};
    wuthering.supportedEngines = {QStringLiteral("Unreal")};
    wuthering.folderIndicators = {QStringLiteral("Wuthering Waves"), QStringLiteral("WutheringWaves")};
    wuthering.applyStrategy = QStringLiteral("future_recipe_gated_loose_localization_only");
    wuthering.restoreStrategy = QStringLiteral("backup_manifest_restore");
    wuthering.riskLevel = RiskLevel::OnlineProtectedGame;
    wuthering.requiresManualConfirmation = true;
    wuthering.notes = QStringLiteral("Wuthering Waves detected, but no safe supported localization path was found in this build.");
    m_recipes.append(wuthering);
}

QVector<GameTranslationRecipe> GameRecipeRegistry::recipes() const { return m_recipes; }

GameTranslationRecipe GameRecipeRegistry::matchRecipe(const QString &gameRoot, EngineKind engine) const
{
    const QString rootText = normalizedPath(gameRoot).toCaseFolded();
    const QString engineText = engineKindLabel(engine);
    for (const GameTranslationRecipe &recipe : m_recipes)
    {
        if (recipe.recipeId == QStringLiteral("generic_safe_text"))
        {
            continue;
        }
        bool engineMatches = recipe.supportedEngines.isEmpty() || recipe.supportedEngines.contains(engineText, Qt::CaseInsensitive);
        bool folderMatches = false;
        for (const QString &indicator : recipe.folderIndicators)
        {
            if (rootText.contains(indicator.toCaseFolded()))
            {
                folderMatches = true;
                break;
            }
        }
        for (const QString &exe : recipe.supportedGameExecutables)
        {
            if (QFileInfo::exists(QDir(gameRoot).filePath(exe)))
            {
                folderMatches = true;
                break;
            }
        }
        if (engineMatches && folderMatches)
        {
            return recipe;
        }
    }
    return m_recipes.first();
}

EngineSupportReport GameEngineDetector::detect(const QString &gameRoot) const
{
    UnityEngineLocalizationAdapter unity;
    UnrealEngineLocalizationAdapter unreal;
    const EngineSupportReport unityReport = unity.detectSupport(gameRoot);
    const EngineSupportReport unrealReport = unreal.detectSupport(gameRoot);
    if (unityReport.confidence >= unrealReport.confidence && unityReport.confidence > 0.0)
    {
        return unityReport;
    }
    if (unrealReport.confidence > 0.0)
    {
        return unrealReport;
    }
    GenericEngineLocalizationAdapter generic;
    return generic.detectSupport(gameRoot);
}

QString UnityEngineLocalizationAdapter::engineName() const { return QStringLiteral("UnityEngineLocalizationAdapter"); }

EngineSupportReport UnityEngineLocalizationAdapter::detectSupport(const QString &gameRoot) const
{
    EngineSupportReport report;
    report.engine = EngineKind::Unity;
    if (!QDir(gameRoot).exists())
    {
        return report;
    }
    QDir root(gameRoot);
    if (QFileInfo::exists(root.filePath(QStringLiteral("UnityPlayer.dll"))))
    {
        report.confidence += 0.35;
    }
    const QStringList dataDirs = root.entryList(QStringList{QStringLiteral("*_Data")}, QDir::Dirs | QDir::NoDotAndDotDot);
    if (!dataDirs.isEmpty())
    {
        report.confidence += 0.30;
    }
    for (const QString &dataDir : dataDirs)
    {
        const QDir data(root.filePath(dataDir));
        if (QFileInfo::exists(data.filePath(QStringLiteral("globalgamemanagers"))))
        {
            report.confidence += 0.15;
        }
        if (QFileInfo::exists(data.filePath(QStringLiteral("StreamingAssets"))))
        {
            report.confidence += 0.15;
        }
    }
    report.confidence = qMin(0.95, report.confidence);
    report.binaryAssetsDetected = scanFiles(gameRoot, unityBinarySuffixes());
    for (QString &path : report.binaryAssetsDetected)
    {
        path = relativePathForRoot(gameRoot, path);
    }
    report.warnings.append(QStringLiteral("Unity detected. LiveGame will translate safe readable localization files only. Binary Unity assets are detected but not modified in this build."));
    return report;
}

EngineLocalizationScanResult UnityEngineLocalizationAdapter::scanLocalization(const QString &gameRoot,
                                                                              const GameTranslationRecipe &recipe) const
{
    EngineLocalizationScanResult scan;
    scan.gameRoot = normalizedPath(gameRoot);
    scan.support = detectSupport(gameRoot);
    scan.support.requiredRecipeId = recipe.recipeId;
    const auto adapters = textAdapters();
    const QStringList files = scanFiles(gameRoot, safeTextSuffixes(), {QStringLiteral("streamingassets"), QStringLiteral("localization"), QStringLiteral("lang"), QStringLiteral("languages"), QStringLiteral("i18n")});
    for (const QString &file : files)
    {
        const QByteArray bytes = readFileBytes(file);
        if (looksBinary(bytes))
        {
            scan.unsupportedFiles.append(relativePathForRoot(gameRoot, file));
            continue;
        }
        const ILocalizationFormatAdapter *adapter = adapterForFile(file, adapters);
        if (adapter == nullptr)
        {
            scan.unsupportedFiles.append(relativePathForRoot(gameRoot, file));
            continue;
        }
        LocalizationDocument document = adapter->read(file, gameRoot, recipe.recipeId);
        if (document.entries.isEmpty())
        {
            scan.skippedFiles.append(document.relativePath);
            continue;
        }
        scan.supportedFiles.append(document.relativePath);
        scan.documents.append(document);
    }
    scan.support.supportedPaths = scan.supportedFiles;
    scan.support.unsupportedPaths = scan.unsupportedFiles;
    scan.support.looseLocalizationDetected = !scan.documents.isEmpty();
    scan.support = mergeSupport(scan.support);
    scan.warnings = scan.support.warnings;
    return scan;
}

PackBuildResult UnityEngineLocalizationAdapter::buildTranslatedPack(const EngineLocalizationScanResult &scan,
                                                                    const QString &targetLanguage) const
{
    LocalizationTranslationBatcher batcher;
    return buildPackCommon(scan, engineName(), EngineKind::Unity, targetLanguage, batcher);
}

ValidationResult UnityEngineLocalizationAdapter::validatePack(const QString &packPath) const
{
    ValidationResult result;
    result.success = QFileInfo::exists(QDir(packPath).filePath(QStringLiteral("manifest.json")));
    return result;
}

ApplyPlan UnityEngineLocalizationAdapter::getApplyPlan(const TranslationPackManifest &manifest, const QString &gameRoot) const
{
    ApplyPlan plan;
    plan.riskLevel = RiskLevel::ReviewRequired;
    plan.requiresUserConfirmation = true;
    plan.reason = QStringLiteral("Unity safe readable localization files only");
    for (const QString &rel : manifest.translatedFiles)
    {
        const QString target = QDir(gameRoot).filePath(rel);
        if (manifest.addedFiles.contains(rel))
        {
            plan.filesToAdd.append(rel);
        }
        else
        {
            plan.filesToReplace.append(rel);
            plan.filesToBackup.append(rel);
        }
        Q_UNUSED(target)
    }
    return plan;
}

QString UnrealEngineLocalizationAdapter::engineName() const { return QStringLiteral("UnrealEngineLocalizationAdapter"); }

EngineSupportReport UnrealEngineLocalizationAdapter::detectSupport(const QString &gameRoot) const
{
    EngineSupportReport report;
    report.engine = EngineKind::Unreal;
    if (!QDir(gameRoot).exists())
    {
        return report;
    }
    if (QFileInfo::exists(QDir(gameRoot).filePath(QStringLiteral("Content"))))
    {
        report.confidence += 0.25;
    }
    if (QFileInfo::exists(QDir(gameRoot).filePath(QStringLiteral("Config"))))
    {
        report.confidence += 0.15;
    }
    if (!scanFiles(gameRoot, {QStringLiteral("locres"), QStringLiteral("po"), QStringLiteral("manifest"), QStringLiteral("archive")}).isEmpty())
    {
        report.confidence += 0.35;
    }
    const QStringList packed = scanFiles(gameRoot, unrealPackedSuffixes());
    report.packedResourcesDetected = packed;
    for (QString &path : report.packedResourcesDetected)
    {
        path = relativePathForRoot(gameRoot, path);
    }
    if (!packed.isEmpty())
    {
        report.confidence += 0.20;
        report.packedLocalizationDetected = true;
    }
    report.confidence = qMin(0.95, report.confidence);
    report.warnings.append(QStringLiteral("Unreal detected. LiveGame supports loose .locres/.po localization files when readable and writable. Packed/encrypted archives are detected but not modified."));
    return report;
}

EngineLocalizationScanResult UnrealEngineLocalizationAdapter::scanLocalization(const QString &gameRoot,
                                                                               const GameTranslationRecipe &recipe) const
{
    EngineLocalizationScanResult scan;
    scan.gameRoot = normalizedPath(gameRoot);
    scan.support = detectSupport(gameRoot);
    scan.support.requiredRecipeId = recipe.recipeId;
    const auto adapters = textAdapters();
    UnrealLocResAdapter locres;
    const QStringList candidates = scanFiles(gameRoot, {QStringLiteral("locres"), QStringLiteral("po"), QStringLiteral("manifest"), QStringLiteral("archive")});
    for (const QString &file : candidates)
    {
        if (!isUnderLocalizationArea(gameRoot, file))
        {
            scan.skippedFiles.append(relativePathForRoot(gameRoot, file));
            continue;
        }
        const ILocalizationFormatAdapter *adapter = lowerSuffix(file) == QStringLiteral("locres")
            ? static_cast<const ILocalizationFormatAdapter *>(&locres)
            : adapterForFile(file, adapters);
        if (adapter == nullptr)
        {
            scan.unsupportedFiles.append(relativePathForRoot(gameRoot, file));
            continue;
        }
        LocalizationDocument document = adapter->read(file, gameRoot, recipe.recipeId);
        if (document.entries.isEmpty())
        {
            scan.unsupportedFiles.append(document.relativePath);
            const QString error = document.adapterState.value(QStringLiteral("error")).toString();
            if (!error.isEmpty())
            {
                scan.warnings.append(QStringLiteral("%1: %2").arg(document.relativePath, error));
            }
            continue;
        }
        scan.supportedFiles.append(document.relativePath);
        scan.documents.append(document);
    }
    scan.support.supportedPaths = scan.supportedFiles;
    scan.support.unsupportedPaths = scan.unsupportedFiles;
    scan.support.looseLocalizationDetected = !scan.documents.isEmpty();
    scan.support = mergeSupport(scan.support);
    scan.warnings.append(scan.support.warnings);
    if (scan.documents.isEmpty() && scan.support.packedLocalizationDetected)
    {
        scan.warnings.append(QStringLiteral("Localization appears packed. Pack modification is not supported without a recipe-approved safe path."));
    }
    return scan;
}

PackBuildResult UnrealEngineLocalizationAdapter::buildTranslatedPack(const EngineLocalizationScanResult &scan,
                                                                     const QString &targetLanguage) const
{
    LocalizationTranslationBatcher batcher;
    return buildPackCommon(scan, engineName(), EngineKind::Unreal, targetLanguage, batcher);
}

ValidationResult UnrealEngineLocalizationAdapter::validatePack(const QString &packPath) const
{
    ValidationResult result;
    result.success = QFileInfo::exists(QDir(packPath).filePath(QStringLiteral("manifest.json")));
    return result;
}

ApplyPlan UnrealEngineLocalizationAdapter::getApplyPlan(const TranslationPackManifest &manifest, const QString &gameRoot) const
{
    ApplyPlan plan;
    plan.riskLevel = RiskLevel::ReviewRequired;
    plan.requiresUserConfirmation = true;
    plan.reason = QStringLiteral("Unreal loose localization files only; packed archives are never modified");
    if (!manifest.packedFilesDetected.isEmpty() && manifest.translatedFiles.isEmpty())
    {
        plan.blockedReason = QStringLiteral("Localization appears packed. Pack modification is not supported without a recipe-approved safe path.");
        plan.riskLevel = RiskLevel::Blocked;
        return plan;
    }
    for (const QString &rel : manifest.translatedFiles)
    {
        if (manifest.addedFiles.contains(rel))
        {
            plan.filesToAdd.append(rel);
        }
        else
        {
            plan.filesToReplace.append(rel);
            plan.filesToBackup.append(rel);
        }
    }
    Q_UNUSED(gameRoot)
    return plan;
}

QString GenericEngineLocalizationAdapter::engineName() const { return QStringLiteral("GenericEngineLocalizationAdapter"); }

EngineSupportReport GenericEngineLocalizationAdapter::detectSupport(const QString &gameRoot) const
{
    EngineSupportReport report;
    report.engine = EngineKind::Generic;
    report.confidence = QDir(gameRoot).exists() ? 0.2 : 0.0;
    return report;
}

EngineLocalizationScanResult GenericEngineLocalizationAdapter::scanLocalization(const QString &gameRoot,
                                                                                const GameTranslationRecipe &recipe) const
{
    EngineLocalizationScanResult scan;
    scan.gameRoot = normalizedPath(gameRoot);
    scan.support = detectSupport(gameRoot);
    scan.support.requiredRecipeId = recipe.recipeId;
    const auto adapters = textAdapters();
    const QStringList files = scanFiles(gameRoot, safeTextSuffixes());
    for (const QString &file : files)
    {
        if (!isUnderLocalizationArea(gameRoot, file))
        {
            continue;
        }
        if (looksBinary(readFileBytes(file)))
        {
            scan.unsupportedFiles.append(relativePathForRoot(gameRoot, file));
            continue;
        }
        const ILocalizationFormatAdapter *adapter = adapterForFile(file, adapters);
        if (adapter == nullptr)
        {
            continue;
        }
        LocalizationDocument document = adapter->read(file, gameRoot, recipe.recipeId);
        if (!document.entries.isEmpty())
        {
            scan.supportedFiles.append(document.relativePath);
            scan.documents.append(document);
        }
    }
    scan.support.supportedPaths = scan.supportedFiles;
    scan.support.unsupportedPaths = scan.unsupportedFiles;
    scan.support.looseLocalizationDetected = !scan.documents.isEmpty();
    scan.support = mergeSupport(scan.support);
    return scan;
}

PackBuildResult GenericEngineLocalizationAdapter::buildTranslatedPack(const EngineLocalizationScanResult &scan,
                                                                      const QString &targetLanguage) const
{
    LocalizationTranslationBatcher batcher;
    return buildPackCommon(scan, engineName(), EngineKind::Generic, targetLanguage, batcher);
}

ValidationResult GenericEngineLocalizationAdapter::validatePack(const QString &packPath) const
{
    ValidationResult result;
    result.success = QFileInfo::exists(QDir(packPath).filePath(QStringLiteral("manifest.json")));
    return result;
}

ApplyPlan GenericEngineLocalizationAdapter::getApplyPlan(const TranslationPackManifest &manifest, const QString &gameRoot) const
{
    ApplyPlan plan;
    plan.riskLevel = RiskLevel::ReviewRequired;
    plan.requiresUserConfirmation = true;
    plan.reason = QStringLiteral("Generic safe text files only");
    for (const QString &rel : manifest.translatedFiles)
    {
        plan.filesToReplace.append(rel);
        plan.filesToBackup.append(rel);
    }
    Q_UNUSED(gameRoot)
    return plan;
}

EngineAdapterRegistry::EngineAdapterRegistry() = default;

const IEngineLocalizationAdapter *EngineAdapterRegistry::bestAdapter(const QString &gameRoot, const EngineKind detectedEngine) const
{
    Q_UNUSED(gameRoot)
    switch (detectedEngine)
    {
    case EngineKind::Unity:
        return &m_unity;
    case EngineKind::Unreal:
        return &m_unreal;
    case EngineKind::Generic:
    case EngineKind::Unknown:
    default:
        return &m_generic;
    }
}

void LocalizationTranslationBatcher::setApiKey(const QString &apiKey) { m_apiKey = apiKey.trimmed(); }
void LocalizationTranslationBatcher::setModel(const QString &model) { m_model = model.trimmed(); }
QString LocalizationTranslationBatcher::providerName() const
{
    if (m_apiKey.trimmed().isEmpty())
    {
        return QStringLiteral("None");
    }
    return isMockLocalizationProviderKey(m_apiKey) ? QStringLiteral("Mock") : QStringLiteral("NativePackOffline");
}
bool LocalizationTranslationBatcher::providerConfigured() const { return !m_apiKey.trimmed().isEmpty(); }
QString LocalizationTranslationBatcher::modelUsed() const
{
    return m_model.trimmed().isEmpty() ? QStringLiteral("native-pack-offline") : m_model.trimmed();
}
LocalizationTranslationBatcher::ProviderBatchResult LocalizationTranslationBatcher::lastProviderResult() const
{
    return m_lastProviderResult;
}

QString LocalizationTranslationBatcher::translateEntry(const LocalizationEntry &entry) const
{
    const QString glossary = ArabicGameGlossary::translateIfKnown(entry.sourceText);
    if (!glossary.isEmpty())
    {
        return glossary;
    }
    QString text = entry.sourceText;
    const auto glossaryEntries = ArabicGameGlossary::entries();
    for (auto it = glossaryEntries.constBegin(); it != glossaryEntries.constEnd(); ++it)
    {
        text.replace(QRegularExpression(QStringLiteral("\\b%1\\b").arg(QRegularExpression::escape(it.key()))), it.value());
    }
    if (text != entry.sourceText)
    {
        return text;
    }
    return entry.sourceText;
}

QVector<LocalizationDocument> LocalizationTranslationBatcher::translateDocuments(QVector<LocalizationDocument> documents,
                                                                                 QStringList *failedEntries) const
{
    ProviderBatchResult providerResult;
    providerResult.providerName = providerName();
    providerResult.providerConfigured = providerConfigured();
    providerResult.modelUsed = modelUsed();
    for (LocalizationDocument &document : documents)
    {
        for (int entryIndex = 0; entryIndex < document.entries.size(); ++entryIndex)
        {
            LocalizationEntry &entry = document.entries[entryIndex];
            if (!entry.shouldTranslate)
            {
                entry.translatedText = entry.sourceText;
                continue;
            }
            if (isMockLocalizationProviderKey(m_apiKey))
            {
                const QHash<QString, QString> mapping = parseMockLocalizationMapping(m_apiKey);
                providerResult.translations.insert(entry.stableId, mockLocalizationValueFor(entry.sourceText, mapping));
            }
            else
            {
                providerResult.translations.insert(entry.stableId, translateEntry(entry));
            }
        }
    }

    if (providerResult.translations.isEmpty())
    {
        providerResult.requestStatus = QStringLiteral("not attempted");
        providerResult.errorCategory = QStringLiteral("empty_batch");
        providerResult.safeErrorMessage = QStringLiteral("No text blocks were available for translation.");
    }
    else if (!providerResult.providerConfigured)
    {
        providerResult.requestStatus = QStringLiteral("failed");
        providerResult.errorCategory = QStringLiteral("missing_provider_config");
        providerResult.safeErrorMessage = QStringLiteral("Native pack translation provider is not configured.");
    }
    else if (m_apiKey.trimmed().startsWith(QStringLiteral("mock-fail"), Qt::CaseInsensitive))
    {
        providerResult.requestStatus = QStringLiteral("failed");
        providerResult.errorCategory = QStringLiteral("mock_provider_failure");
        providerResult.safeErrorMessage = QStringLiteral("Mock provider failure.");
    }
    else
    {
        providerResult.success = true;
        providerResult.requestStatus = QStringLiteral("success");
    }
    m_lastProviderResult = providerResult;
    for (int documentIndex = 0; documentIndex < documents.size(); ++documentIndex)
    {
        LocalizationDocument &document = documents[documentIndex];
        for (LocalizationEntry &entry : document.entries)
        {
            if (!entry.shouldTranslate)
            {
                continue;
            }
            QString candidate = providerResult.translations.value(entry.stableId);
            if (providerResult.success && candidate.trimmed().isEmpty())
            {
                candidate = translateEntry(entry);
            }
            if (candidate.trimmed().isEmpty())
            {
                entry.translatedText = entry.sourceText;
                entry.skipReason = providerResult.safeErrorMessage;
                continue;
            }
            QStringList missing;
            if (!LocalizationStringFilter::placeholdersPreserved(entry.sourceText, candidate, &missing))
            {
                entry.translatedText = entry.sourceText;
                entry.skipReason = QStringLiteral("placeholder_validation_failed:%1").arg(missing.join(QLatin1Char(',')));
                if (failedEntries != nullptr)
                {
                    failedEntries->append(entry.stableId);
                }
                continue;
            }
            entry.translatedText = candidate;
        }
    }
    if (!providerResult.success)
    {
        for (LocalizationDocument &document : documents)
        {
            for (LocalizationEntry &entry : document.entries)
            {
                if (entry.shouldTranslate)
                {
                    entry.skipReason = providerResult.safeErrorMessage;
                    if (failedEntries != nullptr)
                    {
                        failedEntries->append(entry.stableId);
                    }
                }
            }
        }
    }
    return documents;
}

ApplyResult TranslationPackApplier::apply(const TranslationPackManifest &manifest, const QString &gameRoot) const
{
    ApplyResult result;
    const QString stamp = QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss"));
    const QString backupRoot = QDir(appDataBackupRoot()).filePath(QStringLiteral("%1/%2").arg(manifest.recipeId, stamp));
    QDir(backupRoot).mkpath(QStringLiteral("."));
    result.backupPath = backupRoot;

    for (const QString &sourceRel : manifest.sourceFiles)
    {
        const QString originalPath = QDir(gameRoot).filePath(sourceRel);
        if (!QFileInfo::exists(originalPath))
        {
            continue;
        }
        if (checksumForFile(originalPath) != manifest.originalChecksums.value(sourceRel))
        {
            result.errors.append(QStringLiteral("Original changed since build: %1").arg(sourceRel));
            return result;
        }
        const QString backupPath = QDir(backupRoot).filePath(sourceRel);
        ensureParent(backupPath);
        if (!QFile::copy(originalPath, backupPath))
        {
            result.errors.append(QStringLiteral("Backup failed: %1").arg(sourceRel));
            return result;
        }
    }

    TranslationPackManifest backupManifest = manifest;
    backupManifest.backupPath = backupRoot;
    backupManifest.applyStatus = QStringLiteral("backup_created");
    backupManifest.manifestPath = QDir(backupRoot).filePath(QStringLiteral("backup_manifest.json"));
    writeManifest(backupManifest, backupManifest.manifestPath);

    for (const QString &translatedRel : manifest.translatedFiles)
    {
        const QString sourcePackPath = QDir(manifest.packRootPath).filePath(translatedRel);
        const QString destination = QDir(gameRoot).filePath(translatedRel);
        ensureParent(destination);
        if (QFileInfo::exists(destination))
        {
            QFile::remove(destination);
        }
        if (!QFile::copy(sourcePackPath, destination))
        {
            result.errors.append(QStringLiteral("Apply failed: %1").arg(translatedRel));
            return result;
        }
        result.appliedFiles.append(translatedRel);
    }
    result.success = result.errors.isEmpty();
    return result;
}

RestoreResult TranslationPackRestorer::restore(const QString &backupManifestPath, const QString &gameRoot) const
{
    RestoreResult result;
    bool ok = false;
    const TranslationPackManifest manifest = readManifest(backupManifestPath, &ok);
    if (!ok)
    {
        result.errors.append(QStringLiteral("Unable to read backup manifest"));
        return result;
    }
    for (const QString &sourceRel : manifest.sourceFiles)
    {
        const QString backupPath = QDir(manifest.backupPath).filePath(sourceRel);
        const QString destination = QDir(gameRoot).filePath(sourceRel);
        if (!QFileInfo::exists(backupPath))
        {
            result.errors.append(QStringLiteral("Missing backup: %1").arg(sourceRel));
            continue;
        }
        ensureParent(destination);
        if (QFileInfo::exists(destination))
        {
            QFile::remove(destination);
        }
        if (!QFile::copy(backupPath, destination))
        {
            result.errors.append(QStringLiteral("Restore failed: %1").arg(sourceRel));
            continue;
        }
        if (checksumForFile(destination) != manifest.originalChecksums.value(sourceRel))
        {
            result.errors.append(QStringLiteral("Restored checksum mismatch: %1").arg(sourceRel));
            continue;
        }
        result.restoredFiles.append(sourceRel);
    }
    result.success = result.errors.isEmpty();
    return result;
}

void LocalizationPackService::setApiKey(const QString &apiKey) { m_batcher.setApiKey(apiKey); }
void LocalizationPackService::setModel(const QString &model) { m_batcher.setModel(model); }

EngineLocalizationScanResult LocalizationPackService::scanGame(const QString &gameRoot) const
{
    GameEngineDetector detector;
    const EngineSupportReport detection = detector.detect(gameRoot);
    const GameTranslationRecipe recipe = m_recipes.matchRecipe(gameRoot, detection.engine);
    const IEngineLocalizationAdapter *adapter = m_engines.bestAdapter(gameRoot, detection.engine);
    EngineLocalizationScanResult scan = adapter->scanLocalization(gameRoot, recipe);
    scan.support.engine = detection.engine == EngineKind::Unknown ? scan.support.engine : detection.engine;
    scan.support.confidence = qMax(scan.support.confidence, detection.confidence);
    if (recipe.recipeId == QStringLiteral("wuthering_waves_template") && scan.documents.isEmpty())
    {
        scan.support.supportStatus = EngineSupportStatus::DetectedUnsupported;
        scan.support.canBuild = false;
        scan.support.canApply = false;
        scan.warnings.append(QStringLiteral("Wuthering Waves detected. A native pack recipe exists, but no safe writable localization path is supported by this build. No files were modified."));
    }
    return scan;
}

PackBuildResult LocalizationPackService::buildArabicPack(const EngineLocalizationScanResult &scan) const
{
    if (!m_batcher.providerConfigured())
    {
        PackBuildResult result;
        result.translationProvider = m_batcher.providerName();
        result.translationProviderConfigured = false;
        result.lastTranslationRequestStatus = QStringLiteral("failed");
        result.lastProviderError = QStringLiteral("Native pack translation provider is not configured.");
        result.lastModelUsed = m_batcher.modelUsed();
        result.error = result.lastProviderError;
        return result;
    }
    const IEngineLocalizationAdapter *adapter = m_engines.bestAdapter(scan.gameRoot, scan.support.engine);
    EngineLocalizationScanResult translatedScan = scan;
    translatedScan.documents = m_batcher.translateDocuments(scan.documents);
    const LocalizationTranslationBatcher::ProviderBatchResult providerResult = m_batcher.lastProviderResult();
    if (!providerResult.success)
    {
        PackBuildResult result;
        result.translationProvider = providerResult.providerName;
        result.translationProviderConfigured = providerResult.providerConfigured;
        result.lastTranslationRequestStatus = providerResult.requestStatus;
        result.lastProviderError = providerResult.safeErrorMessage;
        result.lastModelUsed = providerResult.modelUsed;
        result.error = providerResult.safeErrorMessage;
        return result;
    }
    PackBuildResult result = buildPackCommon(translatedScan, adapter->engineName(), scan.support.engine, QStringLiteral("Arabic"), m_batcher);
    result.translationProvider = m_batcher.providerName();
    result.translationProviderConfigured = m_batcher.providerConfigured();
    result.lastTranslationRequestStatus = providerResult.requestStatus;
    result.lastProviderError = providerResult.safeErrorMessage;
    result.lastModelUsed = m_batcher.modelUsed();
    result.manifest.translationProvider = result.translationProvider;
    result.manifest.translationProviderConfigured = result.translationProviderConfigured;
    result.manifest.lastTranslationRequestStatus = result.lastTranslationRequestStatus;
    result.manifest.lastModelUsed = result.lastModelUsed;
    return result;
}

ApplyResult LocalizationPackService::applyPack(const TranslationPackManifest &manifest, const QString &gameRoot) const
{
    if (manifest.translatedFiles.isEmpty())
    {
        ApplyResult result;
        result.errors.append(QStringLiteral("Manifest has no translated files"));
        return result;
    }
    TranslationPackApplier applier;
    return applier.apply(manifest, gameRoot);
}

RestoreResult LocalizationPackService::restoreLatest(const QString &gameRoot, const QString &recipeId) const
{
    QDir root(QDir(appDataBackupRoot()).filePath(recipeId));
    const QStringList dirs = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    RestoreResult result;
    if (dirs.isEmpty())
    {
        result.errors.append(QStringLiteral("No backup available"));
        return result;
    }
    const QString latest = dirs.last();
    TranslationPackRestorer restorer;
    return restorer.restore(root.filePath(latest + QStringLiteral("/backup_manifest.json")), gameRoot);
}

QString LocalizationPackService::writeDiagnostics(const EngineLocalizationScanResult &scan,
                                                  const PackBuildResult *build,
                                                  const ApplyResult *apply,
                                                  const RestoreResult *restore) const
{
    QDir().mkpath(QStringLiteral("diagnostics"));
    const QString path = QStringLiteral("diagnostics/native_translation_pack_report.md");
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
    {
        return {};
    }
    QTextStream out(&file);
    out << "# Native Translation Pack Report\n\n";
    out << "- selected game folder hash: " << pathHash(scan.gameRoot) << "\n";
    out << "- detected engine: " << engineKindLabel(scan.support.engine) << "\n";
    out << "- engine confidence: " << QString::number(scan.support.confidence, 'f', 2) << "\n";
    out << "- support status: " << supportStatusLabel(scan.support.supportStatus) << "\n";
    out << "- scan mode: dry-run\n";
    out << "- supported files: " << scan.supportedFiles.size() << "\n";
    out << "- unsupported files: " << scan.unsupportedFiles.size() << "\n";
    out << "- binary resources detected: " << scan.support.binaryAssetsDetected.size() << "\n";
    out << "- packed resources detected: " << scan.support.packedResourcesDetected.size() << "\n";
    int entries = 0;
    int skipped = 0;
    for (const LocalizationDocument &document : scan.documents)
    {
        entries += document.entries.size();
        for (const LocalizationEntry &entry : document.entries)
        {
            if (!entry.shouldTranslate)
            {
                ++skipped;
            }
        }
    }
    out << "- extracted documents: " << scan.documents.size() << "\n";
    out << "- extracted string count: " << entries << "\n";
    out << "- skipped string count: " << skipped << "\n";
    if (build != nullptr)
    {
        out << "- translated string count: " << (entries - skipped - build->manifest.failedEntries.size()) << "\n";
        out << "- failed string count: " << build->manifest.failedEntries.size() << "\n";
        out << "- build output path: " << (build->packRootPath.isEmpty() ? QStringLiteral("-") : QStringLiteral("[redacted-app-data]")) << "\n";
        out << "- manifest path: " << (build->manifestPath.isEmpty() ? QStringLiteral("-") : QStringLiteral("[redacted-app-data]/manifest.json")) << "\n";
        out << "- apply plan: " << build->manifest.applyStrategy << "\n";
        out << "- translation provider: " << build->translationProvider << "\n";
        out << "- provider configured: " << (build->translationProviderConfigured ? QStringLiteral("yes") : QStringLiteral("no")) << "\n";
        out << "- last translation request: " << build->lastTranslationRequestStatus << "\n";
        out << "- last provider error: " << build->lastProviderError << "\n";
        out << "- last model used: " << build->lastModelUsed << "\n";
    }
    if (apply != nullptr)
    {
        out << "- backup path: " << (apply->backupPath.isEmpty() ? QStringLiteral("-") : QStringLiteral("[redacted-app-data]/backups")) << "\n";
        out << "- applied files: " << apply->appliedFiles.size() << "\n";
    }
    if (restore != nullptr)
    {
        out << "- restore status: " << (restore->success ? QStringLiteral("success") : QStringLiteral("failed")) << "\n";
    }
    out << "\n## Warnings\n";
    for (const QString &warning : scan.warnings + scan.support.warnings)
    {
        out << "- " << warning << "\n";
    }
    out << "\nFull game text is intentionally omitted.\n";
    return path;
}

bool writeManifest(const TranslationPackManifest &manifest, const QString &path)
{
    return writeBytes(path, QJsonDocument(manifestToJson(manifest)).toJson(QJsonDocument::Indented));
}

TranslationPackManifest readManifest(const QString &path, bool *ok)
{
    TranslationPackManifest manifest;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(readFileBytes(path), &error);
    if (ok != nullptr)
    {
        *ok = error.error == QJsonParseError::NoError && document.isObject();
    }
    if (error.error != QJsonParseError::NoError || !document.isObject())
    {
        return manifest;
    }
    const QJsonObject object = document.object();
    auto readArray = [&object](const QString &key) {
        QStringList values;
        for (const QJsonValue &value : object.value(key).toArray())
        {
            values.append(value.toString());
        }
        return values;
    };
    auto readMap = [&object](const QString &key) {
        QMap<QString, QString> values;
        const QJsonObject map = object.value(key).toObject();
        for (auto it = map.constBegin(); it != map.constEnd(); ++it)
        {
            values.insert(it.key(), it.value().toString());
        }
        return values;
    };
    manifest.recipeId = object.value(QStringLiteral("recipeId")).toString();
    manifest.gameName = object.value(QStringLiteral("gameName")).toString();
    manifest.detectedEngine = engineFromLabel(object.value(QStringLiteral("detectedEngine")).toString());
    manifest.gamePathHash = object.value(QStringLiteral("gamePathHash")).toString();
    manifest.targetLanguage = object.value(QStringLiteral("targetLanguage")).toString();
    manifest.sourceLanguage = object.value(QStringLiteral("sourceLanguage")).toString();
    manifest.createdAt = QDateTime::fromString(object.value(QStringLiteral("createdAt")).toString(), Qt::ISODate);
    manifest.sourceFiles = readArray(QStringLiteral("sourceFiles"));
    manifest.translatedFiles = readArray(QStringLiteral("translatedFiles"));
    manifest.originalChecksums = readMap(QStringLiteral("originalChecksums"));
    manifest.translatedChecksums = readMap(QStringLiteral("translatedChecksums"));
    manifest.adapterPerFile = readMap(QStringLiteral("adapterPerFile"));
    manifest.skippedFiles = readArray(QStringLiteral("skippedFiles"));
    manifest.failedEntries = readArray(QStringLiteral("failedEntries"));
    manifest.warnings = readArray(QStringLiteral("warnings"));
    manifest.applyStatus = object.value(QStringLiteral("applyStatus")).toString();
    manifest.backupPath = object.value(QStringLiteral("backupPath")).toString();
    manifest.restoreStatus = object.value(QStringLiteral("restoreStatus")).toString();
    manifest.engineAdapterName = object.value(QStringLiteral("engineAdapterName")).toString();
    manifest.engineSupportStatus = supportStatusFromLabel(object.value(QStringLiteral("engineSupportStatus")).toString());
    manifest.applyStrategy = object.value(QStringLiteral("applyStrategy")).toString();
    manifest.addedFiles = readArray(QStringLiteral("addedFiles"));
    manifest.replacedFiles = readArray(QStringLiteral("replacedFiles"));
    manifest.unsupportedEngineFiles = readArray(QStringLiteral("unsupportedEngineFiles"));
    manifest.binaryFilesDetected = readArray(QStringLiteral("binaryFilesDetected"));
    manifest.packedFilesDetected = readArray(QStringLiteral("packedFilesDetected"));
    manifest.cultureCode = object.value(QStringLiteral("cultureCode")).toString();
    manifest.adapterVersions = readMap(QStringLiteral("adapterVersions"));
    manifest.translationProvider = object.value(QStringLiteral("translationProvider")).toString(QStringLiteral("None"));
    manifest.translationProviderConfigured = object.value(QStringLiteral("translationProviderConfigured")).toBool();
    manifest.lastTranslationRequestStatus = object.value(QStringLiteral("lastTranslationRequestStatus")).toString(QStringLiteral("not attempted"));
    manifest.lastProviderError = object.value(QStringLiteral("lastProviderError")).toString();
    manifest.lastModelUsed = object.value(QStringLiteral("lastModelUsed")).toString();
    manifest.packRootPath = object.value(QStringLiteral("packRootPath")).toString();
    manifest.manifestPath = object.value(QStringLiteral("manifestPath")).toString();
    return manifest;
}

} // namespace LocalizationPack
