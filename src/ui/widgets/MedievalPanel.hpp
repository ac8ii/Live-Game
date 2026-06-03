#pragma once

#include <QFrame>
#include <QMargins>

namespace livegame::ui
{

class MedievalPanel final : public QFrame
{
    Q_OBJECT

public:
    enum class Type
    {
        Dark,
        Stone,
        Parchment,
        DarkCard,
        ParchmentCard,
        TranslationLog,
        Sidebar,
        Main,
        Footer,
        TopBanner
    };
    Q_ENUM(Type)

    explicit MedievalPanel(Type type = Type::Dark, QWidget *parent = nullptr);

    Type panelType() const;
    void setPanelType(Type type);
    void setSliceMargins(const QMargins &margins);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QString assetName() const;
    QColor fallbackFill() const;
    QMargins defaultMargins(Type type) const;
    QMargins targetFrameMargins() const;
    void paintCleanSurface(QPainter &painter, const QRect &target) const;
    void paintDecorativePixmap(QPainter &painter, const QRect &target, const QPixmap &pixmap) const;

    Type m_type = Type::Dark;
    QMargins m_sliceMargins{8, 8, 8, 8};
};

} // namespace livegame::ui
