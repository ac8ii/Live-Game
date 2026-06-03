#include "ui/guide_view.h"

#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QFrame>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QStyle>
#include <QVBoxLayout>

#include <algorithm>

namespace
{

constexpr int kResponsiveStackWidth = 940;

struct TutorialTranslationResult
{
    bool hasResult = false;
    QPixmap sourceImage;
    QString sourceLanguage;
    QString contentType;
    QString sourceOrigin;
    QDateTime capturedAt;
    QString status;
    QString translatedTitle;
    QString translatedBody;
    QStringList highlightedTerms;
};

QColor cyanAccent()
{
    return QColor(QStringLiteral("#43D7F4"));
}

QColor magentaAccent()
{
    return QColor(QStringLiteral("#E66DAB"));
}

QString displayOrDash(const QString &value)
{
    const QString trimmed = value.trimmed();
    return trimmed.isEmpty() ? QStringLiteral("—") : trimmed;
}

QString richHighlightedText(QString text, QStringList terms)
{
    text = text.toHtmlEscaped();
    terms.removeDuplicates();
    std::sort(terms.begin(), terms.end(), [](const QString &left, const QString &right) {
        return left.size() > right.size();
    });

    for (const QString &term : terms)
    {
        const QString trimmed = term.trimmed();
        if (trimmed.isEmpty())
        {
            continue;
        }
        const QString escaped = trimmed.toHtmlEscaped();
        text.replace(escaped,
                     QStringLiteral("<span style=\"color:#43D7F4;font-weight:850;\">%1</span>").arg(escaped),
                     Qt::CaseSensitive);
    }
    return text;
}

QLabel *makeLabel(const QString &objectName, const QString &text = QString())
{
    auto *label = new QLabel(text);
    label->setObjectName(objectName);
    label->setWordWrap(true);
    label->setTextFormat(Qt::RichText);
    label->setAlignment(Qt::AlignRight | Qt::AlignTop);
    label->setLayoutDirection(Qt::RightToLeft);
    return label;
}

QFrame *makePanel(const QString &objectName, QWidget *parent)
{
    auto *panel = new QFrame(parent);
    panel->setObjectName(objectName);
    panel->setAttribute(Qt::WA_StyledBackground, true);
    panel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    return panel;
}

class TutorialFlowIndicator final : public QWidget
{
public:
    explicit TutorialFlowIndicator(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("TutorialFlowIndicator"));
        setMinimumHeight(54);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QPointF center(width() / 2.0, height() / 2.0);
        const qreal lineWidth = qMin<qreal>(width() * 0.34, 220.0);
        QLinearGradient gradient(center.x() - lineWidth, center.y(), center.x() + lineWidth, center.y());
        gradient.setColorAt(0.0, QColor(67, 215, 244, 0));
        gradient.setColorAt(0.45, QColor(67, 215, 244, 120));
        gradient.setColorAt(0.55, QColor(230, 109, 171, 120));
        gradient.setColorAt(1.0, QColor(230, 109, 171, 0));

        painter.setPen(QPen(QBrush(gradient), 2.0, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(center.x() - lineWidth, center.y()), QPointF(center.x() + lineWidth, center.y()));

        QPainterPath arrow;
        arrow.moveTo(center.x() - 10.0, center.y() - 6.0);
        arrow.lineTo(center.x(), center.y() + 7.0);
        arrow.lineTo(center.x() + 10.0, center.y() - 6.0);
        painter.setPen(QPen(cyanAccent(), 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(arrow);

        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor(67, 215, 244, 30));
        painter.drawEllipse(center, 23.0, 23.0);
        painter.setBrush(QColor(230, 109, 171, 24));
        painter.drawEllipse(center, 15.0, 15.0);
    }
};

class CaptureImageViewer final : public QWidget
{
public:
    explicit CaptureImageViewer(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("CaptureImageViewer"));
        setMinimumHeight(276);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }

    void setImage(const QPixmap &image)
    {
        m_image = image;
        update();
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);

        const QRectF bounds = rect().adjusted(1, 1, -1, -1);
        QPainterPath frame;
        frame.addRoundedRect(bounds, 22, 22);
        QLinearGradient background(bounds.topLeft(), bounds.bottomRight());
        background.setColorAt(0.0, QColor(QStringLiteral("#112641")));
        background.setColorAt(0.55, QColor(QStringLiteral("#071322")));
        background.setColorAt(1.0, QColor(QStringLiteral("#1B1228")));
        painter.fillPath(frame, background);
        painter.setClipPath(frame);

