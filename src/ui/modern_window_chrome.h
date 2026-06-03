#pragma once

#include <QWidget>

class QPushButton;

namespace livegame::ui
{

class ModernWindowChrome final : public QWidget
{
    Q_OBJECT

public:
    explicit ModernWindowChrome(QWidget *parent = nullptr);

    bool isInteractiveAt(const QPoint &globalPosition) const;
    bool isDragAreaAt(const QPoint &globalPosition) const;
    void setMaximized(bool maximized);

signals:
    void minimizeRequested();
    void maximizeRestoreRequested();
    void closeRequested();

private:
    QPushButton *m_minimizeButton = nullptr;
    QPushButton *m_maximizeButton = nullptr;
    QPushButton *m_closeButton = nullptr;
    QWidget *m_dragArea = nullptr;
};

} // namespace livegame::ui
