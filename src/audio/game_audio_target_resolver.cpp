#include "audio/game_audio_target_resolver.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QCoreApplication>
#include <QRegularExpression>
#include <QStringList>
#include <QVector>

#include "core/logging.h"
#include "core/utility.h"

#include <QtCore/qt_windows.h>
#include <TlHelp32.h>

#include <string>

namespace
{

struct ProcessInfo
{
    quint32 processId = 0;
    quint32 parentProcessId = 0;
    QString executablePath;
};

QString queryProcessPath(const quint32 processId)
{
    if (processId == 0)
    {
        return {};
    }

    HANDLE processHandle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, processId);
    if (processHandle == nullptr)
    {
        return {};
    }

    std::wstring buffer(static_cast<size_t>(MAX_PATH), L'\0');
    DWORD bufferSize = static_cast<DWORD>(buffer.size());
    QString executablePath;
    if (QueryFullProcessImageNameW(processHandle, 0, buffer.data(), &bufferSize) != FALSE && bufferSize > 0)
    {
        executablePath = QString::fromWCharArray(buffer.data(), static_cast<int>(bufferSize)).trimmed();
    }

    CloseHandle(processHandle);
    return executablePath;
}

QHash<quint32, ProcessInfo> snapshotProcesses()
{
    QHash<quint32, ProcessInfo> processes;

    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return processes;
    }

    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    if (Process32FirstW(snapshot, &entry) == FALSE)
    {
        CloseHandle(snapshot);
        return processes;
    }

    do
    {
        ProcessInfo info;
        info.processId = entry.th32ProcessID;
        info.parentProcessId = entry.th32ParentProcessID;
        info.executablePath = queryProcessPath(info.processId);
        processes.insert(info.processId, info);
    } while (Process32NextW(snapshot, &entry) != FALSE);

    CloseHandle(snapshot);
    return processes;
}

bool isDescendantOrSelf(const quint32 processId,
                        const quint32 rootProcessId,
                        const QHash<quint32, ProcessInfo> &processes)
{
    if (processId == 0 || rootProcessId == 0)
    {
        return false;
    }

    quint32 current = processId;
    while (current != 0)
    {
        if (current == rootProcessId)
        {
            return true;
        }

        const auto it = processes.constFind(current);
        if (it == processes.cend() || it->parentProcessId == current)
        {
            break;
        }
        current = it->parentProcessId;
    }

    return false;
}

QVector<quint32> ancestorChain(quint32 processId, const QHash<quint32, ProcessInfo> &processes)
{
    QVector<quint32> chain;
    quint32 current = processId;
    while (current != 0)
    {
        chain.append(current);
        const auto it = processes.constFind(current);
        if (it == processes.cend() || it->parentProcessId == current)
        {
            break;
        }
        current = it->parentProcessId;
    }
    return chain;
}

quint32 lowestCommonAncestor(const QVector<quint32> &processIds,
                             const QHash<quint32, ProcessInfo> &processes,
                             const quint32 boundedRootProcessId)
{
    if (processIds.isEmpty())
    {
        return 0;
    }

    QVector<quint32> referenceChain = ancestorChain(processIds.constFirst(), processes);
    for (const quint32 candidate : referenceChain)
    {
        if (boundedRootProcessId != 0 && !isDescendantOrSelf(candidate, boundedRootProcessId, processes))
        {
            continue;
        }

        bool sharedByAll = true;
        for (int index = 1; index < processIds.size(); ++index)
        {
            if (!ancestorChain(processIds.at(index), processes).contains(candidate))
            {
                sharedByAll = false;
                break;
            }
        }

        if (sharedByAll)
        {
            return candidate;
        }
    }

    return boundedRootProcessId != 0 ? boundedRootProcessId : processIds.constFirst();
}

QString normalizedBaseName(const QString &path)
{
    return Utility::normalizeComparableText(QFileInfo(path).completeBaseName());
}

bool isSelfExecutable(const QString &path)
{
    if (path.trimmed().isEmpty())
    {
        return false;
    }

    const QString applicationPath = QCoreApplication::applicationFilePath().trimmed();
    if (!applicationPath.isEmpty()
        && QString::compare(QDir::toNativeSeparators(path).trimmed(),
                            QDir::toNativeSeparators(applicationPath).trimmed(),
                            Qt::CaseInsensitive) == 0)
    {
        return true;
    }

    const QString applicationBaseName = normalizedBaseName(applicationPath);
    const QString candidateBaseName = normalizedBaseName(path);
    return !applicationBaseName.isEmpty() && applicationBaseName == candidateBaseName;
}