        if (!m_image.isNull())
        {
            const QPixmap scaled = m_image.scaled(bounds.size().toSize(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
            const QPointF topLeft(bounds.center().x() - scaled.width() / 2.0, bounds.center().y() - scaled.height() / 2.0);
            painter.drawPixmap(topLeft, scaled);
            painter.setClipping(false);
            painter.setPen(QPen(QColor(255, 255, 255, 46), 1));
            painter.drawPath(frame);
            return;
        }

        QRadialGradient glow(bounds.right() - bounds.width() * 0.20, bounds.top() + bounds.height() * 0.18, bounds.width() * 0.54);
        glow.setColorAt(0.0, QColor(67, 215, 244, 34));
        glow.setColorAt(1.0, QColor(67, 215, 244, 0));
        painter.fillRect(bounds, glow);

        painter.setClipping(false);
        QPen dashPen(QColor(143, 163, 186, 145), 2.0, Qt::DashLine, Qt::RoundCap);
        painter.setPen(dashPen);
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(bounds.adjusted(12, 12, -12, -12), 18, 18);

        painter.setPen(QPen(QColor(QStringLiteral("#DCE7F4")), 1));
        QFont titleFont = painter.font();
        titleFont.setBold(true);
        titleFont.setPointSize(13);
        painter.setFont(titleFont);
        painter.drawText(bounds.adjusted(30, 0, -30, -18),
                         Qt::AlignCenter | Qt::TextWordWrap,
                         QStringLiteral("لا توجد صورة ملتقطة بعد"));

        QFont bodyFont = painter.font();
        bodyFont.setBold(false);
        bodyFont.setPointSize(10);
        painter.setFont(bodyFont);
        painter.setPen(QPen(QColor(QStringLiteral("#A9B8CC")), 1));
        painter.drawText(bounds.adjusted(38, 74, -38, -28),
                         Qt::AlignCenter | Qt::TextWordWrap,
                         QStringLiteral("ستظهر هنا لقطة شاشة الشرح أو التعليمات من اللعبة مع الحفاظ على أبعادها."));
    }

private:
    QPixmap m_image;
};

} // namespace

class TutorialTranslationPage final : public QWidget
{
public:
    explicit TutorialTranslationPage(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName(QStringLiteral("TutorialTranslationPage"));
        setAttribute(Qt::WA_StyledBackground, true);
        setLayoutDirection(Qt::RightToLeft);
        build();
        setResult(TutorialTranslationResult{});
    }

    void resetState()
    {
        setResult(TutorialTranslationResult{});
    }

    void applyCaptureResult(const UiGuideCaptureResult &capture)
    {
        TutorialTranslationResult next = m_result;
        if (capture.success && !capture.image.isNull())
        {
            next.hasResult = true;
            next.sourceImage = QPixmap::fromImage(capture.image);
            next.sourceOrigin = QStringLiteral("التقطناه من داخل اللعبة");
            next.capturedAt = capture.capturedAt.isValid() ? capture.capturedAt : QDateTime::currentDateTime();
            next.status = next.translatedBody.trimmed().isEmpty() ? QStringLiteral("تم الالتقاط") : QStringLiteral("تمت الترجمة");
            if (next.sourceLanguage.trimmed().isEmpty())
            {
                next.sourceLanguage = QStringLiteral("—");
            }
            if (next.contentType.trimmed().isEmpty())
            {
                next.contentType = QStringLiteral("شرح أو تعليمات داخل اللعبة");
            }
        }
        else if (!capture.failureReason.trimmed().isEmpty())
        {
            next.status = capture.failureReason.trimmed();
        }
        setResult(next);
    }

