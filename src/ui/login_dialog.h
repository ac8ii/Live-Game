#pragma once

#include <QCloseEvent>
#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class BackendAuthClient;

class LoginDialog final : public QDialog
{
    Q_OBJECT

public:
    explicit LoginDialog(QWidget *parent = nullptr);

    void openDialog();

signals:
    void loginSucceeded(const QString &email, const QString &idToken);
    void dialogDismissed();

private slots:
    void attemptLogin();
    void requestAccountCreation();
    void requestPasswordReset();
    void handleLoginResult(bool success, const QString &message, const QString &idToken);
    void handleSignupResult(bool success, const QString &message, const QString &idToken);
    void handlePasswordResetEmailResult(bool success, const QString &message);
    void handlePasswordResetCompleted(bool success, const QString &message);

private:
    void closeEvent(QCloseEvent *event) override;
    void buildUi();
    void presentWindow();
    void promptForPasswordResetCompletion();
    void setMessage(const QString &text, const QString &tone);
    void setAuthBusy(bool busy);

    QLabel *m_messageLabel = nullptr;
    QLineEdit *m_emailEdit = nullptr;
    QLineEdit *m_passwordEdit = nullptr;
    QPushButton *m_loginButton = nullptr;
    QPushButton *m_createAccountButton = nullptr;
    QPushButton *m_forgotPasswordButton = nullptr;
    BackendAuthClient *m_authClient = nullptr;
    bool m_authBusy = false;
};
