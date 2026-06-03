#pragma once

#include "feed/translation_correction_memory_approval_model.h"

#include <QString>

struct TranslationCorrectionMemoryApprovalStoreResult
{
    bool success = false;
    QString reason;
    QString path;
    int approvalCount = 0;
    qint64 bytes = 0;
    int schemaVersion = 1;
};

class TranslationCorrectionMemoryApprovalStore
{
public:
    explicit TranslationCorrectionMemoryApprovalStore(QString path = QString());

    QString path() const;
    TranslationCorrectionMemoryApprovalStoreResult save(
        const TranslationCorrectionMemoryApprovalModel &model) const;
    TranslationCorrectionMemoryApprovalStoreResult load(
        TranslationCorrectionMemoryApprovalModel *model) const;

    static constexpr int kSchemaVersion = 1;
    static QString defaultStorePath();

private:
    QString m_path;
};
