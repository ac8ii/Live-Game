#include "ui/quest_help_dialog.h"

#include <QDesktopServices>
#include <QElapsedTimer>
#include <QFrame>
#include <QHideEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSizePolicy>
#include <QStackedWidget>
#include <QStyle>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <QWidget>
#include <QtMath>

#include "context/quest_help_service.h"
#include "context/quest_search_query_builder.h"
#include "core/logging.h"
#include "core/utility.h"

namespace
{

QFrame *makeQuestHelpPanel(const QString &objectName)
{
    auto *frame = new QFrame;
    frame->setObjectName(objectName);
    frame->setFrameShape(QFrame::NoFrame);
    return frame;
}

QString defaultQuestReadFailureText()
{
    return QStringLiteral("تعذر قراءة المهمة الحالية بوضوح.");
}

} // namespace

class QuestHelpAnalysisIndicator final : public QWidget
{
public:
    explicit QuestHelpAnalysisIndicator(QWidget *parent = nullptr)
        : QWidget(parent)
        , m_timer(new QTimer(this))
    {
        setObjectName(QStringLiteral("questHelpAnalysisIndicator"));
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        setMinimumSize(300, 132);
        connect(m_timer, &QTimer::timeout, this, [this]() {
            m_phase = (m_phase + 1) % 240;
            update();
        });
    }

    QSize sizeHint() const override
    {
        return QSize(360, 148);
    }

    void start()
    {
        if (!m_timer->isActive())
        {
            m_timer->start(33);
        }
        update();
    }

    void stop()
    {
        if (m_timer->isActive())
        {
            m_timer->stop();
        }
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRectF bounds = rect().adjusted(10, 10, -10, -10);
        QLinearGradient panelGradient(bounds.topLeft(), bounds.bottomRight());
        panelGradient.setColorAt(0.0, QColor(27, 39, 54, 178));
        panelGradient.setColorAt(0.55, QColor(12, 18, 28, 218));
        panelGradient.setColorAt(1.0, QColor(8, 12, 19, 235));
        painter.setPen(QPen(QColor(112, 177, 201, 58), 1));
        painter.setBrush(panelGradient);
        painter.drawRoundedRect(bounds, 8, 8);

        const QRectF scanArea = bounds.adjusted(20, 22, -20, -22);
        painter.setPen(QPen(QColor(133, 196, 213, 28), 1));
        for (int row = 0; row < 4; ++row)
        {
            const qreal y = scanArea.top() + ((row + 1) * scanArea.height() / 5.0);
            painter.drawLine(QPointF(scanArea.left(), y), QPointF(scanArea.right(), y));
        }

        const qreal progress = static_cast<qreal>(m_phase % 120) / 119.0;
        const qreal lineY = scanArea.top() + progress * scanArea.height();
        QLinearGradient lineGradient(scanArea.left(), lineY, scanArea.right(), lineY);
        lineGradient.setColorAt(0.0, QColor(108, 210, 230, 0));
        lineGradient.setColorAt(0.24, QColor(108, 210, 230, 54));
        lineGradient.setColorAt(0.50, QColor(220, 248, 255, 156));
        lineGradient.setColorAt(0.76, QColor(108, 210, 230, 54));
        lineGradient.setColorAt(1.0, QColor(108, 210, 230, 0));
        painter.setPen(QPen(QBrush(lineGradient), 2));
        painter.drawLine(QPointF(scanArea.left(), lineY), QPointF(scanArea.right(), lineY));

        painter.setPen(Qt::NoPen);
        for (int i = 0; i < 7; ++i)
        {
            const qreal t = static_cast<qreal>((m_phase * (i + 2) + i * 29) % 180) / 180.0;
            const qreal x = scanArea.left() + scanArea.width() * t;
            const qreal y = scanArea.top()
                + scanArea.height() * (0.18 + 0.64 * ((i * 37 + m_phase) % 100) / 100.0);
            const int alpha = 56 + ((m_phase + i * 17) % 60);
            painter.setBrush(QColor(139, 210, 226, alpha));
            painter.drawEllipse(QPointF(x, y), i % 3 == 0 ? 2.8 : 2.0, i % 3 == 0 ? 2.8 : 2.0);
        }
    }

private:
    QTimer *m_timer = nullptr;
    int m_phase = 0;
};

namespace
{

class QuestHelpWrapLabel final : public QLabel
{
public:
    explicit QuestHelpWrapLabel(QWidget *parent = nullptr)
        : QLabel(parent)
    {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    }

    bool hasHeightForWidth() const override
    {
        return true;
    }

    int heightForWidth(const int width) const override
    {
        QTextDocument document;
        document.setDocumentMargin(0);
        document.setDefaultFont(font());
        document.setPlainText(text());
        document.setTextWidth(qMax(1, width));
        return qCeil(document.size().height());
    }

    QSize sizeHint() const override
    {
        const int preferredWidth = width() > 0 ? width() : 420;
        return QSize(preferredWidth, heightForWidth(preferredWidth));
    }

