#include "character_intelligence/game_context_detector.h"

#include <QFileInfo>
#include <QRegularExpression>
#include <QStringList>

namespace CharacterIntelligence
{

namespace
{

QString normalizeText(QString text)
{
    text = text.toCaseFolded();
    text.replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" "));
    return text.simplified();
}

QString normalizeExecutable(QString text)
{
    text = QFileInfo(text.trimmed()).fileName();
    if (text.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive))
    {
        text.chop(4);
    }
    return normalizeText(text);
}

bool containsFragment(const QString &haystack, const QString &needle)
{
    const QString normalizedNeedle = normalizeText(needle);
    if (haystack.isEmpty() || normalizedNeedle.isEmpty())
    {
        return false;
    }
    return QStringLiteral(" %1 ").arg(haystack).contains(QStringLiteral(" %1 ").arg(normalizedNeedle));
}

QString bestVisibleName(const GameDetectionResult &detection)
{
    if (!detection.windowTitle.trimmed().isEmpty())
    {
        return detection.windowTitle.trimmed();
    }
    if (!detection.processName.trimmed().isEmpty())
    {
        return QFileInfo(detection.processName).completeBaseName();
    }
    return QStringLiteral("Unknown application");
}

void applyDetectionMetadata(LiveGameContextState &state, const GameDetectionResult &detection)
{
    state.processId = detection.processId;
    state.executableName = detection.processName.trimmed();
    if (state.executableName.isEmpty())
    {
        state.executableName = QFileInfo(detection.executablePath).fileName();
    }
    state.windowTitle = detection.windowTitle.trimmed();
    state.windowHandle = detection.windowHandle;
}

LiveGameContextSourceType sourceTypeForDetection(const GameDetectionResult &detection, const GameRegistryMatch &match)
{
    if (match.strongExecutableMatch || !detection.processName.trimmed().isEmpty())
    {
        return LiveGameContextSourceType::ProcessContext;
    }
    if (match.exactTitleMatch || match.titleFragmentMatchCount > 0 || !detection.windowTitle.trimmed().isEmpty())
    {
        return LiveGameContextSourceType::WindowContext;
    }
    return LiveGameContextSourceType::Unknown;
}

} // namespace

bool GameContextDetector::loadRegistry(const QString &registryPath, QString *errorMessage)
{
    return m_registry.loadFromFile(registryPath, errorMessage);
}

void GameContextDetector::setProviderMatchProfiles(const QVector<GameContextMatchProfile> &profiles)
{
    m_providerProfiles = profiles;
}

LiveGameContextState GameContextDetector::detectCurrentContext()
{
    /*
    Lightweight runtime context only. This reads foreground process/window metadata
    through the existing safe detector and maps it through registry/provider
    signatures. Future scanner systems can feed LiveGameContextState directly,
    but this layer intentionally does not do OCR, screenshot parsing, memory reads,
    injection, hooks, or anti-cheat-sensitive inspection.
    */
    const GameDetectionResult detection = m_detector.detectForegroundGame();
    if (!detection.isValid())
    {
        LiveGameContextState state;
        applyDetectionMetadata(state, detection);
        state.contextState = LiveGameContextStateId::NoGameDetected;
        state.sourceType = LiveGameContextSourceType::Unknown;
        state.detectionConfidence = detection.confidence;
        state.sourceDetail = detection.rejectionReason;
        state.detectionSummary = QStringLiteral("No supported foreground game context was detected.");
        return state;
    }

    if (!m_registry.isEmpty())
    {
        const GameRegistryMatch match = m_registry.resolve(detection);
        if (match.isValid())
        {
            return stateFromRegistryMatch(detection, match);
        }
    }

    const LiveGameContextState providerState = stateFromProviderProfiles(detection);
    if (providerState.contextState != LiveGameContextStateId::NoGameDetected)
    {
        return providerState;
    }

    return unsupportedState(detection);
}

