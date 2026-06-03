#pragma once

#include <QPushButton>

namespace livegame::ui
{

class LiveGameButton final : public QPushButton
{
public:
    enum class Role
    {
        Primary,
        Secondary,
        Segment,
        Tab,
        Ghost
    };

    explicit LiveGameButton(const QString &text, Role role = Role::Secondary, QWidget *parent = nullptr);

    Role role() const;
    void setRole(Role role);

protected:
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    Role m_role = Role::Secondary;
    bool m_hovered = false;
};

} // namespace livegame::ui