    QSize minimumSizeHint() const override
    {
        return QSize(120, heightForWidth(120));
    }
};

QLabel *makeQuestHelpValueLabel(QWidget *parent, const QString &objectName)
{
    auto *label = new QuestHelpWrapLabel(parent);
    label->setObjectName(objectName);
    label->setLayoutDirection(Qt::RightToLeft);
    label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setAlignment(Qt::AlignRight | Qt::AlignTop);
    return label;
}

bool containsArabicText(const QString &text)
{
    for (const QChar ch : text)
    {
        const ushort code = ch.unicode();
        if ((code >= 0x0600 && code <= 0x06FF)
            || (code >= 0x0750 && code <= 0x077F)
            || (code >= 0x08A0 && code <= 0x08FF)
            || (code >= 0xFB50 && code <= 0xFDFF)
            || (code >= 0xFE70 && code <= 0xFEFF))
        {
            return true;
        }
    }
    return false;
}

QString localizedQuestTitleFallback(const QString &englishTitle)
{
    const QString normalized = Utility::normalizeComparableText(englishTitle);
    if (normalized == QStringLiteral("the message says good news"))
    {
        return QStringLiteral("الرسالة تقول... أخبار جيدة؟");
    }
    if (normalized.contains(QStringLiteral("message"))
        && normalized.contains(QStringLiteral("good news")))
    {
        return QStringLiteral("رسالة جديدة... أخبار جيدة؟");
    }
    if (normalized.contains(QStringLiteral("message")))
    {
        return QStringLiteral("رسالة جديدة");
    }
    return QStringLiteral("مهمة حالية");
}

QString safeQuestDisplayTitle(const QuestHelpResult &result)
{
    const QString structuredTitle = Utility::normalizeDisplayText(result.questTitleArabic);
    if (!structuredTitle.isEmpty() && containsArabicText(structuredTitle))
    {
        return structuredTitle;
    }

    const QString selectedTitle = Utility::normalizeDisplayText(result.selectedQuestTitle);
    if (!selectedTitle.isEmpty() && containsArabicText(selectedTitle))
    {
        return selectedTitle;
    }

    const QString originalTitle = Utility::normalizeDisplayText(result.questTitle);
    if (!originalTitle.isEmpty() && containsArabicText(originalTitle))
    {
        return originalTitle;
    }

    return originalTitle.isEmpty() ? QString() : localizedQuestTitleFallback(originalTitle);
}

QString missingQuestFieldText(const QString &label)
{
    return QStringLiteral("لم يتم العثور على %1 بشكل موثوق في الشاشة الحالية.").arg(label);
}

QString mainQuestTranslationText(const QuestHelpResult &result)
{
    const QString translatedDescription = Utility::normalizeDisplayText(result.descriptionArabic);
    if (!translatedDescription.isEmpty())
    {
        return translatedDescription;
    }

    const QString shortExplanation = Utility::normalizeDisplayText(result.shortExplanationArabic);
    if (!shortExplanation.isEmpty())
    {
        return shortExplanation;
    }

    const QString briefContext = Utility::normalizeDisplayText(result.briefContextArabic);
    if (!briefContext.isEmpty())
    {
        return briefContext;
    }

    return Utility::normalizeDisplayText(result.explanationText);
}

bool displayTextsEquivalent(const QString &left, const QString &right)
{
    const QString normalizedLeft = Utility::normalizeComparableText(left);
    const QString normalizedRight = Utility::normalizeComparableText(right);
    return !normalizedLeft.isEmpty()
        && !normalizedRight.isEmpty()
        && QuestObjectiveExtractor::looksEquivalent(normalizedLeft, normalizedRight);
}

QString objectiveDisplayText(const QuestHelpResult &result)
{
    const QString translatedObjective = Utility::normalizeDisplayText(result.currentObjectiveArabic);
    if (!translatedObjective.isEmpty())
    {
        return translatedObjective;
    }

    const QString nextStep = Utility::normalizeDisplayText(result.nextStepArabic);
    if (!nextStep.isEmpty())
    {
        return nextStep;
    }

    return {};
}

QString locationDisplayText(const QuestHelpResult &result,
                            const QString &displayTitle,
                            const QString &objective,
                            const QString &explanation)
{
    QString location = Utility::normalizeDisplayText(result.locationArabic);
    if (location.isEmpty())
    {
        location = Utility::normalizeDisplayText(result.selectedLocation);
    }
    if (location.isEmpty())
    {
        location = Utility::normalizeDisplayText(result.locationText);
    }

    if (location.isEmpty()
        || displayTextsEquivalent(location, displayTitle)
        || displayTextsEquivalent(location, objective)
        || displayTextsEquivalent(location, explanation))
    {
        return {};
    }

    return location;
}

QString questHelpGameLineText(const QString &gameTitle)
{
    const QString normalizedGameTitle = gameTitle.trimmed();
    return normalizedGameTitle.isEmpty()
        ? QString()
        : QStringLiteral("اللعبة الحالية: %1").arg(normalizedGameTitle);
}

} // namespace

QuestHelpDialog::QuestHelpDialog(QuestHelpService *service, QWidget *parent)
    : QDialog(parent)
    , m_service(service)
{
    buildUi();

    if (m_service != nullptr)
    {
        connect(m_service, &QuestHelpService::questHelpReady, this, &QuestHelpDialog::handleQuestHelpReady);
    }
}

void QuestHelpDialog::showEvent(QShowEvent *event)
{
    QDialog::showEvent(event);
    emit visibilityChanged(true);
}

void QuestHelpDialog::hideEvent(QHideEvent *event)
{
    QDialog::hideEvent(event);
    if (m_loadingIndicator != nullptr)
    {
        m_loadingIndicator->stop();
    }
    if (!m_currentRequestId.trimmed().isEmpty()
        && !questHelpFlowStateIsTerminal(m_flowState))
    {
        m_lastCancelledRequestId = m_currentRequestId.trimmed();
        transitionFlowState(QuestHelpFlowState::Cancelled,
                            QStringLiteral("ui_drop"),
                            QStringLiteral("dialog_hidden"));
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("request_finished component='QuestHelpDialog' requestId='%1' gameId='%2' success=false stage='ui' reason='dialog_hidden'")
                    .arg(m_lastCancelledRequestId, m_currentGameId));
        m_currentRequestId.clear();
    }
    emit visibilityChanged(false);
}

void QuestHelpDialog::beginQuestRead(const QString &requestId,
                                     const QString &gameId,
                                     const QString &gameTitle,
                                     const QString &questSignature,
                                     const QString &questStableSignature)
{
    const QString normalizedRequestId = requestId.trimmed();
    const QString normalizedQuestSignature = questSignature.trimmed();
    const QString normalizedStableSignature = questStableSignature.trimmed();
    if (!m_currentRequestId.trimmed().isEmpty()
        && m_currentRequestId.trimmed() != normalizedRequestId
        && !questHelpFlowStateIsTerminal(m_flowState))
    {
        m_lastCancelledRequestId = m_currentRequestId.trimmed();
        transitionFlowState(QuestHelpFlowState::Cancelled,
                            QStringLiteral("ui_drop"),
                            QStringLiteral("superseded_by_new_request"));
    }

    const bool sameStage = isSameDisplayedQuestStage(gameId,
                                                     m_currentQuestTitle,
                                                     m_currentObjectiveText,
                                                     m_currentLocationText,
                                                     m_currentDescriptionText,
                                                     normalizedQuestSignature);
    const bool keepVisibleDuringRefresh = isShowingSuccessfulQuest() && !sameStage;
    if (sameStage)
    {
        m_currentRequestId = normalizedRequestId;
        m_currentGameId = gameId.trimmed();
        m_currentGameTitle = gameTitle.trimmed();
        if (!normalizedStableSignature.isEmpty())
        {
            m_currentQuestStableSignature = normalizedStableSignature;
        }
        if (!normalizedQuestSignature.isEmpty())
        {
            m_currentQuestSignature = normalizedQuestSignature;
        }
        presentWindow();
        return;
    }

    m_currentRequestId = normalizedRequestId;
    m_currentGameId = gameId.trimmed();
    m_currentGameTitle = gameTitle.trimmed();
    if (keepVisibleDuringRefresh)
    {
        updateHeaderBar(m_currentGameTitle);
        transitionFlowState(QuestHelpFlowState::RefreshPending,
                            QStringLiteral("request_started"));
        presentWindow();
        return;
    }

    m_currentQuestStableSignature = normalizedStableSignature;
    m_currentQuestSignature = normalizedQuestSignature;
    m_currentQuestTitle.clear();
    m_currentObjectiveText.clear();
    m_currentLocationText.clear();
    m_currentDescriptionText.clear();
    m_currentExplanationText.clear();
    m_currentQualityTier = QuestHelpQualityTier::None;

    updateHeaderBar(m_currentGameTitle);

    transitionFlowState(QuestHelpFlowState::WaitingForInitialCapture,
                        QStringLiteral("request_started"));
    showLoadingState();
    presentWindow();
}

