#include "streaming/StablePrefixDetector.hpp"

#include <QRegularExpression>
#include <QtGlobal>

void StablePrefixDetector::configure(const StablePrefixSettings &settings)
{
    m_settings.minStableChars = qBound(6, settings.minStableChars, 80);
    m_settings.minStableWords = qBound(1, settings.minStableWords, 12);
    m_settings.stabilityRepeats = qBound(1, settings.stabilityRepeats, 5);
    m_settings.previewDebounceMs = qBound(80, settings.previewDebounceMs, 500);
}

void StablePrefixDetector::reset()
{
    m_items.clear();
}

StablePrefixResult StablePrefixDetector::observe(const StreamingTranscriptEvent &event, const qint64 nowMs)
{
    StablePrefixResult result;
    result.itemId = event.itemId;
    result.final = event.isFinal;
    result.sourceRevision = event.sourceRevision;

    const QString text = event.text.trimmed();
    if (event.itemId.trimmed().isEmpty() || text.isEmpty())
    {
        return result;
    }

    ItemState &state = m_items[event.itemId];
    if (event.isFinal)
    {
        state.previousText = text;
        state.lastEmittedPrefix = text;
        result.stableText = text;
        result.eligible = meetsMinimums(text, true);
        return result;
    }

    const QString candidate = stableCandidateFor(state.previousText, text);
    state.previousText = text;
    if (candidate.isEmpty())
    {
        return result;
    }

    if (candidate == state.candidatePrefix)
    {
        ++state.candidateRepeats;
    }
    else
    {
        state.candidatePrefix = candidate;
        state.candidateRepeats = 1;
        state.candidateFirstSeenMs = nowMs;
    }

    const bool repeatedEnough = state.candidateRepeats >= m_settings.stabilityRepeats;
    const bool agedEnough = state.candidateFirstSeenMs > 0
        && nowMs >= state.candidateFirstSeenMs
        && (nowMs - state.candidateFirstSeenMs) >= m_settings.previewDebounceMs;
    if ((repeatedEnough || agedEnough)
        && candidate != state.lastEmittedPrefix
        && meetsMinimums(candidate, false))
    {
        state.lastEmittedPrefix = candidate;
        result.stableText = candidate;
        result.eligible = true;
    }
    return result;
}

QString StablePrefixDetector::stableCandidateFor(const QString &previousText, const QString &newText)
{
    if (previousText.isEmpty() || newText.isEmpty())
    {
        return {};
    }

    const int maximum = qMin(previousText.size(), newText.size());
    int index = 0;
    while (index < maximum && previousText.at(index) == newText.at(index))
    {
        ++index;
    }
    return trimToWordBoundary(newText.left(index).trimmed());
}

QString StablePrefixDetector::trimToWordBoundary(QString text)
{
    text = text.trimmed();
    if (text.isEmpty())
    {
        return {};
    }

    const QChar last = text.at(text.size() - 1);
    if (last.isSpace() || last.isPunct())
    {
        return text.trimmed();
    }

    const int lastSpace = text.lastIndexOf(QRegularExpression(QStringLiteral("\\s")));
    if (lastSpace <= 0)
    {
        return {};
    }
    return text.left(lastSpace).trimmed();
}

int StablePrefixDetector::wordCount(const QString &text)
{
    static const QRegularExpression wordExpression(QStringLiteral("\\b[\\p{L}\\p{N}][\\p{L}\\p{N}'-]*\\b"));
    QRegularExpressionMatchIterator it = wordExpression.globalMatch(text);
    int count = 0;
    while (it.hasNext())
    {
        it.next();
        ++count;
    }
    return count;
}

bool StablePrefixDetector::meetsMinimums(const QString &text, const bool final) const
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty())
    {
        return false;
    }
    static const QRegularExpression usefulCharacter(QStringLiteral("[\\p{L}\\p{N}]"));
    if (!trimmed.contains(usefulCharacter))
    {
        return false;
    }
    if (final)
    {
        return true;
    }
    return trimmed.size() >= m_settings.minStableChars
        && wordCount(trimmed) >= m_settings.minStableWords;
}
