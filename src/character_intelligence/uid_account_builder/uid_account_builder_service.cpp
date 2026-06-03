#include "character_intelligence/uid_account_builder/uid_account_builder_service.h"

#include <QDateTime>
#include <QDebug>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMetaType>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <TlHelp32.h>
#endif

namespace CharacterIntelligence
{

namespace
{

QString noGameMessage()
{
    return QString::fromUtf8(u8"لم يتم التعرف على لعبة نشطة");
}

QString noGameHelpMessage()
{
    return QString::fromUtf8(u8"افتح اللعبة أولًا، ثم أدخل UID الحساب.");
}

constexpr qint64 kGameLostGraceMs = 10000;

} // namespace

UidAccountBuilderService::UidAccountBuilderService(QObject *parent)
    : QObject(parent)
    , m_resolver(std::make_unique<LiveGameCloudUidAccountResolver>(this))
{
    qRegisterMetaType<CharacterIntelligence::DetectedGameContext>("CharacterIntelligence::DetectedGameContext");
    qRegisterMetaType<CharacterIntelligence::AccountResolveResult>("CharacterIntelligence::AccountResolveResult");
    qRegisterMetaType<CharacterIntelligence::ResolvedGameAccount>("CharacterIntelligence::ResolvedGameAccount");
    qRegisterMetaType<CharacterIntelligence::ResolvedAccountCharacter>("CharacterIntelligence::ResolvedAccountCharacter");
    qRegisterMetaType<CharacterIntelligence::CharacterBuildEvaluation>("CharacterIntelligence::CharacterBuildEvaluation");
    qRegisterMetaType<CharacterIntelligence::RetainedGameContextState>("CharacterIntelligence::RetainedGameContextState");
    qRegisterMetaType<CharacterIntelligence::RetainedGameContext>("CharacterIntelligence::RetainedGameContext");

    QString registryError;
    m_contextDetector.loadRegistry(QStringLiteral(":/games/game_registry.json"), &registryError);
    connect(&m_contextRefreshTimer, &QTimer::timeout, this, &UidAccountBuilderService::refreshDetectedGameContext);
    m_contextRefreshTimer.setInterval(2500);
    m_contextRefreshTimer.start();
    refreshDetectedGameContext();
}

UidAccountBuilderService::~UidAccountBuilderService() = default;

void UidAccountBuilderService::setResolver(std::unique_ptr<UIDAccountResolver> resolver)
{
    if (resolver == nullptr)
    {
        return;
    }
    if (resolver->parent() == nullptr)
    {
        resolver->setParent(this);
    }
    m_resolver = std::move(resolver);
    setDetectedGameContext(m_context);
}

void UidAccountBuilderService::setDetectedGameContext(DetectedGameContext context)
{
    const QList<QString> supportedIds = m_resolver != nullptr ? m_resolver->supportedGameIds() : QList<QString>{};
    if (context.detected && !context.gameId.trimmed().isEmpty() && !supportedIds.isEmpty())
    {
        context.supported = supportedIds.contains(context.gameId);
    }
    const bool changed = context.gameId != m_context.gameId
        || context.gameName != m_context.gameName
        || context.retainedState != m_context.retainedState
        || context.detected != m_context.detected
        || context.supported != m_context.supported
        || qAbs(context.confidence - m_context.confidence) > 0.001;
    const bool identityChanged = context.gameId != m_context.gameId
        || context.detected != m_context.detected
        || context.supported != m_context.supported;
    m_context = context;
    if (changed)
    {
        if (identityChanged)
        {
            clearAccount();
        }
        emit contextChanged(m_context);
        if (m_context.detected && m_context.retainedState == RetainedGameContextState::GameRunningInBackground)
        {
            emit stateChanged(QString::fromUtf8(u8"اللعبة تعمل في الخلفية. ما زال LiveGame محتفظًا بسياق اللعبة."));
        }
        else
        {
            emit stateChanged(m_context.detected ? QString::fromUtf8(u8"اللعبة الحالية: %1").arg(m_context.gameName) : noGameMessage());
        }
    }
}

DetectedGameContext UidAccountBuilderService::currentDetectedGameContext() const
{
    return m_context;
}

bool UidAccountBuilderService::canResolveUid() const
{
    return m_context.usableForUid() && !m_resolving;
}

void UidAccountBuilderService::resolveUid(QString uid)
{
    uid = normalizeUid(uid);
    if (!m_context.detected)
    {
        emit resolveFailed(noGameHelpMessage());
        emit stateChanged(noGameHelpMessage());
        return;
    }
    if (!m_context.supported)
    {
        emit resolveFailed(QString::fromUtf8(u8"هذه اللعبة لا تدعم جلب الحساب عبر UID حاليًا."));
        emit stateChanged(QString::fromUtf8(u8"هذه اللعبة لا تدعم جلب الحساب عبر UID حاليًا."));
        return;
    }
    if (uid.isEmpty())
    {
        emit resolveFailed(QString::fromUtf8(u8"أدخل UID الحساب أولًا."));
        emit stateChanged(QString::fromUtf8(u8"أدخل UID الحساب أولًا."));
        return;
    }
    if (!isValidUidFormat(uid))
    {
        emit resolveFailed(QString::fromUtf8(u8"صيغة UID غير صحيحة."));
        emit stateChanged(QString::fromUtf8(u8"صيغة UID غير صحيحة."));
        return;
    }
    if (m_resolver == nullptr)
    {
        emit resolveFailed(QString::fromUtf8(u8"خدمة جلب الحساب غير مفعّلة بعد."));
        emit stateChanged(QString::fromUtf8(u8"خدمة جلب الحساب غير مفعّلة بعد."));
        return;
    }

    clearAccount();
    m_resolving = true;
    emit resolveStarted();
    emit stateChanged(QString::fromUtf8(u8"يتم جلب بيانات الحساب المتاحة..."));

    AccountResolveRequest request;
    request.context = m_context;
    request.accountUid.gameId = m_context.gameId;
    request.accountUid.uid = uid;
    auto *watcher = new QFutureWatcher<AccountResolveResult>(this);
    connect(watcher, &QFutureWatcher<AccountResolveResult>::finished, this, [this, watcher]() {
        const AccountResolveResult result = watcher->result();
        watcher->deleteLater();
        m_resolving = false;
        emit resolveFinished(result);
        emit stateChanged(result.userMessageAr);
        if (!result.success)
        {
            emit resolveFailed(result.userMessageAr);
            return;
        }
        m_account = result.account;
        emit accountChanged(result.account);
    });
    watcher->setFuture(m_resolver->resolveAccount(request));
}

std::optional<ResolvedGameAccount> UidAccountBuilderService::currentAccount() const
{
    return m_account;
}

void UidAccountBuilderService::selectCharacter(QString characterId)
{
    characterId = characterId.trimmed();
    const std::optional<ResolvedAccountCharacter> character = characterById(characterId);
    if (!character.has_value())
    {
        emit stateChanged(QString::fromUtf8(u8"اختر شخصية من الشخصيات المتاحة من الحساب."));
        return;
    }
    m_selectedCharacterId = characterId;
    emit characterSelected(character.value());
    emit stateChanged(QString::fromUtf8(u8"تم اختيار الشخصية من الحساب."));
}

void UidAccountBuilderService::evaluateSelectedCharacter()
{
    if (m_evaluating)
    {
        return;
    }
    if (!m_account.has_value() || m_selectedCharacterId.trimmed().isEmpty())
    {
        emitUnavailableEvaluation(QString::fromUtf8(u8"اختر شخصية من الحساب أولًا."));
        return;
    }

    const std::optional<ResolvedAccountCharacter> character = characterById(m_selectedCharacterId);
    if (!character.has_value())
    {
        emitUnavailableEvaluation(QString::fromUtf8(u8"الشخصية المحددة غير موجودة ضمن البيانات المتاحة من الحساب."));
        return;
    }

    if (m_resolver == nullptr || !m_resolver->isConfigured())
    {
        emit evaluationReady(m_evaluator.evaluate(m_account.value(), character.value()));
        return;
    }

    m_evaluating = true;
    emit stateChanged(QString::fromUtf8(u8"يتم تقييم بناء الشخصية..."));
    auto *watcher = new QFutureWatcher<CharacterBuildEvaluation>(this);
    connect(watcher, &QFutureWatcher<CharacterBuildEvaluation>::finished, this, [this, watcher, character]() {
        CharacterBuildEvaluation evaluation = watcher->result();
        watcher->deleteLater();
        m_evaluating = false;
        if (!evaluation.success)
        {
            evaluation = m_evaluator.evaluate(m_account.value(), character.value());
        }
        emit evaluationReady(evaluation);
        emit stateChanged(QString::fromUtf8(u8"نتيجة البناء جاهزة."));
    });
    watcher->setFuture(m_resolver->evaluateCharacterBuild(m_account->accountId, m_selectedCharacterId));
}

void UidAccountBuilderService::clearAccount()
{
    const bool hadAccount = m_account.has_value() || !m_selectedCharacterId.trimmed().isEmpty();
    m_account.reset();
    m_selectedCharacterId.clear();
    if (hadAccount)
    {
        emit accountCleared();
    }
}

void UidAccountBuilderService::refreshDetectedGameContext()
{
    const LiveGameContextState foregroundState = m_contextDetector.detectCurrentContext();
    updateRetainedContext(foregroundState);
    setDetectedGameContext(activeContextFromRetained());
}

DetectedGameContext UidAccountBuilderService::detectedContextFromLiveGameState(const LiveGameContextState &state) const
{
    DetectedGameContext context;
    context.gameId = state.currentGameId.trimmed();
    context.gameName = state.currentGameDisplayName.trimmed().isEmpty() ? context.gameId : state.currentGameDisplayName.trimmed();
    context.processId = state.processId;
    context.executableName = state.executableName;
    context.windowTitle = state.windowTitle;
    context.windowHandle = state.windowHandle;
    context.detected = state.hasGame();
    context.supported = state.isSupportedGameContext();
    context.confidence = state.detectionConfidence;
    context.sourceSummary = state.detectionSummary.trimmed().isEmpty() ? state.sourceDetail : state.detectionSummary;
    if (!context.detected)
    {
        context.gameName = noGameMessage();
        context.supported = false;
    }
    return context;
}

void UidAccountBuilderService::updateRetainedContext(const LiveGameContextState &foregroundState)
{
    const QDateTime now = QDateTime::currentDateTimeUtc();
    const bool foregroundSupportedGame = foregroundState.isSupportedGameContext() && !foregroundState.currentGameId.trimmed().isEmpty();
    const bool foregroundUnsupported = foregroundState.contextState == LiveGameContextStateId::UnsupportedGame;
    const RetainedGameContextState previousState = m_retainedContext.state;

    if (foregroundSupportedGame)
    {
        const bool newGame = m_retainedContext.gameId != foregroundState.currentGameId.trimmed();
        if (newGame)
        {
            m_retainedContext.firstDetectedAt = now;
        }
        m_retainedContext.gameId = foregroundState.currentGameId.trimmed();
        m_retainedContext.gameDisplayName = foregroundState.currentGameDisplayName.trimmed().isEmpty()
            ? m_retainedContext.gameId
            : foregroundState.currentGameDisplayName.trimmed();
        m_retainedContext.processId = foregroundState.processId;
        m_retainedContext.executableName = foregroundState.executableName;
        m_retainedContext.windowTitle = foregroundState.windowTitle;
        m_retainedContext.windowHandle = foregroundState.windowHandle;
        m_retainedContext.lastSeenAt = now;
        m_retainedContext.lastValidatedAt = now;
        m_retainedContext.confidence = foregroundState.detectionConfidence;
        m_retainedContext.state = RetainedGameContextState::GameForeground;
        logRetainedContext(QStringLiteral("UID_CONTEXT_FOREGROUND_DETECTED"),
                           newGame ? QStringLiteral("foreground_game_detected_new") : QStringLiteral("foreground_game_detected_refresh"),
                           previousState,
                           m_retainedContext.state);
        return;
    }

    if (!m_retainedContext.hasGame())
    {
        if (foregroundUnsupported)
        {
            m_retainedContext.gameDisplayName = foregroundState.currentGameDisplayName;
            m_retainedContext.processId = foregroundState.processId;
            m_retainedContext.executableName = foregroundState.executableName;
            m_retainedContext.windowTitle = foregroundState.windowTitle;
            m_retainedContext.windowHandle = foregroundState.windowHandle;
            m_retainedContext.firstDetectedAt = now;
            m_retainedContext.lastSeenAt = now;
            m_retainedContext.lastValidatedAt = now;
            m_retainedContext.confidence = foregroundState.detectionConfidence;
            m_retainedContext.state = RetainedGameContextState::UnsupportedGame;
            logRetainedContext(QStringLiteral("UID_CONTEXT_FOREGROUND_DETECTED"),
                               QStringLiteral("foreground_application_unsupported"),
                               previousState,
                               m_retainedContext.state);
        }
        return;
    }

    if (m_retainedContext.state == RetainedGameContextState::UnsupportedGame)
    {
        if (foregroundUnsupported)
        {
            m_retainedContext.lastSeenAt = now;
            m_retainedContext.lastValidatedAt = now;
        }
        else
        {
            transitionRetainedState(RetainedGameContextState::NoGameDetected, QStringLiteral("unsupported_foreground_lost"));
            m_retainedContext = {};
        }
        return;
    }

    const bool alive = retainedContextAlive();
    m_retainedContext.lastValidatedAt = now;
    if (alive)
    {
        m_retainedContext.lastSeenAt = now;
        const QString reason = foregroundState.executableName.compare(QStringLiteral("livegame.exe"), Qt::CaseInsensitive) == 0
                || foregroundState.sourceDetail.contains(QStringLiteral("self_process"), Qt::CaseInsensitive)
            ? QStringLiteral("livegame_focused")
            : QStringLiteral("foreground_changed_game_still_alive");
        const QString tag = reason == QStringLiteral("livegame_focused")
            ? QStringLiteral("UID_CONTEXT_LIVEGAME_FOCUSED_KEEPING_GAME")
            : QStringLiteral("UID_CONTEXT_GAME_RUNNING_BACKGROUND");
        transitionRetainedState(RetainedGameContextState::GameRunningInBackground, reason);
        logRetainedContext(tag, reason, previousState, m_retainedContext.state);
        return;
    }

    const qint64 msSinceSeen = m_retainedContext.lastSeenAt.isValid() ? m_retainedContext.lastSeenAt.msecsTo(now) : kGameLostGraceMs + 1;
    if (msSinceSeen <= kGameLostGraceMs)
    {
        transitionRetainedState(RetainedGameContextState::GameLostPendingGrace, QStringLiteral("liveness_failed_within_grace"));
        logRetainedContext(QStringLiteral("UID_CONTEXT_GAME_LOST_PENDING_GRACE"),
                           QStringLiteral("liveness_failed_within_grace"),
                           previousState,
                           m_retainedContext.state);
        return;
    }

    logRetainedContext(QStringLiteral("UID_CONTEXT_CLEARED_GAME_CLOSED"),
                       QStringLiteral("liveness_failed_grace_expired"),
                       previousState,
                       RetainedGameContextState::GameClosed);
    m_retainedContext = {};
    m_retainedContext.state = RetainedGameContextState::GameClosed;
}

DetectedGameContext UidAccountBuilderService::activeContextFromRetained() const
{
    DetectedGameContext context;
    if (!m_retainedContext.hasGame()
        || m_retainedContext.state == RetainedGameContextState::NoGameDetected
        || m_retainedContext.state == RetainedGameContextState::GameClosed)
    {
        context.gameName = noGameMessage();
        context.retainedState = m_retainedContext.state;
        return context;
    }

    context.gameId = m_retainedContext.gameId;
    context.gameName = m_retainedContext.gameDisplayName.trimmed().isEmpty()
        ? m_retainedContext.gameId
        : m_retainedContext.gameDisplayName;
    context.processId = m_retainedContext.processId;
    context.executableName = m_retainedContext.executableName;
    context.windowTitle = m_retainedContext.windowTitle;
    context.windowHandle = m_retainedContext.windowHandle;
    context.retainedState = m_retainedContext.state;
    context.confidence = m_retainedContext.confidence;
    context.sourceSummary = QStringLiteral("retained:%1").arg(retainedGameContextStateId(m_retainedContext.state));
    context.detected = true;
    context.supported = m_retainedContext.state != RetainedGameContextState::UnsupportedGame
        && !context.gameId.trimmed().isEmpty();
    if (m_retainedContext.state == RetainedGameContextState::GameLostPendingGrace)
    {
        context.detected = true;
        context.supported = !context.gameId.trimmed().isEmpty();
    }
    return context;
}

bool UidAccountBuilderService::retainedContextAlive() const
{
    if (m_retainedContext.processId != 0 && processAlive(m_retainedContext.processId))
    {
        return true;
    }
    if (m_retainedContext.windowHandle != 0 && windowAlive(m_retainedContext.windowHandle))
    {
        return true;
    }
    if (!m_retainedContext.executableName.trimmed().isEmpty() && executableAlive(m_retainedContext.executableName))
    {
        return true;
    }
    return false;
}

bool UidAccountBuilderService::processAlive(const quint32 processId) const
{
    if (processId == 0)
    {
        return false;
    }
#ifdef Q_OS_WIN
    HANDLE handle = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(processId));
    if (handle == nullptr)
    {
        return false;
    }
    const DWORD waitResult = WaitForSingleObject(handle, 0);
    CloseHandle(handle);
    return waitResult == WAIT_TIMEOUT;
#else
    return false;
#endif
}