void QuestHelpDialog::requestFromEvidence(const QuestOcrEvidence &evidence, const QStringList &contextLines)
{
    const QuestSemanticProfile semanticProfile = buildQuestSemanticProfile(evidence);
    const QString semanticSignature = semanticProfile.stageSignature().trimmed();
    const QString stableSignature = semanticProfile.stableSignature().trimmed();
    const QString evidenceQuestTitle = Utility::normalizeDisplayText(evidence.questTitle).isEmpty()
        ? Utility::normalizeDisplayText(evidence.rawQuestTitle)
        : Utility::normalizeDisplayText(evidence.questTitle);
    const QString evidenceObjective = Utility::normalizeDisplayText(evidence.objective).isEmpty()
        ? Utility::normalizeDisplayText(evidence.rawObjective)
        : Utility::normalizeDisplayText(evidence.objective);
    const QString evidenceLocation = Utility::normalizeDisplayText(evidence.location).isEmpty()
        ? Utility::normalizeDisplayText(evidence.rawLocation)
        : Utility::normalizeDisplayText(evidence.location);
    const QString evidenceDescription = Utility::normalizeDisplayText(evidence.description).isEmpty()
        ? Utility::normalizeDisplayText(evidence.rawDescription)
        : Utility::normalizeDisplayText(evidence.description);
    const bool sameStage = isSameDisplayedQuestStage(evidence.gameId,
                                                     evidenceQuestTitle,
                                                     evidenceObjective,
                                                     evidenceLocation,
                                                     evidenceDescription,
                                                     semanticSignature);
    const bool keepVisibleDuringRefresh = isShowingSuccessfulQuest() && !sameStage;

    m_currentRequestId = evidence.requestId.trimmed();
    m_currentGameId = evidence.gameId.trimmed();
    m_currentGameTitle = evidence.gameTitle.trimmed();
    if (!keepVisibleDuringRefresh)
    {
        if (!stableSignature.isEmpty())
        {
            m_currentQuestStableSignature = stableSignature;
        }
        if (!semanticSignature.isEmpty())
        {
            m_currentQuestSignature = semanticSignature;
        }
        m_currentQuestTitle = evidenceQuestTitle;
        m_currentObjectiveText = evidenceObjective;
        m_currentLocationText = evidenceLocation;
        m_currentDescriptionText = evidenceDescription;
        transitionFlowState(QuestHelpFlowState::AnalyzingCurrentQuest,
                            QStringLiteral("ocr_accepted"),
                            QuestObjectiveExtractor::screenModeName(evidence.screenMode));
    }

    if (m_service == nullptr)
    {
        if (keepVisibleDuringRefresh)
        {
            m_currentRequestId.clear();
            presentWindow();
            return;
        }
        updateHeaderBar(m_currentGameTitle);
        transitionFlowState(QuestHelpFlowState::ExplanationFailed,
                            QStringLiteral("explanation_failed"),
                            QStringLiteral("service_unavailable"));
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("request_finished component='QuestHelpDialog' requestId='%1' gameId='%2' success=false stage='dialog' reason='service_unavailable'")
                       .arg(m_currentRequestId, m_currentGameId));
        showFailureState(QStringLiteral("خدمة ترجمة المهمة غير متاحة حاليًا."), false);
        presentWindow();
        return;
    }

    updateHeaderBar(m_currentGameTitle);
    if (!keepVisibleDuringRefresh)
    {
        showLoadingState();
        transitionFlowState(QuestHelpFlowState::AnalyzingCurrentQuest,
                            QStringLiteral("explanation_request_enqueued"));
    }
    const QString serviceRequestId = m_service->requestQuestHelp(evidence, contextLines).trimmed();
    if (!serviceRequestId.isEmpty())
    {
        m_currentRequestId = serviceRequestId;
        return;
    }

    if (keepVisibleDuringRefresh)
    {
        m_currentRequestId.clear();
        presentWindow();
        return;
    }

    transitionFlowState(QuestHelpFlowState::ExplanationFailed,
                        QStringLiteral("explanation_failed"),
                        QStringLiteral("service_request_id_missing"));
    logWarning(QStringLiteral("QuestHelp"),
               QStringLiteral("request_finished component='QuestHelpDialog' requestId='%1' gameId='%2' success=false stage='dialog' reason='service_request_id_missing'")
                   .arg(m_currentRequestId, m_currentGameId));
    showFailureState(QStringLiteral("تعذر بدء طلب ترجمة المهمة حاليًا."), true);
}

void QuestHelpDialog::showQuestReadFailure(const QString &gameId,
                                           const QString &gameTitle,
                                           const QString &message,
                                           const QString &subtitle,
                                           const QString &reason,
                                           const QString &requestId)
{
    if (!requestId.trimmed().isEmpty())
    {
        m_currentRequestId = requestId.trimmed();
    }
    m_currentGameId = gameId.trimmed();
    m_currentGameTitle = gameTitle.trimmed();
    m_currentQuestStableSignature.clear();
    m_currentQuestSignature.clear();
    m_currentQuestTitle.clear();
    m_currentObjectiveText.clear();
    m_currentLocationText.clear();
    m_currentDescriptionText.clear();
    m_currentExplanationText.clear();
    m_currentQualityTier = QuestHelpQualityTier::None;

    Q_UNUSED(subtitle);
    updateHeaderBar(m_currentGameTitle);

    const bool explanationFailure = reason == QStringLiteral("service_unavailable")
        || reason == QStringLiteral("missing_api_key")
        || reason == QStringLiteral("request_expired_retry_needed")
        || reason == QStringLiteral("ocr_service_unavailable");
    const bool gatingFailure = reason == QStringLiteral("unsupported_game")
        || reason == QStringLiteral("live_target_unavailable")
        || reason == QStringLiteral("no_supported_game_latched")
        || reason == QStringLiteral("no_recent_quest_snapshot")
        || reason == QStringLiteral("snapshot_stale_or_missing");
    const bool allowRetry = !gatingFailure
        && reason != QStringLiteral("service_unavailable")
        && reason != QStringLiteral("missing_api_key")
        && reason != QStringLiteral("ocr_service_unavailable");
    transitionFlowState(explanationFailure ? QuestHelpFlowState::ExplanationFailed
                                           : gatingFailure ? QuestHelpFlowState::Cancelled
                                                           : QuestHelpFlowState::OcrRejected,
                        explanationFailure ? QStringLiteral("explanation_failed")
                                           : gatingFailure ? QStringLiteral("gating_failed")
                                                           : QStringLiteral("ocr_rejected"),
                        reason);
    logWarning(QStringLiteral("QuestHelp"),
               QStringLiteral("request_finished component='QuestHelpDialog' requestId='%1' gameId='%2' success=false stage='%3' reason='%4'")
                   .arg(m_currentRequestId,
                        m_currentGameId,
                        explanationFailure ? QStringLiteral("dialog")
                                           : gatingFailure ? QStringLiteral("entry")
                                                           : QStringLiteral("ocr"),
                        reason.trimmed()));
    showFailureState(message.trimmed().isEmpty() ? defaultQuestReadFailureText() : message.trimmed(), allowRetry);
    presentWindow();
}