QStringList identityTokens(const GameContextSnapshot &snapshot, const QString &targetExeBase)
{
    QStringList tokens;
    const QString normalizedGameName = Utility::normalizeComparableText(snapshot.activeGameDisplayName);
    if (!normalizedGameName.isEmpty())
    {
        tokens += normalizedGameName.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    }
    if (!targetExeBase.isEmpty())
    {
        tokens += targetExeBase.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    }
    tokens.removeAll(QString());
    tokens.removeDuplicates();
    return tokens;
}

bool matchesIdentity(const GameContextSnapshot &snapshot,
                     const GameAudioSessionInfo &session,
                     const QString &targetExeBase)
{
    if (isSelfExecutable(session.executablePath))
    {
        return false;
    }

    const QString sessionBaseName = normalizedBaseName(session.executablePath);
    if (!targetExeBase.isEmpty() && sessionBaseName == targetExeBase)
    {
        return true;
    }

    const QString normalizedGameName = Utility::normalizeComparableText(snapshot.activeGameDisplayName);
    if (!normalizedGameName.isEmpty() && !sessionBaseName.isEmpty())
    {
        return normalizedGameName.contains(sessionBaseName) || sessionBaseName.contains(normalizedGameName);
    }

    return false;
}

GameAudioBindCandidate buildCandidate(const quint32 processId,
                                      const quint32 treeRootProcessId,
                                      const QString &executablePath,
                                      const QString &reason,
                                      const bool hasActiveSession,
                                      const bool withinTargetTree,
                                      const bool targetProcessMatch)
{
    int score = 10;
    if (targetProcessMatch)
    {
        score += 35;
    }
    if (withinTargetTree)
    {
        score += 30;
    }
    if (hasActiveSession)
    {
        score += 25;
    }

    return GameAudioBindCandidate{processId,
                                  treeRootProcessId != 0 ? treeRootProcessId : processId,
                                  executablePath,
                                  reason,
                                  score,
                                  hasActiveSession,
                                  withinTargetTree,
                                  targetProcessMatch};
}

void logSessionMatch(const GameAudioSessionInfo &session,
                     const GameContextSnapshot &snapshot,
                     const QString &reason)
{
    logInfo(QStringLiteral("Audio"),
            QStringLiteral("GAME_AUDIO_BIND_SESSION_MATCH game=%1 pid=%2 exe=%3 active=%4 reason=%5")
                .arg(snapshot.activeGameId,
                     QString::number(session.processId),
                     session.executablePath,
                     session.active ? QStringLiteral("1") : QStringLiteral("0"),
                     reason));
}

} // namespace