bool UidAccountBuilderService::executableAlive(const QString &executableName) const
{
    const QString target = QFileInfo(executableName.trimmed()).fileName().toCaseFolded();
    if (target.isEmpty())
    {
        return false;
    }
#ifdef Q_OS_WIN
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    if (Process32FirstW(snapshot, &entry) != FALSE)
    {
        do
        {
            const QString current = QString::fromWCharArray(entry.szExeFile).toCaseFolded();
            if (current == target)
            {
                found = true;
                break;
            }
        } while (Process32NextW(snapshot, &entry) != FALSE);
    }
    CloseHandle(snapshot);
    return found;
#else
    return false;
#endif
}

bool UidAccountBuilderService::windowAlive(const quintptr windowHandle) const
{
    if (windowHandle == 0)
    {
        return false;
    }
#ifdef Q_OS_WIN
    return IsWindow(reinterpret_cast<HWND>(windowHandle)) != FALSE;
#else
    return false;
#endif
}

void UidAccountBuilderService::transitionRetainedState(const RetainedGameContextState state, const QString &reason)
{
    const RetainedGameContextState previous = m_retainedContext.state;
    if (previous == state)
    {
        return;
    }
    m_retainedContext.state = state;
    logRetainedContext(QStringLiteral("UID_CONTEXT_RETAINED"), reason, previous, state);
}

