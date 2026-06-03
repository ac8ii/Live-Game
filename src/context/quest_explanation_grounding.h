#pragma once

#include <QString>
#include <QStringList>

#include "context/quest_help_client.h"

class QuestExplanationGrounding final
{
public:
    struct StructuredExplanation
    {
        QuestHelpQualityTier qualityTier = QuestHelpQualityTier::None;
        QString questTitleArabic;
        QString currentObjectiveArabic;
        QString shortExplanationArabic;
        QString briefContextArabic;
        QString nextStepArabic;
        QString locationArabic;
        QString descriptionArabic;
        QString renderedText;
    };

    struct ValidationResult
    {
        bool valid = false;
        QString rejectionReason;
        StructuredExplanation explanation;
        QStringList degradedSections;
        int qualityScore = 0;
        QStringList qualitySignals;
    };

    static ValidationResult validateAndBuild(const QuestHelpRequest &request,
                                             const QString &questTitleArabic,
                                             const QString &currentObjectiveArabic,
                                             const QString &locationArabic,
                                             const QString &descriptionArabic,
                                             const QString &shortExplanationArabic,
                                             const QString &qualityTier);
    static ValidationResult buildGroundedFallback(const QuestHelpRequest &request,
                                                  const QString &questTitleArabic = QString(),
                                                  const QString &currentObjectiveArabic = QString(),
                                                  const QString &locationArabic = QString(),
                                                  const QString &descriptionArabic = QString());
};
