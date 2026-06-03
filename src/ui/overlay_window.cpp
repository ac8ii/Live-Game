#include "ui/overlay_window.h"

#include <QAbstractAnimation>
#include <QApplication>
#include <QDateTime>
#include <QEnterEvent>
#include <QEvent>
#include <QFocusEvent>
#include <QFont>
#include <QFontDatabase>
#include <limits>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QScreen>
#include <QShowEvent>
#include <QSizePolicy>
#include <QTextLayout>
#include <QTextOption>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QWindow>

#include "core/logging.h"
#include "core/pipeline_diagnostics.h"
#include "core/utility.h"
#include "ui/overlay_theme.h"

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace
{

const QString kOverlayCategory = QStringLiteral("Overlay");
const QString kLatencyCategory = QStringLiteral("SubtitleTiming");
constexpr int kMinimumOverlayHeightPx = 88;
constexpr int kScreenHorizontalSafetyMarginPx = 96;
constexpr qreal kMaximumScreenHeightRatio = 0.34;
constexpr int kAbsoluteMinimumContentWidthPx = 168;
constexpr qreal kMinimumContentWidthLineHeightMultiplier = 3.0;
constexpr int kNaturalWidthComfortPaddingPx = 18;
constexpr int kWidthJitterDeadbandPx = 28;
constexpr int kMinimumHorizontalChromeMarginPx = 30;
constexpr int kMaximumHorizontalChromeMarginPx = 44;
constexpr int kMinimumVerticalChromeMarginPx = 18;
constexpr int kMaximumVerticalChromeMarginPx = 30;
constexpr int kMaximumThemedHorizontalChromeMarginPx = kMaximumHorizontalChromeMarginPx + 8;
constexpr int kMaximumThemedVerticalChromeMarginPx = kMaximumVerticalChromeMarginPx + 8;
constexpr int kMinimumReadableDwellMs = 1500;
constexpr int kMaximumReadableDwellMs = 5200;
constexpr int kMinimumProvisionalVisibilityMs = 1500;
constexpr int kMaximumProvisionalVisibilityMs = 5200;
constexpr int kProvisionalVisibilityGraceMs = 350;
constexpr int kMinimumQueueReadableDwellMs = 1200;
constexpr int kMaximumQueueReadableDwellMs = 3600;
constexpr int kPerQueueReadableCharacterDwellMs = 50;
constexpr int kPerQueueReadableWrappedLineDwellMs = 320;
constexpr int kPerQueueReadablePaginatedPageDwellMs = 520;
constexpr int kPerQueueReadableAggregatedFragmentDwellMs = 180;
constexpr int kQueuedAdvanceGraceMs = 220;
constexpr int kQueuedAdvanceMaximumWaitMs = 1500;
constexpr int kPerCharacterDwellMs = 72;
constexpr int kPerWrappedLineDwellMs = 520;
constexpr int kPerPaginatedPageDwellMs = 700;
constexpr int kPerAggregatedFragmentDwellMs = 260;
constexpr int kPendingQueueCapacity = 4;
constexpr int kSpilloverQueueCapacity = 2;
constexpr int kMaximumQueuedBacklogUnits = kPendingQueueCapacity + kSpilloverQueueCapacity;
constexpr int kQueuedBacklogPressureThreshold = 5;
constexpr int kAbsoluteQueuedStaleAgeMs = 10000;
constexpr int kProgressiveTypewriterTickMs = 24;
constexpr int kProgressiveTypewriterNormalChunk = 2;
constexpr int kProgressiveTypewriterCatchupChunk = 5;

int progressiveCommonPrefixLength(const QString &a, const QString &b)
{
    const int limit = qMin(a.size(), b.size());
    int index = 0;
    while (index < limit && a.at(index) == b.at(index))
    {
        ++index;
    }
    return index;
}

void logProgressiveOverlayPatch(const QString &location,
                                const QString &unitId,
                                const QString &oldText,
                                const QString &newText,
                                const QString &speechEpochId,
                                const QString &logicalRequestId,
                                qint64 sourceSequenceId,
                                qint64 sequence,
                                int sourceRevision,
                                const bool identical,
                                const bool finalizingPreview)
{
    QString event;
    QString patchKind;
    if (identical)
    {
        event = QStringLiteral("overlay_progressive_update_rejected_duplicate");
        patchKind = QStringLiteral("no_change");
    }
    else if (newText.startsWith(oldText))
    {
        event = QStringLiteral("overlay_progressive_suffix_appended");
        patchKind = QStringLiteral("append_suffix");
    }
    else
    {
        event = QStringLiteral("overlay_progressive_tail_replaced");
        patchKind = QStringLiteral("replace_tail");
    }
    const int stablePrefixLength = identical ? oldText.size() : progressiveCommonPrefixLength(oldText, newText);
    logInfo(kLatencyCategory,
            QStringLiteral("%1 location=%2 unit_id=%3 speech_epoch_id=%4 source_sequence_id=%5 revision=%6 old_text_length=%7 new_text_length=%8 stable_prefix_length=%9 mutable_tail_length=%10 patch_kind=%11")
                .arg(event,
                     location,
                     unitId.trimmed().isEmpty() ? QStringLiteral("-") : unitId,
                     speechEpochId.trimmed().isEmpty() ? logicalRequestId : speechEpochId,
                     QString::number(sourceSequenceId > 0 ? sourceSequenceId : sequence),
                     QString::number(sourceRevision),
                     QString::number(oldText.size()),
                     QString::number(newText.size()),
                     QString::number(stablePrefixLength),
                     QString::number(qMax(0, newText.size() - stablePrefixLength)),
                     patchKind));
    const QString uppercaseEvent = identical
        ? QStringLiteral("OVERLAY_PROGRESSIVE_UPDATE_REJECTED_DUPLICATE")
        : (patchKind == QStringLiteral("append_suffix")
            ? QStringLiteral("OVERLAY_PROGRESSIVE_SUFFIX_APPENDED")
            : QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_REPLACED"));
    logInfo(kLatencyCategory,
            QStringLiteral("%1 location=%2 unit_id=%3 speech_epoch_id=%4 source_sequence_id=%5 revision=%6 stable_prefix_length=%7 mutable_tail_length=%8")
                .arg(uppercaseEvent,
                     location,
                     unitId.trimmed().isEmpty() ? QStringLiteral("-") : unitId,
                     speechEpochId.trimmed().isEmpty() ? logicalRequestId : speechEpochId,
                     QString::number(sourceSequenceId > 0 ? sourceSequenceId : sequence),
                     QString::number(sourceRevision),
                     QString::number(stablePrefixLength),
                     QString::number(qMax(0, newText.size() - stablePrefixLength))));
    if (finalizingPreview)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("overlay_progressive_utterance_finalized location=%1 unit_id=%2 speech_epoch_id=%3 source_sequence_id=%4")
                    .arg(location,
                         unitId.trimmed().isEmpty() ? QStringLiteral("-") : unitId,
                         speechEpochId.trimmed().isEmpty() ? logicalRequestId : speechEpochId,
                         QString::number(sourceSequenceId > 0 ? sourceSequenceId : sequence)));
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_UTTERANCE_FINALIZED location=%1 unit_id=%2 speech_epoch_id=%3 source_sequence_id=%4")
                    .arg(location,
                         unitId.trimmed().isEmpty() ? QStringLiteral("-") : unitId,
                         speechEpochId.trimmed().isEmpty() ? logicalRequestId : speechEpochId,
                         QString::number(sourceSequenceId > 0 ? sourceSequenceId : sequence)));
    }
}
constexpr int kPressureQueuedStaleAgeMs = 7000;
constexpr int kProvisionalQueuedStaleAgeMs = 4500;
constexpr int kMaximumAssemblyWindowMs = 220;
constexpr int kAggregationLooseGapMs = 520;
constexpr int kTinyFragmentHoldMs = 120;
constexpr int kShortFragmentHoldMs = 90;
constexpr int kSettledAggregationHoldMs = 60;
constexpr int kTinyFragmentChars = 18;
constexpr int kShortFragmentChars = 54;
constexpr int kLongFragmentChars = 140;
constexpr int kCompactTerminalChars = 42;
constexpr int kCompactTerminalWords = 7;
constexpr int kSubtitleComposerSoftTargetChars = 88;
constexpr int kSubtitleComposerHardTargetChars = 132;
constexpr int kSubtitleComposerMinimumChunkChars = 34;
constexpr int kSubtitleComposerMinimumRemainderChars = 24;
constexpr int kSubtitleComposerPreferredMaxLines = 3;
constexpr int kSubtitleComposerEmergencyMaxLines = 4;
constexpr int kSubtitleComposerMaximumUnitsPerMessage = 5;
constexpr int kMaximumMergedChars = 180;
constexpr int kMaximumMergedFragments = 3;
constexpr int kVisibleMergeWindowMs = 260;
constexpr qreal kUnboundedLineWidth = 100000.0;
constexpr int kEligibleProvisionalMinimumChars = 18;
constexpr int kEligibleProvisionalMinimumWords = 3;
constexpr int kEligibleProvisionalTerminalChars = 12;
constexpr int kEligibleProvisionalTerminalWords = 2;
constexpr int kEligibleProvisionalStrongChars = 28;
constexpr int kEligibleProvisionalStrongWords = 4;
constexpr int kImmediateProvisionalMinimumChars = 18;
constexpr int kImmediateProvisionalMinimumWords = 3;
constexpr int kMaterialImprovementMinimumCharDelta = 1;
constexpr int kMaterialImprovementMinimumWordDelta = 1;
constexpr int kMaterialCompletionMinimumCharDelta = 1;
constexpr int kMaterialCompletionMinimumWordDelta = 1;

struct TextTraits
{
    int charCount = 0;
    int wordCount = 0;
    bool startsUpperLatin = false;
    bool startsJoinPunctuation = false;
    bool endsStrongTerminal = false;
    bool endsSoftContinuation = false;
    bool tiny = false;
    bool shortish = false;
    bool longish = false;
    bool reactionLike = false;
    bool discourseStarter = false;
    bool continuationLike = false;
    bool compactTerminal = false;
};

QString overlayTextStyle(const QFont &font, const QColor &textColor)
{
    const QString fontFamily = font.family();
    const QString fontSize = font.pointSizeF() > 0.0
        ? QString::number(font.pointSizeF(), 'f', 1)
        : QString::number(font.pointSize());
    return QStringLiteral(
               "background: transparent; color: %1; font-family: \"%2\"; font-size: %3pt; font-weight: %4;")
        .arg(textColor.name(QColor::HexArgb), fontFamily, fontSize, QString::number(font.weight()));
}

QString preferredArabicOverlayFontFamily()
{
    const QStringList availableFamilies = QFontDatabase::families();
    const QStringList preferredFamilies{
        QStringLiteral("Segoe UI"),
        QStringLiteral("Segoe UI Historic"),
        QStringLiteral("Tahoma"),
        QStringLiteral("Arial"),
        QStringLiteral("Noto Naskh Arabic"),
        QStringLiteral("Noto Sans Arabic")
    };
    for (const QString &family : preferredFamilies)
    {
        if (availableFamilies.contains(family, Qt::CaseInsensitive))
        {
            return family;
        }
    }

    return QStringLiteral("Segoe UI");
}

OverlayTheme cinematicOverlayTheme(OverlayTheme theme)
{
    theme.backgroundColor = QColor(4, 7, 12, 232);
    theme.borderColor = QColor(255, 255, 255, 58);
    theme.textColor = QColor(255, 255, 255, 255);
    theme.ornamentColor = QColor(255, 255, 255, 36);
    theme.accentColor = QColor(80, 176, 255, 96);
    theme.innerOutlineColor = QColor(255, 255, 255, 28);
    theme.borderWidth = qMax(1, theme.borderWidth);
    theme.cornerRadius = qBound(20, theme.cornerRadius + 8, 34);
    theme.horizontalPadding = qBound(kMinimumHorizontalChromeMarginPx, theme.horizontalPadding + 12, kMaximumHorizontalChromeMarginPx);
    theme.verticalPadding = qBound(kMinimumVerticalChromeMarginPx, theme.verticalPadding + 8, kMaximumVerticalChromeMarginPx);
    theme.fontWeight = qMax(theme.fontWeight, 650);
    theme.opacity = 0.86;
    theme.textShadowEnabled = true;
    theme.showDecorations = false;
    theme.innerOutlineEnabled = true;
    theme.compactPadding = false;
    theme.ornamentType = OverlayOrnamentType::None;
    theme.panelStyleVariant = OverlayPanelStyleVariant::Midnight;
    return theme;
}

QString normalizedOverlayAnchorId(QString position)
{
    position = position.trimmed().toCaseFolded();
    position.replace(QLatin1Char('-'), QLatin1Char('_'));
    position.replace(QLatin1Char(' '), QLatin1Char('_'));
    if (position == QStringLiteral("top") || position == QStringLiteral("top_center"))
    {
        return QStringLiteral("top_center");
    }
    if (position == QStringLiteral("center_lower") || position == QStringLiteral("lower_center"))
    {
        return QStringLiteral("center_lower");
    }
    return QStringLiteral("bottom_center_raised");
}

QString overlayLayoutModeForWidth(const int contentWidth, const int minimumContentWidth, const int maximumContentWidth)
{
    const int usableRange = qMax(1, maximumContentWidth - minimumContentWidth);
    const qreal normalized = static_cast<qreal>(contentWidth - minimumContentWidth) / static_cast<qreal>(usableRange);
    if (normalized < 0.25)
    {
        return QStringLiteral("compact");
    }
    if (normalized < 0.68)
    {
        return QStringLiteral("medium");
    }
    return QStringLiteral("expanded");
}

QString rectForLog(const QRect &rect)
{
    if (!rect.isValid())
    {
        return QStringLiteral("invalid");
    }

    return QStringLiteral("%1,%2 %3x%4")
        .arg(QString::number(rect.x()),
             QString::number(rect.y()),
             QString::number(rect.width()),
             QString::number(rect.height()));
}

QString pointerForLog(const quintptr value)
{
    if (value == 0)
    {
        return QStringLiteral("0x0");
    }

    return QStringLiteral("0x%1").arg(QString::number(value, 16));
}

QString overlayLayoutReason(const bool preferredWidthUsed,
                            const bool widthExhausted,
                            const int naturalContentWidth,
                            const int minimumContentWidth,
                            const int maximumContentWidth)
{
    if (preferredWidthUsed)
    {
        return QStringLiteral("preferred_width");
    }
    if (widthExhausted)
    {
        return QStringLiteral("natural_width_exceeded_max");
    }
    if (naturalContentWidth <= minimumContentWidth)
    {
        return QStringLiteral("minimum_bound");
    }
    if (naturalContentWidth >= maximumContentWidth)
    {
        return QStringLiteral("maximum_bound");
    }
    return QStringLiteral("content_measured");
}

QRect cinematicOverlayRect(const QRect &screenGeometry,
                           const int width,
                           const int height,
                           const QString &position)
{
    const int boundedWidth = qMin(width, qMax(1, screenGeometry.width() - kScreenHorizontalSafetyMarginPx));
    const QString anchor = normalizedOverlayAnchorId(position);
    const int x = screenGeometry.left() + ((screenGeometry.width() - boundedWidth) / 2);
    int y = screenGeometry.top() + qRound(screenGeometry.height() * 0.08);
    if (anchor == QStringLiteral("center_lower"))
    {
        y = screenGeometry.top() + qRound(screenGeometry.height() * 0.66) - (height / 2);
    }
    else if (anchor == QStringLiteral("bottom_center_raised"))
    {
        const int balancedBottomMargin = qBound(72,
                                                qRound(screenGeometry.height() * 0.078),
                                                132);
        y = screenGeometry.bottom() - height - balancedBottomMargin;
    }

    const int minY = screenGeometry.top() + 36;
    const int maxY = qMax(minY, screenGeometry.bottom() - height - 36);
    return QRect(x, qBound(minY, y, maxY), boundedWidth, height);
}

qint64 currentWallClockMs()
{
    return QDateTime::currentMSecsSinceEpoch();
}

QString previewTextForLog(QString text)
{
    text = Utility::normalizeDisplayText(text);
    if (text.size() <= 80)
    {
        return text;
    }

    return text.left(77) + QStringLiteral("...");
}

bool isStrongTerminalPunctuation(const QChar character)
{
    return character == QLatin1Char('.')
        || character == QLatin1Char('!')
        || character == QLatin1Char('?')
        || character == QChar(0x061F)
        || character == QChar(0x2026);
}

bool endsWithEllipsis(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    return normalized.endsWith(QStringLiteral("...")) || normalized.endsWith(QChar(0x2026));
}

bool hasMeaningfulSubtitleGlyph(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    for (const QChar character : normalized)
    {
        if (character.isLetterOrNumber())
        {
            return true;
        }
    }

    return false;
}

bool isLivePreviewSourceMaturity(const QString &sourceMaturity)
{
    const QString normalized = sourceMaturity.trimmed();
    return normalized.compare(QStringLiteral("live_preview"), Qt::CaseInsensitive) == 0
        || normalized.compare(QStringLiteral("bounded_preview"), Qt::CaseInsensitive) == 0;
}

bool isSoftContinuationPunctuation(const QChar character)
{
    return character == QLatin1Char(',')
        || character == QLatin1Char(':')
        || character == QLatin1Char(';')
        || character == QLatin1Char('-')
        || character == QChar(0x060C)
        || character == QChar(0x061B)
        || character == QChar(0x2013)
        || character == QChar(0x2014);
}

bool isSentenceClosingGlyph(const QChar character)
{
    return character == QLatin1Char('"')
        || character == QLatin1Char('\'')
        || character == QLatin1Char(')')
        || character == QLatin1Char(']')
        || character == QLatin1Char('}')
        || character == QChar(0x00BB)
        || character == QChar(0x2019)
        || character == QChar(0x201D)
        || character == QChar(0x3009)
        || character == QChar(0x300B)
        || character == QChar(0x300D)
        || character == QChar(0x300F)
        || character == QChar(0x3011);
}

int simplifiedWordCount(const QString &text)
{
    const QString simplified = Utility::normalizeDisplayText(text);
    return simplified.isEmpty() ? 0 : simplified.count(QLatin1Char(' ')) + 1;
}

QString firstComparableWord(const QString &text)
{
    const QString comparable = Utility::normalizeComparableText(text);
    const int separatorIndex = comparable.indexOf(QLatin1Char(' '));
    return separatorIndex < 0 ? comparable : comparable.left(separatorIndex);
}

bool isReactionCueWord(const QString &word)
{
    static const QStringList kReactionCueWords{
        QStringLiteral("ah"),
        QStringLiteral("aha"),
        QStringLiteral("eh"),
        QStringLiteral("fine"),
        QStringLiteral("hey"),
        QStringLiteral("hm"),
        QStringLiteral("hmm"),
        QStringLiteral("huh"),
        QStringLiteral("impossible"),
        QStringLiteral("no"),
        QStringLiteral("oh"),
        QStringLiteral("ok"),
        QStringLiteral("okay"),
        QStringLiteral("really"),
        QStringLiteral("right"),
        QStringLiteral("sure"),
        QStringLiteral("wait"),
        QStringLiteral("what"),
        QStringLiteral("whoa"),
        QStringLiteral("wow"),
        QStringLiteral("yes")
    };
    return kReactionCueWords.contains(word);
}

bool isDiscourseStarterWord(const QString &word)
{
    static const QStringList kDiscourseStarterWords{
        QStringLiteral("actually"),
        QStringLiteral("and"),
        QStringLiteral("anyway"),
        QStringLiteral("because"),
        QStringLiteral("but"),
        QStringLiteral("hey"),
        QStringLiteral("let"),
        QStringLiteral("lets"),
        QStringLiteral("listen"),
        QStringLiteral("look"),
        QStringLiteral("now"),
        QStringLiteral("ok"),
        QStringLiteral("okay"),
        QStringLiteral("plus"),
        QStringLiteral("so"),
        QStringLiteral("still"),
        QStringLiteral("then"),
        QStringLiteral("wait"),
        QStringLiteral("well"),
        QStringLiteral("while")
    };
    return kDiscourseStarterWords.contains(word);
}

TextTraits describeText(const QString &text)
{
    TextTraits traits;
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return traits;
    }

    traits.charCount = normalized.size();
    traits.wordCount = simplifiedWordCount(normalized);

    const QChar first = normalized.front();
    const QChar last = normalized.back();
    const QString firstWord = firstComparableWord(normalized);
    traits.startsUpperLatin = first.isLetter() && first.isUpper();
    traits.startsJoinPunctuation = first.isPunct() && !isStrongTerminalPunctuation(first);
    traits.endsStrongTerminal = isStrongTerminalPunctuation(last);
    traits.endsSoftContinuation = isSoftContinuationPunctuation(last);
    traits.tiny = traits.charCount <= kTinyFragmentChars || traits.wordCount <= 2;
    traits.shortish = traits.charCount <= kShortFragmentChars || traits.wordCount <= 6;
    traits.longish = traits.charCount >= kLongFragmentChars || traits.wordCount >= 14;
    traits.reactionLike = traits.endsStrongTerminal && isReactionCueWord(firstWord);
    traits.discourseStarter = isDiscourseStarterWord(firstWord);
    traits.continuationLike = traits.startsJoinPunctuation || traits.discourseStarter;
    traits.compactTerminal = traits.endsStrongTerminal
        && traits.charCount <= kCompactTerminalChars
        && traits.wordCount <= kCompactTerminalWords;

    return traits;
}

bool isEligibleProvisionalSubtitleText(const QString &text)
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const TextTraits traits = describeText(normalized);
    if (traits.tiny || traits.reactionLike || endsWithEllipsis(normalized))
    {
        return false;
    }

    if ((traits.continuationLike || traits.endsSoftContinuation)
        && traits.charCount < 40
        && traits.wordCount < kImmediateProvisionalMinimumWords)
    {
        return false;
    }

    if (traits.charCount >= kEligibleProvisionalStrongChars
        || traits.wordCount >= kEligibleProvisionalStrongWords)
    {
        return true;
    }

    if (traits.endsStrongTerminal
        && traits.charCount >= kEligibleProvisionalTerminalChars
        && traits.wordCount >= kEligibleProvisionalTerminalWords
        && !traits.discourseStarter)
    {
        return true;
    }

    return traits.charCount >= kEligibleProvisionalMinimumChars
        && traits.wordCount >= kEligibleProvisionalMinimumWords
        && !traits.continuationLike;
}

bool shouldDisplayProvisionalImmediately(const QString &text)
{
    if (!isEligibleProvisionalSubtitleText(text))
    {
        return false;
    }

    const TextTraits traits = describeText(text);
    if (traits.endsStrongTerminal
        && traits.charCount >= kEligibleProvisionalTerminalChars
        && traits.wordCount >= kEligibleProvisionalTerminalWords
        && !traits.discourseStarter)
    {
        return true;
    }

    return !traits.continuationLike && !traits.endsSoftContinuation;
}

bool isMaterialProvisionalImprovement(const QString &currentText, const QString &candidateText)
{
    const QString currentDisplay = Utility::normalizeDisplayText(currentText);
    const QString candidateDisplay = Utility::normalizeDisplayText(candidateText);
    const QString currentComparable = Utility::normalizeComparableText(currentDisplay);
    const QString candidateComparable = Utility::normalizeComparableText(candidateDisplay);
    if (currentComparable.isEmpty()
        || candidateComparable.isEmpty()
        || currentComparable == candidateComparable)
    {
        return false;
    }

    if (!isEligibleProvisionalSubtitleText(candidateDisplay))
    {
        return false;
    }

    const TextTraits currentTraits = describeText(currentDisplay);
    const TextTraits candidateTraits = describeText(candidateDisplay);
    const int deltaChars = candidateTraits.charCount - currentTraits.charCount;
    const int deltaWords = candidateTraits.wordCount - currentTraits.wordCount;
    const bool completionGain = !currentTraits.endsStrongTerminal
        && candidateTraits.endsStrongTerminal;
    const bool readabilityGain = (currentTraits.tiny
                                  || currentTraits.shortish
                                  || currentTraits.continuationLike
                                  || currentTraits.endsSoftContinuation)
        && !candidateTraits.tiny
        && !candidateTraits.continuationLike;
    const bool substantialExpansion = deltaChars >= kMaterialImprovementMinimumCharDelta
        || deltaWords >= kMaterialImprovementMinimumWordDelta;

    if (completionGain || readabilityGain)
    {
        return true;
    }

    return substantialExpansion;
}

QString normalizeOverlayUnitComparison(QString text)
{
    text = Utility::normalizeDisplayText(text);
    text = text.toCaseFolded();
    while (!text.isEmpty())
    {
        const QChar last = text.back();
        if (last.isSpace()
            || last == QLatin1Char('.')
            || last == QLatin1Char(',')
            || last == QLatin1Char('!')
            || last == QLatin1Char('?')
            || last == QLatin1Char(':')
            || last == QLatin1Char(';')
            || last == QChar(0x061F)
            || last == QChar(0x060C)
            || last == QChar(0x061B)
            || last == QChar(0x2026))
        {
            text.chop(1);
            continue;
        }
        break;
    }

    return text.simplified();
}

QStringList overlayUnitTokens(const QString &text)
{
    return Utility::normalizeComparableText(text).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

bool isStrictOverlayTokenSuffix(const QString &candidateText, const QString &fullerText)
{
    const QStringList candidateTokens = overlayUnitTokens(candidateText);
    const QStringList fullerTokens = overlayUnitTokens(fullerText);
    if (candidateTokens.isEmpty() || fullerTokens.isEmpty() || candidateTokens.size() >= fullerTokens.size())
    {
        return false;
    }

    const int offset = fullerTokens.size() - candidateTokens.size();
    for (int index = 0; index < candidateTokens.size(); ++index)
    {
        if (candidateTokens.at(index) != fullerTokens.at(offset + index))
        {
            return false;
        }
    }
    return true;
}

bool isStrictOverlayContainedFragment(const QString &candidateText, const QString &fullerText)
{
    if (isStrictOverlayTokenSuffix(candidateText, fullerText))
    {
        return true;
    }
    const QString candidateComparable = Utility::normalizeComparableText(candidateText);
    const QString fullerComparable = Utility::normalizeComparableText(fullerText);
    return !candidateComparable.isEmpty()
        && !fullerComparable.isEmpty()
        && candidateComparable != fullerComparable
        && fullerComparable.contains(candidateComparable)
        && overlayUnitTokens(candidateText).size() < overlayUnitTokens(fullerText).size();
}

bool tokenPrefixOf(const QStringList &prefix, const QStringList &candidate)
{
    if (prefix.isEmpty() || prefix.size() > candidate.size())
    {
        return false;
    }

    for (int i = 0; i < prefix.size(); ++i)
    {
        if (prefix.at(i) != candidate.at(i))
        {
            return false;
        }
    }

    return true;
}

int commonTokenCount(const QStringList &left, const QStringList &right)
{
    int count = 0;
    QStringList remaining = right;
    for (const QString &token : left)
    {
        const int index = remaining.indexOf(token);
        if (index < 0)
        {
            continue;
        }

        ++count;
        remaining.removeAt(index);
    }
    return count;
}

bool isNearIdenticalSubtitleUpdate(const QString &currentText, const QString &candidateText)
{
    const QString currentComparable = Utility::normalizeComparableText(currentText);
    const QString candidateComparable = Utility::normalizeComparableText(candidateText);
    if (currentComparable.isEmpty()
        || candidateComparable.isEmpty()
        || currentComparable == candidateComparable)
    {
        return currentComparable == candidateComparable && !currentComparable.isEmpty();
    }

    const QStringList currentTokens = overlayUnitTokens(currentText);
    const QStringList candidateTokens = overlayUnitTokens(candidateText);
    const int shorterCount = qMin(currentTokens.size(), candidateTokens.size());
    const int longerCount = qMax(currentTokens.size(), candidateTokens.size());
    if (shorterCount <= 0 || longerCount <= 0)
    {
        return false;
    }

    const int common = commonTokenCount(currentTokens, candidateTokens);
    const int charDelta = qAbs(Utility::normalizeDisplayText(currentText).size()
                               - Utility::normalizeDisplayText(candidateText).size());
    return common * 100 >= longerCount * 90
        && charDelta <= 8
        && (longerCount - shorterCount) <= 1;
}

bool hasStrongComparablePrefix(const QString &shorterText,
                               const QString &longerText,
                               const QStringList &shorterTokens,
                               const QStringList &longerTokens)
{
    if (shorterText.isEmpty() || longerText.isEmpty() || shorterText == longerText)
    {
        return false;
    }

    const bool enoughText = shorterText.size() >= 16 || shorterTokens.size() >= 3;
    if (!enoughText)
    {
        return false;
    }

    if (longerText.startsWith(shorterText))
    {
        return true;
    }

    return tokenPrefixOf(shorterTokens, longerTokens);
}

bool hasSharedNormalizedBeginning(const QStringList &leftTokens, const QStringList &rightTokens)
{
    const int sharedPrefixCount = qMin(qMin(leftTokens.size(), rightTokens.size()), 4);
    if (sharedPrefixCount < 3)
    {
        return false;
    }

    for (int i = 0; i < sharedPrefixCount; ++i)
    {
        if (leftTokens.at(i) != rightTokens.at(i))
        {
            return false;
        }
    }

    return true;
}

bool hasHighTokenOverlapExtension(const QStringList &leftTokens, const QStringList &rightTokens)
{
    const int shorterCount = qMin(leftTokens.size(), rightTokens.size());
    const int longerCount = qMax(leftTokens.size(), rightTokens.size());
    if (shorterCount < 4 || longerCount <= shorterCount)
    {
        return false;
    }

    const int common = commonTokenCount(leftTokens, rightTokens);
    return common * 100 >= shorterCount * 75;
}

QString joinSubtitleText(const QString &leading, const QString &trailing)
{
    if (leading.isEmpty())
    {
        return trailing;
    }
    if (trailing.isEmpty())
    {
        return leading;
    }

    if (trailing.front().isPunct())
    {
        return leading + trailing;
    }

    return leading + QLatin1Char(' ') + trailing;
}

QString paragraphSubtitleText(const QString &text)
{
    return Utility::normalizeDisplayText(text).simplified();
}

bool containsHtmlBreak(const QString &text)
{
    const QString lower = text.toLower();
    return lower.contains(QStringLiteral("<br"))
        || lower.contains(QStringLiteral("&lt;br"));
}

QString textFormatName(const Qt::TextFormat format)
{
    switch (format)
    {
    case Qt::PlainText:
        return QStringLiteral("plain");
    case Qt::RichText:
        return QStringLiteral("rich");
    case Qt::AutoText:
        return QStringLiteral("auto");
    case Qt::MarkdownText:
        return QStringLiteral("markdown");
    }

    return QStringLiteral("unknown");
}

bool containsRepeatedAdjacentPhrase(const QString &text)
{
    const QString normalized = paragraphSubtitleText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    const QStringList tokens = normalized.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const int tokenCount = tokens.size();
    for (int length = 1; length * 2 <= tokenCount; ++length)
    {
        for (int start = 0; start + length * 2 <= tokenCount; ++start)
        {
            bool same = true;
            for (int offset = 0; offset < length; ++offset)
            {
                if (tokens.at(start + offset).compare(tokens.at(start + length + offset), Qt::CaseInsensitive) != 0)
                {
                    same = false;
                    break;
                }
            }
            if (same)
            {
                return true;
            }
        }
    }

    return false;
}

QString overlappingContinuationSuffix(const QString &currentParagraph, const QString &incomingParagraph)
{
    const QString current = paragraphSubtitleText(currentParagraph);
    const QString incoming = paragraphSubtitleText(incomingParagraph);
    const int maximumOverlap = qMin(current.size(), incoming.size());
    for (int overlap = maximumOverlap; overlap >= 4; --overlap)
    {
        if (!current.endsWith(incoming.left(overlap)))
        {
            continue;
        }

        if (overlap < incoming.size())
        {
            const QChar next = incoming.at(overlap);
            if (!next.isSpace() && !next.isPunct())
            {
                continue;
            }
        }

        return incoming.mid(overlap).trimmed();
    }

    return QString();
}

struct ParagraphMergeDecision
{
    QString operation;
    QString result;
    bool normalizedEqual = false;
    bool currentContainsIncoming = false;
    bool incomingContainsCurrent = false;
    QString explanation;
};

ParagraphMergeDecision decideParagraphMergeOperation(const QString &currentParagraph,
                                                     const QString &incomingParagraph,
                                                     const QString &progressiveUtteranceId,
                                                     const QString &currentUnitId,
                                                     const QString &incomingUnitId,
                                                     const QString &patchKind,
                                                     const qint64 progressiveRevision,
                                                     const qint64 currentRevision,
                                                     const qint64 incomingRevision)
{
    Q_UNUSED(progressiveUtteranceId);
    Q_UNUSED(currentUnitId);
    Q_UNUSED(incomingUnitId);
    Q_UNUSED(progressiveRevision);

    ParagraphMergeDecision decision;
    const QString currentNormalized = paragraphSubtitleText(currentParagraph);
    const QString incomingNormalized = paragraphSubtitleText(incomingParagraph);
    const QString normalizedPatchKind = patchKind.trimmed().toLower();

    decision.normalizedEqual = currentNormalized == incomingNormalized;
    decision.currentContainsIncoming = !currentNormalized.isEmpty()
        && !incomingNormalized.isEmpty()
        && currentNormalized.contains(incomingNormalized);
    decision.incomingContainsCurrent = !currentNormalized.isEmpty()
        && !incomingNormalized.isEmpty()
        && incomingNormalized.contains(currentNormalized);

    if (normalizedPatchKind == QStringLiteral("append_suffix")
        || normalizedPatchKind == QStringLiteral("replace_tail"))
    {
        decision.operation = QStringLiteral("apply_progressive_patch");
        decision.result = incomingParagraph;
        decision.explanation = QStringLiteral("visual_progressive_patch_uses_patch_handler");
        return decision;
    }

    if (currentNormalized.isEmpty())
    {
        decision.operation = incomingNormalized.isEmpty()
            ? QStringLiteral("no_merge")
            : QStringLiteral("replace_active_paragraph");
        decision.result = incomingParagraph;
        decision.explanation = QStringLiteral("no_active_normalized_paragraph");
        return decision;
    }

    if (incomingNormalized.isEmpty())
    {
        decision.operation = QStringLiteral("no_growth_equivalent");
        decision.result = currentParagraph;
        decision.explanation = QStringLiteral("empty_incoming_keeps_active_state");
        return decision;
    }

    if (decision.normalizedEqual)
    {
        decision.operation = QStringLiteral("no_growth_equivalent");
        decision.result = currentParagraph;
        decision.explanation = QStringLiteral("incoming_matches_active_visual_state");
        return decision;
    }

    if (decision.incomingContainsCurrent && incomingNormalized.size() > currentNormalized.size())
    {
        decision.operation = QStringLiteral("replace_active_paragraph");
        decision.result = incomingParagraph;
        decision.explanation = QStringLiteral("incoming_is_fuller_replacement_state");
        return decision;
    }

    if (decision.currentContainsIncoming)
    {
        if (incomingRevision > currentRevision && incomingNormalized.size() > currentNormalized.size())
        {
            decision.operation = QStringLiteral("replace_active_paragraph");
            decision.result = incomingParagraph;
            decision.explanation = QStringLiteral("newer_incoming_supersedes_active_state");
            return decision;
        }

        decision.operation = QStringLiteral("no_growth_equivalent");
        decision.result = currentParagraph;
        decision.explanation = QStringLiteral("active_paragraph_already_contains_incoming_state");
        return decision;
    }

    const QString overlapSuffix = overlappingContinuationSuffix(currentParagraph, incomingParagraph);
    if (!overlapSuffix.isEmpty())
    {
        decision.operation = QStringLiteral("append_continuation");
        decision.result = joinSubtitleText(currentParagraph, overlapSuffix);
        decision.explanation = QStringLiteral("incoming_continuation_overlap_trimmed_for_state_composition");
        return decision;
    }

    decision.operation = QStringLiteral("append_continuation");
    decision.result = joinSubtitleText(currentParagraph, incomingParagraph);
    decision.explanation = QStringLiteral("incoming_is_new_continuation_text");
    return decision;
}

QString comparableForwardGrowthSuffix(const QString &leading, const QString &trailing)
{
    const QString leadingComparable = Utility::normalizeComparableText(leading);
    const QString trailingComparable = Utility::normalizeComparableText(trailing);
    if (leadingComparable.isEmpty()
        || trailingComparable.isEmpty()
        || trailingComparable.size() <= leadingComparable.size()
        || !trailingComparable.startsWith(leadingComparable))
    {
        return QString();
    }

    if (trailingComparable.at(leadingComparable.size()) != QLatin1Char(' '))
    {
        return QString();
    }

    return trailingComparable.mid(leadingComparable.size()).trimmed();
}

QString visibleForwardGrowthSuffix(const QString &leading, const QString &trailing)
{
    if (leading.isEmpty()
        || trailing.isEmpty()
        || trailing.size() <= leading.size()
        || !trailing.startsWith(leading))
    {
        return QString();
    }

    return trailing.mid(leading.size());
}

bool growthSuffixStartsNewSentenceUnit(const QString &suffix)
{
    int index = 0;
    while (index < suffix.size() && suffix.at(index).isSpace())
    {
        ++index;
    }

    bool sawStrongTerminal = false;
    while (index < suffix.size())
    {
        const QChar character = suffix.at(index);
        if (isStrongTerminalPunctuation(character))
        {
            sawStrongTerminal = true;
            ++index;
            continue;
        }

        if (sawStrongTerminal && isSentenceClosingGlyph(character))
        {
            ++index;
            continue;
        }

        break;
    }

    if (!sawStrongTerminal)
    {
        return false;
    }

    while (index < suffix.size() && suffix.at(index).isSpace())
    {
        ++index;
    }

    return index < suffix.size();
}

int readableMinimumMsForText(const TextTraits &traits, const int wrappedLines)
{
    if (traits.wordCount <= 2 || traits.charCount <= 12)
    {
        return 1350;
    }

    if (wrappedLines <= 1)
    {
        return 1900;
    }

    return wrappedLines >= 3 ? 2900 : 2500;
}

int boundaryPriorityForSplit(const QString &text, const int splitIndex)
{
    int index = splitIndex - 1;
    while (index >= 0 && text.at(index).isSpace())
    {
        --index;
    }

    if (index < 0)
    {
        return 0;
    }

    const QChar previous = text.at(index);
    if (isStrongTerminalPunctuation(previous))
    {
        return 3;
    }
    if (isSoftContinuationPunctuation(previous))
    {
        return 2;
    }
    if (previous.isSpace())
    {
        return 1;
    }

    return 1;
}

QMargins chromeMarginsFor(const OverlayTheme &theme, const int contentWidth, const int lineCount)
{
    QMargins margins = OverlayThemeManager::chromeMarginsFor(theme, contentWidth, lineCount);
    margins.setLeft(qBound(kMinimumHorizontalChromeMarginPx, margins.left(), kMaximumHorizontalChromeMarginPx));
    margins.setRight(qBound(kMinimumHorizontalChromeMarginPx, margins.right(), kMaximumHorizontalChromeMarginPx));
    margins.setTop(qBound(kMinimumVerticalChromeMarginPx, margins.top(), kMaximumVerticalChromeMarginPx));
    margins.setBottom(qBound(kMinimumVerticalChromeMarginPx, margins.bottom(), kMaximumVerticalChromeMarginPx));
    return margins;
}

qreal cornerRadiusFor(const OverlayTheme &theme, const int contentHeight, const QMargins &margins)
{
    const qreal totalHeight = static_cast<qreal>(contentHeight + margins.top() + margins.bottom());
    return qBound<qreal>(18.0, qMin<qreal>(static_cast<qreal>(theme.cornerRadius), totalHeight * 0.42), 34.0);
}

}

thread_local int OverlayWindow::s_commitGatePublishDepth = 0;

void OverlayWindow::beginAuthorizedCommitGatePublish()
{
    ++s_commitGatePublishDepth;
}

void OverlayWindow::endAuthorizedCommitGatePublish()
{
    if (s_commitGatePublishDepth > 0)
    {
        --s_commitGatePublishDepth;
    }
}

void OverlayWindow::logIllegalOverlayBypass(const QString &method,
                                            const QString &logicalRequestId,
                                            const QString &subtitleUnitId) const
{
    if (s_commitGatePublishDepth > 0)
    {
        return;
    }

    logError(kOverlayCategory,
             QStringLiteral("ILLEGAL_OVERLAY_BYPASS method=%1 logicalRequestId=%2 subtitleUnitId=%3")
                 .arg(method,
                      logicalRequestId.trimmed().isEmpty() ? QStringLiteral("-") : logicalRequestId.trimmed(),
                      subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : subtitleUnitId.trimmed()));
}

void OverlayWindow::publishCommittedSubtitle(const DialogueDisplayCandidate &candidate)
{
    logInfo(kOverlayCategory, QStringLiteral("OVERLAY_COMMIT_GATE_PUBLISH_ENTRY"));
    const bool threadOk = QThread::currentThread() == thread();
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_COMMIT_GATE_PUBLISH_RECEIVED thread_ok=%1 dialogueUnitId=%2 subtitleUnitId=%3 progressiveUtteranceId=%4 progressiveRevision=%5 progressivePatchKind=%6 stablePrefixLength=%7 mutableTailStart=%8 appendLen=%9 replacementTailLen=%10 displayTextLen=%11 final=%12")
                .arg(threadOk ? QStringLiteral("true") : QStringLiteral("false"),
                     candidate.logicalRequestId.trimmed().isEmpty() ? QStringLiteral("-") : candidate.logicalRequestId.trimmed(),
                     candidate.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : candidate.subtitleUnitId.trimmed(),
                     candidate.progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : candidate.progressiveUtteranceId.trimmed(),
                     QString::number(candidate.progressiveRevision),
                     candidate.progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : candidate.progressivePatchKind.trimmed(),
                     QString::number(candidate.stablePrefixLength),
                     QString::number(candidate.mutableTailStart),
                     QString::number(candidate.appendSuffix.size()),
                     QString::number(candidate.replacementTail.size()),
                     QString::number(Utility::normalizeDisplayText(candidate.text).size()),
                     candidate.finalPresentation ? QStringLiteral("true") : QStringLiteral("false")));
    if (QThread::currentThread() != thread())
    {
        const DialogueDisplayCandidate queuedCandidate = candidate;
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PUBLISH_THREAD_REDIRECTED unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4")
                    .arg(candidate.subtitleUnitId.trimmed(),
                         candidate.progressiveUtteranceId.trimmed(),
                         QString::number(candidate.progressiveRevision),
                         candidate.progressivePatchKind.trimmed()));
        QMetaObject::invokeMethod(this,
                                  [this, queuedCandidate]() {
                                      publishCommittedSubtitle(queuedCandidate);
                                  },
                                  Qt::QueuedConnection);
        return;
    }

    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_PUBLISH_THREAD_OK unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4")
                .arg(candidate.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : candidate.subtitleUnitId.trimmed(),
                     candidate.progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : candidate.progressiveUtteranceId.trimmed(),
                     QString::number(candidate.progressiveRevision),
                     candidate.progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : candidate.progressivePatchKind.trimmed()));
    beginAuthorizedCommitGatePublish();
    updateOrCreateSubtitleUnit(candidate.subtitleUnitId,
                               candidate.text,
                               candidate.logicalRequestId,
                               candidate.turnId,
                               candidate.segmentLineageId,
                               candidate.speakerId,
                               candidate.speakerSlot,
                               candidate.dialogueMetadataValidated,
                               candidate.sequence,
                               candidate.sourceRevision,
                               !candidate.finalPresentation,
                               candidate.controllerApprovedProvisional,
                               candidate.revisionId,
                               candidate.revisionKind,
                               candidate.sourceMaturity,
                               candidate.supersedesRevisionId,
                               candidate.speechEpochId,
                               candidate.sourceSequenceId,
                               candidate.commitKind,
                               candidate.controllerApprovedForDisplay,
                               candidate.progressiveUtteranceId,
                               candidate.progressiveRevision,
                               candidate.progressivePatchKind,
                               candidate.stablePrefixLength,
                               candidate.mutableTailStart,
                               candidate.appendSuffix,
                               candidate.replacementTail,
                               candidate.progressiveFinal,
                               candidate.progressivePatchScope,
                               candidate.progressiveChainId,
                               candidate.paragraphOwnerKey,
                               candidate.baseRevision,
                               candidate.baseLogicalHash,
                               candidate.stablePrefixGraphemes,
                               candidate.joiner);
    endAuthorizedCommitGatePublish();
}

OverlayWindow::OverlayWindow(QWidget *parent)
    : QWidget(parent)
{
    setWindowFlags(Qt::Tool
                   | Qt::FramelessWindowHint
                   | Qt::WindowStaysOnTopHint
                   | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setFocusPolicy(Qt::NoFocus);
    setMouseTracking(false);
    unsetCursor();

    auto *rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(kMinimumHorizontalChromeMarginPx,
                                   kMinimumVerticalChromeMarginPx,
                                   kMinimumHorizontalChromeMarginPx,
                                   kMinimumVerticalChromeMarginPx);
    rootLayout->setSpacing(0);

    m_textLabel = new QLabel(this);
    m_textLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_textLabel->setFocusPolicy(Qt::NoFocus);
    m_textLabel->setMouseTracking(false);
    m_textLabel->unsetCursor();
    m_textLabel->setWordWrap(true);
    m_textLabel->setAlignment(Qt::AlignCenter);
    m_textLabel->setTextFormat(Qt::PlainText);
    m_textLabel->setLayoutDirection(Qt::RightToLeft);
    m_textLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_activeTheme = cinematicOverlayTheme(OverlayThemeManager::resolve(m_settings));
    m_textLabel->setStyleSheet(overlayTextStyle(m_textLabel->font(), m_activeTheme.textColor));
    rootLayout->addWidget(m_textLabel);

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    connect(m_hideTimer, &QTimer::timeout, this, &OverlayWindow::displayNextMessage);

    m_assemblyTimer = new QTimer(this);
    m_assemblyTimer->setSingleShot(true);
    connect(m_assemblyTimer, &QTimer::timeout, this, &OverlayWindow::flushAssemblingMessage);

    m_progressiveTypewriterTimer = new QTimer(this);
    m_progressiveTypewriterTimer->setSingleShot(false);
    m_progressiveTypewriterTimer->setInterval(kProgressiveTypewriterTickMs);
    connect(m_progressiveTypewriterTimer, &QTimer::timeout, this, &OverlayWindow::advanceProgressiveTypewriter);

    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_RENDERER_ONLY_MODE semantic_owner=AppController same_unit_identity=subtitleUnitId"));
    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_SEMANTIC_REJECTION_DISABLED path=committed_subtitle_publisher approved_candidates=true"));
    logInfo(kLatencyCategory,
            QStringLiteral("SUBTITLE_COMPOSER_VISUAL_ONLY owner=OverlayWindow action=layout_only"));

    m_opacityAnimation = new QPropertyAnimation(this, "windowOpacity", this);
    m_opacityAnimation->setDuration(180);
    connect(m_opacityAnimation, &QPropertyAnimation::finished, this, [this]() {
        if (windowOpacity() <= 0.01)
        {
            hide();
            m_hasCurrentMessage = false;
            m_currentMessage = OverlayMessage{};
            m_currentLayout = OverlayLayout{};
            m_currentMinimumDwellMs = 0;
            m_currentMaximumVisibilityMs = 0;
            m_currentLineTimer.invalidate();
            emit visibilityStateChanged(false);
        }
    });

    setWindowOpacity(0.0);
    applyNativeOverlayFlags();
    hide();
}

void OverlayWindow::applySettings(const AppSettings &settings)
{
    m_settings = settings;
    m_activeTheme = cinematicOverlayTheme(OverlayThemeManager::resolve(settings));

    QFont font(preferredArabicOverlayFontFamily());
    font.setPointSize(qMax(32, OverlayThemeManager::resolvedOverlayFontSize(settings)));
    font.setWeight(static_cast<QFont::Weight>(m_activeTheme.fontWeight));
    font.setStyleStrategy(QFont::PreferAntialias);
    m_textLabel->setFont(font);
    m_textLabel->setAlignment(Qt::AlignCenter);
    m_textLabel->setLayoutDirection(Qt::RightToLeft);
    m_textLabel->setStyleSheet(overlayTextStyle(font, m_activeTheme.textColor));

    if (m_hasAssemblingMessage)
    {
        scheduleAssemblyFlush();
    }
    refreshTextLayout();
}

void OverlayWindow::setTargetWindow(const quintptr windowHandle, const QRect &windowRect)
{
    const bool changed = m_targetWindowHandle != windowHandle || m_targetWindowRect != windowRect;
    m_targetWindowHandle = windowHandle;
    m_targetWindowRect = windowRect;
    if (!changed)
    {
        return;
    }

    if (m_hasCurrentMessage || isVisible())
    {
        updateGeometryForCurrentScreen();
    }
}

OverlayWindow::OverlayMessage OverlayWindow::makeMessage(const QString &text,
                                                         const QString &logicalRequestId,
                                                         const QString &turnId,
                                                         const QString &segmentLineageId,
                                                         const QString &speakerId,
                                                         const int speakerSlot,
                                                         const bool dialogueMetadataValidated,
                                                         const qint64 sequence,
                                                         const int sourceRevision,
                                                         const bool provisional,
                                                         const bool controllerApprovedProvisional,
                                                         const QString &subtitleUnitId,
                                                         const QString &revisionId,
                                                         const QString &revisionKind,
                                                         const QString &sourceMaturity,
                                                         const QString &supersedesRevisionId,
                                                         const QString &speechEpochId,
                                                         const qint64 sourceSequenceId,
                                                         const QString &commitKind,
                                                         const bool controllerApprovedForDisplay,
                                                         const QString &progressiveUtteranceId,
                                                         const qint64 progressiveRevision,
                                                         const QString &progressivePatchKind,
                                                         const int stablePrefixLength,
                                                         const int mutableTailStart,
                                                         const QString &appendSuffix,
                                                         const QString &replacementTail,
                                                         const bool progressiveFinal,
                                                         const ProgressivePatchScope progressivePatchScope,
                                                         const QString &progressiveChainId,
                                                         const QString &paragraphOwnerKey,
                                                         const qint64 baseRevision,
                                                         const quint64 baseLogicalHash,
                                                         const int stablePrefixGraphemes,
                                                         const QString &joiner) const
{
    OverlayMessage message;
    message.text = paragraphSubtitleText(text);
    message.subtitleUnitId = subtitleUnitId.trimmed();
    message.revisionId = revisionId.trimmed();
    message.revisionKind = revisionKind.trimmed();
    message.sourceMaturity = sourceMaturity.trimmed();
    message.supersedesRevisionId = supersedesRevisionId.trimmed();
    message.speechEpochId = speechEpochId.trimmed();
    message.sourceSequenceId = sourceSequenceId;
    message.commitKind = commitKind.trimmed();
    message.logicalRequestId = logicalRequestId.trimmed();
    message.turnId = turnId.trimmed();
    message.segmentLineageId = segmentLineageId.trimmed();
    message.speakerId = speakerId.trimmed();
    message.speakerSlot = speakerSlot;
    message.dialogueMetadataValidated = dialogueMetadataValidated;
    message.updatedAtMs = currentWallClockMs();
    message.uiReceivedAtMs = message.updatedAtMs;
    message.sequence = sequence;
    message.sourceRevision = sourceRevision;
    message.provisional = provisional;
    message.controllerApprovedProvisional = controllerApprovedProvisional;
    message.controllerApprovedForDisplay = controllerApprovedForDisplay;
    message.progressiveUtteranceId = progressiveUtteranceId.trimmed();
    message.progressiveRevision = progressiveRevision;
    message.progressivePatchKind = progressivePatchKind.trimmed();
    message.stablePrefixLength = stablePrefixLength;
    message.mutableTailStart = mutableTailStart;
    message.appendSuffix = appendSuffix;
    message.replacementTail = replacementTail;
    message.progressiveFinal = progressiveFinal;
    message.progressivePatchScope = progressivePatchScope;
    message.progressiveChainId = progressiveChainId.trimmed().isEmpty() ? message.progressiveUtteranceId : progressiveChainId.trimmed();
    message.paragraphOwnerKey = paragraphOwnerKey.trimmed();
    message.baseRevision = baseRevision;
    message.baseLogicalHash = baseLogicalHash;
    message.stablePrefixGraphemes = stablePrefixGraphemes;
    message.joiner = joiner;
    const QString candidatePatchKind = progressivePatchKind.trimmed().toLower();
    const QString messagePatchKind = message.progressivePatchKind.trimmed().toLower();
    const bool candidateVisualPatch = candidatePatchKind == QStringLiteral("append_suffix")
        || candidatePatchKind == QStringLiteral("replace_tail");
    const bool metadataValid = !message.progressiveUtteranceId.isEmpty()
        && message.progressiveRevision > 0
        && !message.text.isEmpty()
        && ((messagePatchKind == QStringLiteral("append_suffix") && !message.appendSuffix.isEmpty())
            || (messagePatchKind == QStringLiteral("replace_tail") && !message.replacementTail.isEmpty()));
    if (!message.progressiveUtteranceId.isEmpty() || candidateVisualPatch)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_MESSAGE_PROGRESSIVE_METADATA_BUILT utterance_id=%1 revision=%2 patchKind=%3 stablePrefixLength=%4 mutableTailStart=%5 appendLen=%6 replacementTailLen=%7 targetTextLen=%8 progressiveFinal=%9 metadataValid=%10")
                    .arg(message.progressiveUtteranceId.isEmpty() ? QStringLiteral("-") : message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision),
                         message.progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : message.progressivePatchKind.trimmed(),
                         QString::number(message.stablePrefixLength),
                         QString::number(message.mutableTailStart),
                         QString::number(message.appendSuffix.size()),
                         QString::number(message.replacementTail.size()),
                         QString::number(message.text.size()),
                         message.progressiveFinal ? QStringLiteral("true") : QStringLiteral("false"),
                         metadataValid ? QStringLiteral("true") : QStringLiteral("false")));
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_MESSAGE_PROGRESSIVE_METADATA_BUILT_DETAIL unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4 stable_prefix_length=%5 mutable_tail_start=%6 append_len=%7 replacement_tail_len=%8 progressive_final=%9 text_len=%10")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision),
                         message.progressivePatchKind,
                         QString::number(message.stablePrefixLength),
                         QString::number(message.mutableTailStart),
                         QString::number(message.appendSuffix.size()),
                         QString::number(message.replacementTail.size()),
                         message.progressiveFinal ? QStringLiteral("true") : QStringLiteral("false"),
                        QString::number(message.text.size())));
        if (candidateVisualPatch && messagePatchKind != candidatePatchKind)
        {
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_MESSAGE_METADATA_LOST candidatePatchKind=%1 messagePatchKind=%2 reason=patch_kind_changed_during_overlay_message_build")
                           .arg(candidatePatchKind,
                                messagePatchKind.isEmpty() ? QStringLiteral("-") : messagePatchKind));
        }
        if (message.progressivePatchKind.isEmpty())
        {
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_MESSAGE_PROGRESSIVE_METADATA_MISSING unit_id=%1 utterance_id=%2 revision=%3 reason=missing_patch_kind")
                           .arg(message.subtitleUnitId,
                                message.progressiveUtteranceId,
                                QString::number(message.progressiveRevision)));
        }
        else
        {
            logInfo(kOverlayCategory,
                    QStringLiteral("OVERLAY_MESSAGE_PROGRESSIVE_PATCH_KIND unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4")
                        .arg(message.subtitleUnitId,
                             message.progressiveUtteranceId,
                             QString::number(message.progressiveRevision),
                             message.progressivePatchKind));
        }
    }
    return message;
}

void OverlayWindow::showTranslation(const QString &text,
                                    const QString &logicalRequestId,
                                    const QString &turnId,
                                    const QString &segmentLineageId,
                                    const QString &speakerId,
                                    const int speakerSlot,
                                    const bool dialogueMetadataValidated,
                                    const qint64 sequence,
                                    const int sourceRevision,
                                    const bool provisional,
                                    const bool controllerApprovedProvisional,
                                    const QString &subtitleUnitId,
                                    const QString &revisionId,
                                    const QString &revisionKind,
                                    const QString &sourceMaturity,
                                    const QString &supersedesRevisionId,
                                    const QString &speechEpochId,
                                    const qint64 sourceSequenceId,
                                    const QString &commitKind)
{
    logIllegalOverlayBypass(QStringLiteral("showTranslation"), logicalRequestId, subtitleUnitId);
    OverlayMessage message = makeMessage(text,
                                         logicalRequestId,
                                         turnId,
                                         segmentLineageId,
                                         speakerId,
                                         speakerSlot,
                                         dialogueMetadataValidated,
                                         sequence,
                                         sourceRevision,
                                         provisional,
                                         controllerApprovedProvisional,
                                         subtitleUnitId,
                                         revisionId,
                                         revisionKind,
                                         sourceMaturity,
                                         supersedesRevisionId,
                                         speechEpochId,
                                         sourceSequenceId,
                                         commitKind);
    if (message.text.isEmpty())
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("OVERLAY_SUPPRESSED reason=empty_text mode=show chain=%1 seq=%2 rev=%3")
                     .arg(logicalRequestId)
                     .arg(sequence)
                     .arg(sourceRevision));
        return;
    }

    logDebug(kLatencyCategory,
             QStringLiteral("[OVERLAY] enqueue chain=%1 seq=%2 rev=%3 provisional=%4 mode=show")
                 .arg(message.logicalRequestId)
                 .arg(message.sequence)
                 .arg(message.sourceRevision)
                 .arg(message.provisional ? 1 : 0));
    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_ENQUEUE chain=%1 seq=%2 rev=%3 provisional=%4 chars=%5 ui_dispatch_ms=%6 queue_depth=%7")
                .arg(message.logicalRequestId)
                .arg(message.sequence)
                .arg(message.sourceRevision)
                .arg(message.provisional ? 1 : 0)
                .arg(message.text.size())
                .arg(message.uiReceivedAtMs >= message.updatedAtMs ? message.uiReceivedAtMs - message.updatedAtMs : -1)
                .arg(m_pendingQueue.size() + m_spilloverQueue.size()));

    pruneQueuedBacklogForFreshness(QStringLiteral("Trimmed queued subtitles for visual capacity before enqueuing a new overlay line"),
                                   false,
                                   false);

    if (isDialogueTurnMessage(message))
    {
        presentDialogueMessageWithoutLegacyAggregation(message, QStringLiteral("show"));
        return;
    }

    if (tryDisplayCurrentMessageAsCumulativeGrowth(
            message,
            QStringLiteral("Pending queue overflow while growing the active subtitle line")))
    {
        return;
    }

    if (m_hasCurrentMessage && m_currentMessage.provisional)
    {
        const bool sameChain = isSamePresentationChain(m_currentMessage, message);
        if (!message.provisional || (sameChain && isMaterialProvisionalImprovement(m_currentMessage.text, message.text)))
        {
            removeQueuedPresentationChainMessages(m_currentMessage, true);
            if (sameChain)
            {
                message.fragmentCount = m_currentMessage.fragmentCount;
                message.aggregated = m_currentMessage.aggregated;
            }

            displayPreparedMessageNow(message,
                                      false,
                                      QStringLiteral("Pending queue overflow while replacing provisional subtitle content"));
            return;
        }

        if (sameChain)
        {
            removeQueuedPresentationChainMessages(message, true);
            scheduleHideTimerForCurrentState();
            return;
        }
    }

    if (!message.provisional
        && m_hasCurrentMessage
        && !m_currentMessage.provisional
        && message.sequence > 0
        && m_currentMessage.sequence > 0
        && message.sequence > m_currentMessage.sequence
        && !hasQueuedBacklog()
        && !m_hasAssemblingMessage
        && Utility::normalizeComparableText(message.text)
            != Utility::normalizeComparableText(m_currentMessage.text))
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("FINAL_SUPERSEDE_STALE_VISIBLE chain=%1 from_seq=%2 to_seq=%3")
                     .arg(message.logicalRequestId)
                     .arg(m_currentMessage.sequence)
                     .arg(message.sequence));
        displayPreparedMessageNow(message,
                                  false,
                                  QStringLiteral("Pending queue overflow while superseding stale visible subtitle"));
        return;
    }

    if (message.provisional)
    {
        const bool immediateDisplay = shouldDisplayProvisionalImmediately(message.text);
        if (!m_hasCurrentMessage)
        {
            if (m_hasAssemblingMessage)
            {
                if (!m_assemblingMessage.paginated
                    && !m_assemblingMessage.aggregated
                    && m_assemblingMessage.fragmentCount == 1
                    && isSamePresentationChain(m_assemblingMessage, message))
                {
                    m_assemblingMessage.text = message.text;
                    m_assemblingMessage.logicalRequestId = message.logicalRequestId;
                    m_assemblingMessage.turnId = message.turnId;
                    m_assemblingMessage.segmentLineageId = message.segmentLineageId;
                    m_assemblingMessage.speakerId = message.speakerId;
                    m_assemblingMessage.speakerSlot = message.speakerSlot;
                    m_assemblingMessage.dialogueMetadataValidated = message.dialogueMetadataValidated;
                    m_assemblingMessage.renderedText = message.renderedText;
                    m_assemblingMessage.dialogueFrame = message.dialogueFrame;
                    m_assemblingMessage.dialogueSlotCount = message.dialogueSlotCount;
                    m_assemblingMessage.sequence = message.sequence;
                    m_assemblingMessage.sourceRevision = message.sourceRevision;
                    m_assemblingMessage.speechEpochId = message.speechEpochId;
                    m_assemblingMessage.sourceSequenceId = message.sourceSequenceId;
                    m_assemblingMessage.commitKind = message.commitKind;
                    m_assemblingMessage.provisional = message.provisional;
                    m_assemblingMessage.updatedAtMs = message.updatedAtMs;
                    scheduleAssemblyFlush();
                    return;
                }

                if (tryAbsorbIntoAssemblingMessage(message))
                {
                    return;
                }

                appendPendingMessages(preparePresentationMessages(message),
                                      QStringLiteral("Pending queue overflow while deferring provisional subtitle units"));
                return;
            }

            if (!immediateDisplay)
            {
                startAssemblingMessage(message);
                return;
            }

            displayPreparedMessageNow(message,
                                      true,
                                      QStringLiteral("Pending queue overflow while staging provisional subtitle units"));
            return;
        }

        enqueueMessage(message);
        return;
    }

    if (m_hasAssemblingMessage
        && Utility::normalizeComparableText(m_assemblingMessage.text) == Utility::normalizeComparableText(message.text))
    {
        scheduleAssemblyFlush();
        return;
    }

    if (m_hasCurrentMessage
        && Utility::normalizeComparableText(message.text)
            == Utility::normalizeComparableText(m_currentMessage.text)
        && !hasQueuedBacklog()
        && !m_hasAssemblingMessage)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_REFRESH chain=%1 seq=%2 rev=%3 reason=normalized_identical_current dwell_min_ms=%4 dwell_max_ms=%5 ui_dispatch_ms=%6")
                    .arg(message.logicalRequestId)
                    .arg(message.sequence)
                    .arg(message.sourceRevision)
                    .arg(m_currentMinimumDwellMs)
                    .arg(m_currentMaximumVisibilityMs)
                    .arg(message.uiReceivedAtMs >= message.updatedAtMs ? message.uiReceivedAtMs - message.updatedAtMs : -1));
        scheduleHideTimerForCurrentState(true);
        return;
    }

    if (tryAbsorbIntoAssemblingMessage(message))
    {
        return;
    }

    if (m_hasAssemblingMessage)
    {
        flushAssemblingMessage();
        if (tryMergeIntoQueuedMessage(message))
        {
            return;
        }
    }

    if (m_hasCurrentMessage
        && !hasQueuedBacklog()
        && !m_hasAssemblingMessage
        && m_currentLineTimer.isValid()
        && m_currentLineTimer.elapsed() <= kVisibleMergeWindowMs)
    {
        const qint64 gapMs = m_currentLineTimer.elapsed();
        if (shouldMergeMessages(m_currentMessage, message, gapMs))
        {
            logDebug(kOverlayCategory,
                     QStringLiteral("Merged tightly adjacent fragment into the visible overlay line: %1")
                         .arg(previewTextForLog(message.text)));
            displayMessageNow(mergeMessages(m_currentMessage, message), false);
            return;
        }
    }

    if (tryMergeIntoQueuedMessage(message))
    {
        return;
    }

    if (shouldHoldForAggregation(message))
    {
        startAssemblingMessage(message);
        return;
    }

    enqueueMessage(message);
}

void OverlayWindow::replaceCurrentTranslation(const QString &text,
                                              const QString &logicalRequestId,
                                              const QString &turnId,
                                              const QString &segmentLineageId,
                                              const QString &speakerId,
                                              const int speakerSlot,
                                              const bool dialogueMetadataValidated,
                                              const qint64 sequence,
                                              const int sourceRevision,
                                              const bool provisional,
                                              const bool controllerApprovedProvisional,
                                              const QString &subtitleUnitId,
                                              const QString &revisionId,
                                              const QString &revisionKind,
                                              const QString &sourceMaturity,
                                              const QString &supersedesRevisionId,
                                         const QString &speechEpochId,
                                         const qint64 sourceSequenceId,
                                         const QString &commitKind)
{
    logIllegalOverlayBypass(QStringLiteral("replaceCurrentTranslation"), logicalRequestId, subtitleUnitId);
    OverlayMessage message = makeMessage(text,
                                         logicalRequestId,
                                         turnId,
                                         segmentLineageId,
                                         speakerId,
                                         speakerSlot,
                                         dialogueMetadataValidated,
                                         sequence,
                                         sourceRevision,
                                         provisional,
                                         controllerApprovedProvisional,
                                         subtitleUnitId,
                                         revisionId,
                                         revisionKind,
                                         sourceMaturity,
                                         supersedesRevisionId,
                                         speechEpochId,
                                         sourceSequenceId,
                                         commitKind);
    if (message.text.isEmpty())
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("OVERLAY_SUPPRESSED reason=empty_text mode=replace chain=%1 seq=%2 rev=%3")
                     .arg(logicalRequestId)
                     .arg(sequence)
                     .arg(sourceRevision));
        return;
    }

    logDebug(kLatencyCategory,
             QStringLiteral("[OVERLAY] enqueue chain=%1 seq=%2 rev=%3 provisional=%4 mode=replace")
                 .arg(message.logicalRequestId)
                 .arg(message.sequence)
                 .arg(message.sourceRevision)
                 .arg(message.provisional ? 1 : 0));
    logDebug(kLatencyCategory,
             QStringLiteral("[OVERLAY] replace chain=%1 seq=%2 rev=%3 provisional=%4")
                 .arg(message.logicalRequestId)
                 .arg(message.sequence)
                 .arg(message.sourceRevision)
                 .arg(message.provisional ? 1 : 0));

    pruneQueuedBacklogForFreshness(QStringLiteral("Trimmed queued subtitles for visual capacity before replacing the active overlay line"),
                                    false,
                                    false);

    if (m_hasCurrentMessage && !isSamePresentationChain(m_currentMessage, message))
    {
        logWarning(kOverlayCategory,
                   QStringLiteral("Rejected active subtitle replacement for mismatched chain: current=%1 incoming=%2 current_seq=%3 incoming_seq=%4")
                       .arg(m_currentMessage.logicalRequestId,
                            message.logicalRequestId,
                            QString::number(m_currentMessage.sequence),
                            QString::number(message.sequence)));
        enqueueMessage(message);
        return;
    }

    if (isDialogueTurnMessage(message))
    {
        presentDialogueMessageWithoutLegacyAggregation(message, QStringLiteral("replace"));
        return;
    }

    if (tryDisplayCurrentMessageAsCumulativeGrowth(
            message,
            QStringLiteral("Pending queue overflow while growing the active subtitle line")))
    {
        return;
    }

    if (m_hasCurrentMessage && m_currentMessage.provisional)
    {
        const bool sameChain = isSamePresentationChain(m_currentMessage, message);
        const bool sameLogicalRequestId = sameChain
            && !m_currentMessage.logicalRequestId.trimmed().isEmpty()
            && !message.logicalRequestId.trimmed().isEmpty()
            && m_currentMessage.logicalRequestId.compare(message.logicalRequestId, Qt::CaseInsensitive) == 0;
        const bool newerFinalForCurrentPreview = !message.provisional
            && sameLogicalRequestId
            && message.sourceRevision > m_currentMessage.sourceRevision;
        if (newerFinalForCurrentPreview)
        {
            removeQueuedPresentationChainMessages(m_currentMessage, true);
            message.fragmentCount = m_currentMessage.fragmentCount;
            message.aggregated = m_currentMessage.aggregated;
            logDebug(kLatencyCategory,
                     QStringLiteral("FINAL_REPLACE_PREVIEW_IMMEDIATE chain=%1 seq=%2 chars=%3")
                         .arg(message.logicalRequestId)
                         .arg(message.sequence)
                         .arg(message.text.size()));
            displayPreparedMessageNow(message,
                                      false,
                                      QStringLiteral("Pending queue overflow while refreshing provisional subtitle composition"));
            return;
        }

        if (sameChain && message.provisional && isMaterialProvisionalImprovement(m_currentMessage.text, message.text))
        {
            removeQueuedPresentationChainMessages(m_currentMessage, true);
            message.fragmentCount = m_currentMessage.fragmentCount;
            message.aggregated = m_currentMessage.aggregated;

            displayPreparedMessageNow(message,
                                      false,
                                      QStringLiteral("Pending queue overflow while refreshing provisional subtitle composition"));
            return;
        }

        if (sameChain)
        {
            removeQueuedPresentationChainMessages(message, true);
            scheduleHideTimerForCurrentState();
            return;
        }
    }

    if (message.provisional
        && m_hasAssemblingMessage && !m_assemblingMessage.paginated && !m_assemblingMessage.aggregated
        && m_assemblingMessage.fragmentCount == 1)
    {
        m_assemblingMessage.text = message.text;
        m_assemblingMessage.logicalRequestId = message.logicalRequestId;
        m_assemblingMessage.turnId = message.turnId;
        m_assemblingMessage.segmentLineageId = message.segmentLineageId;
        m_assemblingMessage.speakerId = message.speakerId;
        m_assemblingMessage.speakerSlot = message.speakerSlot;
        m_assemblingMessage.dialogueMetadataValidated = message.dialogueMetadataValidated;
        m_assemblingMessage.renderedText = message.renderedText;
        m_assemblingMessage.dialogueFrame = message.dialogueFrame;
        m_assemblingMessage.dialogueSlotCount = message.dialogueSlotCount;
        m_assemblingMessage.sequence = message.sequence;
        m_assemblingMessage.sourceRevision = message.sourceRevision;
        m_assemblingMessage.provisional = message.provisional;
        m_assemblingMessage.updatedAtMs = message.updatedAtMs;
        scheduleAssemblyFlush();
        return;
    }

    if (hasQueuedBacklog())
    {
        const OverlayMessage queuedTail = queuedBacklogTail();
        if (queuedTail.compositionId > 0)
        {
            if (m_hasCurrentMessage && m_currentMessage.compositionId == queuedTail.compositionId)
            {
                replaceActiveCompositionChain(message);
            }
            else
            {
                message.fragmentCount = queuedTail.fragmentCount;
                message.aggregated = queuedTail.aggregated;
                replaceQueuedCompositionChain(message, queuedTail.compositionId);
            }
            return;
        }

        OverlayMessage &queued = queuedBacklogTail();
        if (!queued.paginated && !queued.aggregated && queued.fragmentCount == 1)
        {
            const QList<OverlayMessage> preparedMessages = preparePresentationMessages(message);
            if (preparedMessages.size() > 1)
            {
                removeQueuedBacklogTail();
                appendPendingMessages(preparedMessages,
                                      QStringLiteral("Pending queue overflow while refreshing queued subtitle composition"));
                scheduleHideTimerForCurrentState();
                return;
            }

            const OverlayMessage &replacementMessage = preparedMessages.front();
            queued.text = replacementMessage.text;
            queued.logicalRequestId = replacementMessage.logicalRequestId;
            queued.turnId = replacementMessage.turnId;
            queued.segmentLineageId = replacementMessage.segmentLineageId;
            queued.speakerId = replacementMessage.speakerId;
            queued.speakerSlot = replacementMessage.speakerSlot;
            queued.dialogueMetadataValidated = replacementMessage.dialogueMetadataValidated;
            queued.renderedText = replacementMessage.renderedText;
            queued.dialogueFrame = replacementMessage.dialogueFrame;
            queued.dialogueSlotCount = replacementMessage.dialogueSlotCount;
            queued.preferredContentWidth = replacementMessage.preferredContentWidth;
            queued.preferredLineCount = replacementMessage.preferredLineCount;
            queued.provisional = replacementMessage.provisional;
            queued.sequence = replacementMessage.sequence;
            queued.sourceRevision = replacementMessage.sourceRevision;
            queued.updatedAtMs = replacementMessage.updatedAtMs;
            return;
        }
    }

    if (m_hasCurrentMessage && m_currentMessage.compositionId > 0)
    {
        replaceActiveCompositionChain(message);
        return;
    }

    if (!m_hasCurrentMessage)
    {
        if (message.provisional)
        {
            if (!shouldDisplayProvisionalImmediately(message.text))
            {
                startAssemblingMessage(message);
                return;
            }

            displayPreparedMessageNow(message,
                                      true,
                                      QStringLiteral("Pending queue overflow while staging provisional subtitle units"));
            return;
        }

        if (shouldHoldForAggregation(message))
        {
            startAssemblingMessage(message);
            return;
        }

        enqueueMessage(message);
        return;
    }

    message.fragmentCount = m_currentMessage.fragmentCount;
    message.aggregated = m_currentMessage.aggregated;
    displayPreparedMessageNow(message,
                              false,
                              QStringLiteral("Pending queue overflow while refreshing subtitle composition"));
}

void OverlayWindow::updateOrCreateSubtitleUnit(const QString &subtitleUnitId,
                                               const QString &text,
                                               const QString &logicalRequestId,
                                               const QString &turnId,
                                               const QString &segmentLineageId,
                                               const QString &speakerId,
                                               const int speakerSlot,
                                               const bool dialogueMetadataValidated,
                                               const qint64 sequence,
                                               const int sourceRevision,
                                               const bool provisional,
                                               const bool controllerApprovedProvisional,
                                               const QString &revisionId,
                                               const QString &revisionKind,
                                               const QString &sourceMaturity,
                                               const QString &supersedesRevisionId,
                                               const QString &speechEpochId,
                                               const qint64 sourceSequenceId,
                                               const QString &commitKind,
                                               const bool controllerApprovedForDisplay,
                                               const QString &progressiveUtteranceId,
                                               const qint64 progressiveRevision,
                                               const QString &progressivePatchKind,
                                               const int stablePrefixLength,
                                               const int mutableTailStart,
                                               const QString &appendSuffix,
                                               const QString &replacementTail,
                                               const bool progressiveFinal,
                                               const ProgressivePatchScope progressivePatchScope,
                                               const QString &progressiveChainId,
                                               const QString &paragraphOwnerKey,
                                               const qint64 baseRevision,
                                               const quint64 baseLogicalHash,
                                               const int stablePrefixGraphemes,
                                               const QString &joiner)
{
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_UPDATE_OR_CREATE_ENTRY subtitleUnitId=%1 progressiveUtteranceId=%2 progressiveRevision=%3 progressivePatchKind=%4 appendLen=%5 replacementTailLen=%6")
                .arg(subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : subtitleUnitId.trimmed(),
                     progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : progressiveUtteranceId.trimmed(),
                     QString::number(progressiveRevision),
                     progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : progressivePatchKind.trimmed(),
                     QString::number(appendSuffix.size()),
                     QString::number(replacementTail.size())));
    logIllegalOverlayBypass(QStringLiteral("updateOrCreateSubtitleUnit"), logicalRequestId, subtitleUnitId);
    OverlayMessage message = makeMessage(text,
                                         logicalRequestId,
                                         turnId,
                                         segmentLineageId,
                                         speakerId,
                                         speakerSlot,
                                         dialogueMetadataValidated,
                                         sequence,
                                         sourceRevision,
                                         provisional,
                                         controllerApprovedProvisional,
                                         subtitleUnitId,
                                         revisionId,
                                         revisionKind,
                                         sourceMaturity,
                                         supersedesRevisionId,
                                         speechEpochId,
                                         sourceSequenceId,
                                         commitKind,
                                         controllerApprovedForDisplay,
                                         progressiveUtteranceId,
                                         progressiveRevision,
                                         progressivePatchKind,
                                         stablePrefixLength,
                                         mutableTailStart,
                                         appendSuffix,
                                         replacementTail,
                                         progressiveFinal,
                                         progressivePatchScope,
                                         progressiveChainId,
                                         paragraphOwnerKey,
                                         baseRevision,
                                         baseLogicalHash,
                                         stablePrefixGraphemes,
                                         joiner);
    if (message.subtitleUnitId.trimmed().isEmpty())
    {
        message.subtitleUnitId = !logicalRequestId.trimmed().isEmpty() ? logicalRequestId.trimmed() : revisionId.trimmed();
    }
    if (message.text.isEmpty())
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("OVERLAY_SUPPRESSED reason=empty_text mode=unit_update unit=%1 chain=%2 seq=%3 rev=%4")
                     .arg(message.subtitleUnitId, logicalRequestId, QString::number(sequence), QString::number(sourceRevision)));
        logInfo(kLatencyCategory,
                QStringLiteral("[OVERLAY_DROP] reason=empty_text queue_state=unit_update queue_size=%1")
                    .arg(m_pendingQueue.size() + m_spilloverQueue.size()));
        PipelineDiagnostics::logEvent(QStringLiteral("OverlayLineSuppressedOrHidden"),
                                      {
                                          {QStringLiteral("stage"), QStringLiteral("OverlayLineSuppressedOrHidden")},
                                          {QStringLiteral("segmentSeq"), QString::number(sourceSequenceId > 0 ? sourceSequenceId : sequence)},
                                          {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                          {QStringLiteral("durationMs"), 0},
                                          {QStringLiteral("inputBytes"), 0},
                                          {QStringLiteral("outputBytes"), 0},
                                          {QStringLiteral("success"), false},
                                          {QStringLiteral("reason"), QStringLiteral("empty_text")}
                                      });
        return;
    }

    PipelineDiagnostics::logEvent(QStringLiteral("OverlayLineReceived"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("OverlayLineReceived")},
                                      {QStringLiteral("segmentSeq"), QString::number(sourceSequenceId > 0 ? sourceSequenceId : sequence)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), 0},
                                      {QStringLiteral("inputBytes"), message.text.size()},
                                      {QStringLiteral("outputBytes"), 0},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), provisional ? QStringLiteral("preview") : QStringLiteral("final")}
                                  });

    if (message.provisional)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_SEMANTIC_REJECTION_DISABLED policy=provisional_filter path=unit_update unit=%1 sourceSequenceId=%2")
                    .arg(message.subtitleUnitId,
                         QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
    }

    ensureOverlayUnitId(&message);
    if (!message.progressiveUtteranceId.trimmed().isEmpty())
    {
        const QString normalizedPatchKind = message.progressivePatchKind.trimmed().toLower();
        const bool visualPatch = normalizedPatchKind == QStringLiteral("append_suffix")
            || normalizedPatchKind == QStringLiteral("replace_tail");
        const OverlayLogicalState logicalState = logicalStateForMessage(message);
        if (visualPatch)
        {
            if (message.progressivePatchScope == ProgressivePatchScope::LogicalUtterance
                && !logicalState.paragraphPrefixText.isEmpty())
            {
                OverlayPatchInput auditInput;
                auditInput.scope = message.progressivePatchScope;
                auditInput.overlayUnitId = message.subtitleUnitId;
                auditInput.utteranceId = message.progressiveUtteranceId;
                auditInput.progressiveChainId = message.progressiveChainId;
                auditInput.sourceRevision = message.progressiveRevision;
                auditInput.baseRevision = message.baseRevision;
                auditInput.baseLogicalHash = message.baseLogicalHash;
                auditInput.patchKind = normalizedPatchKind;
                auditInput.targetText = message.text;
                auditInput.paragraphOwnerKey = message.paragraphOwnerKey;
                auditInput.joiner = message.joiner;
                OverlayPatchResult auditResult;
                auditResult.logicalText = message.text;
                auditResult.implicitParagraphRebaseBlocked = true;
                auditResult.paragraphRebaseSkipped = true;
                logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_IMPLICIT_PARAGRAPH_REBASE_BLOCKED"),
                                          message,
                                          logicalState,
                                          auditInput,
                                          auditResult,
                                          QStringLiteral("skip_paragraph_rebase"),
                                          QStringLiteral("logical_utterance_scope"));
                logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PARAGRAPH_REBASE_SKIPPED"),
                                          message,
                                          logicalState,
                                          auditInput,
                                          auditResult,
                                          QStringLiteral("skip_paragraph_rebase"),
                                          QStringLiteral("logical_utterance_scope"));
            }
            logInfo(kOverlayCategory,
                    QStringLiteral("OVERLAY_PROGRESSIVE_PARAGRAPH_REBASE_DECISION utterance_id=%1 patchKind=%2 paragraphPrefixLen=%3 stablePrefixLength=%4 appendLen=%5 replacementTailLen=%6 targetTextLen=%7 rebaseApplied=false doublePrefixDetected=false scope=%8")
                        .arg(message.progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : message.progressiveUtteranceId,
                             normalizedPatchKind,
                             QString::number(logicalState.paragraphPrefixText.size()),
                             QString::number(message.stablePrefixLength),
                             QString::number(message.appendSuffix.size()),
                             QString::number(message.replacementTail.size()),
                             QString::number(message.text.size()),
                             message.progressivePatchScope == ProgressivePatchScope::ParagraphComposite
                                 ? QStringLiteral("ParagraphComposite")
                                 : QStringLiteral("LogicalUtterance")));
        }
        const bool metadataValid = !message.progressiveUtteranceId.trimmed().isEmpty()
            && message.progressiveRevision > 0
            && !message.text.isEmpty()
            && ((normalizedPatchKind == QStringLiteral("append_suffix") && !message.appendSuffix.isEmpty())
                || (normalizedPatchKind == QStringLiteral("replace_tail") && !message.replacementTail.isEmpty()));
        const QString currentVisible = !m_progressiveTyping.currentVisibleText.isEmpty()
            ? m_progressiveTyping.currentVisibleText
            : (m_hasCurrentMessage ? Utility::normalizeDisplayText(m_currentMessage.text) : QString());
        const bool sameSubtitleUnit = (m_hasCurrentMessage
            && (hasSameSubtitleUnit(m_currentMessage, message)
                || m_currentMessage.progressiveUtteranceId.trimmed() == message.progressiveUtteranceId.trimmed()))
            || m_progressiveTyping.utteranceId.trimmed() == message.progressiveUtteranceId.trimmed();
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_RECEIVED utterance_id=%1 revision=%2 patchKind=%3 currentVisibleLength=%4 targetLength=%5 sameSubtitleUnit=%6 metadataValid=%7")
                    .arg(message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision),
                         normalizedPatchKind.isEmpty() ? QStringLiteral("-") : normalizedPatchKind,
                         QString::number(currentVisible.size()),
                         QString::number(message.text.size()),
                         sameSubtitleUnit ? QStringLiteral("true") : QStringLiteral("false"),
                         metadataValid ? QStringLiteral("true") : QStringLiteral("false")));
        if (visualPatch && sameSubtitleUnit)
        {
            logInfo(kOverlayCategory,
                    QStringLiteral("OVERLAY_SAME_UTTERANCE_UNIT_REUSED unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4")
                        .arg(message.subtitleUnitId,
                             message.progressiveUtteranceId,
                             QString::number(message.progressiveRevision),
                             normalizedPatchKind));
        }
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_RECEIVED unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4 stable_prefix_length=%5 mutable_tail_start=%6 append_len=%7 replacement_tail_len=%8 progressive_final=%9 text_len=%10")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision),
                         message.progressivePatchKind,
                         QString::number(message.stablePrefixLength),
                         QString::number(message.mutableTailStart),
                         QString::number(message.appendSuffix.size()),
                         QString::number(message.replacementTail.size()),
                         message.progressiveFinal ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(message.text.size())));
        if (visualPatch)
        {
            if (!metadataValid)
            {
                logWarning(kOverlayCategory,
                           QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_INVALID reason=invalid_visual_patch_payload unit_id=%1 utterance_id=%2 patch_kind=%3 revision=%4 append_len=%5 replacement_tail_len=%6")
                               .arg(message.subtitleUnitId,
                                    message.progressiveUtteranceId,
                                    normalizedPatchKind,
                                    QString::number(message.progressiveRevision),
                                    QString::number(message.appendSuffix.size()),
                                    QString::number(message.replacementTail.size())));
            }
            else
            {
                OverlayMessage patchMessage = message;
                const bool handled = handleProgressiveOverlayPatch(&patchMessage);
                if (handled)
                {
                    return;
                }
                logWarning(kOverlayCategory,
                           QStringLiteral("OVERLAY_FULL_REPLACEMENT_BLOCKED utterance_id=%1 revision=%2 patchKind=%3 blockedFunction=OverlayWindow::updateOrCreateSubtitleUnit reason=valid_progressive_patch_not_consumed")
                               .arg(message.progressiveUtteranceId,
                                    QString::number(message.progressiveRevision),
                                    normalizedPatchKind));
                QJsonObject fallbackFields;
                fallbackFields.insert(QStringLiteral("subtitleUnitId"), message.subtitleUnitId);
                fallbackFields.insert(QStringLiteral("progressiveUtteranceId"), message.progressiveUtteranceId);
                fallbackFields.insert(QStringLiteral("revision"), message.progressiveRevision);
                fallbackFields.insert(QStringLiteral("patchKind"), normalizedPatchKind);
                fallbackFields.insert(QStringLiteral("fallbackReason"), QStringLiteral("valid_progressive_patch_not_consumed"));
                fallbackFields.insert(QStringLiteral("handledByProgressivePath"), false);
                fallbackFields.insert(QStringLiteral("currentVisibleLength"), currentVisible.size());
                fallbackFields.insert(QStringLiteral("targetLength"), message.text.size());
                PipelineDiagnostics::recordCinematicDiagnosticEvent(
                    QStringLiteral("LIVEGAME_PHASE1B_OVERLAY_FULL_REPLACEMENT_FALLBACK"),
                    fallbackFields);
                logWarning(kOverlayCategory,
                           QStringLiteral("OVERLAY_PROGRESSIVE_STATE_UNRECOVERABLE unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4 reason=handler_returned_false")
                               .arg(message.subtitleUnitId,
                                    message.progressiveUtteranceId,
                                    QString::number(message.progressiveRevision),
                                    normalizedPatchKind));
                return;
            }
        }
    }
    if (!message.progressiveUtteranceId.trimmed().isEmpty()
        && message.progressivePatchKind.compare(QStringLiteral("initial"), Qt::CaseInsensitive) == 0)
    {
        const QString currentVisible = !m_progressiveTyping.currentVisibleText.isEmpty()
            ? m_progressiveTyping.currentVisibleText
            : (m_hasCurrentMessage ? Utility::normalizeDisplayText(m_currentMessage.text) : QString());
        const bool sameProgressiveUtterance =
            (m_progressiveTyping.utteranceId.trimmed() == message.progressiveUtteranceId.trimmed())
            || (m_hasCurrentMessage
                && m_currentMessage.progressiveUtteranceId.trimmed() == message.progressiveUtteranceId.trimmed());
        if (sameProgressiveUtterance && !currentVisible.trimmed().isEmpty())
        {
            const qint64 previousRevision = m_progressiveTyping.lastRevision > 0
                ? m_progressiveTyping.lastRevision
                : m_currentMessage.progressiveRevision;
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_UNEXPECTED_INITIAL_FOR_EXISTING_UTTERANCE subtitleUnitId=%1 progressiveUtteranceId=%2 revision=%3 previousRevision=%4 currentVisibleLength=%5 targetLength=%6 patchKind=initial reason=initial_update_for_existing_visible_utterance")
                           .arg(message.subtitleUnitId,
                                message.progressiveUtteranceId,
                                QString::number(message.progressiveRevision),
                                QString::number(previousRevision),
                                QString::number(currentVisible.size()),
                                QString::number(message.text.size())));
            QJsonObject initialFields;
            initialFields.insert(QStringLiteral("subtitleUnitId"), message.subtitleUnitId);
            initialFields.insert(QStringLiteral("progressiveUtteranceId"), message.progressiveUtteranceId);
            initialFields.insert(QStringLiteral("revision"), message.progressiveRevision);
            initialFields.insert(QStringLiteral("previousRevision"), previousRevision);
            initialFields.insert(QStringLiteral("currentVisibleLength"), currentVisible.size());
            initialFields.insert(QStringLiteral("targetLength"), message.text.size());
            initialFields.insert(QStringLiteral("patchKind"), QStringLiteral("initial"));
            initialFields.insert(QStringLiteral("reason"), QStringLiteral("initial_update_for_existing_visible_utterance"));
            PipelineDiagnostics::recordCinematicDiagnosticEvent(
                QStringLiteral("OVERLAY_UNEXPECTED_INITIAL_FOR_EXISTING_UTTERANCE"),
                initialFields);
        }
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_UTTERANCE_STARTED unit_id=%1 utterance_id=%2 source_sequence_id=%3 revision=%4 text_length=%5")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence),
                         QString::number(message.progressiveRevision),
                         QString::number(message.text.size())));
    }
    if (handleProgressiveOverlayPatch(&message))
    {
        return;
    }
    const qint64 dispatchMs = message.uiReceivedAtMs >= message.updatedAtMs ? message.uiReceivedAtMs - message.updatedAtMs : -1;
    QString newSentenceReason = QStringLiteral("no_active_unit");
    const auto rejectStaleShorterSameUnit = [this, &message](const OverlayMessage &existing,
                                                             const OverlayUnitDecision &decision) {
        if (!decision.sameUnit || decision.identical)
        {
            return false;
        }
        const qint64 incomingSequence = message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision;
        if (!isStrictOverlayContainedFragment(message.text, existing.text))
        {
            return false;
        }

        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_SEMANTIC_REJECTION_DISABLED policy=stale_suffix_same_unit action=render_update unit=%1 sourceSequenceId=%2 reason=%3")
                    .arg(existing.subtitleUnitId.trimmed().isEmpty() ? message.subtitleUnitId : existing.subtitleUnitId,
                         QString::number(incomingSequence),
                         decision.reason));
        return false;
    };
    const auto removeQueuedSameUnitMessages = [this](const OverlayMessage &keptMessage,
                                                     const int keepPendingIndex,
                                                     const int keepSpilloverIndex) {
        for (int i = m_pendingQueue.size() - 1; i >= 0; --i)
        {
            if (i == keepPendingIndex)
            {
                continue;
            }
            if (classifyOverlayUnitUpdate(m_pendingQueue[i], keptMessage).sameUnit)
            {
                m_pendingQueue.removeAt(i);
            }
        }
        for (int i = m_spilloverQueue.size() - 1; i >= 0; --i)
        {
            if (i == keepSpilloverIndex)
            {
                continue;
            }
            if (classifyOverlayUnitUpdate(m_spilloverQueue[i], keptMessage).sameUnit)
            {
                m_spilloverQueue.removeAt(i);
            }
        }
    };
    if (m_hasCurrentMessage)
    {
        const OverlayUnitDecision decision = classifyOverlayUnitUpdate(m_currentMessage, message);
        newSentenceReason = decision.reason;
        if (decision.sameUnit)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_UNIT_STACK_PREVENTED] speech_epoch_id=%1 incoming_sequence_id=%2 existing_unit_id=%3 reason=%4")
                        .arg(message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                             QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision),
                             m_currentMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : m_currentMessage.subtitleUnitId,
                             decision.reason));
            if (rejectStaleShorterSameUnit(m_currentMessage, decision))
            {
                scheduleHideTimerForCurrentState(true);
                return;
            }
            preserveOverlayUnitId(&message, m_currentMessage);
            removeQueuedPresentationChainMessages(m_currentMessage, false);
            removeQueuedSameUnitMessages(message, -1, -1);
            if (decision.identical)
            {
                const bool finalizingPreview = m_currentMessage.provisional && !message.provisional;
                logProgressiveOverlayPatch(QStringLiteral("visible"),
                                           m_currentMessage.subtitleUnitId,
                                           m_currentMessage.text,
                                           message.text,
                                           message.speechEpochId,
                                           message.logicalRequestId,
                                           message.sourceSequenceId,
                                           message.sequence,
                                           message.sourceRevision,
                                           true,
                                           finalizingPreview);
                copyRevisionMetadata(&m_currentMessage, message);
                m_currentMessage.provisional = message.provisional;
                m_currentMessage.sourceRevision = qMax(m_currentMessage.sourceRevision, message.sourceRevision);
                logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_REFRESH"),
                                    m_currentMessage.subtitleUnitId,
                                    m_currentMessage.text.size(),
                                    message.text.size(),
                                    decision.reason,
                                    QStringLiteral("refresh"),
                                    message,
                                    m_currentMessage.sourceSequenceId);
                if (finalizingPreview)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("[OVERLAY_SAME_UNIT_REPLACED_IMMEDIATE] location=visible unit_id=%1 speech_epoch_id=%2 old_source_sequence_id=%3 new_source_sequence_id=%4 finalizing_preview=true action=refresh_finality")
                                .arg(m_currentMessage.subtitleUnitId,
                                     m_currentMessage.speechEpochId.trimmed().isEmpty() ? m_currentMessage.logicalRequestId : m_currentMessage.speechEpochId,
                                     QString::number(m_currentMessage.sourceSequenceId),
                                     QString::number(message.sourceSequenceId)));
                }
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_SAME_UNIT_RENDER_UPDATE location=visible unit_id=%1 sourceSequenceId=%2 action=refresh")
                            .arg(m_currentMessage.subtitleUnitId,
                                 QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
                scheduleHideTimerForCurrentState(true);
                return;
            }

            const bool finalizingPreview = m_currentMessage.provisional && !message.provisional;
            message.fragmentCount = m_currentMessage.fragmentCount;
            message.aggregated = m_currentMessage.aggregated;
            logProgressiveOverlayPatch(QStringLiteral("visible"),
                                       message.subtitleUnitId,
                                       m_currentMessage.text,
                                       message.text,
                                       message.speechEpochId,
                                       message.logicalRequestId,
                                       message.sourceSequenceId,
                                       message.sequence,
                                       message.sourceRevision,
                                       false,
                                       finalizingPreview);
            logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_UPDATE"),
                                message.subtitleUnitId,
                                m_currentMessage.text.size(),
                                message.text.size(),
                                decision.reason,
                                QStringLiteral("update"),
                                message,
                                m_currentMessage.sourceSequenceId);
            if (finalizingPreview)
            {
                logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_FINALIZE"),
                                    message.subtitleUnitId,
                                    m_currentMessage.text.size(),
                                    message.text.size(),
                                    decision.reason,
                                    QStringLiteral("finalize"),
                                    message,
                                    m_currentMessage.sourceSequenceId);
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_SAME_UNIT_REPLACED_IMMEDIATE] location=visible unit_id=%1 speech_epoch_id=%2 old_source_sequence_id=%3 new_source_sequence_id=%4 finalizing_preview=%5 action=display_now")
                        .arg(message.subtitleUnitId,
                             message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                             QString::number(m_currentMessage.sourceSequenceId),
                             QString::number(message.sourceSequenceId),
                             finalizingPreview ? QStringLiteral("true") : QStringLiteral("false")));
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_SAME_UNIT_RENDER_UPDATE location=visible unit_id=%1 sourceSequenceId=%2 action=display_now")
                        .arg(message.subtitleUnitId,
                             QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
            displayPreparedMessageNow(message,
                                      false,
                                      QStringLiteral("Pending queue overflow while updating subtitle unit in place"));
            return;
        }
    }

    const bool activeParagraphOpen = m_hasCurrentMessage
        && isVisible()
        && windowOpacity() > 0.01
        && !m_currentMessage.text.trimmed().isEmpty()
        && !message.text.trimmed().isEmpty()
        && !message.provisional
        && !m_currentMessage.provisional
        && !hasQueuedBacklog()
        && !m_hasAssemblingMessage;
    if (activeParagraphOpen)
    {
        OverlayMessage paragraphMessage = message;
        const QString currentParagraph = paragraphSubtitleText(m_currentMessage.text);
        const QString incomingParagraph = paragraphSubtitleText(message.text);
        const qint64 currentRevision = m_currentMessage.progressiveRevision > 0
            ? m_currentMessage.progressiveRevision
            : m_currentMessage.sourceRevision;
        const qint64 incomingRevision = message.progressiveRevision > 0
            ? message.progressiveRevision
            : message.sourceRevision;
        const ParagraphMergeDecision mergeDecision =
            decideParagraphMergeOperation(currentParagraph,
                                          incomingParagraph,
                                          message.progressiveUtteranceId,
                                          m_currentMessage.subtitleUnitId,
                                          message.subtitleUnitId,
                                          message.progressivePatchKind,
                                          message.progressiveRevision,
                                          currentRevision,
                                          incomingRevision);
        paragraphMessage.text = mergeDecision.result;
        paragraphMessage.subtitleUnitId = m_currentMessage.subtitleUnitId.trimmed().isEmpty()
            ? message.subtitleUnitId
            : m_currentMessage.subtitleUnitId;
        paragraphMessage.renderedText.clear();
        paragraphMessage.dialogueFrame = false;
        paragraphMessage.dialogueSlotCount = 0;
        paragraphMessage.fragmentCount = mergeDecision.operation == QStringLiteral("append_continuation")
            ? qMax(1, m_currentMessage.fragmentCount) + 1
            : qMax(qMax(1, m_currentMessage.fragmentCount), qMax(1, message.fragmentCount));
        paragraphMessage.aggregated = mergeDecision.operation == QStringLiteral("append_continuation")
            || m_currentMessage.aggregated
            || message.aggregated;
        paragraphMessage.paginated = false;
        paragraphMessage.compositionId = 0;
        paragraphMessage.compositionIndex = 0;
        paragraphMessage.compositionCount = 1;
        paragraphMessage.preferredLineCount = 0;
        paragraphMessage.preferredContentWidth = 0;
        if (!paragraphMessage.progressiveUtteranceId.trimmed().isEmpty()
            && paragraphMessage.progressivePatchKind.compare(QStringLiteral("initial"), Qt::CaseInsensitive) == 0)
        {
            const QString utteranceId = paragraphMessage.progressiveUtteranceId.trimmed();
            if (mergeDecision.operation == QStringLiteral("append_continuation"))
            {
                paragraphMessage.progressivePatchScope = ProgressivePatchScope::ParagraphComposite;
                paragraphMessage.progressiveChainId = paragraphMessage.progressiveChainId.trimmed().isEmpty()
                    ? utteranceId
                    : paragraphMessage.progressiveChainId.trimmed();
                paragraphMessage.paragraphOwnerKey = paragraphMessage.subtitleUnitId.trimmed();
                paragraphMessage.joiner = currentParagraph.endsWith(QLatin1Char(' ')) ? QString() : QStringLiteral(" ");
                paragraphMessage.stablePrefixLength = currentParagraph.size();
                paragraphMessage.mutableTailStart = currentParagraph.size();
                paragraphMessage.appendSuffix = incomingParagraph;
                OverlayLogicalState &state = m_overlayLogicalStateByUnitId[paragraphMessage.subtitleUnitId.trimmed()];
                state.overlayUnitId = paragraphMessage.subtitleUnitId.trimmed();
                state.utteranceId = utteranceId;
                state.progressiveChainId = paragraphMessage.progressiveChainId;
                state.sourceRevision = paragraphMessage.progressiveRevision > 0
                    ? paragraphMessage.progressiveRevision
                    : paragraphMessage.sourceRevision;
                state.logicalText = incomingParagraph;
                state.logicalTextHash = overlayLogicalTextHash(state.logicalText);
                state.paragraphPrefixText = currentParagraph;
                state.paragraphOwnerKey = paragraphMessage.paragraphOwnerKey;
                state.paragraphEpoch = state.sourceRevision;
            }
            else
            {
                m_overlayLogicalStateByUnitId.remove(paragraphMessage.subtitleUnitId.trimmed());
                paragraphMessage.stablePrefixLength = paragraphMessage.text.size();
                paragraphMessage.mutableTailStart = paragraphMessage.text.size();
                paragraphMessage.appendSuffix = paragraphMessage.text;
            }
            paragraphMessage.replacementTail.clear();
        }
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PARAGRAPH_MERGE_DECISION active_unit_id=%1 incoming_unit_id=%2 progressiveUtteranceId=%3 patchKind=%4 current_len=%5 incoming_len=%6 normalized_equal=%7 current_contains_incoming=%8 incoming_contains_current=%9 operation=%10 result_len=%11 result_contains_newline=%12 explanation=%13")
                    .arg(m_currentMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : m_currentMessage.subtitleUnitId,
                         message.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : message.subtitleUnitId,
                         message.progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : message.progressiveUtteranceId,
                         message.progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : message.progressivePatchKind.trimmed(),
                         QString::number(currentParagraph.size()),
                         QString::number(incomingParagraph.size()),
                         mergeDecision.normalizedEqual ? QStringLiteral("true") : QStringLiteral("false"),
                         mergeDecision.currentContainsIncoming ? QStringLiteral("true") : QStringLiteral("false"),
                         mergeDecision.incomingContainsCurrent ? QStringLiteral("true") : QStringLiteral("false"),
                         mergeDecision.operation,
                         QString::number(paragraphMessage.text.size()),
                         paragraphMessage.text.contains(QLatin1Char('\n')) || paragraphMessage.text.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                         mergeDecision.explanation));
        if (mergeDecision.operation == QStringLiteral("apply_progressive_patch"))
        {
            OverlayMessage patchMessage = message;
            if (handleProgressiveOverlayPatch(&patchMessage))
            {
                return;
            }
            paragraphMessage.text = incomingParagraph;
            paragraphMessage.renderedText.clear();
        }
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_SINGLE_PARAGRAPH_MERGE unit_id=%1 incoming_unit_id=%2 text_len=%3 previous_len=%4 incoming_len=%5 contains_newline=false text='%6'")
                    .arg(paragraphMessage.subtitleUnitId,
                         message.subtitleUnitId,
                         QString::number(paragraphMessage.text.size()),
                         QString::number(currentParagraph.size()),
                         QString::number(incomingParagraph.size()),
                         previewTextForLog(paragraphMessage.text)));
        const bool incomingIsFullReplacement = !currentParagraph.isEmpty()
            && !incomingParagraph.isEmpty()
            && incomingParagraph.startsWith(currentParagraph);
        const bool incomingIsDeltaOnly = !incomingParagraph.isEmpty()
            && !currentParagraph.isEmpty()
            && !incomingParagraph.startsWith(currentParagraph)
            && !currentParagraph.contains(incomingParagraph);
        const bool resultContainsDuplicatePhrase = containsRepeatedAdjacentPhrase(paragraphMessage.text);
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PARAGRAPH_MERGE_TRUTH active_unit_id=%1 incoming_unit_id=%2 progressiveUtteranceId=%3 previous_paragraph='%4' incoming_text='%5' merged_text='%6' incoming_is_full_replacement=%7 incoming_is_delta_only=%8 merge_operation=%9 result_contains_duplicate_phrase=%10 result_contains_newline=%11")
                    .arg(m_currentMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : m_currentMessage.subtitleUnitId,
                         message.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : message.subtitleUnitId,
                         message.progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : message.progressiveUtteranceId,
                         previewTextForLog(currentParagraph),
                         previewTextForLog(incomingParagraph),
                         previewTextForLog(paragraphMessage.text),
                         incomingIsFullReplacement ? QStringLiteral("true") : QStringLiteral("false"),
                         incomingIsDeltaOnly ? QStringLiteral("true") : QStringLiteral("false"),
                         mergeDecision.operation,
                         resultContainsDuplicatePhrase ? QStringLiteral("true") : QStringLiteral("false"),
                         paragraphMessage.text.contains(QLatin1Char('\n')) ? QStringLiteral("true") : QStringLiteral("false")));
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_VISUAL_DUPLICATE_TRACE update_id=%1 utterance_id=%2 subtitle_unit_id=%3 candidate_revision=%4 patchKind=%5 previous_visible_text='%6' incoming_visible_text='%7' final_visible_text='%8' repetition_origin=%9")
                    .arg(QStringLiteral("merge:%1:%2").arg(paragraphMessage.subtitleUnitId, QString::number(paragraphMessage.sourceRevision)),
                         paragraphMessage.progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : paragraphMessage.progressiveUtteranceId,
                         paragraphMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : paragraphMessage.subtitleUnitId,
                         QString::number(paragraphMessage.progressiveRevision),
                         paragraphMessage.progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : paragraphMessage.progressivePatchKind,
                         previewTextForLog(currentParagraph),
                         previewTextForLog(incomingParagraph),
                         previewTextForLog(paragraphMessage.text),
                         resultContainsDuplicatePhrase && mergeDecision.operation == QStringLiteral("append_continuation")
                             ? QStringLiteral("overlay_paragraph_merge_appended_existing_text")
                             : QStringLiteral("unknown")));
        QList<QLabel *> compositionLabels = findChildren<QLabel *>();
        if (m_textLabel != nullptr && !compositionLabels.contains(m_textLabel))
        {
            compositionLabels.prepend(m_textLabel);
        }
        int visibleCompositionLabelCount = 0;
        for (QLabel *label : compositionLabels)
        {
            if (label != nullptr && label->isVisible())
            {
                ++visibleCompositionLabelCount;
            }
        }
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PARAGRAPH_STATE_UPDATED operation=%1 unit_id=%2 previous_text='%3' incoming_text='%4' final_text='%5' previous_len=%6 incoming_len=%7 final_len=%8 contains_newline=%9 visible_label_count=%10")
                    .arg(mergeDecision.operation,
                         paragraphMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : paragraphMessage.subtitleUnitId,
                         previewTextForLog(currentParagraph),
                         previewTextForLog(incomingParagraph),
                         previewTextForLog(paragraphMessage.text),
                         QString::number(currentParagraph.size()),
                         QString::number(incomingParagraph.size()),
                         QString::number(paragraphMessage.text.size()),
                         paragraphMessage.text.contains(QLatin1Char('\n')) || paragraphMessage.text.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(visibleCompositionLabelCount)));
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_VISUAL_STATE_AFTER_COMPOSITION label_count=%1 visible_label_count=%2 text_len=%3 contains_newline=%4 contains_br=%5 wordWrap=%6 final_text='%7'")
                    .arg(QString::number(compositionLabels.size()),
                         QString::number(visibleCompositionLabelCount),
                         QString::number(paragraphMessage.text.size()),
                         paragraphMessage.text.contains(QLatin1Char('\n')) || paragraphMessage.text.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                         containsHtmlBreak(paragraphMessage.text) ? QStringLiteral("true") : QStringLiteral("false"),
                         m_textLabel != nullptr && m_textLabel->wordWrap() ? QStringLiteral("true") : QStringLiteral("false"),
                         previewTextForLog(paragraphMessage.text)));
        displayPreparedMessageNow(paragraphMessage,
                                  false,
                                  QStringLiteral("Pending queue overflow while merging active subtitle paragraph"));
        return;
    }

    if (m_hasAssemblingMessage)
    {
        const OverlayUnitDecision decision = classifyOverlayUnitUpdate(m_assemblingMessage, message);
        if (decision.sameUnit)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_UNIT_STACK_PREVENTED] speech_epoch_id=%1 incoming_sequence_id=%2 existing_unit_id=%3 reason=%4")
                        .arg(message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                             QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision),
                             m_assemblingMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : m_assemblingMessage.subtitleUnitId,
                             decision.reason));
            if (rejectStaleShorterSameUnit(m_assemblingMessage, decision))
            {
                scheduleAssemblyFlush();
                return;
            }
            preserveOverlayUnitId(&message, m_assemblingMessage);
            removeQueuedSameUnitMessages(message, -1, -1);
            if (decision.identical)
            {
                const bool finalizingPreview = m_assemblingMessage.provisional && !message.provisional;
                logProgressiveOverlayPatch(QStringLiteral("assembling"),
                                           m_assemblingMessage.subtitleUnitId,
                                           m_assemblingMessage.text,
                                           message.text,
                                           message.speechEpochId,
                                           message.logicalRequestId,
                                           message.sourceSequenceId,
                                           message.sequence,
                                           message.sourceRevision,
                                           true,
                                           finalizingPreview);
                copyRevisionMetadata(&m_assemblingMessage, message);
                m_assemblingMessage.provisional = message.provisional;
                m_assemblingMessage.sourceRevision = qMax(m_assemblingMessage.sourceRevision, message.sourceRevision);
                logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_REFRESH"),
                                    m_assemblingMessage.subtitleUnitId,
                                    m_assemblingMessage.text.size(),
                                    message.text.size(),
                                    decision.reason,
                                    QStringLiteral("refresh"),
                                    message,
                                    m_assemblingMessage.sourceSequenceId);
                if (finalizingPreview)
                {
                    logInfo(kLatencyCategory,
                            QStringLiteral("[OVERLAY_SAME_UNIT_REPLACED_IMMEDIATE] location=assembling unit_id=%1 speech_epoch_id=%2 old_source_sequence_id=%3 new_source_sequence_id=%4 finalizing_preview=true action=refresh_finality")
                                .arg(m_assemblingMessage.subtitleUnitId,
                                     m_assemblingMessage.speechEpochId.trimmed().isEmpty() ? m_assemblingMessage.logicalRequestId : m_assemblingMessage.speechEpochId,
                                     QString::number(m_assemblingMessage.sourceSequenceId),
                                     QString::number(message.sourceSequenceId)));
                }
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_SAME_UNIT_RENDER_UPDATE location=assembling unit_id=%1 sourceSequenceId=%2 action=refresh")
                            .arg(m_assemblingMessage.subtitleUnitId,
                                 QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
                scheduleAssemblyFlush();
                return;
            }

            const int oldTextLength = m_assemblingMessage.text.size();
            const qint64 oldSourceSequenceId = m_assemblingMessage.sourceSequenceId;
            const bool finalizingPreview = m_assemblingMessage.provisional && !message.provisional;
            logProgressiveOverlayPatch(QStringLiteral("assembling"),
                                       message.subtitleUnitId,
                                       m_assemblingMessage.text,
                                       message.text,
                                       message.speechEpochId,
                                       message.logicalRequestId,
                                       message.sourceSequenceId,
                                       message.sequence,
                                       message.sourceRevision,
                                       false,
                                       finalizingPreview);
            message.fragmentCount = m_assemblingMessage.fragmentCount;
            message.aggregated = m_assemblingMessage.aggregated;
            m_assemblingMessage = message;
            logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_UPDATE"),
                                message.subtitleUnitId,
                                oldTextLength,
                                message.text.size(),
                                decision.reason,
                                QStringLiteral("update"),
                                message,
                                oldSourceSequenceId);
            if (finalizingPreview)
            {
                logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_FINALIZE"),
                                    message.subtitleUnitId,
                                    oldTextLength,
                                    message.text.size(),
                                    decision.reason,
                                    QStringLiteral("finalize"),
                                    message,
                                    oldSourceSequenceId);
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_SAME_UNIT_REPLACED_IMMEDIATE] location=assembling unit_id=%1 speech_epoch_id=%2 old_source_sequence_id=%3 new_source_sequence_id=%4 finalizing_preview=%5 action=replace_assembling")
                        .arg(message.subtitleUnitId,
                             message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                             QString::number(oldSourceSequenceId),
                             QString::number(message.sourceSequenceId),
                             finalizingPreview ? QStringLiteral("true") : QStringLiteral("false")));
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_SAME_UNIT_RENDER_UPDATE location=assembling unit_id=%1 sourceSequenceId=%2 action=replace_assembling")
                        .arg(message.subtitleUnitId,
                             QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
            scheduleAssemblyFlush();
            return;
        }
    }

    for (int i = m_pendingQueue.size() - 1; i >= 0; --i)
    {
        const OverlayUnitDecision decision = classifyOverlayUnitUpdate(m_pendingQueue[i], message);
        if (decision.sameUnit)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_UNIT_STACK_PREVENTED] speech_epoch_id=%1 incoming_sequence_id=%2 existing_unit_id=%3 reason=%4")
                        .arg(message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                             QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision),
                             m_pendingQueue[i].subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : m_pendingQueue[i].subtitleUnitId,
                             decision.reason));
            if (rejectStaleShorterSameUnit(m_pendingQueue[i], decision))
            {
                scheduleHideTimerForCurrentState();
                return;
            }
            preserveOverlayUnitId(&message, m_pendingQueue[i]);
            if (decision.identical)
            {
                const bool finalizingPreview = m_pendingQueue[i].provisional && !message.provisional;
                const qint64 oldSourceSequenceId = m_pendingQueue[i].sourceSequenceId;
                logProgressiveOverlayPatch(QStringLiteral("pending"),
                                           m_pendingQueue[i].subtitleUnitId,
                                           m_pendingQueue[i].text,
                                           message.text,
                                           message.speechEpochId,
                                           message.logicalRequestId,
                                           message.sourceSequenceId,
                                           message.sequence,
                                           message.sourceRevision,
                                           true,
                                           finalizingPreview);
                copyRevisionMetadata(&m_pendingQueue[i], message);
                m_pendingQueue[i].provisional = message.provisional;
                m_pendingQueue[i].sourceRevision = message.sourceRevision;
                m_pendingQueue[i].sourceSequenceId = message.sourceSequenceId;
                removeQueuedSameUnitMessages(m_pendingQueue[i], i, -1);
                logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_REFRESH"),
                                    m_pendingQueue[i].subtitleUnitId,
                                    m_pendingQueue[i].text.size(),
                                    message.text.size(),
                                    decision.reason,
                                    finalizingPreview ? QStringLiteral("refresh_finality") : QStringLiteral("refresh_identical"),
                                    message,
                                    oldSourceSequenceId);
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_SEMANTIC_REJECTION_DISABLED policy=duplicate_same_unit action=refresh_pending unit=%1 sourceSequenceId=%2")
                            .arg(m_pendingQueue[i].subtitleUnitId,
                                 QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_SAME_UNIT_RENDER_UPDATE location=pending unit_id=%1 sourceSequenceId=%2 action=refresh")
                            .arg(m_pendingQueue[i].subtitleUnitId,
                                 QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
                scheduleHideTimerForCurrentState();
                return;
            }

            const int oldTextLength = m_pendingQueue[i].text.size();
            const qint64 oldSourceSequenceId = m_pendingQueue[i].sourceSequenceId;
            const bool finalizingPreview = m_pendingQueue[i].provisional && !message.provisional;
            logProgressiveOverlayPatch(QStringLiteral("pending"),
                                       message.subtitleUnitId,
                                       m_pendingQueue[i].text,
                                       message.text,
                                       message.speechEpochId,
                                       message.logicalRequestId,
                                       message.sourceSequenceId,
                                       message.sequence,
                                       message.sourceRevision,
                                       false,
                                       finalizingPreview);
            message.fragmentCount = m_pendingQueue[i].fragmentCount;
            message.aggregated = m_pendingQueue[i].aggregated;
            m_pendingQueue[i] = message;
            removeQueuedSameUnitMessages(message, i, -1);
            logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_UPDATE"),
                                message.subtitleUnitId,
                                oldTextLength,
                                message.text.size(),
                                decision.reason,
                                QStringLiteral("update"),
                                message,
                                oldSourceSequenceId);
            if (finalizingPreview)
            {
                logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_FINALIZE"),
                                    message.subtitleUnitId,
                                    oldTextLength,
                                    message.text.size(),
                                    decision.reason,
                                    QStringLiteral("finalize"),
                                    message,
                                    oldSourceSequenceId);
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_SAME_UNIT_REPLACED_IMMEDIATE] location=pending unit_id=%1 speech_epoch_id=%2 old_source_sequence_id=%3 new_source_sequence_id=%4 finalizing_preview=%5 action=coalesce_pending")
                        .arg(message.subtitleUnitId,
                             message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                             QString::number(oldSourceSequenceId),
                             QString::number(message.sourceSequenceId),
                             finalizingPreview ? QStringLiteral("true") : QStringLiteral("false")));
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_SAME_UNIT_RENDER_UPDATE location=pending unit_id=%1 sourceSequenceId=%2 action=coalesce_pending")
                        .arg(message.subtitleUnitId,
                             QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
            scheduleHideTimerForCurrentState();
            return;
        }
    }

    for (int i = m_spilloverQueue.size() - 1; i >= 0; --i)
    {
        const OverlayUnitDecision decision = classifyOverlayUnitUpdate(m_spilloverQueue[i], message);
        if (decision.sameUnit)
        {
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_UNIT_STACK_PREVENTED] speech_epoch_id=%1 incoming_sequence_id=%2 existing_unit_id=%3 reason=%4")
                        .arg(message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                             QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision),
                             m_spilloverQueue[i].subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : m_spilloverQueue[i].subtitleUnitId,
                             decision.reason));
            if (rejectStaleShorterSameUnit(m_spilloverQueue[i], decision))
            {
                scheduleHideTimerForCurrentState();
                return;
            }
            preserveOverlayUnitId(&message, m_spilloverQueue[i]);
            if (decision.identical)
            {
                const bool finalizingPreview = m_spilloverQueue[i].provisional && !message.provisional;
                const qint64 oldSourceSequenceId = m_spilloverQueue[i].sourceSequenceId;
                logProgressiveOverlayPatch(QStringLiteral("spillover"),
                                           m_spilloverQueue[i].subtitleUnitId,
                                           m_spilloverQueue[i].text,
                                           message.text,
                                           message.speechEpochId,
                                           message.logicalRequestId,
                                           message.sourceSequenceId,
                                           message.sequence,
                                           message.sourceRevision,
                                           true,
                                           finalizingPreview);
                copyRevisionMetadata(&m_spilloverQueue[i], message);
                m_spilloverQueue[i].provisional = message.provisional;
                m_spilloverQueue[i].sourceRevision = message.sourceRevision;
                m_spilloverQueue[i].sourceSequenceId = message.sourceSequenceId;
                removeQueuedSameUnitMessages(m_spilloverQueue[i], -1, i);
                logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_REFRESH"),
                                    m_spilloverQueue[i].subtitleUnitId,
                                    m_spilloverQueue[i].text.size(),
                                    message.text.size(),
                                    decision.reason,
                                    finalizingPreview ? QStringLiteral("refresh_finality") : QStringLiteral("refresh_identical"),
                                    message,
                                    oldSourceSequenceId);
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_SEMANTIC_REJECTION_DISABLED policy=duplicate_same_unit action=refresh_spillover unit=%1 sourceSequenceId=%2")
                            .arg(m_spilloverQueue[i].subtitleUnitId,
                                 QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
                logInfo(kLatencyCategory,
                        QStringLiteral("OVERLAY_SAME_UNIT_RENDER_UPDATE location=spillover unit_id=%1 sourceSequenceId=%2 action=refresh")
                            .arg(m_spilloverQueue[i].subtitleUnitId,
                                 QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
                scheduleHideTimerForCurrentState();
                return;
            }

            const int oldTextLength = m_spilloverQueue[i].text.size();
            const qint64 oldSourceSequenceId = m_spilloverQueue[i].sourceSequenceId;
            const bool finalizingPreview = m_spilloverQueue[i].provisional && !message.provisional;
            logProgressiveOverlayPatch(QStringLiteral("spillover"),
                                       message.subtitleUnitId,
                                       m_spilloverQueue[i].text,
                                       message.text,
                                       message.speechEpochId,
                                       message.logicalRequestId,
                                       message.sourceSequenceId,
                                       message.sequence,
                                       message.sourceRevision,
                                       false,
                                       finalizingPreview);
            message.fragmentCount = m_spilloverQueue[i].fragmentCount;
            message.aggregated = m_spilloverQueue[i].aggregated;
            m_spilloverQueue[i] = message;
            removeQueuedSameUnitMessages(message, -1, i);
            logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_UPDATE"),
                                message.subtitleUnitId,
                                oldTextLength,
                                message.text.size(),
                                decision.reason,
                                QStringLiteral("update"),
                                message,
                                oldSourceSequenceId);
            if (finalizingPreview)
            {
                logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_FINALIZE"),
                                    message.subtitleUnitId,
                                    oldTextLength,
                                    message.text.size(),
                                    decision.reason,
                                    QStringLiteral("finalize"),
                                    message,
                                    oldSourceSequenceId);
            }
            logInfo(kLatencyCategory,
                    QStringLiteral("[OVERLAY_SAME_UNIT_REPLACED_IMMEDIATE] location=spillover unit_id=%1 speech_epoch_id=%2 old_source_sequence_id=%3 new_source_sequence_id=%4 finalizing_preview=%5 action=coalesce_spillover")
                        .arg(message.subtitleUnitId,
                             message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                             QString::number(oldSourceSequenceId),
                             QString::number(message.sourceSequenceId),
                             finalizingPreview ? QStringLiteral("true") : QStringLiteral("false")));
            logInfo(kLatencyCategory,
                    QStringLiteral("OVERLAY_SAME_UNIT_RENDER_UPDATE location=spillover unit_id=%1 sourceSequenceId=%2 action=coalesce_spillover")
                        .arg(message.subtitleUnitId,
                             QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence)));
            scheduleHideTimerForCurrentState();
            return;
        }
    }

    Q_UNUSED(dispatchMs);
    if (m_hasCurrentMessage)
    {
        logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_NEW_SENTENCE"),
                            m_currentMessage.subtitleUnitId,
                            m_currentMessage.text.size(),
                            message.text.size(),
                            newSentenceReason,
                            QStringLiteral("new"),
                            message);
    }
    logOverlayUnitEvent(QStringLiteral("OVERLAY_UNIT_CREATE"),
                        message.subtitleUnitId,
                        0,
                        message.text.size(),
                        newSentenceReason,
                        QStringLiteral("create"),
                        message);
    logInfo(kLatencyCategory,
            QStringLiteral("overlay_progressive_utterance_started unit_id=%1 speech_epoch_id=%2 source_sequence_id=%3 revision=%4 text_length=%5 provisional=%6")
                .arg(message.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : message.subtitleUnitId,
                     message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                     QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence),
                     QString::number(message.sourceRevision),
                     QString::number(message.text.size()),
                     message.provisional ? QStringLiteral("true") : QStringLiteral("false")));
    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_DISTINCT_UNIT_VISUAL_QUEUE_ONLY unit_id=%1 speech_epoch_id=%2 source_sequence_id=%3 provisional=%4")
                .arg(message.subtitleUnitId,
                     message.speechEpochId.trimmed().isEmpty() ? message.logicalRequestId : message.speechEpochId,
                     QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence),
                     message.provisional ? QStringLiteral("true") : QStringLiteral("false")));
    enqueueMessage(message);
}
void OverlayWindow::clearTranslation()
{
    m_hideTimer->stop();
    m_assemblyTimer->stop();
    m_progressiveTypewriterTimer->stop();
    m_opacityAnimation->stop();
    hide();
    setWindowOpacity(0.0);
    m_textLabel->clear();
    m_currentMessage = OverlayMessage{};
    m_currentLayout = OverlayLayout{};
    m_assemblingMessage = OverlayMessage{};
    m_overlayLogicalStateByUnitId.clear();
    m_pendingQueue.clear();
    m_spilloverQueue.clear();
    m_subtitleComposer.reset();
    m_currentMinimumDwellMs = 0;
    m_currentMaximumVisibilityMs = 0;
    m_nextCompositionId = 1;
    m_nextOverlaySubtitleUnitId = 1;
    m_hasCurrentMessage = false;
    m_hasAssemblingMessage = false;
    m_progressiveTyping = ProgressiveTypingState{};
    m_currentLineTimer.invalidate();
    m_assemblyLifetimeTimer.invalidate();
    m_assemblyGapTimer.invalidate();
    emit displayedTextChanged(QString());
    emit displayedProgressiveTextChanged(QString(), QString(), 0);
    emit visibilityStateChanged(false);
}

int OverlayWindow::minimumReadableDwellMs(const OverlayMessage &message, const int lineCount) const
{
    const TextTraits traits = describeText(message.text);
    const int wrappedLines = qMax(1, lineCount);
    const int paginatedBonusMs = message.paginated ? kPerQueueReadablePaginatedPageDwellMs : 0;
    const int aggregationBonusMs = qMax(0, message.fragmentCount - 1) * kPerQueueReadableAggregatedFragmentDwellMs;
    const int baselineMinimumMs = readableMinimumMsForText(traits, wrappedLines);
    const int computedDwellMs = (traits.charCount * kPerQueueReadableCharacterDwellMs)
        + ((wrappedLines - 1) * kPerQueueReadableWrappedLineDwellMs)
        + paginatedBonusMs
        + aggregationBonusMs;

    return qBound(kMinimumQueueReadableDwellMs,
                  qMax(baselineMinimumMs, computedDwellMs),
                  kMaximumQueueReadableDwellMs);
}

int OverlayWindow::dwellDurationMs(const OverlayMessage &message, const int lineCount) const
{
    const TextTraits traits = describeText(message.text);
    const int wrappedLines = qMax(1, lineCount);
    const int paginatedBonusMs = message.paginated ? kPerPaginatedPageDwellMs : 0;
    const int aggregationBonusMs = qMax(0, message.fragmentCount - 1) * kPerAggregatedFragmentDwellMs;
    const int baselineMinimumMs = readableMinimumMsForText(traits, wrappedLines);
    const int computedDwellMs = (traits.charCount * kPerCharacterDwellMs)
        + ((wrappedLines - 1) * kPerWrappedLineDwellMs)
        + paginatedBonusMs
        + aggregationBonusMs;

    const int configuredCapMs = qBound(4200, m_settings.overlayVisibleMs, 6500);
    return qBound(kMinimumReadableDwellMs,
                  qMax(baselineMinimumMs, computedDwellMs),
                  qMax(kMinimumReadableDwellMs, configuredCapMs));
}

int OverlayWindow::maximumVisibilityDurationMs(const OverlayMessage &message, const int lineCount) const
{
    return dwellDurationMs(message, lineCount);
}

int OverlayWindow::provisionalVisibilityDurationMs(const OverlayMessage &message, const int lineCount) const
{
    const int comfortDurationMs = dwellDurationMs(message, lineCount);
    return qBound(kMinimumProvisionalVisibilityMs,
                  qMax(comfortDurationMs, minimumReadableDwellMs(message, lineCount)) + kProvisionalVisibilityGraceMs,
                  kMaximumProvisionalVisibilityMs);
}

int OverlayWindow::currentLineElapsedMs() const
{
    return m_currentLineTimer.isValid()
        ? qMax(0, static_cast<int>(m_currentLineTimer.elapsed()))
        : 0;
}
int OverlayWindow::aggregationHoldMs(const OverlayMessage &message) const
{
    const TextTraits traits = describeText(message.text);
    if (message.fragmentCount >= 2)
    {
        return kSettledAggregationHoldMs;
    }
    if (traits.tiny)
    {
        return kTinyFragmentHoldMs;
    }
    if (traits.shortish)
    {
        return kShortFragmentHoldMs;
    }

    return 120;
}

bool OverlayWindow::shouldHoldForAggregation(const OverlayMessage &message) const
{
    if (message.paginated || message.text.contains(QLatin1Char('\n')))
    {
        return false;
    }

    const TextTraits traits = describeText(message.text);
    if (traits.longish)
    {
        return false;
    }

    if (message.fragmentCount == 1
        && ((message.provisional && shouldDisplayProvisionalImmediately(message.text))
            || traits.endsStrongTerminal))
    {
        return false;
    }

    if (traits.tiny)
    {
        return true;
    }

    if (!traits.shortish)
    {
        return false;
    }

    return !traits.endsStrongTerminal;
}

OverlayWindow::SubtitleContinuityKind OverlayWindow::classifySubtitleContinuity(const OverlayMessage &current,
                                                                                const OverlayMessage &candidate) const
{
    if (current.compositionId > 0 || candidate.compositionId > 0)
    {
        return current.compositionId > 0 && current.compositionId == candidate.compositionId
            ? SubtitleContinuityKind::SameComposedUnit
            : SubtitleContinuityKind::NewUnit;
    }

    if (current.paginated || candidate.paginated)
    {
        return current.paginated && candidate.paginated && isSamePresentationChain(current, candidate)
            ? SubtitleContinuityKind::SameComposedUnit
            : SubtitleContinuityKind::NewUnit;
    }

    if (!isSamePresentationChain(current, candidate))
    {
        return SubtitleContinuityKind::NewUnit;
    }

    if (current.aggregated || candidate.aggregated)
    {
        return SubtitleContinuityKind::NewUnit;
    }

    if (qMax(1, current.fragmentCount) != 1 || qMax(1, candidate.fragmentCount) != 1)
    {
        return SubtitleContinuityKind::NewUnit;
    }

    if (isSentenceCompleteSubtitleText(current.text))
    {
        return SubtitleContinuityKind::NewUnit;
    }

    return SubtitleContinuityKind::SameUnfinishedUnit;
}

bool OverlayWindow::isSentenceCompleteSubtitleText(const QString &text) const
{
    const QString normalized = Utility::normalizeDisplayText(text);
    if (normalized.isEmpty())
    {
        return false;
    }

    int index = normalized.size() - 1;
    while (index >= 0 && normalized.at(index).isSpace())
    {
        --index;
    }

    while (index >= 0 && isSentenceClosingGlyph(normalized.at(index)))
    {
        --index;
    }

    return index >= 0 && isStrongTerminalPunctuation(normalized.at(index));
}

bool OverlayWindow::shouldMergeMessages(const OverlayMessage &leading,
                                        const OverlayMessage &trailing,
                                        const qint64 gapMs) const
{
    const QString left = Utility::normalizeDisplayText(leading.text);
    const QString right = Utility::normalizeDisplayText(trailing.text);
    if (left.isEmpty() || right.isEmpty())
    {
        return false;
    }

    if (Utility::normalizeComparableText(left) == Utility::normalizeComparableText(right))
    {
        return false;
    }

    if (classifySubtitleContinuity(leading, trailing) != SubtitleContinuityKind::SameUnfinishedUnit)
    {
        return false;
    }

    if (!leading.provisional && !trailing.provisional)
    {
        const bool sameTurn =
            !leading.turnId.trimmed().isEmpty()
            && !trailing.turnId.trimmed().isEmpty()
            && leading.turnId.compare(trailing.turnId, Qt::CaseInsensitive) == 0;
        const bool sameSpeakerSlot =
            leading.speakerSlot <= 0
            || trailing.speakerSlot <= 0
            || leading.speakerSlot == trailing.speakerSlot;
        const bool sameLogicalRequestId =
            !leading.logicalRequestId.trimmed().isEmpty()
            && !trailing.logicalRequestId.trimmed().isEmpty()
            && leading.logicalRequestId.compare(trailing.logicalRequestId, Qt::CaseInsensitive) == 0;
        const bool sameSourceRevision =
            leading.sourceRevision > 0
            && trailing.sourceRevision > 0
            && leading.sourceRevision == trailing.sourceRevision;
        if (!sameTurn || !sameSpeakerSlot || !sameLogicalRequestId || !sameSourceRevision)
        {
            logDebug(kOverlayCategory,
                     QStringLiteral("Rejected final subtitle merge: left_chain=%1 right_chain=%2 left_turn=%3 right_turn=%4 left_slot=%5 right_slot=%6 left_rev=%7 right_rev=%8 reason=%9")
                         .arg(leading.logicalRequestId)
                         .arg(trailing.logicalRequestId)
                         .arg(leading.turnId)
                         .arg(trailing.turnId)
                         .arg(leading.speakerSlot)
                         .arg(trailing.speakerSlot)
                         .arg(leading.sourceRevision)
                         .arg(trailing.sourceRevision)
                         .arg(!sameTurn
                                  ? QStringLiteral("turn_mismatch")
                                  : (!sameSpeakerSlot
                                         ? QStringLiteral("speaker_slot_mismatch")
                                         : (!sameLogicalRequestId
                                                ? QStringLiteral("logical_request_mismatch")
                                                : QStringLiteral("source_revision_mismatch")))));
            return false;
        }
    }

    const TextTraits leftTraits = describeText(left);
    const TextTraits rightTraits = describeText(right);
    const int totalFragments = qMax(1, leading.fragmentCount) + qMax(1, trailing.fragmentCount);
    const int combinedChars = leftTraits.charCount + rightTraits.charCount;
    if (totalFragments > kMaximumMergedFragments || combinedChars > kMaximumMergedChars)
    {
        return false;
    }

    if (gapMs < 0 || gapMs > kAggregationLooseGapMs)
    {
        return false;
    }

    const bool explicitContinuationBoundary = leftTraits.endsSoftContinuation || rightTraits.startsJoinPunctuation;
    if (!explicitContinuationBoundary)
    {
        return false;
    }

    return gapMs <= kAggregationLooseGapMs;
}

OverlayWindow::OverlayMessage OverlayWindow::mergeMessages(const OverlayMessage &leading,
                                                           const OverlayMessage &trailing) const
{
    OverlayMessage merged = leading;
    merged.text = joinSubtitleText(Utility::normalizeDisplayText(leading.text),
                                   Utility::normalizeDisplayText(trailing.text));
    merged.preferredContentWidth = 0;
    merged.preferredLineCount = 0;
    merged.fragmentCount = qMax(1, leading.fragmentCount) + qMax(1, trailing.fragmentCount);
    merged.paginated = false;
    merged.aggregated = true;
    merged.renderedText.clear();
    merged.dialogueFrame = leading.dialogueFrame && trailing.dialogueFrame;
    merged.dialogueSlotCount = qMax(leading.dialogueSlotCount, trailing.dialogueSlotCount);
    merged.updatedAtMs = qMax(leading.updatedAtMs, trailing.updatedAtMs);
    merged.compositionId = 0;
    merged.compositionIndex = 0;
    merged.compositionCount = 1;
    return merged;
}

bool OverlayWindow::isSamePresentationChain(const OverlayMessage &left, const OverlayMessage &right) const
{
    if (hasSameSubtitleUnit(left, right))
    {
        return true;
    }

    if (left.sequence <= 0 || right.sequence <= 0 || left.sequence != right.sequence)
    {
        return false;
    }

    const QString leftTurnId = left.turnId.trimmed();
    const QString rightTurnId = right.turnId.trimmed();
    if (!leftTurnId.isEmpty() || !rightTurnId.isEmpty())
    {
        if (leftTurnId.isEmpty()
            || rightTurnId.isEmpty()
            || leftTurnId.compare(rightTurnId, Qt::CaseInsensitive) != 0)
        {
            return false;
        }
    }

    if (left.speakerSlot > 0 && right.speakerSlot > 0 && left.speakerSlot != right.speakerSlot)
    {
        return false;
    }

    if (left.logicalRequestId.trimmed().isEmpty() || right.logicalRequestId.trimmed().isEmpty())
    {
        return true;
    }

    return left.logicalRequestId.compare(right.logicalRequestId, Qt::CaseInsensitive) == 0;
}

bool OverlayWindow::hasSameSubtitleUnit(const OverlayMessage &left, const OverlayMessage &right) const
{
    return !left.subtitleUnitId.trimmed().isEmpty()
        && !right.subtitleUnitId.trimmed().isEmpty()
        && left.subtitleUnitId.compare(right.subtitleUnitId, Qt::CaseInsensitive) == 0;
}

OverlayWindow::OverlayUnitDecision OverlayWindow::classifyOverlayUnitUpdate(const OverlayMessage &current,
                                                                            const OverlayMessage &candidate) const
{
    OverlayUnitDecision decision;
    if (hasSameSubtitleUnit(current, candidate))
    {
        decision.sameUnit = true;
        decision.reason = QStringLiteral("same_subtitle_unit_id");
    }

    const QString currentTokenComparable = Utility::normalizeComparableText(current.text);
    const QString candidateTokenComparable = Utility::normalizeComparableText(candidate.text);
    decision.identical = !currentTokenComparable.isEmpty()
        && currentTokenComparable == candidateTokenComparable;

    if (decision.sameUnit)
    {
        if (!current.provisional
            && !candidate.provisional
            && (candidate.revisionKind.compare(QStringLiteral("RefinedFinal"), Qt::CaseInsensitive) == 0
                || candidate.commitKind.compare(QStringLiteral("refinement"), Qt::CaseInsensitive) == 0)
            && isNearIdenticalSubtitleUpdate(current.text, candidate.text))
        {
            decision.identical = true;
            decision.reason = QStringLiteral("near_identical_refinement");
        }
        if (decision.identical)
        {
            if (decision.reason != QStringLiteral("near_identical_refinement"))
            {
                decision.reason = QStringLiteral("same_logical_unit_id_identical_text");
            }
        }
        return decision;
    }

    decision.reason = QStringLiteral("distinct_subtitle_unit_id");
    return decision;
}

QString OverlayWindow::ensureOverlayUnitId(OverlayMessage *message)
{
    if (message == nullptr)
    {
        return {};
    }

    if (message->subtitleUnitId.trimmed().isEmpty())
    {
        message->subtitleUnitId = QStringLiteral("overlay-unit-%1").arg(m_nextOverlaySubtitleUnitId++);
    }

    return message->subtitleUnitId;
}

void OverlayWindow::preserveOverlayUnitId(OverlayMessage *message, const OverlayMessage &matched) const
{
    if (message == nullptr)
    {
        return;
    }

    if (!matched.subtitleUnitId.trimmed().isEmpty())
    {
        message->subtitleUnitId = matched.subtitleUnitId;
    }
}

void OverlayWindow::showStreamingSubtitle(const StreamingOverlayLine &line)
{
    const QString subtitleUnitId = QStringLiteral("streaming-%1").arg(line.sourceItemId.trimmed());
    const QString revisionKind = line.isFinal ? QStringLiteral("streaming_final") : QStringLiteral("streaming_preview");
    const QString revisionId = QStringLiteral("%1-r%2-%3")
        .arg(subtitleUnitId,
             QString::number(line.sourceRevision),
             line.isFinal ? QStringLiteral("final") : QStringLiteral("preview"));
    beginAuthorizedCommitGatePublish();
    updateOrCreateSubtitleUnit(subtitleUnitId,
                               line.arabicText,
                               line.sourceItemId,
                               QString(),
                               line.pipelineSessionKey,
                               QString(),
                               0,
                               false,
                               line.pipelineSessionId,
                               line.sourceRevision,
                               line.isPreview,
                               true,
                               revisionId,
                               revisionKind,
                               line.displayMode,
                               QString(),
                               line.pipelineSessionKey,
                               line.pipelineSessionId,
                               line.isFinal ? QStringLiteral("streaming_final") : QStringLiteral("streaming_preview"),
                               true);
    endAuthorizedCommitGatePublish();
}

void OverlayWindow::logOverlayUnitEvent(const QString &event,
                                        const QString &unitId,
                                        const int oldTextLength,
                                        const int newTextLength,
                                        const QString &reason,
                                        const QString &action,
                                        const OverlayMessage &message,
                                        const qint64 oldSourceSequenceId) const
{
    logInfo(kLatencyCategory,
            QStringLiteral("%1 unit=%2 old_len=%3 new_len=%4 reason=%5 action=%6 revision=%7 kind=%8 maturity=%9 chain=%10 seq=%11 rev=%12 provisional=%13")
                .arg(event,
                     unitId.trimmed().isEmpty() ? QStringLiteral("-") : unitId,
                     QString::number(oldTextLength),
                     QString::number(newTextLength),
                     reason,
                     action,
                     message.revisionId.trimmed().isEmpty() ? QStringLiteral("-") : message.revisionId,
                     message.revisionKind.trimmed().isEmpty() ? QStringLiteral("-") : message.revisionKind,
                     message.sourceMaturity.trimmed().isEmpty() ? QStringLiteral("-") : message.sourceMaturity,
                     message.logicalRequestId.trimmed().isEmpty() ? QStringLiteral("-") : message.logicalRequestId,
                     QString::number(message.sequence),
                     QString::number(message.sourceRevision),
                     message.provisional ? QStringLiteral("1") : QStringLiteral("0")));
    const QString overlayUnitId = unitId.trimmed().isEmpty() ? QStringLiteral("-") : unitId.trimmed();
    const QString speechEpochId = message.speechEpochId.trimmed().isEmpty()
        ? (message.logicalRequestId.trimmed().isEmpty() ? QStringLiteral("-") : message.logicalRequestId.trimmed())
        : message.speechEpochId.trimmed();
    const QString commitKind = message.commitKind.trimmed().isEmpty()
        ? (message.sourceMaturity.trimmed().isEmpty() ? (message.provisional ? QStringLiteral("preview") : QStringLiteral("final")) : message.sourceMaturity.trimmed())
        : message.commitKind.trimmed();
    if (event == QStringLiteral("OVERLAY_UNIT_CREATE"))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[OVERLAY_UNIT_CREATE] overlay_unit_id=%1 speech_epoch_id=%2 source_sequence_id=%3 commit_kind=%4")
                    .arg(overlayUnitId,
                         speechEpochId,
                         QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision),
                         commitKind));
        logInfo(kLatencyCategory,
                QStringLiteral("TAIL_FIRST_TRACE stage=overlay_publish raw_stt='-' stt_status=%1 source_sequence_id=%2 commit_decision=%3 request_id=- response_id=- overlay_unit_id=%4 overlay_action=create text_len=%5")
                    .arg(message.provisional ? QStringLiteral("preview") : QStringLiteral("final"),
                         QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision),
                         commitKind,
                         overlayUnitId,
                         QString::number(newTextLength)));
    }
    else if (event == QStringLiteral("OVERLAY_UNIT_UPDATE") || event == QStringLiteral("OVERLAY_UNIT_REFRESH"))
    {
        const qint64 resolvedOldSequenceId = oldSourceSequenceId > 0
            ? oldSourceSequenceId
            : (message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision);
        logInfo(kLatencyCategory,
                QStringLiteral("[OVERLAY_UNIT_UPDATE] overlay_unit_id=%1 speech_epoch_id=%2 old_sequence_id=%3 new_sequence_id=%4 commit_kind=%5")
                    .arg(overlayUnitId,
                         speechEpochId,
                         QString::number(resolvedOldSequenceId),
                         QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision),
                         commitKind));
        logInfo(kLatencyCategory,
                QStringLiteral("TAIL_FIRST_TRACE stage=overlay_publish raw_stt='-' stt_status=%1 source_sequence_id=%2 commit_decision=%3 request_id=- response_id=- overlay_unit_id=%4 overlay_action=%5 old_source_sequence_id=%6 text_len=%7")
                    .arg(message.provisional ? QStringLiteral("preview") : QStringLiteral("final"),
                         QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision),
                         commitKind,
                         overlayUnitId,
                         action,
                         QString::number(resolvedOldSequenceId),
                         QString::number(newTextLength)));
    }
    else if (event == QStringLiteral("OVERLAY_UNIT_FINALIZE"))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("[OVERLAY_UNIT_REPLACE_FINAL] overlay_unit_id=%1 preview_sequence_id=%2 final_sequence_id=%3")
                    .arg(overlayUnitId,
                         message.supersedesRevisionId.trimmed().isEmpty() ? QStringLiteral("-") : message.supersedesRevisionId.trimmed(),
                         QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sourceRevision)));
    }
}

void OverlayWindow::copyRevisionMetadata(OverlayMessage *target, const OverlayMessage &source) const
{
    if (target == nullptr)
    {
        return;
    }
    target->subtitleUnitId = source.subtitleUnitId;
    target->revisionId = source.revisionId;
    target->revisionKind = source.revisionKind;
    target->sourceMaturity = source.sourceMaturity;
    target->supersedesRevisionId = source.supersedesRevisionId;
    target->speechEpochId = source.speechEpochId;
    target->sourceSequenceId = source.sourceSequenceId;
    target->commitKind = source.commitKind;
    target->controllerApprovedForDisplay = source.controllerApprovedForDisplay;
}

bool OverlayWindow::shouldResetDialogueFrameForMessage(const OverlayMessage &message) const
{
    if (!isDialogueTurnMessage(message))
    {
        return false;
    }

    if (!m_hasCurrentMessage || !m_currentMessage.dialogueFrame)
    {
        return false;
    }

    return !isSamePresentationChain(m_currentMessage, message);
}

bool OverlayWindow::isCumulativeSameLineGrowth(const OverlayMessage &current,
                                               const OverlayMessage &candidate) const
{
    if (!current.provisional
        || current.paginated
        || current.aggregated
        || current.fragmentCount != 1
        || current.compositionIndex > 0
        || classifySubtitleContinuity(current, candidate) != SubtitleContinuityKind::SameUnfinishedUnit)
    {
        return false;
    }

    if (current.sourceRevision > 0
        && candidate.sourceRevision > 0
        && candidate.sourceRevision < current.sourceRevision)
    {
        return false;
    }

    if (candidate.sourceRevision == current.sourceRevision
        && candidate.provisional == current.provisional)
    {
        return false;
    }

    const QString currentDisplay = Utility::normalizeDisplayText(current.text);
    const QString candidateDisplay = Utility::normalizeDisplayText(candidate.text);
    if (currentDisplay.isEmpty()
        || candidateDisplay.isEmpty()
        || currentDisplay == candidateDisplay)
    {
        return false;
    }

    if (candidateDisplay.size() < currentDisplay.size()
        && simplifiedWordCount(candidateDisplay) <= simplifiedWordCount(currentDisplay))
    {
        return false;
    }

    const QString growthSuffix = comparableForwardGrowthSuffix(currentDisplay, candidateDisplay);
    if (growthSuffix.isEmpty())
    {
        return false;
    }

    const QString visibleGrowthSuffix = visibleForwardGrowthSuffix(currentDisplay, candidateDisplay);
    if (visibleGrowthSuffix.isEmpty() || growthSuffixStartsNewSentenceUnit(visibleGrowthSuffix))
    {
        return false;
    }

    const int currentComparableWordCount =
        simplifiedWordCount(Utility::normalizeComparableText(currentDisplay));
    const int appendedComparableWordCount = simplifiedWordCount(growthSuffix);
    if (currentComparableWordCount <= 1 && appendedComparableWordCount > 2)
    {
        return false;
    }

    return true;
}

bool OverlayWindow::shouldComposeIntoSubtitleUnits(const OverlayMessage &message) const
{
    if (message.paginated || message.compositionCount > 1)
    {
        return false;
    }

    const QString text = Utility::normalizeDisplayText(message.text);
    if (text.isEmpty() || text.contains(QLatin1Char('\n'))
        || text.size() < (kSubtitleComposerMinimumChunkChars + kSubtitleComposerMinimumRemainderChars))
    {
        return false;
    }

    const OverlayLayout layout = measureCompositionLayout(message, currentScreenGeometry());
    return shouldSplitMeasuredLayout(layout);
}

bool OverlayWindow::shouldSplitMeasuredLayout(const OverlayLayout &layout) const
{
    return layout.exceedsMaximumHeight
        || layout.lineCount > kSubtitleComposerEmergencyMaxLines
        || (layout.widthExhausted && layout.lineCount > kSubtitleComposerPreferredMaxLines);
}

OverlayWindow::OverlayLayout OverlayWindow::measureCompositionLayout(const OverlayMessage &message,
                                                                    const QRect &availableGeometry) const
{
    OverlayLayout layout = measureTextLayout(message.text,
                                             availableGeometry,
                                             message.preferredContentWidth);
    if (message.preferredContentWidth <= 0)
    {
        return layout;
    }

    const bool widthPressure = layout.exceedsMaximumHeight
        || layout.lineCount > kSubtitleComposerPreferredMaxLines;
    if (!widthPressure)
    {
        return layout;
    }

    const OverlayLayout expandedLayout = measureTextLayout(message.text, availableGeometry);
    const bool canWiden = expandedLayout.contentWidth > layout.contentWidth
        && (expandedLayout.lineCount <= layout.lineCount || layout.exceedsMaximumHeight);
    return canWiden ? expandedLayout : layout;
}

QList<OverlayWindow::OverlayMessage> OverlayWindow::composeSubtitleUnits(const OverlayMessage &message)
{
    OverlayMessage baseMessage = message;
    baseMessage.text = paragraphSubtitleText(baseMessage.text);

    QList<OverlayMessage> units;
    baseMessage.preferredLineCount = 0;
    baseMessage.paginated = false;
    baseMessage.compositionId = 0;
    baseMessage.compositionIndex = 0;
    baseMessage.compositionCount = 1;

    units.append(baseMessage);
    return units;
}

QList<OverlayWindow::OverlayMessage> OverlayWindow::preparePresentationMessages(const OverlayMessage &message)
{
    const QList<OverlayMessage> preparedMessages = composeSubtitleUnits(message);
    if (preparedMessages.size() > 1)
    {
        logDebug(kOverlayCategory,
                 QStringLiteral("Prepared %1 subtitle units at overlay intake: %2")
                     .arg(preparedMessages.size())
                     .arg(previewTextForLog(message.text)));
    }

    return preparedMessages;
}

int OverlayWindow::findSubtitleSplitIndex(const QString &text,
                                          const QRect &availableGeometry,
                                          const int preferredContentWidth) const
{
    struct SplitCandidate
    {
        int index = -1;
        int priority = 0;
    };

    QList<SplitCandidate> candidates;
    auto appendCandidate = [&](const int splitIndex) {
        if (splitIndex <= 0 || splitIndex >= text.size())
        {
            return;
        }

        const int priority = boundaryPriorityForSplit(text, splitIndex);
        if (priority <= 0)
        {
            return;
        }

        if (!candidates.isEmpty() && candidates.back().index == splitIndex)
        {
            candidates.back().priority = qMax(candidates.back().priority, priority);
            return;
        }

        SplitCandidate candidate;
        candidate.index = splitIndex;
        candidate.priority = priority;
        candidates.append(candidate);
    };

    for (int index = 1; index < text.size(); ++index)
    {
        const QChar previous = text.at(index - 1);
        if (previous.isSpace() || isSoftContinuationPunctuation(previous) || isStrongTerminalPunctuation(previous))
        {
            appendCandidate(index);
        }
    }

    const int midpoint = text.size() / 2;
    const int preferredSplitChars = qMin(kSubtitleComposerHardTargetChars,
                                         qMax(kSubtitleComposerSoftTargetChars, midpoint));
    auto chooseCandidate = [&](const int minimumPriority, const int maximumLines) {
        int bestIndex = -1;
        int bestScore = std::numeric_limits<int>::min();
        const int targetLines = qMin(maximumLines, kSubtitleComposerPreferredMaxLines);
        for (const SplitCandidate &candidate : candidates)
        {
            if (candidate.priority < minimumPriority)
            {
                continue;
            }

            const QString prefix = Utility::normalizeDisplayText(text.left(candidate.index));
            const QString remainder = Utility::normalizeDisplayText(text.mid(candidate.index));
            if (prefix.size() < kSubtitleComposerMinimumChunkChars
                || remainder.size() < kSubtitleComposerMinimumRemainderChars)
            {
                continue;
            }

            const OverlayLayout prefixLayout = measureTextLayout(prefix,
                                                                 availableGeometry,
                                                                 preferredContentWidth);
            if (prefixLayout.exceedsMaximumHeight || prefixLayout.lineCount > maximumLines)
            {
                continue;
            }

            const OverlayLayout remainderLayout = measureTextLayout(remainder,
                                                                    availableGeometry,
                                                                    preferredContentWidth);

            int score = candidate.priority * 1000;
            score -= qAbs(prefixLayout.lineCount - targetLines) * 260;
            if (prefixLayout.lineCount == targetLines)
            {
                score += 180;
            }
            score -= qAbs(prefix.size() - preferredSplitChars) * 2;
            score -= qAbs(candidate.index - midpoint) * 4;

            if (!remainderLayout.exceedsMaximumHeight
                && remainderLayout.lineCount <= kSubtitleComposerPreferredMaxLines)
            {
                score += 240;
            }
            else if (!remainderLayout.exceedsMaximumHeight
                     && remainderLayout.lineCount <= maximumLines)
            {
                score += 120;
            }
            else if (!remainderLayout.exceedsMaximumHeight)
            {
                score += 40;
            }
            else
            {
                score -= 180;
            }

            const TextTraits tailTraits = describeText(remainder);
            if (tailTraits.discourseStarter || tailTraits.continuationLike)
            {
                score += 140;
            }
            if (remainder.size() < (kSubtitleComposerMinimumRemainderChars + 12))
            {
                score -= 120;
            }

            if (score > bestScore || (score == bestScore && candidate.index > bestIndex))
            {
                bestScore = score;
                bestIndex = candidate.index;
            }
        }

        return bestIndex;
    };

    const int strongBoundaryIndex = chooseCandidate(3, kSubtitleComposerPreferredMaxLines);
    if (strongBoundaryIndex >= 0)
    {
        return strongBoundaryIndex;
    }

    const int softBoundaryIndex = chooseCandidate(2, kSubtitleComposerPreferredMaxLines);
    if (softBoundaryIndex >= 0)
    {
        return softBoundaryIndex;
    }

    const int whitespaceBoundaryIndex = chooseCandidate(1, kSubtitleComposerPreferredMaxLines);
    if (whitespaceBoundaryIndex >= 0)
    {
        return whitespaceBoundaryIndex;
    }

    const int emergencyBoundaryIndex = chooseCandidate(1, kSubtitleComposerEmergencyMaxLines);
    if (emergencyBoundaryIndex >= 0)
    {
        return emergencyBoundaryIndex;
    }

    return -1;
}

bool OverlayWindow::appendPendingMessage(const OverlayMessage &message, const QString &context)
{
    QList<OverlayMessage> messages;
    messages.append(message);
    return queuePendingMessages(messages, context, false);
}

bool OverlayWindow::appendPendingMessages(const QList<OverlayMessage> &messages, const QString &context)
{
    return queuePendingMessages(messages, context, false);
}

bool OverlayWindow::prependPendingMessage(const OverlayMessage &message, const QString &context)
{
    QList<OverlayMessage> messages;
    messages.append(message);
    return queuePendingMessages(messages, context, true);
}

bool OverlayWindow::prependPendingMessages(const QList<OverlayMessage> &messages, const QString &context)
{
    return queuePendingMessages(messages, context, true);
}

bool OverlayWindow::hasQueuedBacklog() const
{
    return !m_pendingQueue.isEmpty() || !m_spilloverQueue.isEmpty();
}

int OverlayWindow::totalQueuedBacklogCount() const
{
    return m_pendingQueue.size() + m_spilloverQueue.size();
}

QList<OverlayWindow::OverlayMessage> OverlayWindow::queuedBacklogMessages() const
{
    QList<OverlayMessage> combined;
    combined.reserve(totalQueuedBacklogCount());
    for (const OverlayMessage &queued : m_pendingQueue)
    {
        combined.append(queued);
    }
    for (const OverlayMessage &queued : m_spilloverQueue)
    {
        combined.append(queued);
    }
    return combined;
}

int OverlayWindow::queuedBacklogGroupSizeAt(const QList<OverlayMessage> &messages, const int index) const
{
    if (index < 0 || index >= messages.size())
    {
        return 0;
    }

    int groupSize = 1;
    while ((index + groupSize) < messages.size()
           && belongsToSameQueuedGroup(messages.at(index), messages.at(index + groupSize)))
    {
        ++groupSize;
    }

    return groupSize;
}

bool OverlayWindow::belongsToSameQueuedGroup(const OverlayMessage &left, const OverlayMessage &right) const
{
    if (left.compositionId > 0 || right.compositionId > 0)
    {
        return left.compositionId > 0 && left.compositionId == right.compositionId;
    }

    if (left.paginated || right.paginated)
    {
        return left.paginated && right.paginated && isSamePresentationChain(left, right);
    }

    return false;
}

int OverlayWindow::removeQueuedBacklogGroup(QList<OverlayMessage> &messages, const bool fromFront) const
{
    if (messages.isEmpty())
    {
        return 0;
    }

    int groupSize = 1;
    if (fromFront)
    {
        groupSize = queuedBacklogGroupSizeAt(messages, 0);
        messages.erase(messages.begin(), messages.begin() + groupSize);
        return groupSize;
    }

    const OverlayMessage &anchor = messages.back();
    int groupStart = messages.size() - 1;
    while (groupStart > 0 && belongsToSameQueuedGroup(messages.at(groupStart - 1), anchor))
    {
        --groupStart;
    }

    groupSize = messages.size() - groupStart;
    messages.erase(messages.begin() + groupStart, messages.end());
    return groupSize;
}

int OverlayWindow::messageFreshnessLifetimeMs(const OverlayMessage &message, const int queuedCount) const
{
    if (message.provisional)
    {
        return kProvisionalQueuedStaleAgeMs;
    }

    return queuedCount >= kQueuedBacklogPressureThreshold
        ? kPressureQueuedStaleAgeMs
        : kAbsoluteQueuedStaleAgeMs;
}

bool OverlayWindow::isQueuedMessageStale(const OverlayMessage &message,
                                         const qint64 nowMs,
                                         const int queuedCount) const
{
    if (message.controllerApprovedForDisplay)
    {
        return false;
    }
    if (message.updatedAtMs <= 0 || nowMs <= message.updatedAtMs)
    {
        return false;
    }

    return (nowMs - message.updatedAtMs) > messageFreshnessLifetimeMs(message, queuedCount);
}

void OverlayWindow::trimQueuedBacklogForFreshness(QList<OverlayMessage> &messages,
                                                  const bool prepend,
                                                  int *staleDroppedCount,
                                                  int *overflowDroppedCount) const
{
    int localStaleDrops = 0;
    int localOverflowDrops = 0;
    const qint64 nowMs = currentWallClockMs();
    const int originalQueuedCount = messages.size();

    if (!messages.isEmpty())
    {
        QList<OverlayMessage> retainedMessages;
        retainedMessages.reserve(messages.size());
        for (int index = 0; index < messages.size();)
        {
            const int groupSize = queuedBacklogGroupSizeAt(messages, index);
            const OverlayMessage &anchor = messages.at(index);
            if (isQueuedMessageStale(anchor, nowMs, originalQueuedCount))
            {
                localStaleDrops += groupSize;
                index += groupSize;
                continue;
            }

            for (int offset = 0; offset < groupSize; ++offset)
            {
                retainedMessages.append(messages.at(index + offset));
            }
            index += groupSize;
        }
        messages = retainedMessages;
    }

    while (messages.size() > kMaximumQueuedBacklogUnits)
    {
        localOverflowDrops += removeQueuedBacklogGroup(messages, !prepend);
    }

    if (staleDroppedCount != nullptr)
    {
        *staleDroppedCount = localStaleDrops;
    }
    if (overflowDroppedCount != nullptr)
    {
        *overflowDroppedCount = localOverflowDrops;
    }
}

bool OverlayWindow::pruneQueuedBacklogForFreshness(const QString &context,
                                                   const bool prepend,
                                                   const bool emitPressure)
{
    if (!hasQueuedBacklog())
    {
        return false;
    }

    QList<OverlayMessage> combined = queuedBacklogMessages();
    int staleDroppedCount = 0;
    int overflowDroppedCount = 0;
    trimQueuedBacklogForFreshness(combined, prepend, &staleDroppedCount, &overflowDroppedCount);
    if (staleDroppedCount <= 0 && overflowDroppedCount <= 0)
    {
        return false;
    }

    rebuildQueuedBacklog(combined);

    logWarning(kOverlayCategory,
               QStringLiteral("%1; visual capacity trim age_expired=%2 overflow=%3 queued=%4 pending=%5 spillover=%6")
                   .arg(context)
                   .arg(staleDroppedCount)
                   .arg(overflowDroppedCount)
                   .arg(combined.size())
                   .arg(m_pendingQueue.size())
                   .arg(m_spilloverQueue.size()));
    if (emitPressure)
    {
        emit queuePressureEvent(QStringLiteral("Overlay queue trimmed subtitle backlog for visual capacity pressure."));
    }
    return true;
}

void OverlayWindow::rebuildQueuedBacklog(const QList<OverlayMessage> &messages)
{
    m_pendingQueue.clear();
    m_spilloverQueue.clear();

    const int cappedCount = qMin(messages.size(), kMaximumQueuedBacklogUnits);
    for (int index = 0; index < cappedCount; ++index)
    {
        if (index < kPendingQueueCapacity)
        {
            m_pendingQueue.enqueue(messages.at(index));
        }
        else if (index < (kPendingQueueCapacity + kSpilloverQueueCapacity))
        {
            m_spilloverQueue.enqueue(messages.at(index));
        }
    }
}

void OverlayWindow::drainSpilloverIntoPendingQueue()
{
    while (m_pendingQueue.size() < kPendingQueueCapacity && !m_spilloverQueue.isEmpty())
    {
        m_pendingQueue.enqueue(m_spilloverQueue.dequeue());
    }
}

OverlayWindow::OverlayMessage &OverlayWindow::queuedBacklogTail()
{
    Q_ASSERT(hasQueuedBacklog());
    return m_spilloverQueue.isEmpty() ? m_pendingQueue.back() : m_spilloverQueue.back();
}

const OverlayWindow::OverlayMessage &OverlayWindow::queuedBacklogTail() const
{
    Q_ASSERT(hasQueuedBacklog());
    return m_spilloverQueue.isEmpty() ? m_pendingQueue.back() : m_spilloverQueue.back();
}

void OverlayWindow::removeQueuedBacklogTail()
{
    if (!m_spilloverQueue.isEmpty())
    {
        m_spilloverQueue.removeLast();
        return;
    }

    if (!m_pendingQueue.isEmpty())
    {
        m_pendingQueue.removeLast();
    }
}

int OverlayWindow::queuedCompositionMessageCount(const qint64 compositionId) const
{
    if (compositionId <= 0 || !hasQueuedBacklog())
    {
        return 0;
    }

    int count = 0;
    for (const OverlayMessage &queued : queuedBacklogMessages())
    {
        if (queued.compositionId == compositionId)
        {
            ++count;
        }
    }

    return count;
}

int OverlayWindow::preferredContentWidthForComposition(const qint64 compositionId) const
{
    if (compositionId <= 0)
    {
        return 0;
    }

    if (m_hasCurrentMessage
        && m_currentMessage.compositionId == compositionId
        && m_currentMessage.preferredContentWidth > 0)
    {
        return m_currentMessage.preferredContentWidth;
    }

    for (const OverlayMessage &queued : queuedBacklogMessages())
    {
        if (queued.compositionId == compositionId && queued.preferredContentWidth > 0)
        {
            return queued.preferredContentWidth;
        }
    }

    return 0;
}

bool OverlayWindow::queuePendingMessages(const QList<OverlayMessage> &messages,
                                         const QString &context,
                                         const bool prepend)
{
    QList<OverlayMessage> filteredMessages;
    filteredMessages.reserve(messages.size());
    for (const OverlayMessage &message : messages)
    {
        if (!message.text.isEmpty())
        {
            filteredMessages.append(message);
        }
    }

    if (filteredMessages.isEmpty())
    {
        return true;
    }

    QList<OverlayMessage> combined = queuedBacklogMessages();
    if (prepend)
    {
        combined = filteredMessages + combined;
    }
    else
    {
        for (const OverlayMessage &message : filteredMessages)
        {
            combined.append(message);
        }
    }

    int staleDroppedCount = 0;
    int overflowDroppedCount = 0;
    trimQueuedBacklogForFreshness(combined, prepend, &staleDroppedCount, &overflowDroppedCount);
    rebuildQueuedBacklog(combined);

    if (staleDroppedCount > 0 || overflowDroppedCount > 0)
    {
        logWarning(kOverlayCategory,
                   QStringLiteral("%1; visual capacity trim age_expired=%2 overflow=%3 queued=%4 pending=%5 spillover=%6 newest=%7")
                       .arg(context)
                       .arg(staleDroppedCount)
                       .arg(overflowDroppedCount)
                       .arg(combined.size())
                       .arg(m_pendingQueue.size())
                       .arg(m_spilloverQueue.size())
                       .arg(previewTextForLog(filteredMessages.back().text)));
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_VISUAL_CAPACITY_PRESSURE_DROP age_expired=%1 overflow=%2 queue_depth=%3 pending=%4 spillover=%5")
                    .arg(staleDroppedCount)
                    .arg(overflowDroppedCount)
                    .arg(combined.size())
                    .arg(m_pendingQueue.size())
                    .arg(m_spilloverQueue.size()));
        logInfo(kLatencyCategory,
                QStringLiteral("[OVERLAY_VISUAL_CAPACITY_PRESSURE_DROP] queue_state=age:%1 overflow:%2 queue_size=%3")
                    .arg(staleDroppedCount)
                    .arg(overflowDroppedCount)
                    .arg(combined.size()));
        PipelineDiagnostics::logEvent(QStringLiteral("queue_drop_detected"),
                                      {
                                          {QStringLiteral("sequence_id"), filteredMessages.isEmpty() ? 0 : filteredMessages.back().sequence},
                                          {QStringLiteral("translated_text_length"), filteredMessages.isEmpty() ? 0 : filteredMessages.back().text.size()},
                                          {QStringLiteral("queue_depth"), combined.size()},
                                          {QStringLiteral("reason"), QStringLiteral("overlay_visual_capacity_pressure")},
                                          {QStringLiteral("overlay_stale_drop_count"), staleDroppedCount},
                                          {QStringLiteral("overlay_overflow_drop_count"), overflowDroppedCount}
                                      });
        emit queuePressureEvent(
            QStringLiteral("Overlay queue trimmed subtitle backlog for visual capacity pressure."));
    }

    return true;
}

void OverlayWindow::displayPreparedMessageNow(const OverlayMessage &message,
                                              const bool resetOpacity,
                                              const QString &overflowContext)
{
    const QList<OverlayMessage> preparedMessages = preparePresentationMessages(message);
    prependPendingMessages(preparedMessages.mid(1), overflowContext);
    OverlayMessage firstMessage = preparedMessages.front();
    if (handleProgressiveOverlayPatch(&firstMessage))
    {
        return;
    }
    displayMessageNow(firstMessage, resetOpacity);
}

void OverlayWindow::replaceActiveCompositionChain(const OverlayMessage &message)
{
    OverlayMessage replacement = message;
    replacement.fragmentCount = m_currentMessage.fragmentCount;
    replacement.aggregated = m_currentMessage.aggregated;
    replacement.compositionId = m_currentMessage.compositionId;
    replacement.preferredContentWidth = m_currentMessage.preferredContentWidth;

    const QList<OverlayMessage> recomposedMessages = preparePresentationMessages(replacement);
    const int currentIndex = qBound(0, m_currentMessage.compositionIndex, recomposedMessages.size() - 1);
    const QList<OverlayMessage> replacementTailMessages = recomposedMessages.mid(currentIndex + 1);
    removeQueuedCompositionMessages(m_currentMessage.compositionId);
    prependPendingMessages(replacementTailMessages,
                           QStringLiteral("Pending queue saturated while refreshing subtitle composition"));
    displayMessageNow(recomposedMessages.at(currentIndex), false);
}

void OverlayWindow::replaceQueuedCompositionChain(const OverlayMessage &message, const qint64 compositionId)
{
    OverlayMessage replacement = message;
    replacement.compositionId = compositionId;
    replacement.preferredContentWidth = preferredContentWidthForComposition(compositionId);
    const QList<OverlayMessage> replacementMessages = preparePresentationMessages(replacement);
    removeQueuedCompositionMessages(compositionId);
    appendPendingMessages(replacementMessages,
                          QStringLiteral("Pending queue saturated while refreshing queued subtitle composition"));
    scheduleHideTimerForCurrentState();
}

void OverlayWindow::removeQueuedCompositionMessages(const qint64 compositionId)
{
    if (compositionId <= 0 || !hasQueuedBacklog())
    {
        return;
    }

    QList<OverlayMessage> retainedMessages;
    const QList<OverlayMessage> queuedMessages = queuedBacklogMessages();
    retainedMessages.reserve(queuedMessages.size());
    for (const OverlayMessage &queued : queuedMessages)
    {
        if (queued.compositionId != compositionId)
        {
            retainedMessages.append(queued);
        }
    }

    rebuildQueuedBacklog(retainedMessages);
}

void OverlayWindow::removeQueuedPresentationChainMessages(const OverlayMessage &message, const bool provisionalOnly)
{
    if (!hasQueuedBacklog())
    {
        return;
    }

    QList<OverlayMessage> retainedMessages;
    const QList<OverlayMessage> queuedMessages = queuedBacklogMessages();
    retainedMessages.reserve(queuedMessages.size());
    for (const OverlayMessage &queued : queuedMessages)
    {
        const bool sameComposition = message.compositionId > 0 && queued.compositionId == message.compositionId;
        const bool sameChain = sameComposition || isSamePresentationChain(queued, message);
        if ((!provisionalOnly || queued.provisional) && sameChain)
        {
            continue;
        }

        retainedMessages.append(queued);
    }

    rebuildQueuedBacklog(retainedMessages);
}

void OverlayWindow::enqueueMessage(const OverlayMessage &message)
{
    const QList<OverlayMessage> preparedMessages = preparePresentationMessages(message);
    const OverlayMessage &firstMessage = preparedMessages.front();
    const QString overflowContext = preparedMessages.size() > 1
        ? QStringLiteral("Pending queue overflow while staging subtitle units")
        : QStringLiteral("Pending queue overflow");

    const bool fadingOut = m_opacityAnimation->state() == QAbstractAnimation::Running
        && m_opacityAnimation->endValue().toReal() <= 0.01;
    const bool canDisplayImmediately = fadingOut
        || !m_hasCurrentMessage
        || (!isVisible() && windowOpacity() <= 0.01 && !m_hideTimer->isActive());
    if (canDisplayImmediately)
    {
        const QList<OverlayMessage> continuationMessages = preparedMessages.mid(1);
        if (!continuationMessages.isEmpty()
            && !prependPendingMessages(continuationMessages, overflowContext))
        {
            logWarning(kOverlayCategory,
                       QStringLiteral("Pending queue overflow while staging subtitle units; deferred the full subtitle batch instead of showing a partial line: %1")
                           .arg(previewTextForLog(firstMessage.text)));
            if (prependPendingMessages(preparedMessages, overflowContext) && !m_pendingQueue.isEmpty())
            {
                const OverlayMessage stagedMessage = m_pendingQueue.dequeue();
                displayMessageNow(stagedMessage, true);
            }
            return;
        }

        OverlayMessage firstDisplayMessage = firstMessage;
        if (handleProgressiveOverlayPatch(&firstDisplayMessage))
        {
            return;
        }
        displayMessageNow(firstDisplayMessage, true);
        return;
    }

    if (!firstMessage.controllerApprovedForDisplay
        && preparedMessages.size() == 1
        && hasQueuedBacklog()
        && Utility::normalizeComparableText(queuedBacklogTail().text)
            == Utility::normalizeComparableText(firstMessage.text))
    {
        return;
    }

    if (appendPendingMessages(preparedMessages, overflowContext))
    {
        scheduleHideTimerForCurrentState();
    }
}

void OverlayWindow::startAssemblingMessage(const OverlayMessage &message)
{
    m_assemblingMessage = message;
    m_hasAssemblingMessage = true;
    m_assemblyLifetimeTimer.restart();
    m_assemblyGapTimer.restart();
    scheduleAssemblyFlush();
}

void OverlayWindow::scheduleAssemblyFlush()
{
    if (!m_hasAssemblingMessage)
    {
        return;
    }

    if (!m_assemblyLifetimeTimer.isValid())
    {
        m_assemblyLifetimeTimer.restart();
    }

    const int remainingWindowMs = qMax(1, kMaximumAssemblyWindowMs - static_cast<int>(m_assemblyLifetimeTimer.elapsed()));
    const int requestedHoldMs = qMax(1, aggregationHoldMs(m_assemblingMessage));
    const int delayMs = qMin(requestedHoldMs, remainingWindowMs);
    if (delayMs <= 1)
    {
        flushAssemblingMessage();
        return;
    }

    m_assemblyTimer->start(delayMs);
}

void OverlayWindow::flushAssemblingMessage()
{
    if (!m_hasAssemblingMessage)
    {
        return;
    }

    m_assemblyTimer->stop();

    const OverlayMessage assembled = m_assemblingMessage;
    m_assemblingMessage = OverlayMessage{};
    m_hasAssemblingMessage = false;
    m_assemblyLifetimeTimer.invalidate();
    m_assemblyGapTimer.invalidate();

    if (assembled.text.isEmpty())
    {
        return;
    }

    if (tryMergeIntoQueuedMessage(assembled))
    {
        return;
    }

    enqueueMessage(assembled);
}

bool OverlayWindow::tryAbsorbIntoAssemblingMessage(const OverlayMessage &message)
{
    if (!m_hasAssemblingMessage)
    {
        return false;
    }

    const qint64 gapMs = m_assemblyGapTimer.isValid() ? m_assemblyGapTimer.elapsed() : kAggregationLooseGapMs + 1;
    if (!shouldMergeMessages(m_assemblingMessage, message, gapMs))
    {
        return false;
    }

    m_assemblingMessage = mergeMessages(m_assemblingMessage, message);
    m_assemblyGapTimer.restart();

    logDebug(kOverlayCategory,
             QStringLiteral("Aggregated tightly adjacent overlay fragment: %1")
                 .arg(previewTextForLog(m_assemblingMessage.text)));

    if (m_assemblingMessage.fragmentCount >= kMaximumMergedFragments
        || (m_assemblyLifetimeTimer.isValid()
            && m_assemblyLifetimeTimer.elapsed() >= kMaximumAssemblyWindowMs))
    {
        flushAssemblingMessage();
        return true;
    }

    scheduleAssemblyFlush();
    return true;
}

bool OverlayWindow::tryMergeIntoQueuedMessage(const OverlayMessage &message)
{
    pruneQueuedBacklogForFreshness(QStringLiteral("Trimmed queued subtitles for visual capacity before merging into the queued overlay tail"),
                                   false,
                                   false);
    if (!hasQueuedBacklog() || message.paginated || message.provisional)
    {
        return false;
    }

    OverlayMessage &queued = queuedBacklogTail();
    if (queued.paginated || queued.compositionId > 0 || queued.provisional)
    {
        return false;
    }

    const qint64 gapMs = queued.updatedAtMs > 0 && message.updatedAtMs > 0
        ? qMax<qint64>(0, message.updatedAtMs - queued.updatedAtMs)
        : kAggregationLooseGapMs + 1;
    if (!shouldMergeMessages(queued, message, gapMs))
    {
        return false;
    }

    queued = mergeMessages(queued, message);
    logDebug(kOverlayCategory,
             QStringLiteral("Merged continuation into queued overlay entry: %1")
                 .arg(previewTextForLog(queued.text)));
    return true;
}

bool OverlayWindow::tryDisplayCurrentMessageAsCumulativeGrowth(const OverlayMessage &message,
                                                               const QString &overflowContext)
{
    if (!m_hasCurrentMessage || !isCumulativeSameLineGrowth(m_currentMessage, message))
    {
        return false;
    }

    if (m_currentMessage.provisional
        && message.provisional
        && !isMaterialProvisionalImprovement(m_currentMessage.text, message.text))
    {
        return false;
    }

    if (m_hasAssemblingMessage && isSamePresentationChain(m_assemblingMessage, message))
    {
        m_assemblyTimer->stop();
        m_assemblingMessage = OverlayMessage{};
        m_hasAssemblingMessage = false;
        m_assemblyLifetimeTimer.invalidate();
        m_assemblyGapTimer.invalidate();
    }

    OverlayMessage growthMessage = message;
    growthMessage.fragmentCount = m_currentMessage.fragmentCount;
    growthMessage.aggregated = m_currentMessage.aggregated;

    logDebug(kOverlayCategory,
             QStringLiteral("Applied cumulative same-line subtitle growth in place: chain=%1 seq=%2 rev=%3 -> %4")
                 .arg(growthMessage.logicalRequestId)
                 .arg(growthMessage.sequence)
                 .arg(m_currentMessage.sourceRevision)
                 .arg(growthMessage.sourceRevision));

    removeQueuedPresentationChainMessages(m_currentMessage, false);
    if (m_currentMessage.compositionId > 0)
    {
        replaceActiveCompositionChain(growthMessage);
        return true;
    }

    displayPreparedMessageNow(growthMessage, false, overflowContext);
    return true;
}

bool OverlayWindow::isDialogueTurnMessage(const OverlayMessage &message) const
{
    const QString turnId = message.turnId.trimmed();
    return message.dialogueMetadataValidated
        && message.speakerSlot > 0
        && !message.speakerId.trimmed().isEmpty()
        && !turnId.isEmpty();
}

int OverlayWindow::repairedSpeakerSlotForDialogueMessage(const OverlayMessage &message) const
{
    if (message.speakerSlot > 0)
    {
        return message.speakerSlot;
    }

    const QString speakerId = message.speakerId.trimmed().toCaseFolded();
    if (speakerId.endsWith(QStringLiteral(" b")) || speakerId.endsWith(QStringLiteral("_b"))
        || speakerId.endsWith(QStringLiteral("-b")) || speakerId == QStringLiteral("speaker b"))
    {
        return 2;
    }
    if (speakerId.endsWith(QStringLiteral(" a")) || speakerId.endsWith(QStringLiteral("_a"))
        || speakerId.endsWith(QStringLiteral("-a")) || speakerId == QStringLiteral("speaker a"))
    {
        return 1;
    }

    const QString identity = message.turnId.trimmed().isEmpty()
        ? message.logicalRequestId.trimmed()
        : message.turnId.trimmed();
    const int markerIndex = identity.lastIndexOf(QStringLiteral(":turn:"), -1, Qt::CaseInsensitive);
    if (markerIndex >= 0)
    {
        bool ok = false;
        const int turnNumber = identity.mid(markerIndex + 6).toInt(&ok);
        if (ok && turnNumber > 0)
        {
            return (turnNumber % 2) == 0 ? 2 : 1;
        }
    }

    return 1;
}

OverlayWindow::OverlayMessage OverlayWindow::normalizeDialogueMessageForComposition(const OverlayMessage &message,
                                                                                     const QString &mode) const
{
    OverlayMessage normalized = message;
    if (normalized.dialogueMetadataValidated && normalized.speakerSlot <= 0)
    {
        normalized.speakerSlot = repairedSpeakerSlotForDialogueMessage(normalized);
        if (normalized.speakerId.trimmed().isEmpty())
        {
            normalized.speakerId = normalized.speakerSlot == 2
                ? QStringLiteral("Speaker B")
                : QStringLiteral("Speaker A");
        }
        logWarning(kLatencyCategory,
                   QStringLiteral("OVERLAY_DIALOGUE_IDENTITY_REPAIR mode=%1 chain=%2 turn=%3 seq=%4 rev=%5 repaired_slot=%6 reason=missing_speaker_slot")
                       .arg(mode,
                            normalized.logicalRequestId,
                            normalized.turnId,
                            QString::number(normalized.sequence),
                            QString::number(normalized.sourceRevision),
                            QString::number(normalized.speakerSlot)));
    }

    return normalized;
}

void OverlayWindow::presentDialogueMessageWithoutLegacyAggregation(const OverlayMessage &message,
                                                                   const QString &mode)
{
    const OverlayMessage normalized = normalizeDialogueMessageForComposition(message, mode);
    if (tryPresentComposedDialogueMessage(normalized, mode))
    {
        return;
    }

    logWarning(kLatencyCategory,
               QStringLiteral("OVERLAY_DIALOGUE_COMPOSER_FALLBACK_DIRECT mode=%1 chain=%2 turn=%3 slot=%4 seq=%5 rev=%6 reason=composition_unavailable")
                   .arg(mode,
                        normalized.logicalRequestId,
                        normalized.turnId,
                        QString::number(normalized.speakerSlot),
                        QString::number(normalized.sequence),
                        QString::number(normalized.sourceRevision)));

    displayPreparedMessageNow(normalized,
                              !m_hasCurrentMessage,
                              QStringLiteral("Pending queue overflow while presenting dialogue subtitle without legacy aggregation"));
}

bool OverlayWindow::tryPresentComposedDialogueMessage(const OverlayMessage &message, const QString &mode)
{
    const SubtitleComposerInput input = composerInputForMessage(message);
    if (!m_subtitleComposer.canCompose(input))
    {
        QString reason = QStringLiteral("unknown");
        if (Utility::normalizeDisplayText(input.text).isEmpty())
        {
            reason = QStringLiteral("empty_text");
        }
        else if (input.turnId.trimmed().isEmpty())
        {
            reason = QStringLiteral("missing_turn_id");
        }
        else if (input.speakerSlot <= 0)
        {
            reason = QStringLiteral("missing_speaker_slot");
        }
        logWarning(kLatencyCategory,
                   QStringLiteral("OVERLAY_DIALOGUE_FRAME_REJECT mode=%1 chain=%2 turn=%3 slot=%4 seq=%5 rev=%6 reason=%7")
                       .arg(mode,
                            input.logicalRequestId,
                            input.turnId,
                            QString::number(input.speakerSlot),
                            QString::number(input.sequence),
                            QString::number(input.sourceRevision),
                            reason));
        return false;
    }

    if (shouldResetDialogueFrameForMessage(message))
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("[OVERLAY] reset_dialogue_frame chain=%1 turn=%2 seq=%3 rev=%4 reason=new_logical_utterance")
                     .arg(message.logicalRequestId,
                          message.turnId,
                          QString::number(message.sequence),
                          QString::number(message.sourceRevision)));
        m_subtitleComposer.reset();
    }
    else if (!m_hasCurrentMessage && !isVisible())
    {
        m_subtitleComposer.reset();
    }
    else if (m_hasCurrentMessage && !m_currentMessage.dialogueFrame)
    {
        m_subtitleComposer.reset();
    }

    const ComposedSubtitleUnit unit = m_subtitleComposer.compose(input);
    if (unit.text.trimmed().isEmpty())
    {
        return false;
    }

    removeQueuedPresentationChainMessages(message, false);
    const bool preserveCurrentWidth =
        m_hasCurrentMessage
        && m_currentMessage.dialogueFrame
        && m_currentLayout.contentWidth > 0
        && (unit.updatedExistingSlot || unit.multiSpeakerFrame);
    const OverlayMessage composedMessage = messageForComposedUnit(message, unit, preserveCurrentWidth);

    logDebug(kLatencyCategory,
             QStringLiteral("OVERLAY_DIALOGUE_FRAME mode=%1 chain=%2 turn=%3 slot=%4 visual_slots=%5 seq=%6 rev=%7 action=%8 chars=%9")
                 .arg(mode,
                      composedMessage.logicalRequestId,
                      composedMessage.turnId,
                      QString::number(composedMessage.speakerSlot),
                      QString::number(composedMessage.dialogueSlotCount),
                      QString::number(composedMessage.sequence),
                      QString::number(composedMessage.sourceRevision),
                      unit.updatedExistingSlot ? QStringLiteral("update") : QStringLiteral("create"),
                      QString::number(composedMessage.text.size())));

    displayPreparedMessageNow(composedMessage,
                              !m_hasCurrentMessage,
                              QStringLiteral("Pending queue overflow while staging dialogue subtitle frame"));
    return true;
}

SubtitleComposerInput OverlayWindow::composerInputForMessage(const OverlayMessage &message) const
{
    SubtitleComposerInput input;
    input.text = message.text;
    input.subtitleUnitId = message.subtitleUnitId;
    input.logicalRequestId = message.logicalRequestId;
    input.turnId = message.turnId;
    input.segmentLineageId = message.segmentLineageId;
    input.speakerId = message.speakerId;
    input.speakerSlot = message.speakerSlot;
    input.sequence = message.sequence;
    input.sourceRevision = message.sourceRevision;
    input.provisional = message.provisional;
    input.updatedAtMs = message.updatedAtMs;
    return input;
}

OverlayWindow::OverlayMessage OverlayWindow::messageForComposedUnit(const OverlayMessage &source,
                                                                    const ComposedSubtitleUnit &unit,
                                                                    const bool preserveCurrentWidth) const
{
    OverlayMessage message = source;
    message.text = paragraphSubtitleText(unit.text);
    message.renderedText.clear();
    if (!unit.subtitleUnitId.trimmed().isEmpty())
    {
        message.subtitleUnitId = unit.subtitleUnitId;
    }
    message.logicalRequestId = unit.logicalRequestId;
    message.turnId = unit.turnId;
    message.segmentLineageId = unit.segmentLineageId;
    message.speakerId = unit.speakerId;
    message.speakerSlot = unit.speakerSlot;
    message.fragmentCount = qMax(1, unit.slotCount);
    message.aggregated = unit.multiSpeakerFrame;
    message.dialogueFrame = true;
    message.dialogueSlotCount = unit.slotCount;
    message.preferredLineCount = 0;
    message.preferredContentWidth = preserveCurrentWidth ? m_currentLayout.contentWidth : source.preferredContentWidth;
    message.paginated = false;
    message.compositionId = 0;
    message.compositionIndex = 0;
    message.compositionCount = 1;
    return message;
}

QString OverlayWindow::richTextForMessage(const OverlayMessage &message) const
{
    if (!message.renderedText.trimmed().isEmpty())
    {
        return paragraphSubtitleText(message.renderedText).toHtmlEscaped();
    }

    return paragraphSubtitleText(message.text).toHtmlEscaped();
}

void OverlayWindow::dumpOverlayVisualWidgetTree(const QString &reason) const
{
    QList<QLabel *> labels = findChildren<QLabel *>();
    if (m_textLabel != nullptr && !labels.contains(m_textLabel))
    {
        labels.prepend(m_textLabel);
    }

    int visibleLabelCount = 0;
    for (QLabel *label : labels)
    {
        if (label != nullptr && label->isVisible())
        {
            ++visibleLabelCount;
        }
    }

    const QString currentText = m_textLabel != nullptr ? m_textLabel->text() : QString();
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_VISUAL_WIDGET_DUMP reason=%1 label_count=%2 visible_label_count=%3 layout_count=%4 current_unit=%5 current_text_len=%6 current_contains_newline=%7 current_contains_br=%8")
                .arg(reason,
                     QString::number(labels.size()),
                     QString::number(visibleLabelCount),
                     QString::number(layout() != nullptr ? layout()->count() : -1),
                     m_hasCurrentMessage ? (m_currentMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : m_currentMessage.subtitleUnitId) : QStringLiteral("-"),
                     QString::number(currentText.size()),
                     currentText.contains(QLatin1Char('\n')) || currentText.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                     containsHtmlBreak(currentText) ? QStringLiteral("true") : QStringLiteral("false")));

    for (int index = 0; index < labels.size(); ++index)
    {
        QLabel *label = labels.at(index);
        if (label == nullptr)
        {
            continue;
        }

        const QRect geometry = label->geometry();
        const QString rawText = label->text();
        QWidget *parent = label->parentWidget();
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_VISUAL_WIDGET_DUMP label_index=%1 objectName=%2 class=%3 visible=%4 geometry=%5,%6,%7,%8 parent=%9 text_len=%10 raw_text='%11' text_format=%12 contains_newline=%13 contains_br=%14 wordWrap=%15 alignment=%16")
                    .arg(QString::number(index),
                         label->objectName().trimmed().isEmpty() ? QStringLiteral("-") : label->objectName(),
                         QString::fromLatin1(label->metaObject()->className()),
                         label->isVisible() ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(geometry.x()),
                         QString::number(geometry.y()),
                         QString::number(geometry.width()),
                         QString::number(geometry.height()),
                         parent != nullptr ? QString::fromLatin1(parent->metaObject()->className()) : QStringLiteral("-"),
                         QString::number(rawText.size()),
                         previewTextForLog(rawText),
                         textFormatName(label->textFormat()),
                         rawText.contains(QLatin1Char('\n')) || rawText.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                         containsHtmlBreak(rawText) ? QStringLiteral("true") : QStringLiteral("false"),
                         label->wordWrap() ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(static_cast<int>(label->alignment()))));
    }

    if (QLayout *rootLayout = layout(); rootLayout != nullptr)
    {
        for (int index = 0; index < rootLayout->count(); ++index)
        {
            QLayoutItem *item = rootLayout->itemAt(index);
            QWidget *widget = item != nullptr ? item->widget() : nullptr;
            const QRect geometry = item != nullptr ? item->geometry() : QRect();
            logInfo(kOverlayCategory,
                    QStringLiteral("OVERLAY_VISUAL_WIDGET_DUMP layout_index=%1 widget_class=%2 objectName=%3 visible=%4 geometry=%5,%6,%7,%8")
                        .arg(QString::number(index),
                             widget != nullptr ? QString::fromLatin1(widget->metaObject()->className()) : QStringLiteral("-"),
                             widget != nullptr && !widget->objectName().trimmed().isEmpty() ? widget->objectName() : QStringLiteral("-"),
                             widget != nullptr && widget->isVisible() ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(geometry.x()),
                             QString::number(geometry.y()),
                             QString::number(geometry.width()),
                             QString::number(geometry.height())));
        }
    }
}

bool OverlayWindow::isProgressiveOverlayPatch(const OverlayMessage &message) const
{
    return !message.progressiveUtteranceId.trimmed().isEmpty()
        && (!message.progressivePatchKind.trimmed().isEmpty()
            || !message.appendSuffix.isEmpty()
            || !message.replacementTail.isEmpty());
}

void OverlayWindow::initializeProgressiveTypingState(const OverlayMessage &message)
{
    if (!isProgressiveOverlayPatch(message))
    {
        resetProgressiveState();
        return;
    }

    if (m_progressiveTypewriterTimer != nullptr)
    {
        m_progressiveTypewriterTimer->stop();
    }

    m_progressiveTyping = ProgressiveTypingState{};
    m_progressiveTyping.utteranceId = message.progressiveUtteranceId.trimmed();
    m_progressiveTyping.subtitleUnitId = message.subtitleUnitId.trimmed();
    m_progressiveTyping.currentVisibleText = Utility::normalizeDisplayText(message.text);
    m_progressiveTyping.targetText = m_progressiveTyping.currentVisibleText;
    m_progressiveTyping.patchKind = message.progressivePatchKind.trimmed().toLower();
    m_progressiveTyping.message = message;
    m_progressiveTyping.lastRevision = message.progressiveRevision;
    m_progressiveTyping.typewriterIndex = m_progressiveTyping.currentVisibleText.size();
    m_progressiveTyping.stablePrefixLength = qBound(0, message.stablePrefixLength, m_progressiveTyping.currentVisibleText.size());
    m_progressiveTyping.mutableTailStart = qBound(0, message.mutableTailStart, m_progressiveTyping.currentVisibleText.size());
    m_progressiveTyping.finalizing = message.progressiveFinal;
}

void OverlayWindow::resetProgressiveState()
{
    if (m_progressiveTypewriterTimer != nullptr)
    {
        m_progressiveTypewriterTimer->stop();
    }
    m_progressiveTyping = ProgressiveTypingState{};
    m_overlayLogicalStateByUnitId.clear();
}

OverlayLogicalState OverlayWindow::logicalStateForMessage(const OverlayMessage &message) const
{
    const QString unitId = message.subtitleUnitId.trimmed();
    OverlayLogicalState state = m_overlayLogicalStateByUnitId.value(unitId);
    if (state.overlayUnitId.trimmed().isEmpty())
    {
        state.overlayUnitId = unitId;
    }
    if (state.utteranceId.trimmed().isEmpty())
    {
        state.utteranceId = message.progressiveUtteranceId.trimmed();
    }
    if (state.progressiveChainId.trimmed().isEmpty())
    {
        state.progressiveChainId = message.progressiveChainId.trimmed().isEmpty()
            ? message.progressiveUtteranceId.trimmed()
            : message.progressiveChainId.trimmed();
    }
    if (state.logicalText.isEmpty())
    {
        if (!m_progressiveTyping.currentVisibleText.isEmpty()
            && (m_progressiveTyping.subtitleUnitId.trimmed() == unitId
                || m_progressiveTyping.utteranceId.trimmed() == message.progressiveUtteranceId.trimmed()))
        {
            state.logicalText = m_progressiveTyping.currentVisibleText;
        }
        else if (m_hasCurrentMessage
                 && (m_currentMessage.subtitleUnitId.trimmed() == unitId
                     || m_currentMessage.progressiveUtteranceId.trimmed() == message.progressiveUtteranceId.trimmed()))
        {
            state.logicalText = Utility::normalizeDisplayText(m_currentMessage.text);
        }
    }
    if (state.logicalTextHash == 0 && !state.logicalText.isEmpty())
    {
        state.logicalTextHash = overlayLogicalTextHash(state.logicalText);
    }
    if (state.sourceRevision < 0)
    {
        state.sourceRevision = message.progressiveRevision > 0 ? message.progressiveRevision : message.sourceRevision;
    }
    return state;
}

void OverlayWindow::rememberLogicalState(const OverlayMessage &message,
                                         const QString &logicalText,
                                         const QString &renderedText)
{
    const QString unitId = message.subtitleUnitId.trimmed();
    if (unitId.isEmpty())
    {
        return;
    }
    OverlayLogicalState &state = m_overlayLogicalStateByUnitId[unitId];
    state.overlayUnitId = unitId;
    state.utteranceId = message.progressiveUtteranceId.trimmed();
    state.progressiveChainId = message.progressiveChainId.trimmed().isEmpty()
        ? message.progressiveUtteranceId.trimmed()
        : message.progressiveChainId.trimmed();
    state.sourceRevision = message.progressiveRevision > 0 ? message.progressiveRevision : message.sourceRevision;
    state.logicalText = Utility::normalizeDisplayText(logicalText);
    state.logicalTextHash = overlayLogicalTextHash(state.logicalText);
    if (message.progressivePatchScope == ProgressivePatchScope::ParagraphComposite)
    {
        state.paragraphOwnerKey = message.paragraphOwnerKey.trimmed();
        state.paragraphPrefixText = renderedText.startsWith(state.logicalText)
            ? QString()
            : renderedText.left(qMax(0, renderedText.size() - state.logicalText.size() - message.joiner.size()));
        state.paragraphEpoch = state.sourceRevision;
    }
}

void OverlayWindow::logOverlayPatchAuditEvent(const QString &event,
                                              const OverlayMessage &message,
                                              const OverlayLogicalState &state,
                                              const OverlayPatchInput &input,
                                              const OverlayPatchResult &result,
                                              const QString &action,
                                              const QString &reason) const
{
    if (!PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        return;
    }

    QJsonObject fields;
    fields.insert(QStringLiteral("utterance_id"), message.progressiveUtteranceId);
    fields.insert(QStringLiteral("overlay_unit_id"), message.subtitleUnitId);
    fields.insert(QStringLiteral("display_unit_id"), message.subtitleUnitId);
    fields.insert(QStringLiteral("progressive_chain_id"), input.progressiveChainId);
    fields.insert(QStringLiteral("paragraph_owner_key"), input.paragraphOwnerKey);
    fields.insert(QStringLiteral("source_revision"), message.sourceRevision);
    fields.insert(QStringLiteral("translation_request_id"), message.revisionId);
    fields.insert(QStringLiteral("patch_kind"), input.patchKind);
    fields.insert(QStringLiteral("patch_scope"),
                  input.scope == ProgressivePatchScope::ParagraphComposite
                      ? QStringLiteral("ParagraphComposite")
                      : QStringLiteral("LogicalUtterance"));
    fields.insert(QStringLiteral("base_revision"), input.baseRevision);
    fields.insert(QStringLiteral("base_logical_hash"), QString::number(input.baseLogicalHash));
    fields.insert(QStringLiteral("current_logical_hash"), QString::number(state.logicalTextHash));
    fields.insert(QStringLiteral("target_logical_hash"), QString::number(overlayLogicalTextHash(result.logicalText)));
    fields.insert(QStringLiteral("paragraph_prefix_length"), state.paragraphPrefixText.size());
    fields.insert(QStringLiteral("joiner_length"), input.joiner.size());
    fields.insert(QStringLiteral("target_text_length_before"), input.targetText.size());
    fields.insert(QStringLiteral("target_text_length_after"), result.logicalText.size());
    fields.insert(QStringLiteral("action"), action);
    fields.insert(QStringLiteral("reason"), reason);
    PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), result.logicalText);
    PipelineDiagnostics::logDuplicateTextEvent(event, fields);
}

bool OverlayWindow::handleProgressiveOverlayPatch(OverlayMessage *message)
{
    if (message == nullptr || !isProgressiveOverlayPatch(*message))
    {
        return false;
    }

    QString patchKind = message->progressivePatchKind.trimmed().toLower();
    if (patchKind.isEmpty())
    {
        if (!message->appendSuffix.isEmpty())
        {
            patchKind = QStringLiteral("append_suffix");
        }
        else if (!message->replacementTail.isEmpty())
        {
            patchKind = QStringLiteral("replace_tail");
        }
        message->progressivePatchKind = patchKind;
        logWarning(kLatencyCategory,
                   QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_REPAIRED_PATCH_KIND unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4")
                       .arg(message->subtitleUnitId,
                            message->progressiveUtteranceId,
                            QString::number(message->progressiveRevision),
                            patchKind.isEmpty() ? QStringLiteral("-") : patchKind));
    }
    if (patchKind == QStringLiteral("initial"))
    {
        return false;
    }

    if (patchKind == QStringLiteral("no_change"))
    {
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_NO_CHANGE unit_id=%1 utterance_id=%2 revision=%3")
                    .arg(message->subtitleUnitId,
                         message->progressiveUtteranceId,
                         QString::number(message->progressiveRevision)));
        return true;
    }

    if (patchKind == QStringLiteral("rejected_stale"))
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_STALE_PATCH_REJECTED unit_id=%1 utterance_id=%2 revision=%3 current_revision=%4")
                    .arg(message->subtitleUnitId,
                         message->progressiveUtteranceId,
                         QString::number(message->progressiveRevision),
                         QString::number(m_progressiveTyping.lastRevision)));
        return true;
    }

    const QString utteranceId = message->progressiveUtteranceId.trimmed();
    if (!m_hasCurrentMessage)
    {
        if (m_progressiveTyping.utteranceId.trimmed() == utteranceId
            && !m_progressiveTyping.currentVisibleText.trimmed().isEmpty())
        {
                logInfo(kOverlayCategory,
                        QStringLiteral("OVERLAY_PROGRESSIVE_RESUME_HIDDEN_UTTERANCE unit_id=%1 utterance_id=%2 patch_kind=%3 revision=%4 visible_len=%5")
                        .arg(message->subtitleUnitId,
                             utteranceId,
                             patchKind,
                             QString::number(message->progressiveRevision),
                             QString::number(m_progressiveTyping.currentVisibleText.size())));
        }
        else
        {
            if (patchKind == QStringLiteral("replace_tail"))
            {
                m_progressiveTyping = ProgressiveTypingState{};
                m_progressiveTyping.utteranceId = utteranceId;
                m_progressiveTyping.subtitleUnitId = message->subtitleUnitId.trimmed();
                m_progressiveTyping.message = *message;
                m_progressiveTyping.lastRevision = qMax<qint64>(0, message->progressiveRevision - 1);
                logWarning(kOverlayCategory,
                           QStringLiteral("OVERLAY_PROGRESSIVE_RESUME_WITH_EMPTY_VISIBLE_REPLACE_TAIL unit_id=%1 utterance_id=%2 revision=%3 reason=no_visible_message")
                               .arg(message->subtitleUnitId,
                                    utteranceId,
                                    QString::number(message->progressiveRevision)));
                return startProgressiveReplaceTail(*message);
            }
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_INVALID reason=no_visible_message unit_id=%1 utterance_id=%2 patch_kind=%3 revision=%4")
                           .arg(message->subtitleUnitId,
                                message->progressiveUtteranceId,
                                patchKind,
                                QString::number(message->progressiveRevision)));
            return patchKind == QStringLiteral("append_suffix");
        }
    }

    if ((m_progressiveTyping.utteranceId.trimmed().isEmpty()
         || m_progressiveTyping.utteranceId.trimmed() != utteranceId)
        && m_currentMessage.progressiveUtteranceId.trimmed() == utteranceId)
    {
        initializeProgressiveTypingState(m_currentMessage);
    }

    if (m_progressiveTyping.utteranceId.trimmed() != utteranceId)
    {
        if (patchKind == QStringLiteral("append_suffix") || patchKind == QStringLiteral("replace_tail"))
        {
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_INVALID reason=utterance_mismatch_no_full_replacement unit_id=%1 utterance_id=%2 active_utterance_id=%3 patch_kind=%4 revision=%5")
                           .arg(message->subtitleUnitId,
                                utteranceId,
                                m_progressiveTyping.utteranceId.trimmed().isEmpty() ? QStringLiteral("-") : m_progressiveTyping.utteranceId.trimmed(),
                                patchKind,
                                QString::number(message->progressiveRevision)));
            return true;
        }
        return false;
    }

    if (message->progressiveRevision > 0
        && m_progressiveTyping.lastRevision > 0
        && message->progressiveRevision < m_progressiveTyping.lastRevision)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_STALE_PATCH_REJECTED unit_id=%1 utterance_id=%2 revision=%3 current_revision=%4")
                    .arg(message->subtitleUnitId,
                         utteranceId,
                         QString::number(message->progressiveRevision),
                         QString::number(m_progressiveTyping.lastRevision)));
        return true;
    }

    if (m_progressiveTypewriterTimer != nullptr
        && m_progressiveTypewriterTimer->isActive())
    {
        return coalesceProgressivePatch(*message);
    }

    if (patchKind == QStringLiteral("append_suffix"))
    {
        return startProgressiveAppendSuffix(*message);
    }

    if (patchKind == QStringLiteral("replace_tail"))
    {
        return startProgressiveReplaceTail(*message);
    }

    if (patchKind == QStringLiteral("final_cleanup"))
    {
        if (Utility::normalizeDisplayText(message->text) == m_progressiveTyping.currentVisibleText)
        {
            m_progressiveTyping.message = *message;
            m_progressiveTyping.lastRevision = qMax(m_progressiveTyping.lastRevision, message->progressiveRevision);
                    logInfo(kOverlayCategory,
                            QStringLiteral("OVERLAY_PROGRESSIVE_FINALIZE_START unit_id=%1 utterance_id=%2 revision=%3 visible_len=%4")
                        .arg(message->subtitleUnitId,
                             utteranceId,
                             QString::number(message->progressiveRevision),
                             QString::number(m_progressiveTyping.currentVisibleText.size())));
            finishProgressivePatch(true);
            return true;
        }

        OverlayMessage finalMessage = *message;
        finalMessage.progressivePatchKind = Utility::normalizeDisplayText(finalMessage.text).startsWith(m_progressiveTyping.currentVisibleText)
            ? QStringLiteral("append_suffix")
            : QStringLiteral("replace_tail");
        finalMessage.progressiveFinal = true;
        return finalMessage.progressivePatchKind == QStringLiteral("append_suffix")
            ? startProgressiveAppendSuffix(finalMessage)
            : startProgressiveReplaceTail(finalMessage);
    }

    logWarning(kOverlayCategory,
               QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_INVALID reason=unknown_patch_kind unit_id=%1 utterance_id=%2 patch_kind=%3 revision=%4")
                   .arg(message->subtitleUnitId,
                        utteranceId,
                        patchKind,
                        QString::number(message->progressiveRevision)));
    return false;
}

bool OverlayWindow::startProgressiveAppendSuffix(const OverlayMessage &message)
{
    const OverlayLogicalState logicalState = logicalStateForMessage(message);
    const QString visibleBase = (m_progressiveTyping.active && !m_progressiveTyping.currentVisibleText.isEmpty())
        ? m_progressiveTyping.currentVisibleText
        : (logicalState.logicalText.isEmpty()
            ? (m_progressiveTyping.currentVisibleText.isEmpty()
                ? Utility::normalizeDisplayText(m_currentMessage.text)
                : m_progressiveTyping.currentVisibleText)
            : logicalState.logicalText);
    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_REPLAY_DIAG_INPUT utterance_id=%1 revision=%2 patchKind=append_suffix currentVisibleTextLength=%3 appendSuffixLength=%4 targetTextLength=%5")
                .arg(message.progressiveUtteranceId,
                     QString::number(message.progressiveRevision),
                     QString::number(visibleBase.size()),
                     QString::number(message.appendSuffix.size()),
                     QString::number(Utility::normalizeDisplayText(message.text).size())));
    OverlayPatchInput patchInput;
    patchInput.scope = message.progressivePatchScope;
    patchInput.overlayUnitId = message.subtitleUnitId.trimmed();
    patchInput.utteranceId = message.progressiveUtteranceId.trimmed();
    patchInput.progressiveChainId = message.progressiveChainId.trimmed().isEmpty()
        ? message.progressiveUtteranceId.trimmed()
        : message.progressiveChainId.trimmed();
    patchInput.sourceRevision = message.progressiveRevision;
    patchInput.baseRevision = message.baseRevision;
    patchInput.baseLogicalHash = message.baseLogicalHash;
    patchInput.stablePrefixLength = message.stablePrefixLength;
    patchInput.mutableTailStart = message.mutableTailStart;
    patchInput.stablePrefixGraphemes = message.stablePrefixGraphemes;
    patchInput.patchKind = QStringLiteral("append_suffix");
    patchInput.targetText = Utility::normalizeDisplayText(message.text);
    patchInput.appendSuffix = message.appendSuffix;
    patchInput.paragraphOwnerKey = message.paragraphOwnerKey;
    patchInput.joiner = message.joiner;
    const OverlayPatchResult patchResult = applyOverlayProgressivePatch(logicalState, patchInput);
    logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_LOGICAL_STATE_BEFORE"),
                              message,
                              logicalState,
                              patchInput,
                              patchResult,
                              QStringLiteral("before_append_suffix"),
                              QStringLiteral("logical_state_before_patch"));
    if (patchResult.baseVerified)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PATCH_BASE_VERIFIED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.baseMismatchFallback)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PATCH_BASE_MISMATCH_FALLBACK_EXACT_TARGET"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.implicitParagraphRebaseBlocked)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_IMPLICIT_PARAGRAPH_REBASE_BLOCKED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.paragraphRebaseSkipped)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PARAGRAPH_REBASE_SKIPPED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.paragraphRebaseApplied)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PARAGRAPH_REBASE_APPLIED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.exactTargetApplied)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_EXACT_TARGET_APPLIED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
        QJsonObject fallbackFields;
        fallbackFields.insert(QStringLiteral("subtitleUnitId"), message.subtitleUnitId);
        fallbackFields.insert(QStringLiteral("progressiveUtteranceId"), message.progressiveUtteranceId);
        fallbackFields.insert(QStringLiteral("revision"), message.progressiveRevision);
        fallbackFields.insert(QStringLiteral("patchKind"), QStringLiteral("append_suffix"));
        fallbackFields.insert(QStringLiteral("fallbackReason"), patchResult.reason);
        fallbackFields.insert(QStringLiteral("handledByProgressivePath"), true);
        fallbackFields.insert(QStringLiteral("currentVisibleLength"), visibleBase.size());
        fallbackFields.insert(QStringLiteral("targetLength"), patchResult.logicalText.size());
        PipelineDiagnostics::recordCinematicDiagnosticEvent(
            QStringLiteral("LIVEGAME_PHASE1B_OVERLAY_FULL_REPLACEMENT_FALLBACK"),
            fallbackFields);
    }
    QString targetText = patchResult.logicalText;
    QString suffix = patchResult.appendSuffix;
    if (!suffix.isEmpty() && !visibleBase.isEmpty() && suffix.startsWith(visibleBase))
    {
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_PREFIX_REPLAY_BLOCKED unit_id=%1 utterance_id=%2 revision=%3 visible_len=%4 append_len=%5 action=recompute_from_target")
                       .arg(message.subtitleUnitId,
                            message.progressiveUtteranceId,
                            QString::number(message.progressiveRevision),
                            QString::number(visibleBase.size()),
                            QString::number(suffix.size())));
        suffix.clear();
    }
    if (targetText.startsWith(visibleBase))
    {
        const QString computedSuffix = targetText.mid(visibleBase.size());
        if (suffix.isEmpty() || suffix == targetText)
        {
            suffix = computedSuffix;
        }
    }
    if (!targetText.startsWith(visibleBase))
    {
        const int prefixLength = overlayCommonPrefixGraphemes(visibleBase, targetText);
        suffix = targetText.mid(prefixLength);
    }
    if (!visibleBase.isEmpty() && suffix == targetText)
    {
        logWarning(kOverlayCategory,
                   QStringLiteral("OVERLAY_PREFIX_REPLAY_BLOCKED unit_id=%1 utterance_id=%2 revision=%3 reason=suffix_equals_target action=recompute_from_visible")
                       .arg(message.subtitleUnitId,
                            message.progressiveUtteranceId,
                            QString::number(message.progressiveRevision)));
        suffix = targetText.mid(visibleBase.size());
        targetText = visibleBase + suffix;
    }

    if (targetText == visibleBase)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_NO_CHANGE unit_id=%1 utterance_id=%2 revision=%3")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision)));
        return true;
    }
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        const bool fullTargetUsedAsSuffix = !visibleBase.isEmpty()
            && PipelineDiagnostics::normalizeDuplicateAuditText(suffix)
                == PipelineDiagnostics::normalizeDuplicateAuditText(targetText);
        const bool replayedPrefix = !visibleBase.isEmpty()
            && !suffix.isEmpty()
            && suffix.startsWith(visibleBase);
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"), message.progressiveUtteranceId);
        fields.insert(QStringLiteral("source_unit_id"), message.subtitleUnitId);
        fields.insert(QStringLiteral("source_revision"), message.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), message.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), message.segmentLineageId);
        fields.insert(QStringLiteral("translation_request_id"), message.revisionId);
        fields.insert(QStringLiteral("display_unit_id"), message.subtitleUnitId);
        fields.insert(QStringLiteral("overlay_unit_id"), message.subtitleUnitId);
        fields.insert(QStringLiteral("patch_kind"), QStringLiteral("append_suffix"));
        fields.insert(QStringLiteral("request_kind"), message.provisional ? QStringLiteral("preview") : QStringLiteral("final"));
        fields.insert(QStringLiteral("visible_before"), visibleBase);
        fields.insert(QStringLiteral("target_text"), targetText);
        fields.insert(QStringLiteral("action"), QStringLiteral("typewriter_append_suffix"));
        fields.insert(QStringLiteral("same_line_update"), true);
        fields.insert(QStringLiteral("full_replacement"), false);
        fields.insert(QStringLiteral("appended_text"), suffix);
        fields.insert(QStringLiteral("replayed_prefix"), replayedPrefix || fullTargetUsedAsSuffix);
        fields.insert(QStringLiteral("visible_reset"), false);
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), targetText);
        const QString currentEventId =
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("OVERLAY_RENDER_DECISION"), fields);
        if (replayedPrefix || fullTargetUsedAsSuffix)
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-OVERLAY-FULL-REPLACEMENT"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("overlay"));
            duplicate.insert(QStringLiteral("utterance_id"), message.progressiveUtteranceId);
            duplicate.insert(QStringLiteral("source_revision"), message.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"), message.revisionId);
            duplicate.insert(QStringLiteral("display_unit_id"), message.subtitleUnitId);
            duplicate.insert(QStringLiteral("overlay_unit_id"), message.subtitleUnitId);
            duplicate.insert(QStringLiteral("evidence"), QStringLiteral("overlay append suffix contains/replays already visible prefix"));
            duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    }

    m_progressiveTyping.utteranceId = message.progressiveUtteranceId.trimmed();
    m_progressiveTyping.subtitleUnitId = message.subtitleUnitId.trimmed();
    m_progressiveTyping.currentVisibleText = visibleBase;
    m_progressiveTyping.targetText = targetText;
    m_progressiveTyping.patchKind = QStringLiteral("append_suffix");
    m_progressiveTyping.message = message;
    m_progressiveTyping.message.text = targetText;
    m_progressiveTyping.message.appendSuffix = suffix;
    m_progressiveTyping.lastRevision = qMax(m_progressiveTyping.lastRevision, message.progressiveRevision);
    m_progressiveTyping.typewriterIndex = visibleBase.size();
    m_progressiveTyping.stablePrefixLength = visibleBase.size();
    m_progressiveTyping.mutableTailStart = visibleBase.size();
    m_progressiveTyping.tickCount = 0;
    m_progressiveTyping.lastLoggedVisibleLength = -1;
    m_progressiveTyping.active = true;
    m_progressiveTyping.finalizing = message.progressiveFinal;
    m_progressiveTyping.startLogged = false;
    m_progressiveTyping.completionLogged = false;
    rememberLogicalState(message, targetText, patchResult.renderedText);
    logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_LOGICAL_STATE_AFTER"),
                              m_progressiveTyping.message,
                              logicalStateForMessage(m_progressiveTyping.message),
                              patchInput,
                              patchResult,
                              QStringLiteral("after_append_suffix"),
                              patchResult.reason);

    m_hideTimer->stop();
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_PROGRESSIVE_APPEND_SUFFIX_START unit_id=%1 utterance_id=%2 revision=%3 previousVisibleLength=%4 appendLen=%5 targetLength=%6")
                .arg(message.subtitleUnitId,
                     message.progressiveUtteranceId,
                     QString::number(message.progressiveRevision),
                     QString::number(visibleBase.size()),
                     QString::number(qMax(0, targetText.size() - visibleBase.size())),
                     QString::number(targetText.size())));
    QJsonObject startFields;
    startFields.insert(QStringLiteral("subtitleUnitId"), message.subtitleUnitId);
    startFields.insert(QStringLiteral("progressiveUtteranceId"), message.progressiveUtteranceId);
    startFields.insert(QStringLiteral("revision"), message.progressiveRevision);
    startFields.insert(QStringLiteral("currentVisibleLength"), visibleBase.size());
    startFields.insert(QStringLiteral("targetLength"), targetText.size());
    startFields.insert(QStringLiteral("patchKind"), QStringLiteral("append_suffix"));
    startFields.insert(QStringLiteral("reason"), patchResult.reason);
    PipelineDiagnostics::recordCinematicDiagnosticEvent(QStringLiteral("OVERLAY_PROGRESSIVE_APPEND_SUFFIX_START"),
                                                        startFields);
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_REPLAY_DIAG_OUTPUT utterance_id=%1 revision=%2 textAddedThisTickLength=0 prefixRetyped=false labelCleared=false setTextFullTarget=false targetTextLength=%3")
                .arg(message.progressiveUtteranceId,
                     QString::number(message.progressiveRevision),
                     QString::number(targetText.size())));
    if (message.progressiveFinal)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_FINALIZE_START unit_id=%1 utterance_id=%2 revision=%3 visible_len=%4 target_len=%5")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision),
                         QString::number(visibleBase.size()),
                         QString::number(targetText.size())));
    }
    m_progressiveTypewriterTimer->start(kProgressiveTypewriterTickMs);
    return true;
}

bool OverlayWindow::startProgressiveReplaceTail(const OverlayMessage &message)
{
    const OverlayLogicalState logicalState = logicalStateForMessage(message);
    const QString currentVisible = (m_progressiveTyping.active && !m_progressiveTyping.currentVisibleText.isEmpty())
        ? m_progressiveTyping.currentVisibleText
        : (logicalState.logicalText.isEmpty()
            ? (m_progressiveTyping.currentVisibleText.isEmpty()
                ? Utility::normalizeDisplayText(m_currentMessage.text)
                : m_progressiveTyping.currentVisibleText)
            : logicalState.logicalText);
    OverlayPatchInput patchInput;
    patchInput.scope = message.progressivePatchScope;
    patchInput.overlayUnitId = message.subtitleUnitId.trimmed();
    patchInput.utteranceId = message.progressiveUtteranceId.trimmed();
    patchInput.progressiveChainId = message.progressiveChainId.trimmed().isEmpty()
        ? message.progressiveUtteranceId.trimmed()
        : message.progressiveChainId.trimmed();
    patchInput.sourceRevision = message.progressiveRevision;
    patchInput.baseRevision = message.baseRevision;
    patchInput.baseLogicalHash = message.baseLogicalHash;
    patchInput.stablePrefixLength = message.stablePrefixLength;
    patchInput.mutableTailStart = message.mutableTailStart;
    patchInput.stablePrefixGraphemes = message.stablePrefixGraphemes;
    patchInput.patchKind = QStringLiteral("replace_tail");
    patchInput.targetText = Utility::normalizeDisplayText(message.text);
    patchInput.replacementTail = message.replacementTail;
    patchInput.paragraphOwnerKey = message.paragraphOwnerKey;
    patchInput.joiner = message.joiner;
    const OverlayPatchResult patchResult = applyOverlayProgressivePatch(logicalState, patchInput);
    const QString currentProgressiveUtteranceId = !m_progressiveTyping.utteranceId.trimmed().isEmpty()
        ? m_progressiveTyping.utteranceId.trimmed()
        : logicalState.utteranceId.trimmed();
    const qint64 currentProgressiveRevision = logicalState.sourceRevision > 0
        ? logicalState.sourceRevision
        : m_progressiveTyping.lastRevision;
    const QString targetTextForRebind = patchResult.logicalText;
    const int visualStablePrefixLength = overlayCommonPrefixGraphemes(currentVisible, targetTextForRebind);
    const int requestedTailStart = message.mutableTailStart > 0 ? message.mutableTailStart : message.stablePrefixLength;
    const bool sameProgressiveUtterance = !patchInput.utteranceId.isEmpty()
        && !currentProgressiveUtteranceId.isEmpty()
        && patchInput.utteranceId.compare(currentProgressiveUtteranceId, Qt::CaseInsensitive) == 0;
    const bool newerProgressiveRevision = message.progressiveRevision > 0
        && ((message.baseRevision > 0 && message.progressiveRevision > message.baseRevision)
            || (currentProgressiveRevision > 0 && message.progressiveRevision > currentProgressiveRevision)
            || currentProgressiveRevision <= 0);
    const bool requestedTailInTargetBounds = requestedTailStart >= 0
        && requestedTailStart <= targetTextForRebind.size();
    const bool visualBaseRebindSafe = patchResult.exactTargetApplied
        && patchResult.reason == QStringLiteral("base_mismatch")
        && sameProgressiveUtterance
        && newerProgressiveRevision
        && !patchResult.replacementTail.isEmpty()
        && !targetTextForRebind.isEmpty()
        && !currentVisible.isEmpty()
        && requestedTailInTargetBounds
        && visualStablePrefixLength > 0
        && visualStablePrefixLength < targetTextForRebind.size();
    logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_LOGICAL_STATE_BEFORE"),
                              message,
                              logicalState,
                              patchInput,
                              patchResult,
                              QStringLiteral("before_replace_tail"),
                              QStringLiteral("logical_state_before_patch"));
    if (patchResult.baseVerified)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PATCH_BASE_VERIFIED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.baseMismatchFallback || patchResult.invalidBoundaryFallback)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PATCH_BASE_MISMATCH_FALLBACK_EXACT_TARGET"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.implicitParagraphRebaseBlocked)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_IMPLICIT_PARAGRAPH_REBASE_BLOCKED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.paragraphRebaseSkipped)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PARAGRAPH_REBASE_SKIPPED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.paragraphRebaseApplied)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_PARAGRAPH_REBASE_APPLIED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
    }
    if (patchResult.exactTargetApplied)
    {
        logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_EXACT_TARGET_APPLIED"),
                                  message,
                                  logicalState,
                                  patchInput,
                                  patchResult,
                                  patchResult.action,
                                  patchResult.reason);
        if (visualBaseRebindSafe)
        {
            QJsonObject rebindFields;
            rebindFields.insert(QStringLiteral("subtitleUnitId"), message.subtitleUnitId);
            rebindFields.insert(QStringLiteral("progressiveUtteranceId"), message.progressiveUtteranceId);
            rebindFields.insert(QStringLiteral("revision"), message.progressiveRevision);
            rebindFields.insert(QStringLiteral("previousRevision"), message.baseRevision);
            rebindFields.insert(QStringLiteral("patchKind"), QStringLiteral("replace_tail"));
            rebindFields.insert(QStringLiteral("currentVisibleLength"), currentVisible.size());
            rebindFields.insert(QStringLiteral("targetLength"), targetTextForRebind.size());
            rebindFields.insert(QStringLiteral("stablePrefixLength"), visualStablePrefixLength);
            rebindFields.insert(QStringLiteral("replacementTailLength"), targetTextForRebind.size() - visualStablePrefixLength);
            rebindFields.insert(QStringLiteral("reason"), QStringLiteral("same_utterance_visual_base_rebind"));
            PipelineDiagnostics::recordCinematicDiagnosticEvent(
                QStringLiteral("LIVEGAME_PHASE1C_REPLACE_TAIL_BASE_REBOUND"),
                rebindFields);
            logInfo(kOverlayCategory,
                    QStringLiteral("LIVEGAME_PHASE1C_REPLACE_TAIL_BASE_REBOUND unit_id=%1 utterance_id=%2 revision=%3 previous_revision=%4 current_visible_len=%5 target_len=%6 stable_prefix_len=%7 replacement_tail_len=%8 reason=same_utterance_visual_base_rebind")
                        .arg(message.subtitleUnitId,
                             message.progressiveUtteranceId,
                             QString::number(message.progressiveRevision),
                             QString::number(message.baseRevision),
                             QString::number(currentVisible.size()),
                             QString::number(targetTextForRebind.size()),
                             QString::number(visualStablePrefixLength),
                             QString::number(targetTextForRebind.size() - visualStablePrefixLength)));
        }
        else
        {
            QJsonObject fallbackFields;
            fallbackFields.insert(QStringLiteral("subtitleUnitId"), message.subtitleUnitId);
            fallbackFields.insert(QStringLiteral("progressiveUtteranceId"), message.progressiveUtteranceId);
            fallbackFields.insert(QStringLiteral("revision"), message.progressiveRevision);
            fallbackFields.insert(QStringLiteral("patchKind"), QStringLiteral("replace_tail"));
            fallbackFields.insert(QStringLiteral("fallbackReason"), patchResult.reason);
            fallbackFields.insert(QStringLiteral("handledByProgressivePath"), true);
            fallbackFields.insert(QStringLiteral("currentVisibleLength"), currentVisible.size());
            fallbackFields.insert(QStringLiteral("targetLength"), patchResult.logicalText.size());
            PipelineDiagnostics::recordCinematicDiagnosticEvent(
                QStringLiteral("LIVEGAME_PHASE1B_OVERLAY_FULL_REPLACEMENT_FALLBACK"),
                fallbackFields);
        }
    }
    int tailStart = visualBaseRebindSafe
        ? qBound(0, visualStablePrefixLength, currentVisible.size())
        : qBound(0, patchResult.mutableTailStart, currentVisible.size());
    QString stablePrefix = currentVisible.left(tailStart);
    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_REPLAY_DIAG_INPUT utterance_id=%1 revision=%2 patchKind=replace_tail currentVisibleTextLength=%3 replacementTailLength=%4 stablePrefixLength=%5 targetTextLength=%6")
                .arg(message.progressiveUtteranceId,
                     QString::number(message.progressiveRevision),
                     QString::number(currentVisible.size()),
                     QString::number(message.replacementTail.size()),
                     QString::number(stablePrefix.size()),
                     QString::number(Utility::normalizeDisplayText(message.text).size())));
    QString targetText = patchResult.logicalText;
    QString replacementTail = visualBaseRebindSafe
        ? targetText.mid(tailStart)
        : patchResult.replacementTail;
    if (!targetText.startsWith(stablePrefix))
    {
        const int prefixLength = overlayCommonPrefixGraphemes(currentVisible, targetText);
        tailStart = prefixLength;
        stablePrefix = currentVisible.left(tailStart);
        targetText = patchResult.logicalText;
        replacementTail = targetText.mid(prefixLength);
    }
    if (!stablePrefix.isEmpty() && !replacementTail.isEmpty() && replacementTail.startsWith(stablePrefix))
    {
        logWarning(kOverlayCategory,
                   QStringLiteral("OVERLAY_PREFIX_REPLAY_BLOCKED unit_id=%1 utterance_id=%2 revision=%3 stable_prefix_len=%4 replacement_tail_len=%5 action=recompute_from_target")
                       .arg(message.subtitleUnitId,
                            message.progressiveUtteranceId,
                            QString::number(message.progressiveRevision),
                            QString::number(stablePrefix.size()),
                            QString::number(replacementTail.size())));
        replacementTail = targetText.startsWith(stablePrefix) ? targetText.mid(stablePrefix.size()) : replacementTail;
        if (targetText.startsWith(stablePrefix))
        {
            targetText = stablePrefix + replacementTail;
        }
    }
    if (targetText == currentVisible)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_NO_CHANGE unit_id=%1 utterance_id=%2 revision=%3")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision)));
        return true;
    }
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        const bool replayedPrefix = !stablePrefix.isEmpty()
            && !replacementTail.isEmpty()
            && replacementTail.startsWith(stablePrefix);
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"), message.progressiveUtteranceId);
        fields.insert(QStringLiteral("source_unit_id"), message.subtitleUnitId);
        fields.insert(QStringLiteral("source_revision"), message.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), message.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), message.segmentLineageId);
        fields.insert(QStringLiteral("translation_request_id"), message.revisionId);
        fields.insert(QStringLiteral("display_unit_id"), message.subtitleUnitId);
        fields.insert(QStringLiteral("overlay_unit_id"), message.subtitleUnitId);
        fields.insert(QStringLiteral("patch_kind"), QStringLiteral("replace_tail"));
        fields.insert(QStringLiteral("request_kind"), message.provisional ? QStringLiteral("preview") : QStringLiteral("final"));
        fields.insert(QStringLiteral("visible_before"), currentVisible);
        fields.insert(QStringLiteral("target_text"), targetText);
        fields.insert(QStringLiteral("action"), QStringLiteral("typewriter_replace_tail"));
        fields.insert(QStringLiteral("same_line_update"), true);
        fields.insert(QStringLiteral("full_replacement"), false);
        fields.insert(QStringLiteral("appended_text"), replacementTail);
        fields.insert(QStringLiteral("replayed_prefix"), replayedPrefix);
        fields.insert(QStringLiteral("visible_reset"), stablePrefix.isEmpty() && !currentVisible.isEmpty());
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), targetText);
        const QString currentEventId =
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("OVERLAY_RENDER_DECISION"), fields);
        if (replayedPrefix || (stablePrefix.isEmpty() && !currentVisible.isEmpty()))
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-OVERLAY-FULL-REPLACEMENT"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("overlay"));
            duplicate.insert(QStringLiteral("utterance_id"), message.progressiveUtteranceId);
            duplicate.insert(QStringLiteral("source_revision"), message.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"), message.revisionId);
            duplicate.insert(QStringLiteral("display_unit_id"), message.subtitleUnitId);
            duplicate.insert(QStringLiteral("overlay_unit_id"), message.subtitleUnitId);
            duplicate.insert(QStringLiteral("evidence"), replayedPrefix
                                 ? QStringLiteral("overlay replacement tail contains/replays stable prefix")
                                 : QStringLiteral("overlay replace_tail reset visible text to empty prefix"));
            duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    }

    m_progressiveTyping.utteranceId = message.progressiveUtteranceId.trimmed();
    m_progressiveTyping.subtitleUnitId = message.subtitleUnitId.trimmed();
    m_progressiveTyping.currentVisibleText = stablePrefix;
    m_progressiveTyping.targetText = targetText;
    m_progressiveTyping.patchKind = QStringLiteral("replace_tail");
    m_progressiveTyping.message = message;
    m_progressiveTyping.message.text = targetText;
    m_progressiveTyping.message.replacementTail = replacementTail;
    m_progressiveTyping.lastRevision = qMax(m_progressiveTyping.lastRevision, message.progressiveRevision);
    m_progressiveTyping.typewriterIndex = stablePrefix.size();
    m_progressiveTyping.stablePrefixLength = stablePrefix.size();
    m_progressiveTyping.mutableTailStart = tailStart;
    m_progressiveTyping.tickCount = 0;
    m_progressiveTyping.lastLoggedVisibleLength = -1;
    m_progressiveTyping.active = true;
    m_progressiveTyping.finalizing = message.progressiveFinal;
    m_progressiveTyping.startLogged = false;
    m_progressiveTyping.completionLogged = false;
    rememberLogicalState(message, targetText, patchResult.renderedText);
    logOverlayPatchAuditEvent(QStringLiteral("OVERLAY_LOGICAL_STATE_AFTER"),
                              m_progressiveTyping.message,
                              logicalStateForMessage(m_progressiveTyping.message),
                              patchInput,
                              patchResult,
                              QStringLiteral("after_replace_tail"),
                              patchResult.reason);

    m_hideTimer->stop();
    applyProgressiveVisibleText(stablePrefix, m_progressiveTyping.message);
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_PROGRESSIVE_REPLACE_TAIL_START unit_id=%1 utterance_id=%2 revision=%3 previousVisibleLength=%4 stablePrefixLength=%5 mutableTailStart=%6 replacementTailLen=%7 targetLength=%8")
                .arg(message.subtitleUnitId,
                     message.progressiveUtteranceId,
                     QString::number(message.progressiveRevision),
                     QString::number(currentVisible.size()),
                     QString::number(stablePrefix.size()),
                     QString::number(tailStart),
                     QString::number(qMax(0, targetText.size() - stablePrefix.size())),
                     QString::number(targetText.size())));
    QJsonObject startFields;
    startFields.insert(QStringLiteral("subtitleUnitId"), message.subtitleUnitId);
    startFields.insert(QStringLiteral("progressiveUtteranceId"), message.progressiveUtteranceId);
    startFields.insert(QStringLiteral("revision"), message.progressiveRevision);
    startFields.insert(QStringLiteral("currentVisibleLength"), currentVisible.size());
    startFields.insert(QStringLiteral("targetLength"), targetText.size());
    startFields.insert(QStringLiteral("patchKind"), QStringLiteral("replace_tail"));
    startFields.insert(QStringLiteral("reason"), patchResult.reason);
    PipelineDiagnostics::recordCinematicDiagnosticEvent(QStringLiteral("OVERLAY_PROGRESSIVE_REPLACE_TAIL_START"),
                                                        startFields);
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_REPLAY_DIAG_OUTPUT utterance_id=%1 revision=%2 textAddedThisTickLength=0 prefixRetyped=false labelCleared=false setTextFullTarget=false targetTextLength=%3")
                .arg(message.progressiveUtteranceId,
                     QString::number(message.progressiveRevision),
                     QString::number(targetText.size())));
    if (message.progressiveFinal)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_FINALIZE_START unit_id=%1 utterance_id=%2 revision=%3 visible_len=%4 target_len=%5")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision),
                         QString::number(stablePrefix.size()),
                         QString::number(targetText.size())));
    }
    m_progressiveTypewriterTimer->start(kProgressiveTypewriterTickMs);
    return true;
}

bool OverlayWindow::coalesceProgressivePatch(const OverlayMessage &message)
{
    const QString patchKind = message.progressivePatchKind.trimmed().toLower();
    if (message.progressiveRevision > 0
        && m_progressiveTyping.lastRevision > 0
        && message.progressiveRevision < m_progressiveTyping.lastRevision)
    {
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_STALE_PATCH_REJECTED unit_id=%1 utterance_id=%2 revision=%3 current_revision=%4")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision),
                         QString::number(m_progressiveTyping.lastRevision)));
        return true;
    }

    if (patchKind == QStringLiteral("no_change"))
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_NO_CHANGE unit_id=%1 utterance_id=%2 revision=%3")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision)));
        return true;
    }

    if (patchKind == QStringLiteral("append_suffix") || patchKind == QStringLiteral("final_cleanup"))
    {
        QString targetText = Utility::normalizeDisplayText(message.text);
        QString suffix = message.appendSuffix;
        const QString currentVisible = m_progressiveTyping.currentVisibleText;
        if (!suffix.isEmpty()
            && !currentVisible.isEmpty()
            && suffix.startsWith(currentVisible))
        {
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_PREFIX_REPLAY_BLOCKED unit_id=%1 utterance_id=%2 revision=%3 visible_len=%4 append_len=%5 action=coalesce_recompute_from_target")
                           .arg(message.subtitleUnitId,
                                message.progressiveUtteranceId,
                                QString::number(message.progressiveRevision),
                                QString::number(currentVisible.size()),
                                QString::number(suffix.size())));
            suffix.clear();
        }
        if (targetText.startsWith(currentVisible)
            && (suffix.isEmpty() || suffix == targetText))
        {
            suffix = targetText.mid(currentVisible.size());
        }
        if (targetText.isEmpty() && !suffix.isEmpty())
        {
            targetText = currentVisible + suffix;
        }
        if (!targetText.startsWith(currentVisible))
        {
            const int prefixLength = overlayCommonPrefixGraphemes(currentVisible, targetText);
            OverlayMessage replacementMessage = message;
            replacementMessage.progressivePatchKind = QStringLiteral("replace_tail");
            replacementMessage.stablePrefixLength = prefixLength;
            replacementMessage.mutableTailStart = prefixLength;
            replacementMessage.replacementTail = targetText.mid(prefixLength);
            replacementMessage.appendSuffix.clear();
            if (m_progressiveTypewriterTimer != nullptr)
            {
                m_progressiveTypewriterTimer->stop();
            }
            return startProgressiveReplaceTail(replacementMessage);
        }
        if (targetText.size() <= currentVisible.size())
        {
            return true;
        }
        m_progressiveTyping.targetText = targetText;
        m_progressiveTyping.message = message;
        m_progressiveTyping.message.text = targetText;
        m_progressiveTyping.message.appendSuffix = suffix;
        m_progressiveTyping.patchKind = QStringLiteral("append_suffix");
        m_progressiveTyping.lastRevision = qMax(m_progressiveTyping.lastRevision, message.progressiveRevision);
        m_progressiveTyping.finalizing = m_progressiveTyping.finalizing || message.progressiveFinal || patchKind == QStringLiteral("final_cleanup");
        rememberLogicalState(message, targetText, targetText);
        if (patchKind == QStringLiteral("final_cleanup"))
        {
            logInfo(kOverlayCategory,
                    QStringLiteral("OVERLAY_PROGRESSIVE_FINALIZE_START unit_id=%1 utterance_id=%2 revision=%3 visible_len=%4 target_len=%5")
                        .arg(message.subtitleUnitId,
                             message.progressiveUtteranceId,
                             QString::number(message.progressiveRevision),
                             QString::number(m_progressiveTyping.currentVisibleText.size()),
                             QString::number(targetText.size())));
        }
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_PATCH_COALESCED_DURING_TYPING unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4 target_len=%5")
                    .arg(message.subtitleUnitId,
                         message.progressiveUtteranceId,
                         QString::number(message.progressiveRevision),
                         patchKind,
                         QString::number(targetText.size())));
        return true;
    }

    if (patchKind == QStringLiteral("replace_tail"))
    {
        return startProgressiveReplaceTail(message);
    }

    logWarning(kOverlayCategory,
               QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_INVALID reason=coalesce_unknown_patch unit_id=%1 utterance_id=%2 patch_kind=%3 revision=%4")
                   .arg(message.subtitleUnitId,
                        message.progressiveUtteranceId,
                        patchKind,
                        QString::number(message.progressiveRevision)));
    return false;
}

int OverlayWindow::progressiveTypewriterChunkSize() const
{
    const int remaining = qMax(0, m_progressiveTyping.targetText.size() - m_progressiveTyping.typewriterIndex);
    if (m_progressiveTyping.finalizing || hasQueuedBacklog() || remaining > 80)
    {
        return kProgressiveTypewriterCatchupChunk;
    }
    return kProgressiveTypewriterNormalChunk;
}

void OverlayWindow::advanceProgressiveTypewriter()
{
    if (!m_progressiveTyping.active)
    {
        m_progressiveTypewriterTimer->stop();
        return;
    }

    if (m_progressiveTyping.typewriterIndex >= m_progressiveTyping.targetText.size())
    {
        finishProgressivePatch(m_progressiveTyping.finalizing);
        return;
    }

    int nextIndex = qMin(m_progressiveTyping.targetText.size(),
                         m_progressiveTyping.typewriterIndex + progressiveTypewriterChunkSize());
    while (nextIndex < m_progressiveTyping.targetText.size()
           && nextIndex > 0
           && !overlayIsGraphemeBoundary(m_progressiveTyping.targetText, nextIndex))
    {
        ++nextIndex;
    }

    m_progressiveTyping.typewriterIndex = nextIndex;
    const QString previousVisibleText = m_progressiveTyping.currentVisibleText;
    const QString visibleText = m_progressiveTyping.targetText.left(nextIndex);
    QString textAddedThisTick;
    bool prefixRetyped = false;
    if (visibleText.startsWith(previousVisibleText))
    {
        textAddedThisTick = visibleText.mid(previousVisibleText.size());
    }
    else
    {
        prefixRetyped = true;
        textAddedThisTick = visibleText;
    }
    if (m_progressiveTyping.patchKind == QStringLiteral("append_suffix")
        && !previousVisibleText.isEmpty()
        && textAddedThisTick.startsWith(previousVisibleText))
    {
        prefixRetyped = true;
        logWarning(kOverlayCategory,
                   QStringLiteral("OVERLAY_PREFIX_REPLAY_BLOCKED unit_id=%1 utterance_id=%2 revision=%3 text_added_len=%4 visible_len=%5 action=stop_patch")
                       .arg(m_progressiveTyping.subtitleUnitId,
                            m_progressiveTyping.utteranceId,
                            QString::number(m_progressiveTyping.lastRevision),
                            QString::number(textAddedThisTick.size()),
                            QString::number(previousVisibleText.size())));
        if (m_progressiveTypewriterTimer != nullptr)
        {
            m_progressiveTypewriterTimer->stop();
        }
        m_progressiveTyping.active = false;
        scheduleHideTimerForCurrentState(false);
        return;
    }
    applyProgressiveVisibleText(visibleText, m_progressiveTyping.message);
    ++m_progressiveTyping.tickCount;
    if ((m_progressiveTyping.tickCount % 4) == 0 || nextIndex >= m_progressiveTyping.targetText.size())
    {
        const QString tickEvent = m_progressiveTyping.patchKind == QStringLiteral("replace_tail")
            ? QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_TYPED")
            : QStringLiteral("OVERLAY_PROGRESSIVE_APPEND_SUFFIX_TICK");
        logInfo(kOverlayCategory,
                QStringLiteral("%1 unit_id=%2 utterance_id=%3 revision=%4 typedLen=%5 visibleLength=%6 targetLength=%7")
                    .arg(tickEvent,
                         m_progressiveTyping.subtitleUnitId,
                         m_progressiveTyping.utteranceId,
                         QString::number(m_progressiveTyping.lastRevision),
                         QString::number(qMax(0, visibleText.size() - m_progressiveTyping.stablePrefixLength)),
                         QString::number(visibleText.size()),
                         QString::number(m_progressiveTyping.targetText.size())));
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_REPLAY_DIAG_OUTPUT utterance_id=%1 revision=%2 textAddedThisTickLength=%3 prefixRetyped=%4 labelCleared=false setTextFullTarget=false targetTextLength=%5")
                    .arg(m_progressiveTyping.utteranceId,
                         QString::number(m_progressiveTyping.lastRevision),
                         QString::number(textAddedThisTick.size()),
                         prefixRetyped ? QStringLiteral("true") : QStringLiteral("false"),
                         QString::number(m_progressiveTyping.targetText.size())));
    }

    if (m_progressiveTyping.typewriterIndex >= m_progressiveTyping.targetText.size())
    {
        finishProgressivePatch(m_progressiveTyping.finalizing);
    }
}

void OverlayWindow::applyProgressiveVisibleText(const QString &visibleText, const OverlayMessage &message)
{
    const QString previousVisibleText = m_progressiveTyping.currentVisibleText;
    const QString statePatchKind = m_progressiveTyping.patchKind.trimmed().toLower();
    const QString messagePatchKind = message.progressivePatchKind.trimmed().toLower();
    const QString activePatchKind = !statePatchKind.isEmpty() ? statePatchKind : messagePatchKind;
    const bool replaceTailPatch = activePatchKind == QStringLiteral("replace_tail");
    const bool appendSuffixPatch = activePatchKind == QStringLiteral("append_suffix")
        || activePatchKind == QStringLiteral("final_cleanup");
    const bool progressivePatchActive = (m_progressiveTyping.active || !message.progressiveUtteranceId.trimmed().isEmpty())
        && (replaceTailPatch || appendSuffixPatch);
    const QString activeTargetText = !m_progressiveTyping.targetText.isEmpty()
        ? m_progressiveTyping.targetText
        : Utility::normalizeDisplayText(message.text);
    const QString activeUtteranceId = !m_progressiveTyping.utteranceId.trimmed().isEmpty()
        ? m_progressiveTyping.utteranceId.trimmed()
        : message.progressiveUtteranceId.trimmed();
    const QString activeUnitId = !m_progressiveTyping.subtitleUnitId.trimmed().isEmpty()
        ? m_progressiveTyping.subtitleUnitId.trimmed()
        : message.subtitleUnitId.trimmed();
    const qint64 activeRevision = m_progressiveTyping.lastRevision > 0
        ? m_progressiveTyping.lastRevision
        : message.progressiveRevision;

    OverlayMessage displayMessage = message;
    displayMessage.text = Utility::normalizeDisplayText(visibleText);
    displayMessage.uiReceivedAtMs = currentWallClockMs();

    if (progressivePatchActive)
    {
        if (!m_progressiveTyping.startLogged)
        {
                logInfo(kOverlayCategory,
                        QStringLiteral("OVERLAY_PROGRESSIVE_PATH_DECISION utterance_id=%1 revision=%2 patchKind=%3 handledByProgressivePath=true fallbackReason=- currentVisibleLength=%4 targetLength=%5")
                        .arg(activeUtteranceId,
                             QString::number(activeRevision),
                             activePatchKind,
                             QString::number(previousVisibleText.size()),
                             QString::number(activeTargetText.size())));
                logInfo(kOverlayCategory,
                        QStringLiteral("OVERLAY_FULL_REPLACEMENT_BLOCKED utterance_id=%1 patchKind=%2 reason=progressive_patch_rendered_incrementally")
                        .arg(activeUtteranceId,
                             activePatchKind));
            const QString startEvent = replaceTailPatch
                ? QStringLiteral("OVERLAY_PROGRESSIVE_REPLACE_TAIL_START")
                : QStringLiteral("OVERLAY_PROGRESSIVE_APPEND_SUFFIX_START");
            logInfo(kOverlayCategory,
                    QStringLiteral("%1 unit_id=%2 utterance_id=%3 revision=%4 stablePrefixLength=%5 previousVisibleLength=%6 typedLen=%7 targetLength=%8")
                        .arg(startEvent,
                             activeUnitId,
                             activeUtteranceId,
                             QString::number(activeRevision),
                             QString::number(m_progressiveTyping.stablePrefixLength),
                             QString::number(previousVisibleText.size()),
                             QString::number(qMax(0, activeTargetText.size() - m_progressiveTyping.stablePrefixLength)),
                             QString::number(activeTargetText.size())));
            m_progressiveTyping.startLogged = true;
        }

        if (!previousVisibleText.isEmpty()
            && displayMessage.text.isEmpty()
            && m_progressiveTyping.stablePrefixLength > 0)
        {
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_PROGRESSIVE_VISIBLE_RESET_BUG unit_id=%1 utterance_id=%2 revision=%3 previous_visible_len=%4 target_len=%5 action=blocked")
                           .arg(m_progressiveTyping.subtitleUnitId,
                                activeUtteranceId,
                                QString::number(activeRevision),
                                QString::number(previousVisibleText.size()),
                                QString::number(activeTargetText.size())));
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_PROGRESSIVE_CLEAR_LABEL_BLOCKED subtitleUnitId=%1 progressiveUtteranceId=%2 revision=%3 currentVisibleLength=%4 targetLength=%5 patchKind=%6 reason=progressive_visible_reset_guard")
                           .arg(m_progressiveTyping.subtitleUnitId,
                                activeUtteranceId,
                                QString::number(activeRevision),
                                QString::number(previousVisibleText.size()),
                                QString::number(activeTargetText.size()),
                                activePatchKind));
            QJsonObject clearFields;
            clearFields.insert(QStringLiteral("subtitleUnitId"), m_progressiveTyping.subtitleUnitId);
            clearFields.insert(QStringLiteral("progressiveUtteranceId"), activeUtteranceId);
            clearFields.insert(QStringLiteral("revision"), activeRevision);
            clearFields.insert(QStringLiteral("currentVisibleLength"), previousVisibleText.size());
            clearFields.insert(QStringLiteral("targetLength"), activeTargetText.size());
            clearFields.insert(QStringLiteral("patchKind"), activePatchKind);
            clearFields.insert(QStringLiteral("reason"), QStringLiteral("progressive_visible_reset_guard"));
            PipelineDiagnostics::recordCinematicDiagnosticEvent(QStringLiteral("OVERLAY_PROGRESSIVE_CLEAR_LABEL_BLOCKED"),
                                                                clearFields);
            return;
        }

        QString textAddedThisTick;
        bool prefixRetyped = false;
        if (displayMessage.text.startsWith(previousVisibleText))
        {
            textAddedThisTick = displayMessage.text.mid(previousVisibleText.size());
        }
        else if (replaceTailPatch)
        {
            const int stablePrefixLength = qBound(0, m_progressiveTyping.stablePrefixLength, displayMessage.text.size());
            const QString stablePrefix = activeTargetText.left(stablePrefixLength);
            prefixRetyped = stablePrefixLength > 0 && !displayMessage.text.startsWith(stablePrefix);
            textAddedThisTick = displayMessage.text.mid(stablePrefixLength);
        }
        else
        {
            prefixRetyped = true;
            textAddedThisTick = displayMessage.text;
        }

        if (appendSuffixPatch
            && !previousVisibleText.isEmpty()
            && textAddedThisTick.startsWith(previousVisibleText))
        {
            logWarning(kOverlayCategory,
                       QStringLiteral("OVERLAY_PREFIX_REPLAY_BLOCKED unit_id=%1 utterance_id=%2 revision=%3 text_added_len=%4 visible_len=%5 action=reject_tick")
                           .arg(m_progressiveTyping.subtitleUnitId,
                                activeUtteranceId,
                                QString::number(activeRevision),
                                QString::number(textAddedThisTick.size()),
                                QString::number(previousVisibleText.size())));
            return;
        }

        const bool visibleLengthChanged = displayMessage.text.size() != m_progressiveTyping.lastLoggedVisibleLength;
        const bool typedAnyPayload = displayMessage.text.size() > m_progressiveTyping.stablePrefixLength;
        if (visibleLengthChanged && typedAnyPayload)
        {
            const QString tickEvent = replaceTailPatch
                ? QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_TYPED")
                : QStringLiteral("OVERLAY_PROGRESSIVE_APPEND_SUFFIX_TICK");
            logInfo(kOverlayCategory,
                    QStringLiteral("%1 unit_id=%2 utterance_id=%3 revision=%4 typedLen=%5 visibleLength=%6 targetLength=%7")
                        .arg(tickEvent,
                             activeUnitId,
                             activeUtteranceId,
                             QString::number(activeRevision),
                             QString::number(qMax(0, displayMessage.text.size() - m_progressiveTyping.stablePrefixLength)),
                             QString::number(displayMessage.text.size()),
                             QString::number(activeTargetText.size())));
            logInfo(kOverlayCategory,
                    QStringLiteral("OVERLAY_REPLAY_DIAG_OUTPUT utterance_id=%1 revision=%2 textAddedThisTickLength=%3 prefixRetyped=%4 labelCleared=false setTextFullTarget=false targetTextLength=%5")
                        .arg(activeUtteranceId,
                             QString::number(activeRevision),
                             QString::number(textAddedThisTick.size()),
                             prefixRetyped ? QStringLiteral("true") : QStringLiteral("false"),
                             QString::number(activeTargetText.size())));
            m_progressiveTyping.lastLoggedVisibleLength = displayMessage.text.size();
        }
    }

    OverlayLayout measuredLayout = measureTextLayout(displayMessage.text,
                                                     currentScreenGeometry());
    m_currentMessage = displayMessage;
    m_currentLayout = measuredLayout;
    const int effectiveLineCount = displayMessage.preferredLineCount > 0
        ? displayMessage.preferredLineCount
        : measuredLayout.lineCount;
    m_currentMinimumDwellMs = minimumReadableDwellMs(displayMessage, effectiveLineCount);
    m_currentMaximumVisibilityMs = maximumVisibilityDurationMs(displayMessage, effectiveLineCount);
    m_hasCurrentMessage = true;
    if (!m_currentLineTimer.isValid())
    {
        m_currentLineTimer.restart();
    }

    m_progressiveTyping.currentVisibleText = displayMessage.text;

    m_textLabel->setTextFormat(Qt::PlainText);
    m_textLabel->setText(displayMessage.text);
    const QList<QLabel *> progressiveLabels = findChildren<QLabel *>();
    int progressiveVisibleLabelCount = 0;
    for (QLabel *label : progressiveLabels)
    {
        if (label != nullptr && label->isVisible())
        {
            ++progressiveVisibleLabelCount;
        }
    }
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_VISUAL_TEXT_BUILD_TRACE update_id=%1 source_function=OverlayWindow::applyProgressiveVisibleText incoming_unit_count=1 active_visible_unit_count=%2 subtitle_unit_id=%3 progressiveUtteranceId=%4 patchKind=%5 before_text_raw='%6' incoming_text_raw='%7' after_text_raw='%8' before_contains_newline=%9 incoming_contains_newline=%10 after_contains_newline=%11 before_contains_br=%12 incoming_contains_br=%13 after_contains_br=%14 label_count_after_update=%15 visible_label_count_after_update=%16")
                .arg(QStringLiteral("progressive:%1:%2").arg(activeUnitId, QString::number(activeRevision)),
                     QString::number(progressiveVisibleLabelCount),
                     activeUnitId.trimmed().isEmpty() ? QStringLiteral("-") : activeUnitId,
                     activeUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : activeUtteranceId,
                     activePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : activePatchKind,
                     previewTextForLog(previousVisibleText),
                     previewTextForLog(activeTargetText),
                     previewTextForLog(displayMessage.text),
                     previousVisibleText.contains(QLatin1Char('\n')) || previousVisibleText.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                     activeTargetText.contains(QLatin1Char('\n')) || activeTargetText.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                     displayMessage.text.contains(QLatin1Char('\n')) || displayMessage.text.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                     containsHtmlBreak(previousVisibleText) ? QStringLiteral("true") : QStringLiteral("false"),
                     containsHtmlBreak(activeTargetText) ? QStringLiteral("true") : QStringLiteral("false"),
                     containsHtmlBreak(displayMessage.text) ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(progressiveLabels.size()),
                     QString::number(progressiveVisibleLabelCount)));
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_SINGLE_PARAGRAPH_RENDERED unit_id=%1 text_len=%2 contains_newline=%3 label_format=plain source=progressive text='%4'")
                .arg(displayMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.subtitleUnitId,
                     QString::number(displayMessage.text.size()),
                     displayMessage.text.contains(QLatin1Char('\n')) ? QStringLiteral("true") : QStringLiteral("false"),
                     previewTextForLog(displayMessage.text)));
    dumpOverlayVisualWidgetTree(QStringLiteral("applyProgressiveVisibleText"));
    applyMeasuredLayout(measuredLayout);
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_PROGRESSIVE_ADAPTIVE_RESIZE utterance_id=%1 revision=%2 patchKind=%3 visible_text_len=%4 final_width=%5 final_height=%6 wrapped=%7")
                .arg(activeUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : activeUtteranceId,
                     QString::number(activeRevision),
                     activePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : activePatchKind,
                     QString::number(displayMessage.text.size()),
                     QString::number(measuredLayout.windowSize.width()),
                     QString::number(measuredLayout.windowSize.height()),
                     measuredLayout.lineCount > 1 ? QStringLiteral("true") : QStringLiteral("false")));
    emit displayedTextChanged(displayMessage.text);
    if (!displayMessage.progressiveUtteranceId.trimmed().isEmpty())
    {
        emit displayedProgressiveTextChanged(displayMessage.text,
                                             displayMessage.progressiveUtteranceId.trimmed(),
                                             displayMessage.progressiveRevision);
    }
    show();
    emit visibilityStateChanged(true);
    raise();
    ensureGeometryOnResolvedScreen();
    applyNativeOverlayFlags();
    enforceVisibleOpacityForCurrentLine(displayMessage, QStringLiteral("progressive_typewriter_tick"));

    if (progressivePatchActive
        && !m_progressiveTyping.completionLogged
        && !activeTargetText.isEmpty()
        && displayMessage.text == activeTargetText)
    {
        const QString completionEvent = replaceTailPatch
            ? QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_REPLACED")
            : QStringLiteral("OVERLAY_PROGRESSIVE_SUFFIX_APPENDED");
        logInfo(kOverlayCategory,
                QStringLiteral("%1 unit_id=%2 utterance_id=%3 revision=%4 finalVisibleLength=%5 stablePrefixLength=%6 source=apply_visible_text")
                    .arg(completionEvent,
                         activeUnitId,
                         activeUtteranceId,
                         QString::number(activeRevision),
                         QString::number(displayMessage.text.size()),
                         QString::number(m_progressiveTyping.stablePrefixLength)));
        QJsonObject completionFields;
        completionFields.insert(QStringLiteral("subtitleUnitId"), activeUnitId);
        completionFields.insert(QStringLiteral("progressiveUtteranceId"), activeUtteranceId);
        completionFields.insert(QStringLiteral("revision"), activeRevision);
        completionFields.insert(QStringLiteral("currentVisibleLength"), displayMessage.text.size());
        completionFields.insert(QStringLiteral("targetLength"), activeTargetText.size());
        completionFields.insert(QStringLiteral("patchKind"), replaceTailPatch
                                ? QStringLiteral("replace_tail")
                                : QStringLiteral("append_suffix"));
        completionFields.insert(QStringLiteral("reason"), QStringLiteral("apply_visible_text_completed"));
        PipelineDiagnostics::recordCinematicDiagnosticEvent(completionEvent, completionFields);
        m_progressiveTyping.completionLogged = true;
    }
}

void OverlayWindow::finishProgressivePatch(const bool finalizing)
{
    if (m_progressiveTypewriterTimer != nullptr)
    {
        m_progressiveTypewriterTimer->stop();
    }
    if (m_progressiveTyping.currentVisibleText != m_progressiveTyping.targetText)
    {
        applyProgressiveVisibleText(m_progressiveTyping.targetText, m_progressiveTyping.message);
    }

    const QString completionEvent = m_progressiveTyping.patchKind == QStringLiteral("replace_tail")
        ? QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_REPLACED")
        : QStringLiteral("OVERLAY_PROGRESSIVE_SUFFIX_APPENDED");
    if (m_progressiveTyping.patchKind == QStringLiteral("replace_tail"))
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_TAIL_TYPED unit_id=%1 utterance_id=%2 revision=%3 typedLen=%4 visibleLength=%5")
                    .arg(m_progressiveTyping.subtitleUnitId,
                         m_progressiveTyping.utteranceId,
                         QString::number(m_progressiveTyping.lastRevision),
                         QString::number(qMax(0, m_progressiveTyping.currentVisibleText.size() - m_progressiveTyping.stablePrefixLength)),
                         QString::number(m_progressiveTyping.currentVisibleText.size())));
    }
    if (!m_progressiveTyping.completionLogged)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("%1 unit_id=%2 utterance_id=%3 revision=%4 finalVisibleLength=%5 stablePrefixLength=%6")
                    .arg(completionEvent,
                         m_progressiveTyping.subtitleUnitId,
                         m_progressiveTyping.utteranceId,
                         QString::number(m_progressiveTyping.lastRevision),
                         QString::number(m_progressiveTyping.currentVisibleText.size()),
                         QString::number(m_progressiveTyping.stablePrefixLength)));
        QJsonObject completionFields;
        completionFields.insert(QStringLiteral("subtitleUnitId"), m_progressiveTyping.subtitleUnitId);
        completionFields.insert(QStringLiteral("progressiveUtteranceId"), m_progressiveTyping.utteranceId);
        completionFields.insert(QStringLiteral("revision"), m_progressiveTyping.lastRevision);
        completionFields.insert(QStringLiteral("currentVisibleLength"), m_progressiveTyping.currentVisibleText.size());
        completionFields.insert(QStringLiteral("targetLength"), m_progressiveTyping.targetText.size());
        completionFields.insert(QStringLiteral("patchKind"), m_progressiveTyping.patchKind);
        completionFields.insert(QStringLiteral("reason"), QStringLiteral("finish_progressive_patch_completed"));
        PipelineDiagnostics::recordCinematicDiagnosticEvent(completionEvent, completionFields);
        m_progressiveTyping.completionLogged = true;
    }

    m_progressiveTyping.active = false;
    if (finalizing)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_PROGRESSIVE_UTTERANCE_FINALIZED unit_id=%1 utterance_id=%2 revision=%3 final_text_len=%4")
                    .arg(m_progressiveTyping.subtitleUnitId,
                         m_progressiveTyping.utteranceId,
                         QString::number(m_progressiveTyping.lastRevision),
                         QString::number(m_progressiveTyping.currentVisibleText.size())));
        scheduleHideTimerForCurrentState(true);
        return;
    }

    scheduleHideTimerForCurrentState(false);
}

void OverlayWindow::scheduleHideTimerForCurrentState(const bool resetElapsed)
{
    if (m_progressiveTypewriterTimer != nullptr && m_progressiveTypewriterTimer->isActive())
    {
        m_hideTimer->stop();
        return;
    }

    if (!m_hasCurrentMessage)
    {
        m_hideTimer->stop();
        return;
    }

    const int elapsedMs = resetElapsed ? 0 : currentLineElapsedMs();
    if (m_currentMessage.provisional)
    {
        const int effectiveLineCount = m_currentMessage.preferredLineCount > 0
            ? m_currentMessage.preferredLineCount
            : qMax(1, m_currentLayout.lineCount);
        const int targetDelayMs = qMax(1, provisionalVisibilityDurationMs(m_currentMessage, effectiveLineCount) - elapsedMs);
        const int currentRemainingMs = m_hideTimer->isActive() ? m_hideTimer->remainingTime() : -1;
        if (resetElapsed || currentRemainingMs < 0 || currentRemainingMs > targetDelayMs)
        {
            m_hideTimer->start(targetDelayMs);
        }
        return;
    }

    pruneQueuedBacklogForFreshness(QStringLiteral("Trimmed queued subtitles for visual capacity before recalculating overlay dwell timing"),
                                   false,
                                   false);
    const bool hasQueuedMessage = hasQueuedBacklog();
    const int maximumVisibilityMs = qMax(m_currentMaximumVisibilityMs,
                                         m_currentMinimumDwellMs);

    int targetDelayMs = maximumVisibilityMs - elapsedMs;
    if (hasQueuedMessage)
    {
        const int remainingReadableMs = qMax(0, m_currentMinimumDwellMs - elapsedMs);
        const int remainingPreferredMs = qMax(0, maximumVisibilityMs - elapsedMs);
        targetDelayMs = remainingReadableMs > 0
            ? qMin(kQueuedAdvanceMaximumWaitMs, remainingReadableMs)
            : qMin(kQueuedAdvanceMaximumWaitMs,
                   qMax(kQueuedAdvanceGraceMs, qMin(450, remainingPreferredMs)));
    }

    targetDelayMs = qMax(1, targetDelayMs);
    const int currentRemainingMs = m_hideTimer->isActive() ? m_hideTimer->remainingTime() : -1;
    if (resetElapsed || currentRemainingMs < 0 || currentRemainingMs > targetDelayMs)
    {
        m_hideTimer->start(targetDelayMs);
    }
}
void OverlayWindow::displayNextMessage()
{
    if (m_hasCurrentMessage && m_currentMessage.provisional)
    {
        logDebug(kOverlayCategory,
                 QStringLiteral("Expired provisional subtitle without a committed upgrade: %1")
                     .arg(previewTextForLog(m_currentMessage.text)));
        removeQueuedPresentationChainMessages(m_currentMessage, true);
    }

    pruneQueuedBacklogForFreshness(QStringLiteral("Trimmed queued subtitles for visual capacity before advancing the overlay queue"),
                                   false,
                                   false);
    drainSpilloverIntoPendingQueue();
    if (!m_pendingQueue.isEmpty())
    {
        const OverlayMessage next = m_pendingQueue.dequeue();
        drainSpilloverIntoPendingQueue();
        displayMessageNow(next, false);
        return;
    }

    if (m_hasAssemblingMessage)
    {
        m_assemblyTimer->stop();
        const OverlayMessage assembled = m_assemblingMessage;
        m_assemblingMessage = OverlayMessage{};
        m_hasAssemblingMessage = false;
        m_assemblyLifetimeTimer.invalidate();
        m_assemblyGapTimer.invalidate();
        displayMessageNow(assembled, false);
        return;
    }

    startFadeOut();
}
void OverlayWindow::displayMessageNow(const OverlayMessage &message, const bool resetOpacity)
{
    OverlayMessage displayMessage = message;
    if (!displayMessage.progressiveUtteranceId.trimmed().isEmpty())
    {
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_DISPLAY_NOW_PROGRESSIVE_METADATA unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4 append_len=%5 replacement_tail_len=%6 text_len=%7")
                    .arg(displayMessage.subtitleUnitId,
                         displayMessage.progressiveUtteranceId,
                         QString::number(displayMessage.progressiveRevision),
                         displayMessage.progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.progressivePatchKind.trimmed(),
                         QString::number(displayMessage.appendSuffix.size()),
                         QString::number(displayMessage.replacementTail.size()),
                         QString::number(displayMessage.text.size())));
        const QString utteranceId = displayMessage.progressiveUtteranceId.trimmed();
        const bool sameProgressiveUtterance =
            (m_progressiveTyping.utteranceId.trimmed() == utteranceId)
            || (m_hasCurrentMessage && m_currentMessage.progressiveUtteranceId.trimmed() == utteranceId);
        const QString patchKind = displayMessage.progressivePatchKind.trimmed().toLower();
        if (sameProgressiveUtterance
            && patchKind != QStringLiteral("initial")
            && patchKind != QStringLiteral("no_change"))
        {
            QString currentVisible = !m_progressiveTyping.currentVisibleText.isEmpty()
                ? m_progressiveTyping.currentVisibleText
                : Utility::normalizeDisplayText(m_currentMessage.text);
            const QString targetText = Utility::normalizeDisplayText(displayMessage.text);
            if (!targetText.isEmpty() && targetText != currentVisible)
            {
                if (displayMessage.progressivePatchKind.trimmed().isEmpty())
                {
                    if (!currentVisible.isEmpty() && targetText.startsWith(currentVisible))
                    {
                        displayMessage.progressivePatchKind = QStringLiteral("append_suffix");
                        displayMessage.stablePrefixLength = currentVisible.size();
                        displayMessage.mutableTailStart = currentVisible.size();
                        displayMessage.appendSuffix = targetText.mid(currentVisible.size());
                    }
                    else
                    {
                        const int prefixLength = overlayCommonPrefixGraphemes(currentVisible, targetText);
                        displayMessage.progressivePatchKind = QStringLiteral("replace_tail");
                        displayMessage.stablePrefixLength = prefixLength;
                        displayMessage.mutableTailStart = prefixLength;
                        displayMessage.replacementTail = targetText.mid(prefixLength);
                    }
                    logWarning(kLatencyCategory,
                               QStringLiteral("OVERLAY_PROGRESSIVE_METADATA_RECONSTRUCTED_AT_DISPLAY unit_id=%1 utterance_id=%2 revision=%3 patch_kind=%4 stable_prefix_len=%5 append_len=%6 replacement_tail_len=%7")
                                   .arg(displayMessage.subtitleUnitId,
                                        utteranceId,
                                        QString::number(displayMessage.progressiveRevision),
                                        displayMessage.progressivePatchKind,
                                        QString::number(displayMessage.stablePrefixLength),
                                        QString::number(displayMessage.appendSuffix.size()),
                                        QString::number(displayMessage.replacementTail.size())));
                }
                if (handleProgressiveOverlayPatch(&displayMessage))
                {
                    return;
                }
            }
        }
    }
    const bool updatingSameUnit = m_hasCurrentMessage && hasSameSubtitleUnit(m_currentMessage, displayMessage);
    const QSize previousSameUnitContentSize = updatingSameUnit ? m_currentLayout.contentSize : QSize();
    displayMessage.uiReceivedAtMs = currentWallClockMs();
    QElapsedTimer layoutTimer;
    layoutTimer.start();
    displayMessage.layoutStartedAtMs = displayMessage.uiReceivedAtMs;
    auto stageContinuationOrDefer = [&](const QList<OverlayMessage> &messages,
                                        const QString &overflowContext,
                                        const QString &warningContext) {
        if (messages.size() <= 1)
        {
            return true;
        }

        if (prependPendingMessages(messages.mid(1), overflowContext))
        {
            return true;
        }

        logWarning(kOverlayCategory,
                   QStringLiteral("%1: %2")
                       .arg(warningContext)
                       .arg(previewTextForLog(messages.front().text)));

        if (prependPendingMessages(messages, overflowContext))
        {
            if (!m_hasCurrentMessage && !m_pendingQueue.isEmpty())
            {
                const OverlayMessage stagedMessage = m_pendingQueue.dequeue();
                displayMessageNow(stagedMessage, resetOpacity);
            }
            else
            {
                scheduleHideTimerForCurrentState();
            }
        }

        return false;
    };

    const QList<OverlayMessage> composedMessages = composeSubtitleUnits(displayMessage);
    if (!composedMessages.isEmpty())
    {
        if (composedMessages.size() > 1)
        {
            logDebug(kOverlayCategory,
                     QStringLiteral("Composed long translation into %1 subtitle units: %2")
                         .arg(composedMessages.size())
                         .arg(previewTextForLog(message.text)));
            if (!stageContinuationOrDefer(
                    composedMessages,
                    QStringLiteral("Pending queue overflow while composing long subtitle units"),
                    QStringLiteral("Pending queue overflow while composing long subtitle units; deferred the full subtitle instead of showing a partial line")))
            {
                return;
            }
        }

        displayMessage = composedMessages.front();
    }

    OverlayLayout measuredLayout = measureTextLayout(displayMessage.text,
                                                     currentScreenGeometry());
    if (measuredLayout.exceedsMaximumHeight)
    {
        const QList<OverlayMessage> paginatedMessages = paginateMessage(displayMessage, measuredLayout);
        if (!paginatedMessages.isEmpty())
        {
            if (paginatedMessages.size() > 1)
            {
                logInfo(kOverlayCategory,
                        QStringLiteral("Overlay paginated an oversized translation into %1 readable pages.")
                            .arg(paginatedMessages.size()));
            }

            if (!stageContinuationOrDefer(
                    paginatedMessages,
                    QStringLiteral("Pending queue overflow while paginating oversized subtitle pages"),
                    QStringLiteral("Pending queue overflow while paginating oversized subtitle pages; deferred the full subtitle instead of showing a partial page")))
            {
                return;
            }

            displayMessage = paginatedMessages.front();

            measuredLayout = measureTextLayout(displayMessage.text,
                                               currentScreenGeometry());
        }
    }
    displayMessage.layoutFinishedAtMs = currentWallClockMs();
    displayMessage.layoutDurationMs = layoutTimer.isValid() ? layoutTimer.elapsed() : -1;
    if (updatingSameUnit)
    {
        const int previousContentWidth = m_currentLayout.contentWidth > 0
            ? m_currentLayout.contentWidth
            : previousSameUnitContentSize.width();
        const int previousWindowWidth = m_currentLayout.windowSize.width();
        const int widthDelta = qAbs(measuredLayout.windowSize.width() - previousWindowWidth);
        if (previousContentWidth > 0 && previousWindowWidth > 0 && widthDelta > 0 && widthDelta < kWidthJitterDeadbandPx)
        {
            measuredLayout.layoutModeReason = QStringLiteral("same_unit_adaptive_remeasure");
        }
        logInfo(kLatencyCategory,
                QStringLiteral("OVERLAY_UNIT_STABLE_GEOMETRY unit=%1 revision=%2 prev_w=%3 prev_h=%4 new_w=%5 new_h=%6 preferred_w=%7 width_delta=%8 deadband=%9 layout_ms=%10")
                    .arg(displayMessage.subtitleUnitId,
                         displayMessage.revisionId,
                         QString::number(previousSameUnitContentSize.width()),
                         QString::number(previousSameUnitContentSize.height()),
                         QString::number(measuredLayout.contentSize.width()),
                         QString::number(measuredLayout.contentSize.height()),
                         QString::number(displayMessage.preferredContentWidth),
                         QString::number(widthDelta),
                         QString::number(kWidthJitterDeadbandPx),
                         QString::number(displayMessage.layoutDurationMs)));
    }

    m_hideTimer->stop();
    m_opacityAnimation->stop();

    const QString previousVisibleBeforeDisplay = m_hasCurrentMessage ? m_currentMessage.text : QString();
    const QString displayProgressiveUtteranceId = displayMessage.progressiveUtteranceId.trimmed();
    const QString displayPatchKind = displayMessage.progressivePatchKind.trimmed().toLower();
    const bool sameDisplayProgressiveUtterance = !displayProgressiveUtteranceId.isEmpty()
        && ((m_progressiveTyping.utteranceId.trimmed().compare(displayProgressiveUtteranceId, Qt::CaseInsensitive) == 0)
            || (m_hasCurrentMessage
                && m_currentMessage.progressiveUtteranceId.trimmed().compare(displayProgressiveUtteranceId,
                                                                              Qt::CaseInsensitive) == 0));
    const QString currentVisibleBeforeDisplay = !m_progressiveTyping.currentVisibleText.isEmpty()
        ? m_progressiveTyping.currentVisibleText
        : previousVisibleBeforeDisplay;
    if (sameDisplayProgressiveUtterance
        && !currentVisibleBeforeDisplay.trimmed().isEmpty()
        && (displayPatchKind.isEmpty() || displayPatchKind == QStringLiteral("initial"))
        && Utility::normalizeDisplayText(displayMessage.text) != Utility::normalizeDisplayText(currentVisibleBeforeDisplay))
    {
        const qint64 previousRevision = m_progressiveTyping.lastRevision > 0
            ? m_progressiveTyping.lastRevision
            : m_currentMessage.progressiveRevision;
        logWarning(kOverlayCategory,
                   QStringLiteral("OVERLAY_UNEXPECTED_INITIAL_FOR_EXISTING_UTTERANCE subtitleUnitId=%1 progressiveUtteranceId=%2 revision=%3 previousRevision=%4 currentVisibleLength=%5 targetLength=%6 patchKind=%7 reason=display_message_now_initial_or_full_update_for_existing_utterance")
                       .arg(displayMessage.subtitleUnitId,
                            displayProgressiveUtteranceId,
                            QString::number(displayMessage.progressiveRevision),
                            QString::number(previousRevision),
                            QString::number(currentVisibleBeforeDisplay.size()),
                            QString::number(displayMessage.text.size()),
                            displayPatchKind.isEmpty() ? QStringLiteral("full") : displayPatchKind));
        QJsonObject initialFields;
        initialFields.insert(QStringLiteral("subtitleUnitId"), displayMessage.subtitleUnitId);
        initialFields.insert(QStringLiteral("progressiveUtteranceId"), displayProgressiveUtteranceId);
        initialFields.insert(QStringLiteral("revision"), displayMessage.progressiveRevision);
        initialFields.insert(QStringLiteral("previousRevision"), previousRevision);
        initialFields.insert(QStringLiteral("currentVisibleLength"), currentVisibleBeforeDisplay.size());
        initialFields.insert(QStringLiteral("targetLength"), displayMessage.text.size());
        initialFields.insert(QStringLiteral("patchKind"), displayPatchKind.isEmpty() ? QStringLiteral("full") : displayPatchKind);
        initialFields.insert(QStringLiteral("reason"), QStringLiteral("display_message_now_initial_or_full_update_for_existing_utterance"));
        PipelineDiagnostics::recordCinematicDiagnosticEvent(
            QStringLiteral("OVERLAY_UNEXPECTED_INITIAL_FOR_EXISTING_UTTERANCE"),
            initialFields);
    }
    if (!displayProgressiveUtteranceId.isEmpty()
        && (displayPatchKind == QStringLiteral("append_suffix")
            || displayPatchKind == QStringLiteral("replace_tail")))
    {
        QJsonObject fallbackFields;
        fallbackFields.insert(QStringLiteral("subtitleUnitId"), displayMessage.subtitleUnitId);
        fallbackFields.insert(QStringLiteral("progressiveUtteranceId"), displayProgressiveUtteranceId);
        fallbackFields.insert(QStringLiteral("revision"), displayMessage.progressiveRevision);
        fallbackFields.insert(QStringLiteral("patchKind"), displayPatchKind);
        fallbackFields.insert(QStringLiteral("fallbackReason"),
                              QStringLiteral("progressive_visual_patch_reached_display_message_now"));
        fallbackFields.insert(QStringLiteral("handledByProgressivePath"), false);
        fallbackFields.insert(QStringLiteral("currentVisibleLength"), currentVisibleBeforeDisplay.size());
        fallbackFields.insert(QStringLiteral("targetLength"), displayMessage.text.size());
        PipelineDiagnostics::recordCinematicDiagnosticEvent(
            QStringLiteral("LIVEGAME_PHASE1B_OVERLAY_FULL_REPLACEMENT_FALLBACK"),
            fallbackFields);
    }
    if (PipelineDiagnostics::duplicateTextAuditEnabled())
    {
        const QString normalizedPrevious = PipelineDiagnostics::normalizeDuplicateAuditText(previousVisibleBeforeDisplay);
        const QString normalizedTarget = PipelineDiagnostics::normalizeDuplicateAuditText(displayMessage.text);
        const bool sameProgressiveUtterance = !displayMessage.progressiveUtteranceId.trimmed().isEmpty()
            && m_hasCurrentMessage
            && m_currentMessage.progressiveUtteranceId.trimmed().compare(displayMessage.progressiveUtteranceId.trimmed(),
                                                                         Qt::CaseInsensitive) == 0;
        const bool fullReplacement = !displayMessage.progressiveUtteranceId.trimmed().isEmpty()
            && displayMessage.progressivePatchKind.trimmed().toLower() != QStringLiteral("append_suffix")
            && displayMessage.progressivePatchKind.trimmed().toLower() != QStringLiteral("replace_tail")
            && !normalizedPrevious.isEmpty();
        const bool replayedPrefix = !normalizedPrevious.isEmpty()
            && normalizedTarget.startsWith(normalizedPrevious)
            && !updatingSameUnit
            && !sameProgressiveUtterance;
        QJsonObject fields;
        fields.insert(QStringLiteral("utterance_id"),
                      displayMessage.progressiveUtteranceId.trimmed().isEmpty()
                          ? displayMessage.logicalRequestId
                          : displayMessage.progressiveUtteranceId);
        fields.insert(QStringLiteral("source_unit_id"), displayMessage.subtitleUnitId);
        fields.insert(QStringLiteral("source_revision"), displayMessage.sourceRevision);
        fields.insert(QStringLiteral("source_maturity"), displayMessage.sourceMaturity);
        fields.insert(QStringLiteral("segment_ids"), displayMessage.segmentLineageId);
        fields.insert(QStringLiteral("translation_request_id"), displayMessage.revisionId);
        fields.insert(QStringLiteral("display_unit_id"), displayMessage.subtitleUnitId);
        fields.insert(QStringLiteral("overlay_unit_id"), displayMessage.subtitleUnitId);
        fields.insert(QStringLiteral("patch_kind"), displayMessage.progressivePatchKind);
        fields.insert(QStringLiteral("request_kind"), displayMessage.provisional ? QStringLiteral("preview") : QStringLiteral("final"));
        fields.insert(QStringLiteral("visible_before"), previousVisibleBeforeDisplay);
        fields.insert(QStringLiteral("target_text"), displayMessage.text);
        fields.insert(QStringLiteral("action"), updatingSameUnit ? QStringLiteral("same_unit_display") : QStringLiteral("display_full_message"));
        fields.insert(QStringLiteral("same_line_update"), updatingSameUnit || sameProgressiveUtterance);
        fields.insert(QStringLiteral("full_replacement"), fullReplacement);
        fields.insert(QStringLiteral("appended_text"), QString());
        fields.insert(QStringLiteral("replayed_prefix"), replayedPrefix);
        fields.insert(QStringLiteral("visible_reset"), !normalizedPrevious.isEmpty() && normalizedTarget.isEmpty());
        PipelineDiagnostics::addDuplicateAuditTextFields(&fields, QStringLiteral("text"), displayMessage.text);
        const QString currentEventId =
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("OVERLAY_RENDER_DECISION"), fields);
        if (fullReplacement || replayedPrefix)
        {
            QJsonObject duplicate;
            duplicate.insert(QStringLiteral("duplicate_class"), QStringLiteral("DUP-OVERLAY-FULL-REPLACEMENT"));
            duplicate.insert(QStringLiteral("first_stage"), QStringLiteral("overlay"));
            duplicate.insert(QStringLiteral("utterance_id"),
                             displayMessage.progressiveUtteranceId.trimmed().isEmpty()
                                 ? displayMessage.logicalRequestId
                                 : displayMessage.progressiveUtteranceId);
            duplicate.insert(QStringLiteral("source_revision"), displayMessage.sourceRevision);
            duplicate.insert(QStringLiteral("translation_request_id"), displayMessage.revisionId);
            duplicate.insert(QStringLiteral("display_unit_id"), displayMessage.subtitleUnitId);
            duplicate.insert(QStringLiteral("overlay_unit_id"), displayMessage.subtitleUnitId);
            duplicate.insert(QStringLiteral("evidence"), fullReplacement
                                 ? QStringLiteral("progressive message reached displayMessageNow full display path")
                                 : QStringLiteral("new overlay message target starts with previous visible text outside same-line update"));
            duplicate.insert(QStringLiteral("current_event_id"), currentEventId);
            PipelineDiagnostics::logDuplicateTextEvent(QStringLiteral("DUPLICATE_TEXT_DETECTED"), duplicate);
        }
    }
    m_currentMessage = displayMessage;
    if (!displayMessage.progressiveUtteranceId.trimmed().isEmpty())
    {
        rememberLogicalState(displayMessage, displayMessage.text, displayMessage.text);
    }
    m_currentLayout = measuredLayout;
    const int effectiveLineCount = displayMessage.preferredLineCount > 0
        ? displayMessage.preferredLineCount
        : measuredLayout.lineCount;
    m_currentMinimumDwellMs = minimumReadableDwellMs(displayMessage, effectiveLineCount);
    m_currentMaximumVisibilityMs = maximumVisibilityDurationMs(displayMessage, effectiveLineCount);
    m_hasCurrentMessage = true;
    m_currentLineTimer.restart();

    const qint64 nowMs = currentWallClockMs();
    const qint64 overlayWaitMs = (displayMessage.updatedAtMs > 0 && nowMs >= displayMessage.updatedAtMs)
        ? (nowMs - displayMessage.updatedAtMs)
        : -1;
    const qint64 uiDispatchMs = (displayMessage.uiReceivedAtMs > 0 && displayMessage.updatedAtMs > 0
                                 && displayMessage.uiReceivedAtMs >= displayMessage.updatedAtMs)
        ? (displayMessage.uiReceivedAtMs - displayMessage.updatedAtMs)
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("OVERLAY_DISPLAY chain=%1 seq=%2 rev=%3 provisional=%4 queue_wait_ms=%5 ui_dispatch_ms=%6 layout_ms=%7 chars=%8")
                 .arg(displayMessage.logicalRequestId)
                 .arg(displayMessage.sequence)
                 .arg(displayMessage.sourceRevision)
                 .arg(displayMessage.provisional ? 1 : 0)
                 .arg(overlayWaitMs)
                 .arg(uiDispatchMs)
                 .arg(displayMessage.layoutDurationMs)
                 .arg(displayMessage.text.size()));
    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_SHOW chain=%1 seq=%2 rev=%3 provisional=%4 queue_wait_ms=%5 ui_dispatch_ms=%6 layout_ms=%7 chars=%8 dwell_min_ms=%9 dwell_max_ms=%10 configured_visible_ms=%11 queue_depth=%12")
                .arg(displayMessage.logicalRequestId)
                .arg(displayMessage.sequence)
                .arg(displayMessage.sourceRevision)
                .arg(displayMessage.provisional ? 1 : 0)
                .arg(overlayWaitMs)
                .arg(uiDispatchMs)
                .arg(displayMessage.layoutDurationMs)
                .arg(displayMessage.text.size())
                .arg(m_currentMinimumDwellMs)
                .arg(m_currentMaximumVisibilityMs)
                .arg(m_settings.overlayVisibleMs)
                .arg(m_pendingQueue.size() + m_spilloverQueue.size()));
    PipelineDiagnostics::logEvent(QStringLiteral("overlay_paint_or_display"),
                                  {
                                      {QStringLiteral("sequence_id"), displayMessage.sequence},
                                      {QStringLiteral("duration_ms"), static_cast<int>(overlayWaitMs)},
                                      {QStringLiteral("translated_text_length"), displayMessage.text.size()},
                                      {QStringLiteral("queue_depth"), m_pendingQueue.size() + m_spilloverQueue.size()},
                                      {QStringLiteral("reason"), displayMessage.provisional ? QStringLiteral("preview_display") : QStringLiteral("final_display")}
                                  });
    PipelineDiagnostics::logEvent(QStringLiteral("OverlayLineDisplayed"),
                                  {
                                      {QStringLiteral("stage"), QStringLiteral("OverlayLineDisplayed")},
                                      {QStringLiteral("segmentSeq"), QString::number(displayMessage.sourceSequenceId > 0 ? displayMessage.sourceSequenceId : displayMessage.sequence)},
                                      {QStringLiteral("timestamp"), QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                                      {QStringLiteral("durationMs"), static_cast<int>(overlayWaitMs)},
                                      {QStringLiteral("inputBytes"), displayMessage.text.size()},
                                      {QStringLiteral("outputBytes"), displayMessage.text.size()},
                                      {QStringLiteral("success"), true},
                                      {QStringLiteral("reason"), displayMessage.provisional ? QStringLiteral("preview_display") : QStringLiteral("final_display")}
                                  });
    logDebug(kLatencyCategory,
             QStringLiteral("SUBTITLE_PRESENTED chain=%1 seq=%2 rev=%3 provisional=%4 chars=%5")
                 .arg(displayMessage.logicalRequestId)
                 .arg(displayMessage.sequence)
                 .arg(displayMessage.sourceRevision)
                 .arg(displayMessage.provisional ? 1 : 0)
                 .arg(displayMessage.text.size()));
    logDebug(kLatencyCategory,
             QStringLiteral("[OVERLAY] show chain=%1 seq=%2 rev=%3 provisional=%4 queue_wait_ms=%5 chars=%6")
                 .arg(displayMessage.logicalRequestId)
                 .arg(displayMessage.sequence)
                 .arg(displayMessage.sourceRevision)
                 .arg(displayMessage.provisional ? 1 : 0)
                 .arg(overlayWaitMs)
                 .arg(displayMessage.text.size()));
    if (isDialogueTurnMessage(displayMessage))
    {
        logDebug(kLatencyCategory,
                 QStringLiteral("OVERLAY_DISPLAY_IDENTITY chain=%1 turn=%2 slot=%3 seq=%4 rev=%5 dialogue=%6 slots=%7")
                     .arg(displayMessage.logicalRequestId,
                          displayMessage.turnId,
                          QString::number(displayMessage.speakerSlot),
                          QString::number(displayMessage.sequence),
                          QString::number(displayMessage.sourceRevision),
                          displayMessage.dialogueFrame ? QStringLiteral("1") : QStringLiteral("0"),
                          QString::number(displayMessage.dialogueSlotCount)));
    }

    if (displayMessage.dialogueFrame && !displayMessage.renderedText.trimmed().isEmpty())
    {
        m_textLabel->setTextFormat(Qt::RichText);
        m_textLabel->setText(richTextForMessage(displayMessage));
    }
    else
    {
        m_textLabel->setTextFormat(Qt::PlainText);
        m_textLabel->setText(Utility::normalizeDisplayText(displayMessage.text));
    }
    const QString afterLabelText = m_textLabel->text();
    const QList<QLabel *> displayLabels = findChildren<QLabel *>();
    int displayVisibleLabelCount = 0;
    for (QLabel *label : displayLabels)
    {
        if (label != nullptr && label->isVisible())
        {
            ++displayVisibleLabelCount;
        }
    }
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_VISUAL_TEXT_BUILD_TRACE update_id=%1 source_function=OverlayWindow::displayMessageNow incoming_unit_count=%2 active_visible_unit_count=%3 subtitle_unit_id=%4 progressiveUtteranceId=%5 patchKind=%6 before_text_raw='%7' incoming_text_raw='%8' after_text_raw='%9' before_contains_newline=%10 incoming_contains_newline=%11 after_contains_newline=%12 before_contains_br=%13 incoming_contains_br=%14 after_contains_br=%15 label_count_after_update=%16 visible_label_count_after_update=%17")
                .arg(QStringLiteral("display:%1:%2").arg(displayMessage.subtitleUnitId, QString::number(displayMessage.sourceRevision)),
                     QString::number(composedMessages.size()),
                     QString::number(displayVisibleLabelCount),
                     displayMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.subtitleUnitId,
                     displayMessage.progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.progressiveUtteranceId,
                     displayMessage.progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.progressivePatchKind,
                     previousVisibleBeforeDisplay.isEmpty() ? QStringLiteral("-") : previewTextForLog(previousVisibleBeforeDisplay),
                     previewTextForLog(displayMessage.text),
                     previewTextForLog(afterLabelText),
                     previousVisibleBeforeDisplay.contains(QLatin1Char('\n')) || previousVisibleBeforeDisplay.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                     displayMessage.text.contains(QLatin1Char('\n')) || displayMessage.text.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                     afterLabelText.contains(QLatin1Char('\n')) || afterLabelText.contains(QLatin1Char('\r')) ? QStringLiteral("true") : QStringLiteral("false"),
                     containsHtmlBreak(previousVisibleBeforeDisplay) ? QStringLiteral("true") : QStringLiteral("false"),
                     containsHtmlBreak(displayMessage.text) ? QStringLiteral("true") : QStringLiteral("false"),
                     containsHtmlBreak(afterLabelText) ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(displayLabels.size()),
                     QString::number(displayVisibleLabelCount)));
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_VISUAL_DUPLICATE_TRACE update_id=%1 utterance_id=%2 subtitle_unit_id=%3 candidate_revision=%4 patchKind=%5 previous_visible_text='%6' incoming_visible_text='%7' final_visible_text='%8' repetition_origin=%9")
                .arg(QStringLiteral("display:%1:%2").arg(displayMessage.subtitleUnitId, QString::number(displayMessage.sourceRevision)),
                     displayMessage.progressiveUtteranceId.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.progressiveUtteranceId,
                     displayMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.subtitleUnitId,
                     QString::number(displayMessage.progressiveRevision),
                     displayMessage.progressivePatchKind.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.progressivePatchKind,
                     previousVisibleBeforeDisplay.isEmpty() ? QStringLiteral("-") : previewTextForLog(previousVisibleBeforeDisplay),
                     previewTextForLog(displayMessage.text),
                     previewTextForLog(afterLabelText),
                     containsRepeatedAdjacentPhrase(afterLabelText) ? QStringLiteral("commit_candidate_repeated_before_overlay") : QStringLiteral("unknown")));
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_SINGLE_PARAGRAPH_RENDERED unit_id=%1 text_len=%2 contains_newline=%3 label_format=%4 text='%5'")
                .arg(displayMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.subtitleUnitId,
                     QString::number(Utility::normalizeDisplayText(displayMessage.text).size()),
                     Utility::normalizeDisplayText(displayMessage.text).contains(QLatin1Char('\n')) ? QStringLiteral("true") : QStringLiteral("false"),
                     m_textLabel->textFormat() == Qt::RichText ? QStringLiteral("rich") : QStringLiteral("plain"),
                     previewTextForLog(displayMessage.text)));
    dumpOverlayVisualWidgetTree(QStringLiteral("displayMessageNow"));
    applyMeasuredLayout(measuredLayout);
    logInfo(kLatencyCategory,
            QStringLiteral("[OVERLAY_VISUAL_CARD_RENDERED] overlay_unit_id=%1 text_len=%2 line_count=%3 card_width=%4 card_height=%5 anchor=%6")
                .arg(displayMessage.subtitleUnitId.trimmed().isEmpty() ? QStringLiteral("-") : displayMessage.subtitleUnitId,
                     QString::number(Utility::normalizeDisplayText(displayMessage.text).size()),
                     QString::number(measuredLayout.lineCount),
                     QString::number(measuredLayout.windowSize.width()),
                     QString::number(measuredLayout.windowSize.height()),
                     normalizedOverlayAnchorId(m_settings.overlayPosition)));

    emit displayedTextChanged(displayMessage.text);
    if (!displayMessage.progressiveUtteranceId.trimmed().isEmpty())
    {
        emit displayedProgressiveTextChanged(displayMessage.text,
                                             displayMessage.progressiveUtteranceId.trimmed(),
                                             displayMessage.progressiveRevision);
    }
    m_currentMessage.showRequestedAtMs = currentWallClockMs();
    show();
    emit visibilityStateChanged(true);
    raise();
    ensureGeometryOnResolvedScreen();
    applyNativeOverlayFlags();
    enforceVisibleOpacityForCurrentLine(displayMessage, QStringLiteral("accepted_valid_line"));
    logVisibilityDiagnostics(displayMessage, QStringLiteral("post_visible_invariant"));

    scheduleHideTimerForCurrentState(true);

    if (isProgressiveOverlayPatch(displayMessage)
        && displayMessage.progressivePatchKind.compare(QStringLiteral("initial"), Qt::CaseInsensitive) == 0)
    {
        initializeProgressiveTypingState(displayMessage);
    }
    else if (!isProgressiveOverlayPatch(displayMessage))
    {
        resetProgressiveState();
    }

    QTimer::singleShot(220, this, [this, displayMessage]() {
        if (m_hasCurrentMessage && hasSameSubtitleUnit(m_currentMessage, displayMessage))
        {
            enforceVisibleOpacityForCurrentLine(displayMessage, QStringLiteral("post_repaint_invariant"));
            logVisibilityDiagnostics(displayMessage, QStringLiteral("post_fade"));
        }
    });
}

void OverlayWindow::applyMeasuredLayout(const OverlayLayout &measuredLayout)
{
    const int minimumOverlayHeight = qMax(kMinimumOverlayHeightPx,
                                          OverlayThemeManager::resolvedMinimumOverlayHeight(m_settings));
    const QSize targetContentSize = measuredLayout.contentSize;
    const QMargins targetMargins = measuredLayout.chromeMargins;
    const QSize targetWindowSize(measuredLayout.windowSize.width(),
                                 qMax(measuredLayout.windowSize.height(), minimumOverlayHeight));

    if (m_textLabel->size() != targetContentSize)
    {
        m_textLabel->setFixedSize(targetContentSize);
        m_textLabel->updateGeometry();
    }

    if (QLayout *rootLayout = layout(); rootLayout != nullptr)
    {
        if (rootLayout->contentsMargins() != targetMargins)
        {
            rootLayout->setContentsMargins(targetMargins.left(),
                                           targetMargins.top(),
                                           targetMargins.right(),
                                           targetMargins.bottom());
            rootLayout->activate();
        }
    }

    if (size() != targetWindowSize)
    {
        setFixedSize(targetWindowSize);
    }

    const bool wrapped = measuredLayout.lineCount > 1;
    const bool textHasExplicitBreak = m_currentMessage.text.contains(QLatin1Char('\n'))
        || m_currentMessage.text.contains(QLatin1Char('\r'))
        || containsHtmlBreak(m_currentMessage.text);
    if (wrapped && !measuredLayout.widthExhausted && !textHasExplicitBreak)
    {
        logWarning(kOverlayCategory,
                   QStringLiteral("OVERLAY_EARLY_WRAP_BUG_CONFIRMED text_len=%1 final_width=%2 available_screen_width=%3 reason=%4")
                       .arg(Utility::normalizeDisplayText(m_currentMessage.text).size())
                       .arg(measuredLayout.windowSize.width())
                       .arg(currentScreenGeometry().width())
                       .arg(measuredLayout.layoutModeReason));
    }
    if (m_textLabel->width() < targetContentSize.width())
    {
        logWarning(kOverlayCategory,
                   QStringLiteral("OVERLAY_LAYOUT_WIDTH_CLAMP_CONFIRMED label_width=%1 expected_content_width=%2 reason=%3")
                       .arg(m_textLabel->width())
                       .arg(targetContentSize.width())
                       .arg(measuredLayout.layoutModeReason));
    }
    if (width() < targetWindowSize.width())
    {
        logWarning(kOverlayCategory,
                   QStringLiteral("OVERLAY_PARENT_WIDTH_CLAMP_CONFIRMED parent_width=%1 expected_window_width=%2 reason=%3")
                       .arg(width())
                       .arg(targetWindowSize.width())
                       .arg(measuredLayout.layoutModeReason));
    }

    updateGeometryForCurrentScreen();
    update();
}

OverlayWindow::OverlayLayout OverlayWindow::measureTextLayout(const QString &text,
                                                              const QRect &availableGeometry,
                                                              const int preferredContentWidth) const
{
    Q_UNUSED(preferredContentWidth);

    OverlayLayout result;
    const QFont font = m_textLabel->font();
    const QFontMetricsF metrics(font);
    const int minimumContentWidth = qMax(OverlayThemeManager::resolvedMinimumContentWidth(m_settings),
                                         qMax(kAbsoluteMinimumContentWidthPx,
                                              qCeil(metrics.lineSpacing() * kMinimumContentWidthLineHeightMultiplier)));
    const int minimumOverlayHeight = qMax(kMinimumOverlayHeightPx,
                                          OverlayThemeManager::resolvedMinimumOverlayHeight(m_settings));
    const int minimumWindowWidth = minimumContentWidth + (kMaximumThemedHorizontalChromeMarginPx * 2);

    const int hardMaximumWindowWidth = qMax(minimumWindowWidth,
                                            availableGeometry.width() - kScreenHorizontalSafetyMarginPx);
    const int maximumContentWidth = qMax(minimumContentWidth,
                                         hardMaximumWindowWidth - (kMaximumThemedHorizontalChromeMarginPx * 2));

    QTextOption wrapOption;
    wrapOption.setAlignment(m_textLabel->alignment());
    wrapOption.setTextDirection(m_textLabel->layoutDirection() == Qt::RightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
    wrapOption.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);

    QTextOption noWrapOption = wrapOption;
    noWrapOption.setWrapMode(QTextOption::NoWrap);

    auto buildLayout = [&](const QTextOption &option, const qreal lineWidth) {
        struct LayoutSnapshot
        {
            qreal maximumLineWidth = 0.0;
            qreal totalHeight = 0.0;
            QStringList wrappedLines;
        };

        LayoutSnapshot snapshot;
        QTextLayout layout(text, font);
        layout.setTextOption(option);
        layout.beginLayout();
        while (true)
        {
            QTextLine line = layout.createLine();
            if (!line.isValid())
            {
                break;
            }

            line.setLineWidth(lineWidth);
            line.setPosition(QPointF(0.0, snapshot.totalHeight));
            snapshot.totalHeight += line.height();
            snapshot.maximumLineWidth = qMax(snapshot.maximumLineWidth, line.naturalTextWidth());

            QString lineText = text.mid(line.textStart(), line.textLength()).trimmed();
            if (lineText.isEmpty())
            {
                lineText = QStringLiteral(" ");
            }
            snapshot.wrappedLines.append(lineText);
        }
        layout.endLayout();
        return snapshot;
    };

    if (text.isEmpty())
    {
        result.contentWidth = minimumContentWidth;
        result.lineCount = 1;
        result.measuredTextWidth = 0;
        result.layoutMode = overlayLayoutModeForWidth(minimumContentWidth, minimumContentWidth, maximumContentWidth);
        result.layoutModeReason = QStringLiteral("empty_text");
        result.chromeMargins = chromeMarginsFor(m_activeTheme, minimumContentWidth, 1);
        result.contentSize = QSize(minimumContentWidth,
                                   qMax(1, minimumOverlayHeight - result.chromeMargins.top() - result.chromeMargins.bottom()));
        result.windowSize = QSize(minimumContentWidth + result.chromeMargins.left() + result.chromeMargins.right(),
                                  qMax(minimumOverlayHeight,
                                       result.contentSize.height() + result.chromeMargins.top() + result.chromeMargins.bottom()));
        result.maximumContentHeight = qMax(qCeil(metrics.lineSpacing() * 2.0),
                                           qMin(qCeil(availableGeometry.height() * kMaximumScreenHeightRatio)
                                                    - (kMaximumThemedVerticalChromeMarginPx * 2),
                                                qCeil(metrics.lineSpacing() * 3.15)));
        result.cornerRadius = cornerRadiusFor(m_activeTheme, result.contentSize.height(), result.chromeMargins);
        logInfo(kLatencyCategory,
                QStringLiteral("[OVERLAY_LAYOUT_MODE] mode=%1 reason=%2")
                    .arg(result.layoutMode, result.layoutModeReason));
        logInfo(kLatencyCategory,
                QStringLiteral("[OVERLAY_LAYOUT_MEASURE] text_len=0 measured_text_width=0 chosen_card_width=%1 chosen_card_height=%2 line_count=1 screen_width=%3 anchor_mode=%4")
                    .arg(result.windowSize.width())
                    .arg(result.windowSize.height())
                    .arg(availableGeometry.width())
                    .arg(normalizedOverlayAnchorId(m_settings.overlayPosition)));
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_ADAPTIVE_WIDTH_MEASURED text_len=0 text_width=0 padding_width=%1 desired_width=%2 available_screen_width=%3 safe_margin=%4 final_width=%5 reason=%6")
                    .arg(result.chromeMargins.left() + result.chromeMargins.right())
                    .arg(result.windowSize.width())
                    .arg(availableGeometry.width())
                    .arg(kScreenHorizontalSafetyMarginPx)
                    .arg(result.windowSize.width())
                    .arg(result.layoutModeReason));
        return result;
    }

    const auto unwrapped = buildLayout(noWrapOption, kUnboundedLineWidth);
    const int scaledComfortPadding = qMax(kNaturalWidthComfortPaddingPx,
                                          qRound(kNaturalWidthComfortPaddingPx
                                                 * OverlayThemeManager::resolvedSizeScale(m_settings) * 1.25));
    const int measuredTextWidth = qCeil(unwrapped.maximumLineWidth);
    const int naturalContentWidth = measuredTextWidth + scaledComfortPadding;
    const int resolvedContentWidth = qBound(minimumContentWidth, naturalContentWidth, maximumContentWidth);
    const auto wrapped = buildLayout(wrapOption, resolvedContentWidth);

    const int contentHeight = qMax(1, qCeil(wrapped.totalHeight));
    const int lineCount = qMax(1, wrapped.wrappedLines.size());
    const QMargins chromeMargins = chromeMarginsFor(m_activeTheme, resolvedContentWidth, lineCount);
    const int maximumContentHeight = qMax(qCeil(metrics.lineSpacing() * 2.0),
                                          qMin(qCeil(availableGeometry.height() * kMaximumScreenHeightRatio)
                                                   - (kMaximumThemedVerticalChromeMarginPx * 2),
                                               qCeil(metrics.lineSpacing() * 3.15)));

    result.contentWidth = resolvedContentWidth;
    result.lineCount = lineCount;
    result.measuredTextWidth = measuredTextWidth;
    result.contentSize = QSize(resolvedContentWidth, contentHeight);
    result.windowSize = QSize(resolvedContentWidth + chromeMargins.left() + chromeMargins.right(),
                              contentHeight + chromeMargins.top() + chromeMargins.bottom());
    result.wrappedLines = wrapped.wrappedLines;
    result.chromeMargins = chromeMargins;
    result.maximumContentHeight = maximumContentHeight;
    result.cornerRadius = cornerRadiusFor(m_activeTheme, contentHeight, chromeMargins);
    result.widthExhausted = naturalContentWidth > resolvedContentWidth;
    result.exceedsMaximumHeight = contentHeight > maximumContentHeight;
    result.layoutMode = overlayLayoutModeForWidth(resolvedContentWidth, minimumContentWidth, maximumContentWidth);
    result.layoutModeReason = overlayLayoutReason(false,
                                                  result.widthExhausted,
                                                  naturalContentWidth,
                                                  minimumContentWidth,
                                                  maximumContentWidth);
    const int paddingWidth = scaledComfortPadding + chromeMargins.left() + chromeMargins.right();
    const int desiredWindowWidth = qMax(minimumWindowWidth, measuredTextWidth + paddingWidth);

    logInfo(kLatencyCategory,
            QStringLiteral("[OVERLAY_LAYOUT_MODE] mode=%1 reason=%2")
                .arg(result.layoutMode, result.layoutModeReason));
    logInfo(kLatencyCategory,
            QStringLiteral("[OVERLAY_LAYOUT_MEASURE] text_len=%1 measured_text_width=%2 chosen_card_width=%3 chosen_card_height=%4 line_count=%5 screen_width=%6 anchor_mode=%7")
                .arg(Utility::normalizeDisplayText(text).size())
                .arg(result.measuredTextWidth)
                .arg(result.windowSize.width())
                .arg(result.windowSize.height())
                .arg(result.lineCount)
                .arg(availableGeometry.width())
                .arg(normalizedOverlayAnchorId(m_settings.overlayPosition)));
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_ADAPTIVE_WIDTH_MEASURED text_len=%1 text_width=%2 padding_width=%3 desired_width=%4 available_screen_width=%5 safe_margin=%6 final_width=%7 reason=%8")
                .arg(Utility::normalizeDisplayText(text).size())
                .arg(result.measuredTextWidth)
                .arg(paddingWidth)
                .arg(desiredWindowWidth)
                .arg(availableGeometry.width())
                .arg(kScreenHorizontalSafetyMarginPx)
                .arg(result.windowSize.width())
                .arg(result.layoutModeReason));

    return result;
}

QList<OverlayWindow::OverlayMessage> OverlayWindow::paginateMessage(const OverlayMessage &message,
                                                                    const OverlayLayout &layout) const
{
    QList<OverlayMessage> pages;
    if (layout.wrappedLines.isEmpty())
    {
        pages.append(message);
        return pages;
    }

    const qreal averageLineHeight = layout.lineCount > 0
        ? static_cast<qreal>(layout.contentSize.height()) / static_cast<qreal>(layout.lineCount)
        : QFontMetricsF(m_textLabel->font()).lineSpacing();
    const int maxLinesPerPage = qMax(1, static_cast<int>(layout.maximumContentHeight / qMax<qreal>(1.0, averageLineHeight)));
    if (maxLinesPerPage >= layout.lineCount)
    {
        pages.append(message);
        return pages;
    }

    for (int index = 0; index < layout.wrappedLines.size(); index += maxLinesPerPage)
    {
        const QStringList pageLines = layout.wrappedLines.mid(index, maxLinesPerPage);
        OverlayMessage page = message;
        page.text = pageLines.join(QLatin1Char('\n'));
        page.renderedText.clear();
        page.preferredContentWidth = layout.contentWidth;
        page.preferredLineCount = pageLines.size();
        page.paginated = true;
        pages.append(page);
    }

    return pages;
}

QRect OverlayWindow::resolvedTargetWindowRect() const
{
    if (m_targetWindowRect.isValid())
    {
        return m_targetWindowRect;
    }

#ifdef Q_OS_WIN
    if (m_targetWindowHandle != 0)
    {
        RECT rect{};
        if (GetWindowRect(reinterpret_cast<HWND>(m_targetWindowHandle), &rect) != FALSE)
        {
            return QRect(rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top);
        }
    }
#endif

    return {};
}

QScreen *OverlayWindow::resolveTargetScreen() const
{
    const QRect targetRect = resolvedTargetWindowRect();
    if (targetRect.isValid())
    {
        if (QScreen *targetScreen = QGuiApplication::screenAt(targetRect.center()); targetScreen != nullptr)
        {
            m_lastResolvedScreenName = targetScreen->name();
            return targetScreen;
        }

        const QList<QScreen *> screens = QGuiApplication::screens();
        for (QScreen *candidate : screens)
        {
            if (candidate != nullptr && candidate->geometry().intersects(targetRect))
            {
                m_lastResolvedScreenName = candidate->name();
                return candidate;
            }
        }
    }

    if (!m_lastResolvedScreenName.trimmed().isEmpty())
    {
        const QList<QScreen *> screens = QGuiApplication::screens();
        for (QScreen *candidate : screens)
        {
            if (candidate != nullptr && candidate->name() == m_lastResolvedScreenName)
            {
                return candidate;
            }
        }
    }

    if (isVisible() && screen() != nullptr)
    {
        m_lastResolvedScreenName = screen()->name();
        return screen();
    }

    if (QWindow *focusWindow = QGuiApplication::focusWindow(); focusWindow != nullptr && focusWindow->screen() != nullptr)
    {
        m_lastResolvedScreenName = focusWindow->screen()->name();
        return focusWindow->screen();
    }

    if (QWidget *activeWindow = QApplication::activeWindow(); activeWindow != nullptr && activeWindow->screen() != nullptr)
    {
        m_lastResolvedScreenName = activeWindow->screen()->name();
        return activeWindow->screen();
    }

    if (QScreen *primary = QGuiApplication::primaryScreen(); primary != nullptr)
    {
        m_lastResolvedScreenName = primary->name();
        return primary;
    }

    return nullptr;
}

QRect OverlayWindow::currentScreenGeometry() const
{
    if (QScreen *targetScreen = resolveTargetScreen(); targetScreen != nullptr)
    {
        return targetScreen->availableGeometry();
    }

    return QRect(0, 0, 1920, 1080);
}

void OverlayWindow::refreshTextLayout()
{
    if (!m_hasCurrentMessage)
    {
        return;
    }

    displayMessageNow(m_currentMessage, false);
}

void OverlayWindow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QElapsedTimer paintTimer;
    paintTimer.start();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF rect = this->rect().adjusted(0.8, 0.8, -0.8, -0.8);
    OverlayTheme panelTheme = m_activeTheme;
    if (m_currentLayout.cornerRadius > 0.0)
    {
        panelTheme.cornerRadius = qRound(m_currentLayout.cornerRadius);
    }
    for (int glow = 4; glow >= 1; --glow)
    {
        const qreal inset = static_cast<qreal>(glow) * 2.6;
        QRectF glowRect = rect.adjusted(-inset, -inset, inset, inset);
        QPainterPath glowPath;
        const qreal glowRadius = qBound<qreal>(18.0,
                                               static_cast<qreal>(panelTheme.cornerRadius) + inset,
                                               42.0);
        glowPath.addRoundedRect(glowRect, glowRadius, glowRadius);
        QColor glowColor(0, 0, 0, 22 + (glow * 7));
        painter.fillPath(glowPath, glowColor);
    }
    OverlayThemeManager::paintPanel(&painter, rect, panelTheme, m_currentLayout.chromeMargins);
    const qint64 nowMs = currentWallClockMs();
    const qint64 showToPaintMs = (m_currentMessage.showRequestedAtMs > 0 && nowMs >= m_currentMessage.showRequestedAtMs)
        ? nowMs - m_currentMessage.showRequestedAtMs
        : -1;
    logDebug(kLatencyCategory,
             QStringLiteral("OVERLAY_PAINT chain=%1 seq=%2 rev=%3 show_to_paint_ms=%4 paint_ms=%5")
                 .arg(m_currentMessage.logicalRequestId)
                 .arg(m_currentMessage.sequence)
                 .arg(m_currentMessage.sourceRevision)
                 .arg(showToPaintMs)
                 .arg(paintTimer.elapsed()));
}

void OverlayWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    applyNativeOverlayFlags();
}

void OverlayWindow::mousePressEvent(QMouseEvent *event)
{
    event->ignore();
}

void OverlayWindow::mouseReleaseEvent(QMouseEvent *event)
{
    event->ignore();
}

void OverlayWindow::mouseMoveEvent(QMouseEvent *event)
{
    event->ignore();
}

void OverlayWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
    event->ignore();
}

void OverlayWindow::wheelEvent(QWheelEvent *event)
{
    event->ignore();
}

void OverlayWindow::enterEvent(QEnterEvent *event)
{
    event->ignore();
}

void OverlayWindow::leaveEvent(QEvent *event)
{
    event->ignore();
}

void OverlayWindow::keyPressEvent(QKeyEvent *event)
{
    event->ignore();
}

void OverlayWindow::keyReleaseEvent(QKeyEvent *event)
{
    event->ignore();
}

void OverlayWindow::focusInEvent(QFocusEvent *event)
{
    clearFocus();
    event->ignore();
}

void OverlayWindow::updateGeometryForCurrentScreen()
{
    QScreen *targetScreen = resolveTargetScreen();
    if (targetScreen == nullptr)
    {
        return;
    }

    const QSize overlaySize(size().width(),
                            qMax(size().height(),
                                 qMax(kMinimumOverlayHeightPx,
                                      OverlayThemeManager::resolvedMinimumOverlayHeight(m_settings))));
    const QRect geometry = cinematicOverlayRect(targetScreen->availableGeometry(),
                                                overlaySize.width(),
                                                overlaySize.height(),
                                                m_settings.overlayPosition);
    if (this->geometry() == geometry)
    {
        logInfo(kOverlayCategory,
                QStringLiteral("OVERLAY_GEOMETRY_APPLIED x=%1 y=%2 width=%3 height=%4 screen_width=%5 screen_height=%6 text_len=%7 wrapped=%8 reason=%9")
                    .arg(geometry.x())
                    .arg(geometry.y())
                    .arg(geometry.width())
                    .arg(geometry.height())
                    .arg(targetScreen->availableGeometry().width())
                    .arg(targetScreen->availableGeometry().height())
                    .arg(m_hasCurrentMessage ? Utility::normalizeDisplayText(m_currentMessage.text).size() : 0)
                    .arg(m_currentLayout.lineCount > 1 ? QStringLiteral("true") : QStringLiteral("false"))
                    .arg(QStringLiteral("%1_geometry_unchanged").arg(m_currentLayout.layoutModeReason)));
        return;
    }

    logInfo(kLatencyCategory,
            QStringLiteral("[OVERLAY_LAYOUT_RENDER] final_x=%1 final_y=%2 final_width=%3 final_height=%4")
                .arg(geometry.x())
                .arg(geometry.y())
                .arg(geometry.width())
                .arg(geometry.height()));
    logInfo(kOverlayCategory,
            QStringLiteral("OVERLAY_GEOMETRY_APPLIED x=%1 y=%2 width=%3 height=%4 screen_width=%5 screen_height=%6 text_len=%7 wrapped=%8 reason=%9")
                .arg(geometry.x())
                .arg(geometry.y())
                .arg(geometry.width())
                .arg(geometry.height())
                .arg(targetScreen->availableGeometry().width())
                .arg(targetScreen->availableGeometry().height())
                .arg(m_hasCurrentMessage ? Utility::normalizeDisplayText(m_currentMessage.text).size() : 0)
                .arg(m_currentLayout.lineCount > 1 ? QStringLiteral("true") : QStringLiteral("false"))
                .arg(m_currentLayout.layoutModeReason));
    setGeometry(geometry);
    applyNativeOverlayFlags();
}

void OverlayWindow::ensureGeometryOnResolvedScreen()
{
    QScreen *targetScreen = resolveTargetScreen();
    if (targetScreen == nullptr)
    {
        return;
    }

    const QRect screenGeometry = targetScreen->availableGeometry();
    const QRect currentGeometry = geometry();
    bool intersectsAnyScreen = false;
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (QScreen *candidate : screens)
    {
        if (candidate != nullptr && candidate->availableGeometry().intersects(currentGeometry))
        {
            intersectsAnyScreen = true;
            break;
        }
    }

    const bool zeroSized = currentGeometry.width() <= 0 || currentGeometry.height() <= 0;
    const bool intersectsTargetScreen = screenGeometry.intersects(currentGeometry);
    const bool entirelyInsideTargetScreen = screenGeometry.contains(currentGeometry);
    if (currentGeometry.isValid()
        && !zeroSized
        && intersectsAnyScreen
        && intersectsTargetScreen
        && entirelyInsideTargetScreen)
    {
        return;
    }

    const QSize overlaySize(size().width(),
                            qMax(size().height(),
                                 qMax(kMinimumOverlayHeightPx,
                                      OverlayThemeManager::resolvedMinimumOverlayHeight(m_settings))));
    const QRect repairedGeometry = cinematicOverlayRect(screenGeometry,
                                                        overlaySize.width(),
                                                        overlaySize.height(),
                                                        m_settings.overlayPosition);
    logWarning(kOverlayCategory,
               QStringLiteral("[LG_OVERLAY_VISIBILITY] action=reposition reason=invalid_or_wrong_screen_geometry old_rect='%1' new_rect='%2' screen='%3' screen_rect='%4' zero_sized=%5 intersects_any_screen=%6 intersects_active_game_screen=%7 inside_active_game_screen=%8")
                   .arg(rectForLog(currentGeometry),
                        rectForLog(repairedGeometry),
                        targetScreen->name(),
                        rectForLog(screenGeometry),
                        zeroSized ? QStringLiteral("true") : QStringLiteral("false"),
                        intersectsAnyScreen ? QStringLiteral("true") : QStringLiteral("false"),
                        intersectsTargetScreen ? QStringLiteral("true") : QStringLiteral("false"),
                        entirelyInsideTargetScreen ? QStringLiteral("true") : QStringLiteral("false")));
    setGeometry(repairedGeometry);
}

void OverlayWindow::applyNativeOverlayFlags()
{
    if (!m_nativeOverlayQtAttributesApplied)
    {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setAttribute(Qt::WA_ShowWithoutActivating, true);
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        setFocusPolicy(Qt::NoFocus);
        setMouseTracking(false);
        unsetCursor();
        if (m_textLabel != nullptr)
        {
            m_textLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            m_textLabel->setFocusPolicy(Qt::NoFocus);
            m_textLabel->setMouseTracking(false);
            m_textLabel->unsetCursor();
        }
        m_nativeOverlayQtAttributesApplied = true;
    }

#ifdef Q_OS_WIN
    HWND hwnd = reinterpret_cast<HWND>(winId());
    if (hwnd == nullptr)
    {
        return;
    }
    LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    const LONG_PTR desiredStyle = exStyle
        | WS_EX_LAYERED
        | WS_EX_TRANSPARENT
        | WS_EX_TOOLWINDOW
        | WS_EX_NOACTIVATE;
    const quintptr hwndValue = reinterpret_cast<quintptr>(hwnd);
    if (m_lastNativeOverlayHwnd == hwndValue
        && m_lastNativeOverlayExStyle == desiredStyle
        && exStyle == desiredStyle)
    {
        return;
    }
    UINT setWindowPosFlags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_NOSENDCHANGING | SWP_SHOWWINDOW;
    if (desiredStyle != exStyle)
    {
        SetWindowLongPtrW(hwnd, GWL_EXSTYLE, desiredStyle);
        setWindowPosFlags |= SWP_FRAMECHANGED;
    }
    SetWindowPos(hwnd,
                 HWND_TOPMOST,
                 0,
                 0,
                 0,
                 0,
                 setWindowPosFlags);
    m_lastNativeOverlayHwnd = hwndValue;
    m_lastNativeOverlayExStyle = desiredStyle;
#endif
}

void OverlayWindow::logVisibilityDiagnostics(const OverlayMessage &message, const QString &phase) const
{
    QScreen *targetScreen = resolveTargetScreen();
    const QRect targetScreenGeometry = targetScreen != nullptr ? targetScreen->availableGeometry() : QRect();
    const QRect overlayRect = geometry();
    const QRect overlayFrameRect = frameGeometry();
    const QRect topLevelRect = window() != nullptr ? window()->frameGeometry() : overlayFrameRect;
    const QRect targetRect = resolvedTargetWindowRect();
    bool overlayRectOnValidScreen = false;
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (QScreen *candidate : screens)
    {
        if (candidate != nullptr && candidate->availableGeometry().intersects(overlayRect))
        {
            overlayRectOnValidScreen = true;
            break;
        }
    }
    const bool intersectsTargetScreen = targetScreenGeometry.isValid() && overlayRect.intersects(targetScreenGeometry);
    const bool foregroundEqualsOverlay =
#ifdef Q_OS_WIN
        GetForegroundWindow() == reinterpret_cast<HWND>(winId());
#else
        false;
#endif
    const QString screenName = targetScreen != nullptr ? targetScreen->name() : QStringLiteral("-");
    const qreal devicePixelRatio = targetScreen != nullptr ? targetScreen->devicePixelRatio() : devicePixelRatioF();

#ifdef Q_OS_WIN
    HWND overlayHwnd = reinterpret_cast<HWND>(winId());
    const HWND foregroundHwnd = GetForegroundWindow();
    RECT nativeOverlayRect{};
    const bool nativeOverlayRectValid = overlayHwnd != nullptr
        && GetWindowRect(overlayHwnd, &nativeOverlayRect) != FALSE;
    const QRect nativeTopLevelRect = nativeOverlayRectValid
        ? QRect(nativeOverlayRect.left,
                nativeOverlayRect.top,
                nativeOverlayRect.right - nativeOverlayRect.left,
                nativeOverlayRect.bottom - nativeOverlayRect.top)
        : QRect();
    const LONG_PTR style = overlayHwnd != nullptr ? GetWindowLongPtrW(overlayHwnd, GWL_STYLE) : 0;
    const LONG_PTR exStyle = overlayHwnd != nullptr ? GetWindowLongPtrW(overlayHwnd, GWL_EXSTYLE) : 0;
    const quintptr overlayHwndValue = reinterpret_cast<quintptr>(overlayHwnd);
    const quintptr foregroundHwndValue = reinterpret_cast<quintptr>(foregroundHwnd);
    const bool topmost = (exStyle & WS_EX_TOPMOST) != 0;
    const bool layered = (exStyle & WS_EX_LAYERED) != 0;
    const bool transparent = (exStyle & WS_EX_TRANSPARENT) != 0;
    const bool toolWindow = (exStyle & WS_EX_TOOLWINDOW) != 0;
#else
    const quintptr overlayHwndValue = winId();
    const quintptr foregroundHwndValue = 0;
    const quintptr style = 0;
    const quintptr exStyle = 0;
    const QRect nativeTopLevelRect;
    const bool topmost = false;
    const bool layered = false;
    const bool transparent = false;
    const bool toolWindow = false;
#endif

    logInfo(kLatencyCategory,
            QStringLiteral("[LG_OVERLAY_VISIBILITY] phase=%1 hwnd=%2 visible=%3 geometry='%4' frame_geometry='%5' screen='%6' screen_geometry='%7' device_pixel_ratio=%8 opacity=%9 style=%10 exStyle=%11 ws_ex_topmost=%12 ws_ex_layered=%13 ws_ex_transparent=%14 ws_ex_toolwindow=%15 foreground_hwnd=%16 foreground_equals_overlay=%17 overlay_hwnd=%18 target_hwnd=%19 target_rect='%20' top_level_rect='%21' native_top_level_rect='%22' overlay_rect_on_valid_screen=%23 intersects_active_game_screen=%24 chain=%25 seq=%26 rev=%27")
                .arg(phase.trimmed().isEmpty() ? QStringLiteral("post_flags") : phase.trimmed(),
                     pointerForLog(overlayHwndValue),
                     isVisible() ? QStringLiteral("true") : QStringLiteral("false"),
                     rectForLog(overlayRect),
                     rectForLog(overlayFrameRect),
                     screenName,
                     rectForLog(targetScreenGeometry),
                     QString::number(devicePixelRatio, 'f', 2),
                     QString::number(windowOpacity(), 'f', 2),
                     pointerForLog(static_cast<quintptr>(style)),
                     pointerForLog(static_cast<quintptr>(exStyle)),
                     topmost ? QStringLiteral("true") : QStringLiteral("false"),
                     layered ? QStringLiteral("true") : QStringLiteral("false"),
                     transparent ? QStringLiteral("true") : QStringLiteral("false"),
                     toolWindow ? QStringLiteral("true") : QStringLiteral("false"),
                     pointerForLog(foregroundHwndValue),
                     foregroundEqualsOverlay ? QStringLiteral("true") : QStringLiteral("false"),
                     pointerForLog(overlayHwndValue),
                     pointerForLog(m_targetWindowHandle),
                     rectForLog(targetRect),
                     rectForLog(topLevelRect),
                     rectForLog(nativeTopLevelRect),
                     overlayRectOnValidScreen ? QStringLiteral("true") : QStringLiteral("false"),
                     intersectsTargetScreen ? QStringLiteral("true") : QStringLiteral("false"),
                     message.logicalRequestId,
                     QString::number(message.sequence),
                     QString::number(message.sourceRevision)));
}

void OverlayWindow::logOverlayVisibilityState(const OverlayMessage &message, const QString &reason) const
{
    const int dwellRemainingMs = m_hideTimer != nullptr && m_hideTimer->isActive()
        ? m_hideTimer->remainingTime()
        : -1;
    const QString animationState = m_opacityAnimation == nullptr
        ? QStringLiteral("missing")
        : (m_opacityAnimation->state() == QAbstractAnimation::Running
               ? QStringLiteral("running")
               : (m_opacityAnimation->state() == QAbstractAnimation::Paused
                      ? QStringLiteral("paused")
                      : QStringLiteral("stopped")));
    const bool hasText = m_textLabel != nullptr
        && !Utility::normalizeDisplayText(m_textLabel->text()).isEmpty();

    logInfo(kLatencyCategory,
            QStringLiteral("OVERLAY_VISIBILITY_STATE sequenceId=%1 isVisible=%2 windowOpacity=%3 hasText=%4 dwellRemainingMs=%5 fadeAnimationState=%6 reason=%7")
                .arg(QString::number(message.sourceSequenceId > 0 ? message.sourceSequenceId : message.sequence),
                     isVisible() ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(windowOpacity(), 'f', 2),
                     hasText ? QStringLiteral("true") : QStringLiteral("false"),
                     QString::number(dwellRemainingMs),
                     animationState,
                     reason.trimmed().isEmpty() ? QStringLiteral("unspecified") : reason.trimmed()));
}

void OverlayWindow::enforceVisibleOpacityForCurrentLine(const OverlayMessage &message, const QString &reason)
{
    if (!m_hasCurrentMessage || Utility::normalizeDisplayText(message.text).isEmpty())
    {
        logOverlayVisibilityState(message, reason + QStringLiteral("_skipped_no_current_text"));
        return;
    }

    if (m_opacityAnimation != nullptr)
    {
        m_opacityAnimation->stop();
    }
    if (m_hideTimer != nullptr && m_currentLineTimer.isValid())
    {
        const int elapsedMs = currentLineElapsedMs();
        if (elapsedMs < m_currentMinimumDwellMs
            && !m_hideTimer->isActive())
        {
            scheduleHideTimerForCurrentState();
        }
    }

    if (!isVisible())
    {
        show();
    }
    raise();
    ensureGeometryOnResolvedScreen();
    applyNativeOverlayFlags();

#ifdef Q_OS_WIN
    if (HWND hwnd = reinterpret_cast<HWND>(winId()); hwnd != nullptr)
    {
        const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if ((exStyle & WS_EX_LAYERED) != 0)
        {
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle & ~WS_EX_LAYERED);
            SetWindowLongPtrW(hwnd, GWL_EXSTYLE, exStyle);
        }
        SetWindowPos(hwnd,
                     HWND_TOPMOST,
                     0,
                     0,
                     0,
                     0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER
                         | SWP_NOSENDCHANGING | SWP_SHOWWINDOW | SWP_FRAMECHANGED);
    }
#endif
    if (windowOpacity() < 0.90)
    {
        setWindowOpacity(1.0);
    }
    update();
    if (m_textLabel != nullptr)
    {
        m_textLabel->update();
    }

    logOverlayVisibilityState(message, reason);
}

void OverlayWindow::startFadeIn()
{
    m_opacityAnimation->stop();
    m_opacityAnimation->setStartValue(windowOpacity());
    m_opacityAnimation->setEndValue(1.0);
    m_opacityAnimation->start();
}

void OverlayWindow::startFadeOut()
{
    m_subtitleComposer.expireFrame();
    m_opacityAnimation->stop();
    m_opacityAnimation->setStartValue(windowOpacity());
    m_opacityAnimation->setEndValue(0.0);
    m_opacityAnimation->start();
}















