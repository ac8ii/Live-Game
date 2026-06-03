#include "ui/login_dialog.h"

#include "auth/backend_auth_client.h"

#include <QDebug>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QStyle>
#include <QVBoxLayout>
#include <QWidget>

namespace
{

QFrame *makeLoginPanel(const QString &objectName)
{
    auto *frame = new QFrame;
    frame->setObjectName(objectName);
    frame->setFrameShape(QFrame::NoFrame);
    return frame;
}

void repolish(QWidget *widget)
{
    if (widget == nullptr)
    {
        return;
    }

    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

}

LoginDialog::LoginDialog(QWidget *parent)
    : QDialog(parent)
    , m_authClient(new BackendAuthClient(this))
{
    buildUi();

    connect(m_authClient, &BackendAuthClient::loginFinished, this, &LoginDialog::handleLoginResult);
    connect(m_authClient, &BackendAuthClient::signupFinished, this, &LoginDialog::handleSignupResult);
    connect(m_authClient,
            &BackendAuthClient::passwordResetEmailFinished,
            this,
            &LoginDialog::handlePasswordResetEmailResult);
    connect(m_authClient, &BackendAuthClient::passwordResetCompleted, this, &LoginDialog::handlePasswordResetCompleted);
}

void LoginDialog::openDialog()
{
    if (m_passwordEdit != nullptr)
    {
        m_passwordEdit->clear();
    }

    setAuthBusy(false);
    setMessage(QStringLiteral("سجّل الدخول إلى حساب LiveGame للوصول إلى اشتراكك وإدارة حالة الحساب."),
               QStringLiteral("info"));
    presentWindow();
}

void LoginDialog::attemptLogin()
{
    const QString email = m_emailEdit != nullptr ? m_emailEdit->text().trimmed() : QString();
    const QString password = m_passwordEdit != nullptr ? m_passwordEdit->text() : QString();

    if (m_authBusy)
    {
        return;
    }

    if (email.isEmpty() || password.trimmed().isEmpty())
    {
        setMessage(QStringLiteral("أدخل البريد الإلكتروني وكلمة المرور للمتابعة."), QStringLiteral("error"));
        return;
    }

    setAuthBusy(true);
    setMessage(QStringLiteral("جارٍ تسجيل الدخول..."), QStringLiteral("info"));
    m_authClient->login(email, password);
}

void LoginDialog::requestAccountCreation()
{
    const QString email = m_emailEdit != nullptr ? m_emailEdit->text().trimmed() : QString();
    const QString password = m_passwordEdit != nullptr ? m_passwordEdit->text() : QString();

    if (m_authBusy)
    {
        return;
    }

    if (email.isEmpty() || password.trimmed().isEmpty())
    {
        setMessage(QStringLiteral("أدخل البريد الإلكتروني وكلمة المرور لإنشاء الحساب."), QStringLiteral("error"));
        return;
    }

    setAuthBusy(true);
    setMessage(QStringLiteral("جارٍ إنشاء الحساب..."), QStringLiteral("info"));
    m_authClient->signup(email, password);
}

void LoginDialog::requestPasswordReset()
{
    const QString email = m_emailEdit != nullptr ? m_emailEdit->text().trimmed() : QString();
    if (email.isEmpty())
    {
        setMessage(QStringLiteral("أدخل البريد الإلكتروني أولًا للمتابعة."), QStringLiteral("warning"));
        return;
    }

    if (m_authBusy)
    {
        return;
    }

    setAuthBusy(true);
    setMessage(QStringLiteral("جارٍ إرسال تعليمات إعادة تعيين كلمة المرور..."), QStringLiteral("info"));
    m_authClient->requestPasswordReset(email);
}

void LoginDialog::handleLoginResult(bool success, const QString &message, const QString &idToken)
{
    setAuthBusy(false);
    if (!success)
    {
        setMessage(message, QStringLiteral("error"));
        return;
    }

    const QString email = m_emailEdit != nullptr ? m_emailEdit->text().trimmed() : QString();
    emit loginSucceeded(email, idToken);
    hide();
}

void LoginDialog::handleSignupResult(bool success, const QString &message, const QString &idToken)
{
    setAuthBusy(false);
    if (!success)
    {
        setMessage(message, QStringLiteral("error"));
        return;
    }

    setMessage(message, QStringLiteral("success"));
    qInfo() << "Auth UI message shown" << message;

    const QString email = m_emailEdit != nullptr ? m_emailEdit->text().trimmed() : QString();
    emit loginSucceeded(email, idToken);
    hide();
}

void LoginDialog::handlePasswordResetEmailResult(bool success, const QString &message)
{
    setAuthBusy(false);
    setMessage(message, success ? QStringLiteral("success") : QStringLiteral("error"));
    qInfo() << "Auth UI message shown" << message;
    if (success)
    {
        promptForPasswordResetCompletion();
    }
}

void LoginDialog::handlePasswordResetCompleted(bool success, const QString &message)
{
    setAuthBusy(false);
    setMessage(message, success ? QStringLiteral("success") : QStringLiteral("error"));
    qInfo() << "Auth UI message shown" << message;
}

void LoginDialog::closeEvent(QCloseEvent *event)
{
    QDialog::closeEvent(event);
    emit dialogDismissed();
}

void LoginDialog::buildUi()
{
    setObjectName(QStringLiteral("loginDialog"));
    setLayoutDirection(Qt::RightToLeft);
    setWindowTitle(QStringLiteral("تسجيل الدخول"));
    setModal(false);
    setWindowModality(Qt::NonModal);
    setMinimumSize(900, 560);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    auto *dialogLayout = new QVBoxLayout(this);
    dialogLayout->setContentsMargins(28, 28, 28, 24);
    dialogLayout->setSpacing(18);

    auto *shellCard = makeLoginPanel(QStringLiteral("loginShellCard"));
    auto *shellLayout = new QHBoxLayout(shellCard);
    shellLayout->setContentsMargins(18, 18, 18, 18);
    shellLayout->setSpacing(18);
    dialogLayout->addWidget(shellCard, 1);

    auto *brandPanel = makeLoginPanel(QStringLiteral("loginBrandPanel"));
    auto *brandLayout = new QVBoxLayout(brandPanel);
    brandLayout->setContentsMargins(28, 28, 28, 28);
    brandLayout->setSpacing(14);

    auto *brandEyebrow = new QLabel(QStringLiteral("LIVEGAME ACCOUNT"), brandPanel);
    brandEyebrow->setObjectName(QStringLiteral("loginBrandEyebrow"));
    brandLayout->addWidget(brandEyebrow);

    auto *brandTitle = new QLabel(QStringLiteral("إدارة حسابك في مكان واحد"), brandPanel);
    brandTitle->setObjectName(QStringLiteral("loginBrandTitle"));
    brandTitle->setWordWrap(true);
    brandLayout->addWidget(brandTitle);

    const QStringList highlights = {
        QStringLiteral("الوصول إلى حالة الاشتراك"),
        QStringLiteral("إدارة الخطة الحالية"),
        QStringLiteral("استعادة الوصول إلى الحساب"),
        QStringLiteral("متابعة خدمات LiveGame الرسمية")
    };
    for (const QString &highlight : highlights)
    {
        auto *item = new QLabel(QStringLiteral("- %1").arg(highlight), brandPanel);
        item->setObjectName(QStringLiteral("loginBrandFeature"));
        item->setWordWrap(true);
        brandLayout->addWidget(item);
    }
    brandLayout->addStretch(1);
    shellLayout->addWidget(brandPanel, 4);

    auto *formCard = makeLoginPanel(QStringLiteral("loginFormCard"));
    auto *formLayout = new QVBoxLayout(formCard);
    formLayout->setContentsMargins(30, 30, 30, 28);
    formLayout->setSpacing(14);

    auto *titleLabel = new QLabel(QStringLiteral("تسجيل الدخول"), formCard);
    titleLabel->setObjectName(QStringLiteral("loginDialogTitle"));
    titleLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    formLayout->addWidget(titleLabel);

    auto *subtitleLabel = new QLabel(
        QStringLiteral("سجّل الدخول إلى حساب LiveGame للوصول إلى اشتراكك وإدارة حالة الحساب."),
        formCard);
    subtitleLabel->setObjectName(QStringLiteral("loginDialogSubtitle"));
    subtitleLabel->setWordWrap(true);
    formLayout->addWidget(subtitleLabel);

    m_messageLabel = new QLabel(formCard);
    m_messageLabel->setObjectName(QStringLiteral("loginMessageBanner"));
    m_messageLabel->setWordWrap(true);
    m_messageLabel->setProperty("messageTone", QStringLiteral("info"));
    m_messageLabel->setMinimumHeight(56);
    formLayout->addWidget(m_messageLabel);

    auto *emailLabel = new QLabel(QStringLiteral("البريد الإلكتروني"), formCard);
    emailLabel->setObjectName(QStringLiteral("authFieldLabel"));
    formLayout->addWidget(emailLabel);

    m_emailEdit = new QLineEdit(formCard);
    m_emailEdit->setObjectName(QStringLiteral("loginEmailField"));
    m_emailEdit->setLayoutDirection(Qt::LeftToRight);
    m_emailEdit->setPlaceholderText(QStringLiteral("name@example.com"));
    m_emailEdit->setClearButtonEnabled(true);
    formLayout->addWidget(m_emailEdit);

    auto *passwordLabel = new QLabel(QStringLiteral("كلمة المرور"), formCard);
    passwordLabel->setObjectName(QStringLiteral("authFieldLabel"));
    formLayout->addWidget(passwordLabel);

    m_passwordEdit = new QLineEdit(formCard);
    m_passwordEdit->setObjectName(QStringLiteral("loginPasswordField"));
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_passwordEdit->setLayoutDirection(Qt::LeftToRight);
    m_passwordEdit->setPlaceholderText(QStringLiteral("********"));
    formLayout->addWidget(m_passwordEdit);

    auto *linkRow = new QHBoxLayout;
    linkRow->setContentsMargins(0, 0, 0, 0);
    linkRow->setSpacing(10);
    linkRow->addStretch(1);
    m_forgotPasswordButton = new QPushButton(QStringLiteral("نسيت كلمة المرور؟"), formCard);
    m_forgotPasswordButton->setObjectName(QStringLiteral("loginForgotPasswordButton"));
    m_forgotPasswordButton->setProperty("authLink", true);
    linkRow->addWidget(m_forgotPasswordButton);
    formLayout->addLayout(linkRow);

    auto *actionColumn = new QVBoxLayout;
    actionColumn->setContentsMargins(0, 8, 0, 0);
    actionColumn->setSpacing(10);

    m_loginButton = new QPushButton(QStringLiteral("تسجيل الدخول"), formCard);
    m_loginButton->setObjectName(QStringLiteral("loginPrimaryButton"));
    m_loginButton->setMinimumHeight(52);
    m_loginButton->setDefault(true);
    actionColumn->addWidget(m_loginButton);

    m_createAccountButton = new QPushButton(QStringLiteral("إنشاء حساب جديد"), formCard);
    m_createAccountButton->setObjectName(QStringLiteral("loginSecondaryButton"));
    m_createAccountButton->setMinimumHeight(46);
    actionColumn->addWidget(m_createAccountButton);

    formLayout->addLayout(actionColumn);
    formLayout->addStretch(1);

    shellLayout->addWidget(formCard, 5);

    connect(m_loginButton, &QPushButton::clicked, this, &LoginDialog::attemptLogin);
    connect(m_forgotPasswordButton, &QPushButton::clicked, this, &LoginDialog::requestPasswordReset);
    connect(m_createAccountButton, &QPushButton::clicked, this, &LoginDialog::requestAccountCreation);

    setMessage(QStringLiteral("سجّل الدخول إلى حساب LiveGame للوصول إلى اشتراكك وإدارة حالة الحساب."),
               QStringLiteral("info"));
}

void LoginDialog::presentWindow()
{
    adjustSize();
    if (QWidget *parent = parentWidget(); parent != nullptr && parent->isVisible())
    {
        move(parent->frameGeometry().center() - QPoint(width() / 2, height() / 2));
    }
    else if (QScreen *screen = QGuiApplication::primaryScreen(); screen != nullptr)
    {
        move(screen->availableGeometry().center() - QPoint(width() / 2, height() / 2));
    }

    show();
    raise();
    activateWindow();
    if (m_emailEdit != nullptr)
    {
        m_emailEdit->setFocus(Qt::ActiveWindowFocusReason);
    }
}

void LoginDialog::promptForPasswordResetCompletion()
{
    const QString email = m_emailEdit != nullptr ? m_emailEdit->text().trimmed() : QString();
    if (email.isEmpty() || m_authClient == nullptr)
    {
        return;
    }

    bool codeAccepted = false;
    const QString code = QInputDialog::getText(this,
                                               QStringLiteral("رمز إعادة التعيين"),
                                               QStringLiteral("أدخل رمز إعادة تعيين كلمة المرور المرسل إلى بريدك الإلكتروني"),
                                               QLineEdit::Normal,
                                               QString(),
                                               &codeAccepted)
                             .trimmed();
    if (!codeAccepted || code.isEmpty())
    {
        return;
    }

    bool passwordAccepted = false;
    const QString newPassword = QInputDialog::getText(this,
                                                      QStringLiteral("كلمة المرور الجديدة"),
                                                      QStringLiteral("أدخل كلمة المرور الجديدة"),
                                                      QLineEdit::Password,
                                                      QString(),
                                                      &passwordAccepted);
    if (!passwordAccepted || newPassword.trimmed().isEmpty())
    {
        return;
    }

    setAuthBusy(true);
    setMessage(QStringLiteral("جارٍ تحديث كلمة المرور..."), QStringLiteral("info"));
    m_authClient->completePasswordReset(email, code, newPassword);
}

void LoginDialog::setMessage(const QString &text, const QString &tone)
{
    if (m_messageLabel == nullptr)
    {
        return;
    }

    m_messageLabel->setText(text.trimmed());
    m_messageLabel->setProperty("messageTone", tone.trimmed().isEmpty() ? QStringLiteral("info") : tone.trimmed());
    repolish(m_messageLabel);
}

void LoginDialog::setAuthBusy(bool busy)
{
    m_authBusy = busy;
    if (m_emailEdit != nullptr)
    {
        m_emailEdit->setEnabled(!busy);
    }
    if (m_passwordEdit != nullptr)
    {
        m_passwordEdit->setEnabled(!busy);
    }
    if (m_loginButton != nullptr)
    {
        m_loginButton->setEnabled(!busy);
    }
    if (m_createAccountButton != nullptr)
    {
        m_createAccountButton->setEnabled(!busy);
    }
    if (m_forgotPasswordButton != nullptr)
    {
        m_forgotPasswordButton->setEnabled(!busy);
    }
}