    void applyAnalysisResult(const UiGuideAnalysisResult &analysis)
    {
        TutorialTranslationResult next = m_result;
        if (analysis.success)
        {
            next.hasResult = true;
            next.sourceLanguage = QStringLiteral("—");
            next.contentType = displayOrDash(analysis.presentation.screenType);
            next.sourceOrigin = next.sourceOrigin.trimmed().isEmpty() ? QStringLiteral("التقطناه من داخل اللعبة") : next.sourceOrigin;
            if (!next.capturedAt.isValid())
            {
                next.capturedAt = analysis.completedAt.isValid() ? analysis.completedAt : QDateTime::currentDateTime();
            }
            next.status = QStringLiteral("تمت الترجمة");
            next.translatedTitle = displayOrDash(analysis.presentation.screenTitle);
            QStringList bodyParts;
            for (const QString &part : {analysis.presentation.shortSummary,
                                        analysis.presentation.whatThisScreenShows,
                                        analysis.presentation.practicalNote,
                                        analysis.presentation.confidenceNote})
            {
                if (!part.trimmed().isEmpty())
                {
                    bodyParts.append(part.trimmed());
                }
            }
            next.translatedBody = bodyParts.join(QStringLiteral("\n\n"));
            next.highlightedTerms.clear();
            for (const UiGuidePresentationElement &element : analysis.presentation.importantElements)
            {
                if (!element.originalTerm.trimmed().isEmpty())
                {
                    next.highlightedTerms.append(element.originalTerm.trimmed());
                }
                if (!element.visibleValue.trimmed().isEmpty())
                {
                    next.highlightedTerms.append(element.visibleValue.trimmed());
                }
            }
        }
        else if (!analysis.error.trimmed().isEmpty())
        {
            next.status = analysis.error.trimmed();
        }
        setResult(next);
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        updateResponsive();
    }

private:
    void build()
    {
        setStyleSheet(styleSheet());

        auto *root = new QVBoxLayout(this);
        root->setContentsMargins(18, 16, 18, 16);
        root->setSpacing(16);

        buildHeader(root);
        buildContent(root);
    }

    QString styleSheet() const
    {
        return QStringLiteral(
            "QWidget#TutorialTranslationPage {"
            "background: qlineargradient(x1:0,y1:0,x2:1,y2:1, stop:0 #081326, stop:0.52 #070D19, stop:1 #1A1026);"
            "border-radius: 18px;"
            "}"
            "QLabel#TutorialTranslationEyebrow { color: #43D7F4; font: 900 11px 'Segoe UI'; letter-spacing: 1px; }"
            "QLabel#TutorialTranslationTitle { color: #F4F8FF; font: 900 29px 'Segoe UI'; }"
            "QLabel#TutorialTranslationSubtitle { color: #A9B8CC; font: 15px 'Segoe UI'; }"
            "QFrame#TutorialOuterPanel { background: rgba(10,18,34,166); border: 1px solid rgba(255,255,255,30); border-radius: 24px; }"
            "QFrame#SourcePanel, QFrame#InfoPanel, QFrame#ArabicPanel, QFrame#EmptyStatePanel { background: rgba(255,255,255,13); border: 1px solid rgba(255,255,255,24); border-radius: 20px; }"
            "QLabel#PanelBadge { color: #06111D; background: #43D7F4; border-radius: 11px; padding: 5px 10px; font: 900 12px 'Segoe UI'; }"
            "QLabel#PanelBadgePink { color: #FFFFFF; background: rgba(230,109,171,210); border-radius: 11px; padding: 5px 10px; font: 900 12px 'Segoe UI'; }"
            "QLabel#InfoTitle { color: #F4F8FF; font: 900 18px 'Segoe UI'; }"
            "QLabel#InfoFieldLabel { color: #8FA3BA; font: 800 12px 'Segoe UI'; }"
            "QLabel#InfoFieldValue { color: #F4F8FF; font: 800 14px 'Segoe UI'; }"
            "QLabel#TranslationHeroTitle { color: #F4F8FF; font: 900 28px 'Segoe UI'; }"
            "QLabel#TranslationHeroBody { color: #DCE7F4; font: 17px 'Segoe UI'; line-height: 1.5; }"
            "QLabel#TutorialNote { color: #A9B8CC; font: 12px 'Segoe UI'; }"
            "QLabel#StatusLabel { color: #8FE6FF; font: 800 12px 'Segoe UI'; }"
            "QLabel#EmptyTitle { color: #F4F8FF; font: 900 25px 'Segoe UI'; }"
            "QLabel#EmptyBody { color: #A9B8CC; font: 15px 'Segoe UI'; }"
            "QPushButton#TutorialPrimaryButton { border: 0; border-radius: 13px; padding: 11px 18px; color: #06111D; background: #43D7F4; font: 900 14px 'Segoe UI'; }"
            "QPushButton#TutorialPrimaryButton:hover { background: #69E4FA; }"
            "QPushButton#TutorialPrimaryButton:disabled { color: rgba(6,17,29,125); background: rgba(67,215,244,92); }"
            "QPushButton#TutorialSecondaryButton { border: 1px solid rgba(255,255,255,42); border-radius: 13px; padding: 10px 16px; color: #F4F8FF; background: rgba(255,255,255,14); font: 800 14px 'Segoe UI'; }"
            "QPushButton#TutorialSecondaryButton:hover { border-color: rgba(230,109,171,125); background: rgba(230,109,171,22); }"
            "QPushButton#TutorialSecondaryButton:disabled { color: rgba(169,184,204,78); border-color: rgba(255,255,255,18); background: rgba(255,255,255,6); }");
    }

