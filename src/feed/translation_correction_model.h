#pragma once

#include "feed/translation_correction_entry.h"
#include "feed/translation_correction_privacy_action.h"

#include <QObject>
#include <QVector>

class TranslationCorrectionModel final : public QObject
{
    Q_OBJECT

public:
    struct AddResult
    {
        bool accepted = false;
        bool added = false;
        bool updated = false;
        bool rejected = false;
        int index = -1;
        QString correctionId;
        QString reason;
    };

    explicit TranslationCorrectionModel(QObject *parent = nullptr);

    AddResult addOrUpdateCorrection(TranslationCorrectionEntry correction, bool flagEnabled = true);
    TranslationCorrectionPrivacyActionResult applyPrivacyAction(
        const TranslationCorrectionPrivacyActionRequest &request,
        bool flagEnabled = true);
    TranslationCorrectionPrivacyActionResult archiveCorrection(
        const TranslationCorrectionPrivacyActionRequest &request,
        bool flagEnabled = true);
    TranslationCorrectionPrivacyActionResult deleteCorrection(
        const TranslationCorrectionPrivacyActionRequest &request,
        bool flagEnabled = true);
    TranslationCorrectionPrivacyActionResult redactCorrection(
        const TranslationCorrectionPrivacyActionRequest &request,
        bool flagEnabled = true);
    TranslationCorrectionEntry correctionForFeedEntry(const QString &feedEntryId) const;
    QVector<TranslationCorrectionEntry> correctionsForLogicalRequest(const QString &logicalRequestId) const;
    QVector<TranslationCorrectionEntry> corrections() const;
    void clearSessionDrafts();
    int size() const;
    bool isEmpty() const;

    static QString statusName(TranslationCorrectionStatus status);
    static TranslationCorrectionStatus statusFromName(const QString &statusName);
    static QString normalizedTextHash(const QString &text);
    static QString normalizedPrivacyState(const QString &privacyState);
    static bool isArchived(const TranslationCorrectionEntry &correction);
    static bool isDeleted(const TranslationCorrectionEntry &correction);
    static bool isRedacted(const TranslationCorrectionEntry &correction);
    static bool isPrivacyInactive(const TranslationCorrectionEntry &correction);

    enum class ChangeKind
    {
        Added,
        Updated,
        PrivacyUpdated,
        Rejected
    };

private:
    int findUpdateIndex(const TranslationCorrectionEntry &correction) const;
    int findPrivacyActionIndex(const TranslationCorrectionPrivacyActionRequest &request) const;
    void normalizeCorrection(TranslationCorrectionEntry *correction) const;
    QString makeCorrectionId(const TranslationCorrectionEntry &correction) const;
    void emitDiagnostic(ChangeKind kind,
                        const TranslationCorrectionEntry &correction,
                        const AddResult &result,
                        bool flagEnabled,
                        const QString &reason) const;
    void emitPrivacyDiagnostic(const QString &eventName,
                               const TranslationCorrectionPrivacyActionRequest &request,
                               const TranslationCorrectionPrivacyActionResult &result,
                               bool flagEnabled) const;

    QVector<TranslationCorrectionEntry> m_corrections;
};
