#pragma once

#include <QWidget>

#include "core/config_manager.h"

class OverlayThemePreviewWidget final : public QWidget
{
    Q_OBJECT

public:
    explicit OverlayThemePreviewWidget(QWidget *parent = nullptr);

    void applySettings(const AppSettings &settings);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    AppSettings m_settings;
};
