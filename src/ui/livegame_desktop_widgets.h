#pragma once

#include <QColor>
#include <QFrame>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QString>
#include <QWidget>

#include "ui/chameleon_theme_registry.h"

class MascotArtWidget;
class QVBoxLayout;

struct DesktopThemeTokens
{
    QColor rootBgTop;
    QColor rootBgBottom;
    QColor panelBg;
    QColor panelBgStrong;
    QColor panelBorder;
    QColor textPrimary;
    QColor textSecondary;
    QColor accentCyan;
    QColor accentViolet;
    QColor accentBlue;
    QColor glow;
    QColor danger;
    QColor success;
};

DesktopThemeTokens desktopThemeTokensForPack(const ChameleonThemePack &pack);

class LiveGameSubtitleStage final : public QFrame
{
    Q_OBJECT

public:
    explicit LiveGameSubtitleStage(QWidget *parent = nullptr);

    QLabel *translationLabel() const;
    QLabel *sourceLabel() const;
    void setThemePack(const ChameleonThemePack &pack);
    void playArrival();
    void setReducedMotion(bool reducedMotion);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QLabel *m_translationLabel = nullptr;
    QLabel *m_sourceLabel = nullptr;
    ChameleonThemePack m_pack;
    bool m_reducedMotion = false;
};

class LiveGameSlideOverSheet final : public QFrame
{
    Q_OBJECT

public:
    enum class Side
    {
        Left,
        Right
    };

    explicit LiveGameSlideOverSheet(QWidget *parent = nullptr);

    bool isOpened() const;
    Side side() const;
    void setThemePack(const ChameleonThemePack &pack);
    void setHeaderText(const QString &title, const QString &subtitle);
    void showLoading(const QString &title, const QString &subtitle, const QString &message);
    void showError(const QString &title, const QString &subtitle, const QString &message, bool allowRetry);
    void showStoryBrief(const QString &gameTitle, const QString &briefText);
    void showQuestResult(const QString &gameTitle,
                         const QString &questTitle,
                         const QString &description,
                         const QString &objective,
                         const QString &explanation,
                         const QString &youtubeSearchQuery = QString());
    void showQuestStatus(const QString &gameTitle, const QString &statusText, bool loading);
    void openIn(const QRect &hostRect, Side side);
    void closeSheet();
    void updateHostRect(const QRect &hostRect);

    QPushButton *retryButton() const;

signals:
    void closedByUser();
    void retryRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void clearBody();
    void addSection(const QString &caption, const QString &body, const QString &tone = QString());
    QRect openedGeometry(const QRect &hostRect) const;
    QRect closedGeometry(const QRect &hostRect, Side side) const;
    void moveToState(const QRect &target, bool hideWhenDone);
    QString surfaceStyle() const;

    QLabel *m_titleLabel = nullptr;
    QLabel *m_subtitleLabel = nullptr;
    QLabel *m_statusLabel = nullptr;
    QWidget *m_bodyWidget = nullptr;
    QVBoxLayout *m_bodyLayout = nullptr;
    QPushButton *m_youtubeButton = nullptr;
    QPushButton *m_retryButton = nullptr;
    QPushButton *m_closeButton = nullptr;
    ChameleonThemePack m_pack;
    QString m_youtubeSearchQuery;
    QRect m_hostRect;
    Side m_side = Side::Right;
    bool m_opened = false;
};
