#pragma once

#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QString>

#include <optional>

struct QuestAssistSourceText
{
    QString missionTitle;
    QString objective;
    QString nextStep;
    QString hint;
    QString sourceTag;
    QString gameId;
    QString locale;
    QDateTime observedAt;
    bool explicitUserRequest = false;
};

struct QuestAssistLocalizedText
{
    QString missionTitleArabic;
    QString objectiveArabic;
    QString nextStepArabic;
    QString hintArabic;
    QString fingerprint;
    bool fromCache = false;
    QString usedModel;
    bool usedFallback = false;
};

enum class QuestAssistLocalizeError
{
    None,
    EmptyInput,
    NoSafeSource,
    BusyDuplicate,
    Timeout,
    Network,
    InvalidResponse,
    ArabicGuardFailed,
    CancelledShutdown
};

class QuestAssistLocalizer final : public QObject
{
    Q_OBJECT

public:
    explicit QuestAssistLocalizer(QObject *parent = nullptr);

    QString fingerprintFor(const QuestAssistSourceText &source) const;
    std::optional<QuestAssistLocalizedText> cached(const QString &fingerprint) const;
    QuestAssistLocalizedText localizeSynchronouslyForProbe(const QuestAssistSourceText &source) const;
    void requestSingleShot(const QuestAssistSourceText &source);
    void cancelInflight();
    void beginShutdown();

signals:
    void localizedReady(const QuestAssistLocalizedText &localized);
    void localizedFailed(const QString &fingerprint, QuestAssistLocalizeError error, const QString &message);

private:
    QuestAssistSourceText normalizeSource(const QuestAssistSourceText &source) const;
    QuestAssistLocalizedText localizeNow(const QuestAssistSourceText &source) const;

    QHash<QString, QuestAssistLocalizedText> m_cache;
    QString m_inflightFingerprint;
    bool m_shuttingDown = false;
};

Q_DECLARE_METATYPE(QuestAssistSourceText)
Q_DECLARE_METATYPE(QuestAssistLocalizedText)
Q_DECLARE_METATYPE(QuestAssistLocalizeError)