void QuestHelpDialog::handleQuestHelpReady(const QuestHelpResult &result)
{
    const QString normalizedRequestId = result.requestId.trimmed();
    if (normalizedRequestId.isEmpty())
    {
        logWarning(QStringLiteral("QuestHelp"),
                   QStringLiteral("ui_drop component='QuestHelpDialog' requestId='' gameId='%1' reason='missing_result_request_id'")
                       .arg(m_currentGameId));
        return;
    }
    if (normalizedRequestId != m_currentRequestId)
    {
        const QString reason = normalizedRequestId == m_lastCancelledRequestId
            ? QStringLiteral("cancelled_request_result")
            : QStringLiteral("stale_request_result");
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("ui_drop component='QuestHelpDialog' requestId='%1' gameId='%2' reason='%3' activeRequestId='%4'")
                    .arg(normalizedRequestId, result.gameId, reason, m_currentRequestId));
        return;
    }

    const bool sameStage = isSameDisplayedQuestStage(result.gameId,
                                                     result.questTitle,
                                                     result.objectiveText,
                                                     result.locationText,
                                                     result.descriptionText,
                                                     result.questSignature);
    const bool sameFamily = isSameDisplayedQuestFamily(result.gameId,
                                                       result.questTitle,
                                                       result.objectiveText,
                                                       result.locationText,
                                                       result.descriptionText,
                                                       result.questStableSignature);
    const QString currentTranslationBody = m_translationValueLabel == nullptr
        ? QString()
        : Utility::normalizeDisplayText(m_translationValueLabel->text());
    const bool currentHasConcreteTranslation = !currentTranslationBody.isEmpty()
        && currentTranslationBody != missingQuestFieldText(QStringLiteral("ترجمة المهمة"));
    const bool incomingMissingTranslation = mainQuestTranslationText(result).isEmpty();
    if (!result.success && isShowingSuccessfulQuest())
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("result_retained component='QuestHelpDialog' requestId='%1' gameId='%2' replaced_previous=false reason='failed_refresh_kept_previous'")
                    .arg(normalizedRequestId, result.gameId));
        m_currentRequestId.clear();
        return;
    }
    if (result.success
        && sameStage
        && qualityTierRank(result.qualityTier) < qualityTierRank(m_currentQualityTier))
    {
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("result_retained component='QuestHelpDialog' requestId='%1' gameId='%2' replaced_previous=false reason='lower_quality_same_stage'")
                    .arg(normalizedRequestId, result.gameId));
        m_currentRequestId.clear();
        return;
    }
    if (result.success
        && isShowingSuccessfulQuest()
        && sameFamily
        && ((qualityTierRank(result.qualityTier) < qualityTierRank(m_currentQualityTier))
            || (currentHasConcreteTranslation && incomingMissingTranslation)))
    {
        const QString retainReason = currentHasConcreteTranslation && incomingMissingTranslation
            ? QStringLiteral("same_family_missing_translation_kept_previous")
            : QStringLiteral("lower_quality_same_family");
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("result_retained component='QuestHelpDialog' requestId='%1' gameId='%2' replaced_previous=false reason='%3'")
                    .arg(normalizedRequestId, result.gameId, retainReason));
        m_currentRequestId.clear();
        return;
    }

    if (result.success)
    {
        transitionFlowState(QuestHelpFlowState::DisplayingResult,
                            QStringLiteral("explanation_ready"));
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("ui_delivered component='QuestHelpDialog' requestId='%1' gameId='%2' success=true fallback=%3")
                    .arg(normalizedRequestId,
                         result.gameId,
                         result.usedGroundedFallback ? QStringLiteral("true")
                                                     : QStringLiteral("false")));
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("[QUEST_HELP] QUEST_RESULT_DISPLAYED requestId='%1' gameId='%2' success=true fallback=%3")
                    .arg(normalizedRequestId,
                         result.gameId,
                         result.usedGroundedFallback ? QStringLiteral("true")
                                                     : QStringLiteral("false")));
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("request_finished component='QuestHelpDialog' requestId='%1' gameId='%2' success=true stage='ui' fallback=%3")
                    .arg(normalizedRequestId,
                         result.gameId,
                         result.usedGroundedFallback ? QStringLiteral("true")
                                                     : QStringLiteral("false")));
        logInfo(QStringLiteral("QuestHelp"),
                QStringLiteral("result_replaced component='QuestHelpDialog' requestId='%1' gameId='%2' replaced_previous=%3 signature='%4'")
                    .arg(normalizedRequestId,
                         result.gameId,
                         isShowingSuccessfulQuest() ? QStringLiteral("true") : QStringLiteral("false"),
                         result.questSignature));
        showSuccessState(result);
        transitionFlowState(QuestHelpFlowState::MonitoringForChange,
                            QStringLiteral("monitoring_started"));
        return;
    }

    transitionFlowState(QuestHelpFlowState::ExplanationFailed,
                        QStringLiteral("explanation_failed"),
                        result.error);
    logWarning(QStringLiteral("QuestHelp"),
               QStringLiteral("ui_delivered component='QuestHelpDialog' requestId='%1' gameId='%2' success=false reason='%3'")
                   .arg(normalizedRequestId, result.gameId, result.error));
    logWarning(QStringLiteral("QuestHelp"),
               QStringLiteral("[QUEST_HELP] QUEST_RESULT_DISPLAYED requestId='%1' gameId='%2' success=false reason='%3'")
                   .arg(normalizedRequestId, result.gameId, result.error));
    logWarning(QStringLiteral("QuestHelp"),
               QStringLiteral("request_finished component='QuestHelpDialog' requestId='%1' gameId='%2' success=false stage='ui' reason='%3'")
                   .arg(normalizedRequestId, result.gameId, result.error));
    showFailureState(userFacingErrorText(result), true);
}

