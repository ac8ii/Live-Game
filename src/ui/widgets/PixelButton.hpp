#pragma once

#include <QPushButton>

namespace livegame::ui
{

class PixelButton final : public QPushButton
{
    Q_OBJECT

public:
    enum class Type
    {
        Start,
        Mode,
        Small,
        Tool
    };
    Q_ENUM(Type)

    explicit PixelButton(const QString &text, Type type = Type::Small, QWidget *parent = nullptr);

    Type buttonType() const;
    void setButtonType(Type type);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QColor textColor() const;
    void drawPixelButton(QPainter &painter, const QRect &target) const;
    void drawStartOrnament(QPainter &painter, const QRect &target) const;

    Type m_type = Type::Small;
    bool m_hovered = false;
};

} // namespace livegame::ui
