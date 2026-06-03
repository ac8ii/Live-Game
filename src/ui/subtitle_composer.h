#pragma once

#include <QList>
#include <QString>

struct SubtitleComposerInput
{
    QString text;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    qint64 sequence = 0;
    int sourceRevision = 0;
    bool provisional = false;
    qint64 updatedAtMs = 0;
};

struct ComposedSubtitleUnit
{
    QString text;
    QString renderedText;
    QString subtitleUnitId;
    QString logicalRequestId;
    QString turnId;
    QString segmentLineageId;
    QString speakerId;
    int speakerSlot = 0;
    int slotCount = 0;
    bool updatedExistingSlot = false;
    bool multiSpeakerFrame = false;
};

class SubtitleComposer final
{
public:
    bool canCompose(const SubtitleComposerInput &input) const;
    ComposedSubtitleUnit compose(const SubtitleComposerInput &input);
    void reset();
    void expireFrame();
    void setSpeakerAccentsEnabled(bool enabled);

private:
    struct SubtitleVisualSlot
    {
        QString text;
        QString subtitleUnitId;
        QString logicalRequestId;
        QString turnId;
        QString segmentLineageId;
        QString speakerId;
        int speakerSlot = 0;
        qint64 sequence = 0;
        int sourceRevision = 0;
        bool provisional = false;
        qint64 updatedAtMs = 0;
        bool active = false;
    };

    static SubtitleVisualSlot slotFromInput(const SubtitleComposerInput &input);
    static bool isSameSubtitleUnit(const SubtitleVisualSlot &slot, const SubtitleComposerInput &input);
    static bool isSameTurn(const SubtitleVisualSlot &slot, const SubtitleComposerInput &input);
    static bool isSameSpeakerSlot(const SubtitleVisualSlot &slot, const SubtitleComposerInput &input);
    static QString accentColorForSlot(int speakerSlot);
    QString renderLine(const SubtitleVisualSlot &slot) const;
    QString renderFrameText(const QList<SubtitleVisualSlot> &visualSlots) const;
    QList<SubtitleVisualSlot> activeSlotsInDisplayOrder() const;

    SubtitleVisualSlot m_primary;
    SubtitleVisualSlot m_secondary;
    bool m_speakerAccentsEnabled = true;
};