void QuestHelpDialog::openYouTubeSearch()
{
    const QString searchQuery = youtubeSearchQuery();
    if (searchQuery.isEmpty())
    {
        return;
    }

    QUrl url(QStringLiteral("https://www.youtube.com/results"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("search_query"), searchQuery);
    url.setQuery(query);
    QDesktopServices::openUrl(url);
}

void QuestHelpDialog::buildUi()
{
    setObjectName(QStringLiteral("questHelpDialog"));
    setLayoutDirection(Qt::RightToLeft);
    setWindowTitle(QStringLiteral("شرح المهمة"));
    setModal(false);
    setWindowModality(Qt::NonModal);
    setMinimumSize(860, 620);
    resize(920, 700);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    auto *dialogLayout = new QVBoxLayout(this);
    dialogLayout->setContentsMargins(12, 12, 12, 12);
    dialogLayout->setSpacing(0);

    m_shellFrame = makeQuestHelpPanel(QStringLiteral("questHelpRoot"));
    dialogLayout->addWidget(m_shellFrame);

    auto *shellLayout = new QVBoxLayout(m_shellFrame);
    shellLayout->setContentsMargins(18, 16, 18, 16);
    shellLayout->setSpacing(12);

    auto *headerBar = makeQuestHelpPanel(QStringLiteral("questHelpHeaderBar"));
    headerBar->setLayoutDirection(Qt::LeftToRight);
    auto *headerLayout = new QHBoxLayout(headerBar);
    headerLayout->setDirection(QBoxLayout::LeftToRight);
    headerLayout->setContentsMargins(18, 12, 16, 12);
    headerLayout->setSpacing(14);

    auto *titleBlock = makeQuestHelpPanel(QStringLiteral("questHelpHeaderTitleBlock"));
    titleBlock->setLayoutDirection(Qt::RightToLeft);
    auto *titleBlockLayout = new QVBoxLayout(titleBlock);
    titleBlockLayout->setContentsMargins(0, 0, 0, 0);
    titleBlockLayout->setSpacing(2);

    m_headerTitleLabel = new QLabel(QStringLiteral("شرح المهمة"), titleBlock);
    m_headerTitleLabel->setObjectName(QStringLiteral("questHelpHeaderTitle"));
    m_headerTitleLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    titleBlockLayout->addWidget(m_headerTitleLabel);

    m_headerGameLabel = new QLabel(titleBlock);
    m_headerGameLabel->setObjectName(QStringLiteral("questHelpHeaderGameLabel"));
    m_headerGameLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_headerGameLabel->setWordWrap(true);
    m_headerGameLabel->setVisible(false);
    titleBlockLayout->addWidget(m_headerGameLabel);

    m_closeButton = new QPushButton(QStringLiteral("إغلاق"), headerBar);
    m_closeButton->setObjectName(QStringLiteral("questHelpHeaderCloseButton"));
    headerLayout->addWidget(m_closeButton, 0, Qt::AlignVCenter);
    headerLayout->addWidget(titleBlock, 1, Qt::AlignVCenter);
    shellLayout->addWidget(headerBar);

    m_bodyFrame = makeQuestHelpPanel(QStringLiteral("questHelpBody"));
    auto *bodyLayout = new QVBoxLayout(m_bodyFrame);
    bodyLayout->setContentsMargins(18, 18, 18, 18);
    bodyLayout->setSpacing(0);
    shellLayout->addWidget(m_bodyFrame, 1);

    m_stateStack = new QStackedWidget(m_bodyFrame);
    m_stateStack->setObjectName(QStringLiteral("questHelpStateStack"));
    m_stateStack->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    bodyLayout->addWidget(m_stateStack, 1);

    m_loadingPage = new QWidget(m_bodyFrame);
    auto *loadingPageLayout = new QVBoxLayout(m_loadingPage);
    loadingPageLayout->setContentsMargins(0, 0, 0, 0);
    loadingPageLayout->setSpacing(0);
    loadingPageLayout->addStretch(1);
    auto *loadingPanel = makeQuestHelpPanel(QStringLiteral("questHelpStatePanel"));
    loadingPanel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *loadingPanelLayout = new QVBoxLayout(loadingPanel);
    loadingPanelLayout->setContentsMargins(24, 24, 24, 24);
    loadingPanelLayout->setSpacing(0);
    m_loadingIndicator = new QuestHelpAnalysisIndicator(loadingPanel);
    loadingPanelLayout->addWidget(m_loadingIndicator, 0, Qt::AlignCenter);
    loadingPageLayout->addWidget(loadingPanel, 0);
    loadingPageLayout->addStretch(1);
    m_stateStack->addWidget(m_loadingPage);

    m_contentPage = new QWidget(m_bodyFrame);
    m_contentPage->setLayoutDirection(Qt::RightToLeft);
    auto *contentPageLayout = new QVBoxLayout(m_contentPage);
    contentPageLayout->setContentsMargins(0, 0, 0, 0);
    contentPageLayout->setSpacing(0);
    m_contentScrollArea = new QScrollArea(m_contentPage);
    m_contentScrollArea->setObjectName(QStringLiteral("questHelpContentScrollArea"));
    m_contentScrollArea->setWidgetResizable(true);
    m_contentScrollArea->setFrameShape(QFrame::NoFrame);
    m_contentScrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_contentScrollArea->setAlignment(Qt::AlignTop);
    auto *scrollWidget = new QWidget(m_contentScrollArea);
    scrollWidget->setLayoutDirection(Qt::RightToLeft);
    scrollWidget->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    auto *scrollLayout = new QVBoxLayout(scrollWidget);
    scrollLayout->setContentsMargins(6, 2, 6, 2);
    scrollLayout->setSpacing(0);

    auto *readingColumn = new QWidget(scrollWidget);
    readingColumn->setObjectName(QStringLiteral("questHelpContentColumn"));
    readingColumn->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *readingColumnLayout = new QVBoxLayout(readingColumn);
    readingColumnLayout->setContentsMargins(0, 0, 0, 0);
    readingColumnLayout->setSpacing(16);

    m_resultCard = makeQuestHelpPanel(QStringLiteral("questHelpContentPanel"));
    m_resultCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::MinimumExpanding);
    auto *resultLayout = new QVBoxLayout(m_resultCard);
    resultLayout->setContentsMargins(24, 22, 24, 22);
    resultLayout->setSpacing(14);

    const auto createSection = [&](QFrame *&sectionFrame,
                                   QLabel *&sectionLabel,
                                   QLabel *&valueLabel,
                                   const QString &titleText,
                                   const QString &valueObjectName,
                                   const QString &tone) {
        sectionFrame = makeQuestHelpPanel(QStringLiteral("questHelpContentSection"));
        sectionFrame->setProperty("sectionTone", tone);
        sectionFrame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
        auto *sectionLayout = new QVBoxLayout(sectionFrame);
        if (tone == QStringLiteral("title"))
        {
            sectionLayout->setContentsMargins(24, 20, 24, 20);
            sectionLayout->setSpacing(10);
        }
        else if (tone == QStringLiteral("objective"))
        {
            sectionLayout->setContentsMargins(22, 18, 22, 18);
            sectionLayout->setSpacing(10);
        }
        else
        {
            sectionLayout->setContentsMargins(22, 18, 22, 18);
            sectionLayout->setSpacing(10);
        }

        sectionLabel = new QLabel(titleText, sectionFrame);
        sectionLabel->setObjectName(QStringLiteral("questHelpSectionTitle"));
        sectionLabel->setLayoutDirection(Qt::RightToLeft);
        sectionLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        sectionLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        sectionLayout->addWidget(sectionLabel);

        auto *divider = new QFrame(sectionFrame);
        divider->setObjectName(QStringLiteral("questHelpSectionDivider"));
        divider->setFixedHeight(2);
        sectionLayout->addWidget(divider);

        valueLabel = makeQuestHelpValueLabel(sectionFrame, valueObjectName);
        valueLabel->setAlignment(Qt::AlignRight | Qt::AlignTop);
        sectionLayout->addWidget(valueLabel);

        resultLayout->addWidget(sectionFrame, 0);
    };

    createSection(m_titleSection,
                  m_titleSectionLabel,
                  m_titleValueLabel,
                  QStringLiteral("المهمة"),
                  QStringLiteral("questHelpQuestTitleValue"),
                  QStringLiteral("title"));
    createSection(m_objectiveSection,
                  m_objectiveSectionLabel,
                  m_objectiveValueLabel,
                  QStringLiteral("المطلوب"),
                  QStringLiteral("questHelpObjectiveBody"),
                  QStringLiteral("objective"));
    createSection(m_translationSection,
                  m_translationSectionLabel,
                  m_translationValueLabel,
                  QStringLiteral("الشرح"),
                  QStringLiteral("questHelpExplanationBody"),
                  QStringLiteral("translation"));
    createSection(m_locationSection,
                  m_locationSectionLabel,
                  m_locationValueLabel,
                  QStringLiteral("الموقع"),
                  QStringLiteral("questHelpLocationBody"),
                  QStringLiteral("location"));
    resultLayout->addStretch(1);

    readingColumnLayout->addWidget(m_resultCard, 1);
    scrollLayout->addWidget(readingColumn, 1);
    m_contentScrollArea->setWidget(scrollWidget);
    contentPageLayout->addWidget(m_contentScrollArea);
    m_stateStack->addWidget(m_contentPage);

    m_errorPage = new QWidget(m_bodyFrame);
    auto *errorPageLayout = new QVBoxLayout(m_errorPage);
    errorPageLayout->setContentsMargins(0, 0, 0, 0);
    errorPageLayout->setSpacing(0);
    errorPageLayout->addStretch(1);
    auto *errorPanel = makeQuestHelpPanel(QStringLiteral("questHelpStatePanel"));
    errorPanel->setMaximumWidth(560);
    auto *errorPanelLayout = new QVBoxLayout(errorPanel);
    errorPanelLayout->setContentsMargins(30, 28, 30, 28);
    errorPanelLayout->setSpacing(12);
    m_errorLabel = new QLabel(errorPanel);
    m_errorLabel->setObjectName(QStringLiteral("questHelpStateLabel"));
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setAlignment(Qt::AlignCenter);
    errorPanelLayout->addWidget(m_errorLabel);
    errorPageLayout->addWidget(errorPanel, 0, Qt::AlignHCenter);
    errorPageLayout->addStretch(1);
    m_stateStack->addWidget(m_errorPage);

    auto *footerFrame = makeQuestHelpPanel(QStringLiteral("questHelpFooter"));
    auto *buttonRow = new QHBoxLayout(footerFrame);
    buttonRow->setDirection(QBoxLayout::LeftToRight);
    buttonRow->setContentsMargins(12, 10, 12, 10);
    buttonRow->setSpacing(10);
    buttonRow->addStretch(1);
    m_youtubeButton = new QPushButton(QStringLiteral("البحث في يوتيوب"), footerFrame);
    m_youtubeButton->setObjectName(QStringLiteral("questHelpFooterYoutubeButton"));
    m_youtubeButton->setEnabled(false);
    buttonRow->addWidget(m_youtubeButton);
    m_retryButton = new QPushButton(QStringLiteral("إعادة المحاولة"), footerFrame);
    m_retryButton->setObjectName(QStringLiteral("questHelpFooterRetryButton"));
    m_retryButton->setVisible(false);
    buttonRow->addWidget(m_retryButton);
    m_footerCloseButton = new QPushButton(QStringLiteral("إغلاق"), footerFrame);
    m_footerCloseButton->setObjectName(QStringLiteral("questHelpFooterCloseButton"));
    buttonRow->addWidget(m_footerCloseButton);
    buttonRow->addStretch(1);
    shellLayout->addWidget(footerFrame);

    connect(m_youtubeButton, &QPushButton::clicked, this, &QuestHelpDialog::openYouTubeSearch);
    connect(m_retryButton, &QPushButton::clicked, this, &QuestHelpDialog::retryRequested);
    connect(m_closeButton, &QPushButton::clicked, this, &QDialog::hide);
    connect(m_footerCloseButton, &QPushButton::clicked, this, &QDialog::hide);
    updateHeaderBar();
    showFailureState(defaultQuestReadFailureText(), false);
}