GameAudioTargetSelection GameAudioTargetResolver::resolve(const GameContextSnapshot &snapshot,
                                                          const QVector<GameAudioSessionInfo> &sessions) const
{
    GameAudioTargetSelection selection;
    const QHash<quint32, ProcessInfo> processes = snapshotProcesses();
    const quint32 targetProcessId = snapshot.targetProcessId;
    const QString targetExecutablePath = snapshot.targetExecutablePath.trimmed();
    const QString targetExeBase = normalizedBaseName(targetExecutablePath);

    if (!snapshot.activeGameId.trimmed().isEmpty() && isSelfExecutable(targetExecutablePath))
    {
        logWarning(QStringLiteral("Audio"),
                   QStringLiteral("GAME_AUDIO_BIND_FAILED reason=self_target_mismatch game=%1 pid=%2 exe=%3 fallback=0")
                       .arg(snapshot.activeGameId,
                            QString::number(targetProcessId),
                            targetExecutablePath));
        return selection;
    }

    QVector<GameAudioSessionInfo> descendantMatches;
    QVector<GameAudioSessionInfo> identityMatches;

    for (const GameAudioSessionInfo &session : sessions)
    {
        if (session.processId == 0 || !session.active || session.systemSounds)
        {
            continue;
        }

        if (isSelfExecutable(session.executablePath))
        {
            continue;
        }

        const bool withinTargetTree = targetProcessId != 0
            && isDescendantOrSelf(session.processId, targetProcessId, processes);
        const bool identityMatch = matchesIdentity(snapshot, session, targetExeBase);

        if (withinTargetTree)
        {
            descendantMatches.append(session);
            logSessionMatch(session, snapshot, QStringLiteral("target_tree"));
        }
        else if (identityMatch)
        {
            identityMatches.append(session);
            logSessionMatch(session, snapshot, QStringLiteral("identity"));
        }
    }

    if (!descendantMatches.isEmpty())
    {
        QVector<quint32> sessionProcessIds;
        for (const GameAudioSessionInfo &session : descendantMatches)
        {
            selection.candidates.append(buildCandidate(session.processId,
                                                       session.processId,
                                                       session.executablePath,
                                                       QStringLiteral("active_descendant_session"),
                                                       true,
                                                       true,
                                                       session.processId == targetProcessId));
            sessionProcessIds.append(session.processId);
        }

        const quint32 selectedProcessId = descendantMatches.size() == 1
            ? descendantMatches.constFirst().processId
            : lowestCommonAncestor(sessionProcessIds, processes, targetProcessId);

        selection.valid = true;
        selection.processId = selectedProcessId;
        selection.treeRootProcessId = selectedProcessId;
        selection.executablePath = processes.value(selectedProcessId).executablePath.trimmed().isEmpty()
            ? descendantMatches.constFirst().executablePath
            : processes.value(selectedProcessId).executablePath;
        selection.reason = descendantMatches.size() == 1
            ? QStringLiteral("active_descendant_session")
            : QStringLiteral("active_descendant_lca");
        selection.hasActiveRenderSessions = true;
        return selection;
    }

    if (targetProcessId != 0)
    {
        const QVector<quint32> ancestors = ancestorChain(targetProcessId, processes);
        const QStringList tokens = identityTokens(snapshot, targetExeBase);
        for (int index = 1; index < ancestors.size(); ++index)
        {
            const quint32 ancestorProcessId = ancestors.at(index);
            QVector<GameAudioSessionInfo> ancestorMatches;
            for (const GameAudioSessionInfo &session : sessions)
            {
                if (session.processId == 0 || !session.active || session.systemSounds)
                {
                    continue;
                }

                if (!isDescendantOrSelf(session.processId, ancestorProcessId, processes))
                {
                    continue;
                }

                const QString sessionBaseName = normalizedBaseName(session.executablePath);
                bool tokenMatch = targetExeBase == sessionBaseName;
                if (!tokenMatch)
                {
                    for (const QString &token : tokens)
                    {
                        if (!token.isEmpty() && sessionBaseName.contains(token))
                        {
                            tokenMatch = true;
                            break;
                        }
                    }
                }

                if (tokenMatch)
                {
                    ancestorMatches.append(session);
                }
            }

            if (!ancestorMatches.isEmpty())
            {
                selection.valid = true;
                selection.processId = ancestorProcessId;
                selection.treeRootProcessId = ancestorProcessId;
                selection.executablePath = processes.value(ancestorProcessId).executablePath;
                selection.reason = QStringLiteral("ancestor_tree_session_match");
                selection.hasActiveRenderSessions = true;
                selection.usedAncestor = true;
                selection.candidates.append(buildCandidate(ancestorProcessId,
                                                           ancestorProcessId,
                                                           selection.executablePath,
                                                           QStringLiteral("ancestor_tree_session_match"),
                                                           true,
                                                           false,
                                                           false));
                return selection;
            }
        }
    }

    if (!identityMatches.isEmpty())
    {
        selection.valid = true;
        selection.processId = identityMatches.constFirst().processId;
        selection.treeRootProcessId = identityMatches.constFirst().processId;
        selection.executablePath = identityMatches.constFirst().executablePath;
        selection.reason = QStringLiteral("identity_session_match");
        selection.hasActiveRenderSessions = true;
        selection.candidates.append(buildCandidate(identityMatches.constFirst().processId,
                                                   identityMatches.constFirst().processId,
                                                   identityMatches.constFirst().executablePath,
                                                   QStringLiteral("identity_session_match"),
                                                   true,
                                                   false,
                                                   false));
        return selection;
    }

    if (targetProcessId != 0)
    {
        const QString resolvedTargetPath = targetExecutablePath.isEmpty()
            ? processes.value(targetProcessId).executablePath
            : targetExecutablePath;
        if (isSelfExecutable(resolvedTargetPath))
        {
            logWarning(QStringLiteral("Audio"),
                       QStringLiteral("GAME_AUDIO_BIND_FAILED reason=self_target_process_tree game=%1 pid=%2 exe=%3 fallback=0")
                           .arg(snapshot.activeGameId,
                                QString::number(targetProcessId),
                                resolvedTargetPath));
            return selection;
        }

        selection.valid = true;
        selection.processId = targetProcessId;
        selection.treeRootProcessId = targetProcessId;
        selection.executablePath = resolvedTargetPath;
        selection.reason = QStringLiteral("target_process_tree_root");
        selection.hasActiveRenderSessions = false;
        selection.candidates.append(buildCandidate(targetProcessId,
                                                   targetProcessId,
                                                   selection.executablePath,
                                                   QStringLiteral("target_process_tree_root"),
                                                   false,
                                                   true,
                                                   true));
        return selection;
    }

    if (!targetExecutablePath.isEmpty())
    {
        selection.valid = true;
        selection.processId = 0;
        selection.treeRootProcessId = 0;
        selection.executablePath = targetExecutablePath;
        selection.reason = QStringLiteral("target_executable_only");
        selection.hasActiveRenderSessions = false;
        selection.candidates.append(buildCandidate(0,
                                                   0,
                                                   targetExecutablePath,
                                                   QStringLiteral("target_executable_only"),
                                                   false,
                                                   false,
                                                   false));
    }

    return selection;
}
