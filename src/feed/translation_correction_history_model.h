#pragma once

#include "feed/translation_correction_history_entry.h"

#include <QObject>
#include <QVector>

class TranslationCorrectionHistoryModel final : public QObject
{
    Q_OBJECT

public:
    struct AppendResult
    {
        bool accepted = false;
        bool rejected = false;
        int index = -1;
        QString eventId;
        QString reason;
    };

    explicit TranslationCorrectionHistoryModel(QObject *parent = nullptr);

    AppendResult appendEvent(TranslationCorrectionHistoryEvent event, bool flagEnabled = true);
    QVector<TranslationCorrectionHistoryEvent> events() const;
    QVector<TranslationCorrectionHistoryEvent> eventsForCorrection(const QString &correctionId) const;
    QVector<TranslationCorrectionHistoryEvent> eventsForFeedEntry(const QString &feedEntryId) const;
    TranslationCorrectionHistoryEvent latestEventForCorrection(const QString &correctionId) const;
    int size() const;
    bool isEmpty() const;
    void clear();

private:
    void normalizeEvent(TranslationCorrectionHistoryEvent *event) const;
    QString makeEventId(const TranslationCorrectionHistoryEvent &event) const;
    void emitDiagnostic(const QString &eventName,
                        const TranslationCorrectionHistoryEvent &event,
                        const AppendResult &result,
                        bool flagEnabled,
                        const QString &reason) const;

    QVector<TranslationCorrectionHistoryEvent> m_events;
};