    void buildHeader(QVBoxLayout *root)
    {
        auto *header = new QVBoxLayout;
        header->setContentsMargins(0, 0, 0, 0);
        header->setSpacing(3);

        auto *eyebrow = new QLabel(QStringLiteral("IN-GAME TUTORIAL TRANSLATION"), this);
        eyebrow->setObjectName(QStringLiteral("TutorialTranslationEyebrow"));
        eyebrow->setAlignment(Qt::AlignRight);
        header->addWidget(eyebrow);

        auto *title = new QLabel(QStringLiteral("ترجمة الشروحات داخل اللعبة"), this);
        title->setObjectName(QStringLiteral("TutorialTranslationTitle"));
        title->setAlignment(Qt::AlignRight);
        header->addWidget(title);

        auto *subtitle = new QLabel(QStringLiteral("ترجم النصوص التعليمية وشرح اللعبة مباشرة لتفهمها بسهولة."), this);
        subtitle->setObjectName(QStringLiteral("TutorialTranslationSubtitle"));
        subtitle->setAlignment(Qt::AlignRight);
        subtitle->setWordWrap(true);
        header->addWidget(subtitle);

        root->addLayout(header);
    }

    void buildContent(QVBoxLayout *root)
    {
        auto *outerPanel = makePanel(QStringLiteral("TutorialOuterPanel"), this);
        auto *shadow = new QGraphicsDropShadowEffect(outerPanel);
        shadow->setBlurRadius(36);
        shadow->setOffset(0, 18);
        shadow->setColor(QColor(0, 0, 0, 112));
        outerPanel->setGraphicsEffect(shadow);

        auto *outer = new QVBoxLayout(outerPanel);
        outer->setContentsMargins(18, 18, 18, 16);
        outer->setSpacing(14);

        topLayout = new QBoxLayout(QBoxLayout::LeftToRight);
        topLayout->setContentsMargins(0, 0, 0, 0);
        topLayout->setSpacing(14);

        topLayout->addWidget(buildSourcePanel(outerPanel), 64);
        topLayout->addWidget(buildInfoPanel(outerPanel), 36);
        outer->addLayout(topLayout, 1);

        flowIndicator = new TutorialFlowIndicator(outerPanel);
        outer->addWidget(flowIndicator);

        emptyStatePanel = buildEmptyStatePanel(outerPanel);
        outer->addWidget(emptyStatePanel, 0);
        arabicPanel = buildArabicPanel(outerPanel);
        outer->addWidget(arabicPanel, 0);
        root->addWidget(outerPanel, 1);
    }

    QWidget *buildSourcePanel(QWidget *parent)
    {
        auto *panel = makePanel(QStringLiteral("SourcePanel"), parent);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(16, 16, 16, 16);
        layout->setSpacing(12);

        auto *badgeRow = new QHBoxLayout;
        badgeRow->setContentsMargins(0, 0, 0, 0);
        badgeRow->addStretch(1);
        sourceBadge = new QLabel(QStringLiteral("الصورة الأصلية من اللعبة"), panel);
        sourceBadge->setObjectName(QStringLiteral("PanelBadge"));
        sourceBadge->setAlignment(Qt::AlignCenter);
        badgeRow->addWidget(sourceBadge, 0, Qt::AlignRight);
        layout->addLayout(badgeRow);

        imageViewer = new CaptureImageViewer(panel);
        layout->addWidget(imageViewer, 1);
        return panel;
    }