void UidAccountBuilderService::logRetainedContext(const QString &tag,
                                                  const QString &reason,
                                                  const RetainedGameContextState previousState,
                                                  const RetainedGameContextState nextState) const
{
    qInfo().noquote()
        << QStringLiteral("[%1] gameId='%2' processId=%3 executableName='%4' state='%5->%6' reason='%7'")
               .arg(tag,
                    m_retainedContext.gameId,
                    QString::number(m_retainedContext.processId),
                    m_retainedContext.executableName,
                    retainedGameContextStateId(previousState),
                    retainedGameContextStateId(nextState),
                    reason);
}

std::optional<ResolvedAccountCharacter> UidAccountBuilderService::characterById(const QString &characterId) const
{
    if (!m_account.has_value())
    {
        return std::nullopt;
    }
    for (const ResolvedAccountCharacter &character : m_account->availableCharacters)
    {
        if (character.characterId == characterId)
        {
            return character;
        }
    }
    return std::nullopt;
}

void UidAccountBuilderService::emitUnavailableEvaluation(const QString &messageAr)
{
    CharacterBuildEvaluation evaluation;
    evaluation.success = false;
    evaluation.mainIssueAr = messageAr;
    evaluation.bestNextActionAr = messageAr;
    emit evaluationReady(evaluation);
    emit stateChanged(messageAr);
}

} // namespace CharacterIntelligence