void GameContextDetector::reset()
{
    m_detector.reset();
}

LiveGameContextState GameContextDetector::stateFromRegistryMatch(const GameDetectionResult &detection,
                                                                 const GameRegistryMatch &match) const
{
    LiveGameContextState state;
    applyDetectionMetadata(state, detection);
    state.currentGameId = match.gameId;
    state.currentGameDisplayName = match.displayName;
    state.contextState = LiveGameContextStateId::GameDetected;
    state.sourceType = sourceTypeForDetection(detection, match);
    state.detectionConfidence = qMin(0.99, (detection.confidence * 0.35) + (match.confidence * 0.65));
    state.sourceDetail = QStringLiteral("registry:%1").arg(match.reason);
    state.detectionSummary = QStringLiteral("Registry matched active context to %1. Character context is not detected yet.")
                                 .arg(match.displayName);
    return state;
}

LiveGameContextState GameContextDetector::stateFromProviderProfiles(const GameDetectionResult &detection) const
{
    const QString normalizedSignature = normalizeText(detection.normalizedSignature);
    const QString normalizedTitle = normalizeText(detection.windowTitle);
    const QString normalizedProcess = normalizeExecutable(detection.processName);

    LiveGameContextState bestState;
    double bestScore = 0.0;

    for (const GameContextMatchProfile &profile : m_providerProfiles)
    {
        if (!profile.supported || profile.gameId.trimmed().isEmpty())
        {
            continue;
        }

        double score = 0.0;
        QStringList reasons;
        for (const QString &executable : profile.executableNames)
        {
            if (!normalizedProcess.isEmpty() && normalizedProcess == normalizeExecutable(executable))
            {
                score += 0.72;
                reasons.append(QStringLiteral("provider_exe"));
                break;
            }
        }
        for (const QString &fragment : profile.titleFragments)
        {
            if (containsFragment(normalizedTitle, fragment))
            {
                score += 0.22;
                reasons.append(QStringLiteral("provider_title"));
                break;
            }
        }
        for (const QString &alias : profile.aliases)
        {
            if (containsFragment(normalizedSignature, alias))
            {
                score += 0.16;
                reasons.append(QStringLiteral("provider_alias"));
                break;
            }
        }

        if (score > bestScore && score >= 0.30)
        {
            bestScore = score;
            applyDetectionMetadata(bestState, detection);
            bestState.currentGameId = profile.gameId;
            bestState.currentGameDisplayName = profile.displayName.trimmed().isEmpty() ? profile.gameId : profile.displayName;
            bestState.contextState = LiveGameContextStateId::GameDetected;
            bestState.sourceType = score >= 0.70 ? LiveGameContextSourceType::ProcessContext : LiveGameContextSourceType::WindowContext;
            bestState.detectionConfidence = qMin(0.96, (detection.confidence * 0.35) + (score * 0.65));
            bestState.sourceDetail = QStringLiteral("provider:%1").arg(reasons.join(QLatin1Char('+')));
            bestState.detectionSummary = QStringLiteral("Provider metadata matched active context to %1. Character context is not detected yet.")
                                             .arg(bestState.currentGameDisplayName);
        }
    }

    return bestState;
}

LiveGameContextState GameContextDetector::unsupportedState(const GameDetectionResult &detection) const
{
    LiveGameContextState state;
    applyDetectionMetadata(state, detection);
    state.currentGameDisplayName = bestVisibleName(detection);
    state.contextState = LiveGameContextStateId::UnsupportedGame;
    state.sourceType = !detection.processName.trimmed().isEmpty()
        ? LiveGameContextSourceType::ProcessContext
        : LiveGameContextSourceType::WindowContext;
    state.detectionConfidence = detection.confidence;
    state.sourceDetail = QStringLiteral("unmatched:%1").arg(detection.processName);
    state.detectionSummary = QStringLiteral("Foreground application was detected but is not mapped in the LiveGame registry.");
    return state;
}

} // namespace CharacterIntelligence