    QWidget *buildInfoPanel(QWidget *parent)
    {
        auto *panel = makePanel(QStringLiteral("InfoPanel"), parent);
        panel->setMinimumWidth(250);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(18, 18, 18, 18);
        layout->setSpacing(12);

        auto *title = new QLabel(QStringLiteral("معلومات"), panel);
        title->setObjectName(QStringLiteral("InfoTitle"));
        title->setAlignment(Qt::AlignRight);
        layout->addWidget(title);

        languageValue = addInfoField(layout, panel, QStringLiteral("اللغة الأصلية"));
        contentTypeValue = addInfoField(layout, panel, QStringLiteral("نوع المحتوى"));
        originValue = addInfoField(layout, panel, QStringLiteral("المصدر"));
        timeValue = addInfoField(layout, panel, QStringLiteral("الوقت"));
        statusValue = addInfoField(layout, panel, QStringLiteral("الحالة"));

        layout->addStretch(1);
        statusLabel = new QLabel(panel);
        statusLabel->setObjectName(QStringLiteral("StatusLabel"));
        statusLabel->setAlignment(Qt::AlignRight);
        statusLabel->setWordWrap(true);
        layout->addWidget(statusLabel);
        return panel;
    }

    QLabel *addInfoField(QVBoxLayout *layout, QWidget *parent, const QString &labelText)
    {
        auto *field = new QFrame(parent);
        field->setObjectName(QStringLiteral("InfoField"));
        auto *fieldLayout = new QVBoxLayout(field);
        fieldLayout->setContentsMargins(0, 0, 0, 0);
        fieldLayout->setSpacing(2);

        auto *label = new QLabel(labelText, field);
        label->setObjectName(QStringLiteral("InfoFieldLabel"));
        label->setAlignment(Qt::AlignRight);
        auto *value = new QLabel(field);
        value->setObjectName(QStringLiteral("InfoFieldValue"));
        value->setAlignment(Qt::AlignRight);
        value->setWordWrap(true);
        fieldLayout->addWidget(label);
        fieldLayout->addWidget(value);
        layout->addWidget(field);
        return value;
    }

    QWidget *buildEmptyStatePanel(QWidget *parent)
    {
        auto *panel = makePanel(QStringLiteral("EmptyStatePanel"), parent);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(22, 22, 22, 22);
        layout->setSpacing(10);

        auto *title = makeLabel(QStringLiteral("EmptyTitle"), QStringLiteral("لا توجد شروحات مترجمة بعد"));
        layout->addWidget(title);
        auto *body = makeLabel(QStringLiteral("EmptyBody"),
                               QStringLiteral("عندما تلتقط LiveGame شاشة شرح أو تعليمات داخل اللعبة، ستظهر هنا الصورة الأصلية وترجمتها العربية."));
        layout->addWidget(body);

        auto *buttonRow = new QHBoxLayout;
        buttonRow->setContentsMargins(0, 6, 0, 0);
        buttonRow->setSpacing(9);
        captureButton = makeActionButton(QStringLiteral("التقاط شرح من اللعبة"), QStringLiteral("TutorialPrimaryButton"), panel);
        captureButton->setEnabled(false);
        auto *soon = makeLabel(QStringLiteral("TutorialNote"), QStringLiteral("قريبًا"));
        buttonRow->addWidget(captureButton, 0, Qt::AlignRight);
        buttonRow->addWidget(soon, 0, Qt::AlignVCenter);
        buttonRow->addStretch(1);
        layout->addLayout(buttonRow);
        return panel;
    }

