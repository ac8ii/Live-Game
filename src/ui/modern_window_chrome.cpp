#include "ui/modern_window_chrome.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QWidget>

namespace livegame::ui
{

namespace
{

QPushButton *makeChromeButton(const QString &objectName,
                              const QString &text,
                              const QString &accessibleName,
                              QWidget *parent)
{
    auto *button = new QPushButton(text, parent);
    button->setObjectName(objectName);
    button->setProperty("chromeControl", true);
    button->setAccessibleName(accessibleName);
    button->setCursor(Qt::ArrowCursor);
    button->setFocusPolicy(Qt::NoFocus);
    button->setFixedSize(42, 30);
    return button;
}

} // namespace

ModernWindowChrome::ModernWindowChrome(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("ModernWindowChrome"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(42);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(18, 5, 10, 5);
    layout->setSpacing(10);

    auto *titleLabel = new QLabel(QStringLiteral("LiveGame"), this);
    titleLabel->setObjectName(QStringLiteral("ChromeTitle"));
    titleLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    layout->addWidget(titleLabel, 0, Qt::AlignLeft | Qt::AlignVCenter);

    m_dragArea = new QWidget(this);
    m_dragArea->setObjectName(QStringLiteral("ChromeDragArea"));
    m_dragArea->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    layout->addWidget(m_dragArea, 1);

    auto *controls = new QWidget(this);
    controls->setObjectName(QStringLiteral("ChromeControls"));
    auto *controlsLayout = new QHBoxLayout(controls);
    controlsLayout->setContentsMargins(0, 0, 0, 0);
    controlsLayout->setSpacing(2);

    m_minimizeButton = makeChromeButton(QStringLiteral("ChromeButtonMinimize"),
                                        QStringLiteral("_"),
                                        QStringLiteral("Minimize window"),
                                        controls);
    m_maximizeButton = makeChromeButton(QStringLiteral("ChromeButtonMaximize"),
                                        QStringLiteral("[]"),
                                        QStringLiteral("Maximize window"),
                                        controls);
    m_closeButton = makeChromeButton(QStringLiteral("ChromeButtonClose"),
                                     QStringLiteral("X"),
                                     QStringLiteral("Close window"),
                                     controls);

    controlsLayout->addWidget(m_minimizeButton);
    controlsLayout->addWidget(m_maximizeButton);
    controlsLayout->addWidget(m_closeButton);
    layout->addWidget(controls, 0, Qt::AlignRight | Qt::AlignVCenter);

    connect(m_minimizeButton, &QPushButton::clicked, this, &ModernWindowChrome::minimizeRequested);
    connect(m_maximizeButton, &QPushButton::clicked, this, &ModernWindowChrome::maximizeRestoreRequested);
    connect(m_closeButton, &QPushButton::clicked, this, &ModernWindowChrome::closeRequested);
}

bool ModernWindowChrome::isInteractiveAt(const QPoint &globalPosition) const
{
    const auto containsGlobalPoint = [globalPosition](const QWidget *widget) {
        return widget != nullptr
            && widget->isVisible()
            && widget->rect().contains(widget->mapFromGlobal(globalPosition));
    };
    if (containsGlobalPoint(m_minimizeButton)
        || containsGlobalPoint(m_maximizeButton)
        || containsGlobalPoint(m_closeButton))
    {
        return true;
    }

    const QWidget *target = childAt(mapFromGlobal(globalPosition));
    while (target != nullptr && target != this)
    {
        if (target->property("chromeControl").toBool())
        {
            return true;
        }
        target = target->parentWidget();
    }
    return false;
}

bool ModernWindowChrome::isDragAreaAt(const QPoint &globalPosition) const
{
    if (!rect().contains(mapFromGlobal(globalPosition)) || isInteractiveAt(globalPosition))
    {
        return false;
    }
    return true;
}

void ModernWindowChrome::setMaximized(const bool maximized)
{
    if (m_maximizeButton == nullptr)
    {
        return;
    }
    m_maximizeButton->setText(maximized ? QStringLiteral("<>") : QStringLiteral("[]"));
    m_maximizeButton->setAccessibleName(maximized
                                            ? QStringLiteral("Restore window")
                                            : QStringLiteral("Maximize window"));
}

} // namespace livegame::ui
