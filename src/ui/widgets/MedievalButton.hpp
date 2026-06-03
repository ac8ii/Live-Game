#pragma once

#include <QMargins>
#include <QPushButton>

namespace livegame::ui
{

class MedievalButton final : public QPushButton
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

    explicit MedievalButton(const QString &text, Type type = Type::Small, QWidget *parent = nullptr);

    Type buttonType() const;
    void setButtonType(Type type);
    void setSliceMargins(const QMargins &margins);

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    QString assetName() const;
    QColor textColor() const;

    Type m_type = Type::Small;
    QMargins m_sliceMargins{8, 8, 8, 8};
    bool m_hovered = false;
};

} // namespace livegame::ui