    QWidget *buildArabicPanel(QWidget *parent)
    {
        auto *panel = makePanel(QStringLiteral("ArabicPanel"), parent);
        auto *layout = new QVBoxLayout(panel);
        layout->setContentsMargins(20, 18, 20, 18);
        layout->setSpacing(12);

        auto *badgeRow = new QHBoxLayout;
        badgeRow->setContentsMargins(0, 0, 0, 0);
        badgeRow->addStretch(1);
        auto *badge = new QLabel(QStringLiteral("الترجمة العربية"), panel);
        badge->setObjectName(QStringLiteral("PanelBadgePink"));
        badge->setAlignment(Qt::AlignCenter);
        badgeRow->addWidget(badge, 0, Qt::AlignRight);
        layout->addLayout(badgeRow);

        translationTitle = new QLabel(panel);
        translationTitle->setObjectName(QStringLiteral("TranslationHeroTitle"));
        translationTitle->setAlignment(Qt::AlignRight);
        translationTitle->setWordWrap(true);
        layout->addWidget(translationTitle);

        translationBody = makeLabel(QStringLiteral("TranslationHeroBody"));
        layout->addWidget(translationBody);

        termsHost = new QWidget(panel);
        termsLayout = new QHBoxLayout(termsHost);
        termsLayout->setContentsMargins(0, 0, 0, 0);
        termsLayout->setSpacing(7);
        layout->addWidget(termsHost);

        auto *note = makeLabel(QStringLiteral("TutorialNote"),
                               QStringLiteral("النص مترجم آليًا وقد لا يكون مثاليًا 100%، لكننا نسعى لتحسين الجودة باستمرار."));
        layout->addWidget(note);

        auto *buttons = new QHBoxLayout;
        buttons->setContentsMargins(0, 4, 0, 0);
        buttons->setSpacing(9);

        doneButton = makeActionButton(QStringLiteral("تم الفهم"), QStringLiteral("TutorialPrimaryButton"), panel);
        overlayButton = makeActionButton(QStringLiteral("عرض في الأوفرلاي"), QStringLiteral("TutorialSecondaryButton"), panel);
        copyButton = makeActionButton(QStringLiteral("نسخ الترجمة"), QStringLiteral("TutorialSecondaryButton"), panel);
        buttons->addWidget(doneButton);
        buttons->addWidget(overlayButton);
        buttons->addWidget(copyButton);
        buttons->addStretch(1);
        layout->addLayout(buttons);

        connect(copyButton, &QPushButton::clicked, this, [this]() {
            if (QClipboard *clipboard = QApplication::clipboard())
            {
                clipboard->setText(m_result.translatedBody);
            }
            setStatus(QStringLiteral("تم نسخ الترجمة"));
        });
        connect(overlayButton, &QPushButton::clicked, this, [this]() {
            setStatus(QStringLiteral("جاهز للإرسال إلى الأوفرلاي لاحقًا"));
        });
        connect(doneButton, &QPushButton::clicked, this, [this]() {
            setStatus(QStringLiteral("تم الفهم"));
        });

        return panel;
    }

    QPushButton *makeActionButton(const QString &text, const QString &objectName, QWidget *parent)
    {
        auto *button = new QPushButton(text, parent);
        button->setObjectName(objectName);
        button->setCursor(Qt::PointingHandCursor);
        button->setMinimumHeight(42);
        return button;
    }

    void setResult(const TutorialTranslationResult &result)
    {
        m_result = result;
        const bool hasResult = m_result.hasResult;
        imageViewer->setImage(hasResult ? m_result.sourceImage : QPixmap());
        emptyStatePanel->setVisible(!hasResult);
        arabicPanel->setVisible(hasResult);
        flowIndicator->setVisible(hasResult);

        languageValue->setText(hasResult ? displayOrDash(m_result.sourceLanguage) : QStringLiteral("—"));
        contentTypeValue->setText(hasResult ? displayOrDash(m_result.contentType) : QStringLiteral("—"));
        originValue->setText(hasResult ? displayOrDash(m_result.sourceOrigin) : QStringLiteral("—"));
        timeValue->setText(hasResult && m_result.capturedAt.isValid()
                               ? m_result.capturedAt.toString(QStringLiteral("HH:mm"))
                               : QStringLiteral("—"));
        statusValue->setText(hasResult ? displayOrDash(m_result.status) : QStringLiteral("لا توجد نتيجة"));
        setStatus(hasResult ? displayOrDash(m_result.status) : QStringLiteral("في انتظار التقاط شرح من اللعبة"));

        translationTitle->setText(displayOrDash(m_result.translatedTitle));
        translationBody->setText(richHighlightedText(displayOrDash(m_result.translatedBody), m_result.highlightedTerms));
        renderTerms();

        const bool hasTranslation = hasResult && !m_result.translatedBody.trimmed().isEmpty();
        copyButton->setEnabled(hasTranslation);
        overlayButton->setEnabled(hasTranslation);
        doneButton->setEnabled(hasTranslation);
    }