void QuestHelpDialog::transitionFlowState(const QuestHelpFlowState state,
                                          const QString &event,
                                          const QString &reason)
{
    m_flowState = state;
    const QString message =
        QStringLiteral("%1 component='QuestHelpDialog' requestId='%2' gameId='%3' state='%4' reason='%5'")
            .arg(event.trimmed().isEmpty() ? QStringLiteral("state_transition") : event.trimmed(),
                 m_currentRequestId,
                 m_currentGameId,
                 questHelpFlowStateName(state),
                 reason.trimmed());
    if (state == QuestHelpFlowState::OcrRejected || state == QuestHelpFlowState::ExplanationFailed)
    {
        logWarning(QStringLiteral("QuestHelp"), message);
    }
    else
    {
        logInfo(QStringLiteral("QuestHelp"), message);
    }
}

void QuestHelpDialog::showLoadingState()
{
    if (m_loadingIndicator != nullptr)
    {
        m_loadingIndicator->start();
    }
    if (m_retryButton != nullptr)
    {
        m_retryButton->setVisible(false);
    }
    if (m_stateStack != nullptr && m_loadingPage != nullptr)
    {
        if (m_stateStack->currentWidget() != m_loadingPage)
        {
            m_stateStack->setCurrentWidget(m_loadingPage);
        }
    }
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] QUEST_HELP_UI_LOADING_SHOWN requestId='%1' gameId='%2' state='%3'")
                .arg(m_currentRequestId, m_currentGameId, questHelpFlowStateName(m_flowState)));
    updateYouTubeButtonState();
}

void QuestHelpDialog::showSuccessState(const QuestHelpResult &result)
{
    QElapsedTimer renderTimer;
    renderTimer.start();
    if (m_loadingIndicator != nullptr)
    {
        m_loadingIndicator->stop();
    }

    m_currentRequestId.clear();
    m_currentQuestStableSignature = result.questStableSignature.trimmed().isEmpty()
        ? questStableSignature(result.gameId,
                               result.questTitle,
                               result.objectiveText,
                               result.locationText,
                               result.descriptionText)
        : result.questStableSignature.trimmed();
    m_currentQuestSignature = result.questSignature.trimmed().isEmpty()
        ? questSemanticSignature(result.gameId,
                                 result.questTitle,
                                 result.objectiveText,
                                 result.locationText,
                                 result.descriptionText)
        : result.questSignature.trimmed();
    m_currentGameTitle = result.gameTitle.trimmed().isEmpty() ? m_currentGameTitle : result.gameTitle.trimmed();
    QString displayTitle = safeQuestDisplayTitle(result);
    m_currentQuestTitle = Utility::normalizeDisplayText(result.questTitle);
    if (m_currentQuestTitle.isEmpty() && displayTitle != QStringLiteral("مهمة حالية"))
    {
        m_currentQuestTitle = displayTitle;
    }
    m_currentObjectiveText = Utility::normalizeDisplayText(result.objectiveText);
    m_currentLocationText = Utility::normalizeDisplayText(result.locationText);
    m_currentDescriptionText = Utility::normalizeDisplayText(result.descriptionText);
    m_currentExplanationText = Utility::normalizeDisplayText(result.explanationText);
    m_currentQualityTier = result.qualityTier;
    updateHeaderBar(m_currentGameTitle);

    QString objectiveText = objectiveDisplayText(result);
    QString explanationText = mainQuestTranslationText(result);
    if (displayTitle.isEmpty() && objectiveText.isEmpty() && explanationText.isEmpty())
    {
        displayTitle = QStringLiteral("المهمة غير واضحة");
        explanationText = QStringLiteral("لا تظهر مهمة محددة بوضوح في الشاشة الحالية. افتح سجل المهام أو حدّد المهمة المطلوبة ثم حاول مرة أخرى.");
    }
    const QString locationText = locationDisplayText(result, displayTitle, objectiveText, explanationText);
    int visibleSectionCount = 0;

    setContentSection(m_titleSection,
                      m_titleSectionLabel,
                      m_titleValueLabel,
                      QStringLiteral("المهمة"),
                      displayTitle,
                      QStringLiteral("title"));
    if (!Utility::normalizeDisplayText(displayTitle).isEmpty())
    {
        ++visibleSectionCount;
    }
    setContentSection(m_objectiveSection,
                      m_objectiveSectionLabel,
                      m_objectiveValueLabel,
                      QStringLiteral("المطلوب"),
                      objectiveText,
                      QStringLiteral("objective"));
    if (!objectiveText.isEmpty())
    {
        ++visibleSectionCount;
    }
    setContentSection(m_translationSection,
                      m_translationSectionLabel,
                      m_translationValueLabel,
                      QStringLiteral("الشرح"),
                      explanationText,
                      QStringLiteral("translation"));
    if (!explanationText.isEmpty())
    {
        ++visibleSectionCount;
    }
    setContentSection(m_locationSection,
                      m_locationSectionLabel,
                      m_locationValueLabel,
                      QStringLiteral("الموقع"),
                      locationText,
                      QStringLiteral("location"));
    if (!locationText.isEmpty())
    {
        ++visibleSectionCount;
    }

    if (m_retryButton != nullptr)
    {
        m_retryButton->setVisible(false);
    }
    if (m_stateStack != nullptr && m_contentPage != nullptr)
    {
        if (m_stateStack->currentWidget() != m_contentPage)
        {
            m_stateStack->setCurrentWidget(m_contentPage);
        }
    }
    updateYouTubeButtonState();
    const qint64 renderMs = renderTimer.elapsed();
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] QUEST_HELP_UI_RESULT_RENDERED requestId='%1' gameId='%2' sections=%3")
                .arg(result.requestId.trimmed(), result.gameId, QString::number(visibleSectionCount)));
    logInfo(QStringLiteral("QuestHelp"),
            QStringLiteral("[QUEST_HELP] QUEST_HELP_UI_RENDER_MS requestId='%1' ms=%2")
                .arg(result.requestId.trimmed(), QString::number(renderMs)));
}

