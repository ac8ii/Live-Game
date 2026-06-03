#pragma once

#include <QFrame>

namespace livegame::ui
{

class LiveGameSurface final : public QFrame
{
public:
    enum class Role
    {
        Canvas,
        AppBar,
        Rail,
        Workspace,
        Surface,
        Elevated,
        Context,
        TranslationFeed,
        Footer
    };

    explicit LiveGameSurface(Role role = Role::Surface, QWidget *parent = nullptr);

    Role role() const;
    void setRole(Role role);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    Role m_role = Role::Surface;
};

} // namespace livegame::ui
