#include "visual/visual_change_detector.h"

#include "core/logging.h"

namespace
{
const QString kCorCategory = QStringLiteral("COR");
}

VisualChangeDecision VisualChangeDetector::observe(const VisualRegion &region, const qint64 observedAtMs)
{
    VisualChangeDecision decision;
    decision.region = region;
    if (region.id.trimmed().isEmpty() || region.imageHash.trimmed().isEmpty())
    {
        decision.reason = QStringLiteral("invalid_region");
        return decision;
    }

    if (m_processedImageHashes.contains(region.imageHash))
    {
        decision.duplicate = true;
        decision.reason = QStringLiteral("processed_visual_hash");
        logInfo(kCorCategory,
                QStringLiteral("COR_DUPLICATE_VISUAL_HASH_SKIPPED region=%1 hash=%2")
                    .arg(region.id, region.imageHash.left(16)));
        return decision;
    }

    RegionState &state = m_regions[region.id];
    if (state.imageHash.isEmpty())
    {
        state.imageHash = region.imageHash;
        state.firstObservedAtMs = observedAtMs;
        state.lastObservedAtMs = observedAtMs;
        state.revision = 1;
        decision.region.revision = state.revision;
        decision.reason = QStringLiteral("new_region_waiting");
        logInfo(kCorCategory,
                QStringLiteral("COR_REGION_CHANGED region=%1 revision=%2")
                    .arg(region.id, QString::number(state.revision)));
        logInfo(kCorCategory,
                QStringLiteral("COR_REGION_UNSTABLE_WAIT region=%1 elapsed_ms=0").arg(region.id));
        return decision;
    }

    if (state.imageHash != region.imageHash)
    {
        state.imageHash = region.imageHash;
        state.firstObservedAtMs = observedAtMs;
        state.lastObservedAtMs = observedAtMs;
        ++state.revision;
        decision.region.revision = state.revision;
        decision.reason = QStringLiteral("changed_waiting");
        logInfo(kCorCategory,
                QStringLiteral("COR_REGION_CHANGED region=%1 revision=%2")
                    .arg(region.id, QString::number(state.revision)));
        logInfo(kCorCategory,
                QStringLiteral("COR_REGION_UNSTABLE_WAIT region=%1 elapsed_ms=0").arg(region.id));
        return decision;
    }

    state.lastObservedAtMs = observedAtMs;
    decision.region.revision = state.revision;
    const qint64 stableMs = qMax<qint64>(0, observedAtMs - state.firstObservedAtMs);
    if (stableMs < StabilityWindowMs)
    {
        decision.reason = QStringLiteral("stability_window");
        logInfo(kCorCategory,
                QStringLiteral("COR_FRAME_UNCHANGED_SKIPPED region=%1 elapsed_ms=%2")
                    .arg(region.id, QString::number(stableMs)));
        logInfo(kCorCategory,
                QStringLiteral("COR_REGION_UNSTABLE_WAIT region=%1 elapsed_ms=%2")
                    .arg(region.id, QString::number(stableMs)));
        return decision;
    }

    decision.stable = true;
    decision.reason = QStringLiteral("stable");
    logInfo(kCorCategory,
            QStringLiteral("COR_REGION_STABLE region=%1 revision=%2 elapsed_ms=%3")
                .arg(region.id, QString::number(state.revision), QString::number(stableMs)));
    return decision;
}

void VisualChangeDetector::markProcessedImageHash(const QString &imageHash)
{
    const QString normalized = imageHash.trimmed();
    if (!normalized.isEmpty())
    {
        m_processedImageHashes.insert(normalized);
    }
}

bool VisualChangeDetector::hasProcessedSourceTextHash(const QString &sourceTextHash) const
{
    const QString normalized = sourceTextHash.trimmed();
    return !normalized.isEmpty() && m_processedSourceTextHashes.contains(normalized);
}

void VisualChangeDetector::markProcessedSourceTextHash(const QString &sourceTextHash)
{
    const QString normalized = sourceTextHash.trimmed();
    if (!normalized.isEmpty())
    {
        m_processedSourceTextHashes.insert(normalized);
    }
}

void VisualChangeDetector::reset()
{
    m_regions.clear();
    m_processedImageHashes.clear();
    m_processedSourceTextHashes.clear();
}