void QuestHelpDialog::updateHeaderBar(const QString &gameTitle)
{
    if (m_headerTitleLabel != nullptr)
    {
        m_headerTitleLabel->setText(QStringLiteral("شرح المهمة"));
    }
    if (m_headerGameLabel != nullptr)
    {
        const QString gameLine = questHelpGameLineText(gameTitle);
        m_headerGameLabel->setText(gameLine);
        m_headerGameLabel->setVisible(!gameLine.isEmpty());
    }
}

void QuestHelpDialog::setContentSection(QFrame *sectionFrame,
                                        QLabel *titleLabel,
                                        QLabel *bodyLabel,
                                        const QString &title,
                                        const QString &body,
                                        const QString &tone,
                                        const QString &fallback)
{
    if (sectionFrame == nullptr || titleLabel == nullptr || bodyLabel == nullptr)
    {
        return;
    }

    const QString normalizedBody = Utility::normalizeDisplayText(body);
    const QString displayBody = normalizedBody.isEmpty()
        ? Utility::normalizeDisplayText(fallback)
        : normalizedBody;
    const bool shouldShow = !displayBody.isEmpty();
    if (sectionFrame->isVisible() != shouldShow)
    {
        sectionFrame->setVisible(shouldShow);
    }
    if (titleLabel->text() != title)
    {
        titleLabel->setText(title);
    }
    if (bodyLabel->text() != displayBody)
    {
        bodyLabel->setText(displayBody);
    }

    const bool placeholder = normalizedBody.isEmpty() && !displayBody.isEmpty();
    bool repolishBody = false;
    bool repolishSection = false;
    if (bodyLabel->property("placeholder").toBool() != placeholder)
    {
        bodyLabel->setProperty("placeholder", placeholder);
        repolishBody = true;
    }
    if (sectionFrame->property("sectionTone").toString() != tone)
    {
        sectionFrame->setProperty("sectionTone", tone);
        repolishSection = true;
    }
    if (repolishSection)
    {
        style()->unpolish(sectionFrame);
        style()->polish(sectionFrame);
    }
    if (repolishBody)
    {
        style()->unpolish(bodyLabel);
        style()->polish(bodyLabel);
    }
}

void QuestHelpDialog::showFailureState(const QString &message, const bool allowRetry)
{
    if (m_loadingIndicator != nullptr)
    {
        m_loadingIndicator->stop();
    }
    m_currentRequestId.clear();
    m_currentQuestStableSignature.clear();
    m_currentQuestSignature.clear();
    m_currentQuestTitle.clear();
    m_currentObjectiveText.clear();
    m_currentLocationText.clear();
    m_currentDescriptionText.clear();
    m_currentExplanationText.clear();
    m_currentQualityTier = QuestHelpQualityTier::None;
    if (m_errorLabel != nullptr)
    {
        m_errorLabel->setText(message.trimmed().isEmpty() ? defaultQuestReadFailureText() : message.trimmed());
    }
    if (m_retryButton != nullptr)
    {
        m_retryButton->setVisible(allowRetry);
    }
    setContentSection(m_titleSection, m_titleSectionLabel, m_titleValueLabel, QStringLiteral("المهمة"), QString());
    setContentSection(m_objectiveSection, m_objectiveSectionLabel, m_objectiveValueLabel, QStringLiteral("المطلوب"), QString());
    setContentSection(m_translationSection, m_translationSectionLabel, m_translationValueLabel, QStringLiteral("الشرح"), QString());
    setContentSection(m_locationSection, m_locationSectionLabel, m_locationValueLabel, QStringLiteral("الموقع"), QString());
    if (m_stateStack != nullptr && m_errorPage != nullptr)
    {
        if (m_stateStack->currentWidget() != m_errorPage)
        {
            m_stateStack->setCurrentWidget(m_errorPage);
        }
    }
    updateYouTubeButtonState();
}