    void renderTerms()
    {
        while (QLayoutItem *item = termsLayout->takeAt(0))
        {
            if (QWidget *widget = item->widget())
            {
                delete widget;
            }
            delete item;
        }

        for (const QString &term : m_result.highlightedTerms)
        {
            const QString trimmed = term.trimmed();
            if (trimmed.isEmpty())
            {
                continue;
            }
            auto *chip = new QLabel(trimmed, termsHost);
            chip->setAlignment(Qt::AlignCenter);
            chip->setStyleSheet(QStringLiteral("color:#DCE7F4; background:rgba(67,215,244,24); border:1px solid rgba(67,215,244,70); border-radius:11px; padding:5px 9px; font:800 12px 'Segoe UI';"));
            termsLayout->addWidget(chip, 0, Qt::AlignRight);
        }
        termsLayout->addStretch(1);
        termsHost->setVisible(!m_result.highlightedTerms.isEmpty());
    }

    void setStatus(const QString &text)
    {
        if (statusLabel != nullptr)
        {
            statusLabel->setText(text);
        }
    }

    void updateResponsive()
    {
        if (topLayout == nullptr)
        {
            return;
        }
        topLayout->setDirection(width() < kResponsiveStackWidth ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    }

    TutorialTranslationResult m_result;
    QBoxLayout *topLayout = nullptr;
    TutorialFlowIndicator *flowIndicator = nullptr;
    CaptureImageViewer *imageViewer = nullptr;
    QLabel *sourceBadge = nullptr;
    QLabel *languageValue = nullptr;
    QLabel *contentTypeValue = nullptr;
    QLabel *originValue = nullptr;
    QLabel *timeValue = nullptr;
    QLabel *statusValue = nullptr;
    QLabel *statusLabel = nullptr;
    QWidget *emptyStatePanel = nullptr;
    QWidget *arabicPanel = nullptr;
    QLabel *translationTitle = nullptr;
    QLabel *translationBody = nullptr;
    QWidget *termsHost = nullptr;
    QHBoxLayout *termsLayout = nullptr;
    QPushButton *captureButton = nullptr;
    QPushButton *copyButton = nullptr;
    QPushButton *overlayButton = nullptr;
    QPushButton *doneButton = nullptr;
};

class UiGuideView::Private
{
public:
    explicit Private(UiGuideView *owner)
        : page(new TutorialTranslationPage(owner))
    {
        auto *layout = new QVBoxLayout(owner);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        layout->addWidget(page);
    }

    TutorialTranslationPage *page = nullptr;
};

UiGuideView::UiGuideView(QWidget *parent)
    : QWidget(parent)
    , d(new Private(this))
{
}

UiGuideView::~UiGuideView()
{
    delete d;
}

void UiGuideView::openTopic(const QString &topicId)
{
    Q_UNUSED(topicId)
}

void UiGuideView::setCaptureLoading(const QString &message)
{
    if (d != nullptr && d->page != nullptr && !message.trimmed().isEmpty())
    {
        Q_UNUSED(message)
    }
}

void UiGuideView::setCaptureResult(const UiGuideCaptureResult &result)
{
    if (d != nullptr && d->page != nullptr)
    {
        d->page->applyCaptureResult(result);
    }
}

void UiGuideView::setAnalysisLoading(const QString &message)
{
    if (d != nullptr && d->page != nullptr && !message.trimmed().isEmpty())
    {
        Q_UNUSED(message)
    }
}

void UiGuideView::setAnalysisResult(const UiGuideAnalysisResult &result)
{
    if (d != nullptr && d->page != nullptr)
    {
        d->page->applyAnalysisResult(result);
    }
}

void UiGuideView::setInteractionPerformanceMode(const bool enabled)
{
    setUpdatesEnabled(!enabled);
    if (!enabled)
    {
        update();
    }
}

void UiGuideView::reset()
{
    if (d != nullptr && d->page != nullptr)
    {
        d->page->resetState();
    }
}

void UiGuideView::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
}
