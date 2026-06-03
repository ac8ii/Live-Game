#pragma once

#include <QFrame>

#include "ui/nyra/nyra_identity_pack.h"
#include "ui/nyra/nyra_motion_engine.h"
#include "ui/nyra/nyra_state.h"

class NyraController;

class NyraPresenceWidget final : public QFrame
{
    Q_OBJECT

public:
    explicit NyraPresenceWidget(QWidget *parent = nullptr);

    void bindController(NyraController *controller);
    void setState(NyraState state);
    void setAudioLevel(qreal level);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void applyState(NyraState state);
    QString stateLabel() const;

    NyraMotionEngine *m_motion = nullptr;
    NyraIdentityPack m_identity;
    NyraState m_state = NyraState::Idle;
};