QString QuestHelpDialog::userFacingErrorText(const QuestHelpResult &result) const
{
    const QString normalizedError = result.error.trimmed();
    if (normalizedError == QStringLiteral("service_unavailable")
        || normalizedError == QStringLiteral("missing_api_key")
        || normalizedError == QStringLiteral("ocr_service_unavailable"))
    {
        return QStringLiteral("خدمة شرح المهمة غير متاحة حاليًا.");
    }
    if (normalizedError == QStringLiteral("request_expired_retry_needed")
        || normalizedError == QStringLiteral("inflight_request_expired"))
    {
        return QStringLiteral("استغرق هذا الطلب وقتًا أطول من المتوقع. حاول مرة أخرى.");
    }
    if (normalizedError == QStringLiteral("quest_journal_layout_not_detected")
        || normalizedError == QStringLiteral("unsupported_layout_requires_quest_journal")
        || normalizedError == QStringLiteral("unsupported_layout_requires_quest_screen"))
    {
        return QStringLiteral("افتح شاشة المهمة أو تفاصيلها بحيث يظهر العنوان والهدف الحالي بوضوح ثم حاول مرة أخرى.");
    }
    if (normalizedError == QStringLiteral("quest_selection_ambiguous"))
    {
        return QStringLiteral("تعذر تحديد المهمة المحددة في الشاشة الحالية بوضوح. افتح تفاصيل المهمة المحددة بشكل أوضح ثم حاول مرة أخرى.");
    }
    if (normalizedError == QStringLiteral("quest_screen_capture_missing")
        || normalizedError == QStringLiteral("vision_capture_missing")
        || normalizedError == QStringLiteral("capture_rect_invalid")
        || normalizedError == QStringLiteral("capture_not_trusted")
        || normalizedError == QStringLiteral("capture_failed"))
    {
        return QStringLiteral("تعذر التقاط شاشة المهمة الحالية بشكل صالح. افتح شاشة المهام أو تفاصيل المهمة بوضوح ثم حاول مرة أخرى.");
    }
    if (normalizedError == QStringLiteral("quest_text_not_found")
        || normalizedError == QStringLiteral("field_shape_rejected")
        || normalizedError == QStringLiteral("insufficient_grounded_fields"))
    {
        return QStringLiteral("تعذر العثور على نص مهمة موثوق في الشاشة الحالية.");
    }
    if (normalizedError == QStringLiteral("quest_help_aborted"))
    {
        return QStringLiteral("تم إلغاء طلب شرح المهمة قبل اكتماله.");
    }
    if (normalizedError == QStringLiteral("parse_failed")
        || normalizedError == QStringLiteral("malformed_json")
        || normalizedError == QStringLiteral("model_contract_mismatch")
        || normalizedError == QStringLiteral("missing_required_sections")
        || normalizedError == QStringLiteral("empty_after_sanitize")
        || normalizedError == QStringLiteral("grounding_rejected"))
    {
        return QStringLiteral("تمت قراءة المهمة، لكن تعذر توليد شرح صالح من الاستجابة الحالية.");
    }
    if (normalizedError == QStringLiteral("hard_fail_snapshot_too_weak"))
    {
        if (!result.rawModelText.trimmed().isEmpty()
            || result.usedRecoveryMode
            || !result.recoveryFieldsFound.isEmpty())
        {
            return QStringLiteral("تمت قراءة المهمة، لكن تعذر استرجاع شرح صالح من الاستجابة الحالية.");
        }
        return QStringLiteral("النص المقروء لا يكفي لبناء شرح موثوق للمهمة الحالية.");
    }
    if (normalizedError == QStringLiteral("weak_ocr_rejected")
        || normalizedError == QStringLiteral("title_plausibility_failed")
        || normalizedError == QStringLiteral("objective_plausibility_failed"))
    {
        return QStringLiteral("تم رفض النص المقروء لأنه لا يبدو كبيانات مهمة موثوقة في الشاشة الحالية.");
    }
    if (normalizedError == QStringLiteral("sparse_structured_fallback")
        || normalizedError == QStringLiteral("renderability_gate_failed"))
    {
        return QStringLiteral("تمت قراءة المهمة، لكن النتيجة الحالية ليست كافية للعرض بشكل موثوق.");
    }
    if (normalizedError == QStringLiteral("hard_fail_both_paths_failed"))
    {
        return QStringLiteral("تمت قراءة المهمة، لكن تعذر توليد شرح موثوق من البيانات الحالية.");
    }
    if (result.error == QStringLiteral("semantic_grounding_failed"))
    {
        return QStringLiteral("تعذر توليد شرح موثوق للمهمة الحالية");
    }
    if (normalizedError == QStringLiteral("no_recent_quest_snapshot")
        || normalizedError == QStringLiteral("snapshot_stale_or_missing"))
    {
        return QStringLiteral("لا توجد لقطة مهمة حديثة محفوظة لهذه الجلسة بعد.");
    }
    switch (result.failureReason)
    {
    case QuestHelpFailureReason::MissingApiKey:
        return QStringLiteral("خدمة شرح المهمة غير متاحة حاليًا.");
    case QuestHelpFailureReason::Timeout:
        return QStringLiteral("تمت قراءة المهمة، لكن طلب الشرح استغرق وقتًا أطول من المتوقع.");
    case QuestHelpFailureReason::NetworkError:
        return QStringLiteral("فشل طلب شرح المهمة. حاول مرة أخرى.");
    case QuestHelpFailureReason::InsufficientContext:
        return QStringLiteral("النص المقروء لا يكفي لشرح موثوق للمهمة الحالية.");
    case QuestHelpFailureReason::EmptyResponse:
    case QuestHelpFailureReason::InvalidResponse:
        return QStringLiteral("تمت قراءة المهمة، لكن استجابة الشرح لم تكن صالحة.");
    case QuestHelpFailureReason::None:
        break;
    }

    return defaultQuestReadFailureText();
}

void QuestHelpDialog::updateYouTubeButtonState()
{
    if (m_youtubeButton == nullptr)
    {
        return;
    }

    const bool loading = m_stateStack != nullptr && m_stateStack->currentWidget() == m_loadingPage;
    m_youtubeButton->setEnabled(!loading && !youtubeSearchQuery().isEmpty());
}

QString QuestHelpDialog::youtubeSearchQuery() const
{
    QuestSearchQueryInput input;
    input.gameId = m_currentGameId;
    input.gameTitle = m_currentGameTitle;
    input.questTitle = m_currentQuestTitle;
    input.fallbackQuestTitle = m_currentQuestTitle;
    input.ocrObjectiveText = m_currentObjectiveText;
    input.ocrObjectiveTitle = m_currentQuestTitle;
    input.searchPhraseEnglish = m_currentQuestTitle;
    return QuestSearchQueryBuilder::buildYouTubeSearchQuery(input);
}

bool QuestHelpDialog::isShowingSuccessfulQuest() const
{
    return m_stateStack != nullptr
        && m_stateStack->currentWidget() == m_contentPage
        && (m_currentQualityTier != QuestHelpQualityTier::None
            || !m_currentQuestSignature.trimmed().isEmpty()
            || !m_currentExplanationText.trimmed().isEmpty());
}

bool QuestHelpDialog::isSameDisplayedQuestStage(const QString &gameId,
                                                const QString &questTitle,
                                                const QString &objectiveText,
                                                const QString &locationText,
                                                const QString &descriptionText,
                                                const QString &questSignature) const
{
    if (!isShowingSuccessfulQuest())
    {
        return false;
    }

    const QString normalizedSignature = questSignature.trimmed();
    if (!normalizedSignature.isEmpty() && normalizedSignature == m_currentQuestSignature.trimmed())
    {
        return true;
    }

    return questStageIdentityMatchesOrSimilar(buildQuestStageIdentity(gameId,
                                                                      questTitle,
                                                                      objectiveText,
                                                                      locationText,
                                                                      descriptionText),
                                              buildQuestStageIdentity(m_currentGameId,
                                                                      m_currentQuestTitle,
                                                                      m_currentObjectiveText,
                                                                      m_currentLocationText,
                                                                      m_currentDescriptionText));
}

bool QuestHelpDialog::isSameDisplayedQuestFamily(const QString &gameId,
                                                 const QString &questTitle,
                                                 const QString &objectiveText,
                                                 const QString &locationText,
                                                 const QString &descriptionText,
                                                 const QString &questStableSignature) const
{
    if (!isShowingSuccessfulQuest())
    {
        return false;
    }

    const QString normalizedStableSignature = questStableSignature.trimmed();
    if (!normalizedStableSignature.isEmpty() && normalizedStableSignature == m_currentQuestStableSignature.trimmed())
    {
        return true;
    }

    return questStableMatchesOrSimilar(gameId,
                                       questTitle,
                                       objectiveText,
                                       locationText,
                                       descriptionText,
                                       m_currentGameId,
                                       m_currentQuestTitle,
                                       m_currentObjectiveText,
                                       m_currentLocationText,
                                       m_currentDescriptionText);
}

int QuestHelpDialog::qualityTierRank(const QuestHelpQualityTier tier)
{
    switch (tier)
    {
    case QuestHelpQualityTier::TierA:
        return 3;
    case QuestHelpQualityTier::TierB:
        return 2;
    case QuestHelpQualityTier::TierC:
        return 1;
    case QuestHelpQualityTier::None:
        break;
    }

    return 0;
}

void QuestHelpDialog::presentWindow()
{
    adjustSize();
    if (parentWidget() != nullptr)
    {
        move(parentWidget()->frameGeometry().center() - QPoint(width() / 2, height() / 2));
    }
    show();
    raise();
    activateWindow();
}


