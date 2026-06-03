#pragma once

#include <QFrame>

namespace livegame::ui
{

class PixelPanel final : public QFrame
{
    Q_OBJECT

public:
    enum class Type
    {
        Dark,
        Sidebar,
        Main,
        DarkCard,
        ParchmentCard,
        TranslationLog,
        Footer,
        Banner
    };
    Q_ENUM(Type)

    explicit PixelPanel(Type type = Type::Dark, QWidget *parent = nullptr);

    Type panelType() const;
    void setPanelType(Type type);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void paintPanel(QPainter &painter, const QRect &target) const;
    void paintParchment(QPainter &painter, const QRect &target, bool translationLog) const;
    void paintFooter(QPainter &painter, const QRect &target) const;
    void paintBanner(QPainter &painter, const QRect &target) const;
    void drawPixelFrame(QPainter &painter,
                        const QRect &target,
                        const QColor &fill,
                        const QColor &edge,
                        const QColor &highlight,
                        int thickness) const;
    void drawDither(QPainter &painter, const QRect &target, const QColor &color, int step, int alpha) const;

    Type m_type = Type::Dark;
};

} // namespace livegame::ui
