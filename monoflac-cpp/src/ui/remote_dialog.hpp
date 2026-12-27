#pragma once

#include <string>

#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QWidget>

#include "core/qr_code.hpp"
#include "core/remote_server.hpp"

namespace monoflac {

class QrCodeWidget : public QWidget {
    Q_OBJECT

public:
    explicit QrCodeWidget(QWidget* parent = nullptr);
    void setText(const std::string& text);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QrMatrix matrix_;
};

class RemoteDialog : public QDialog {
    Q_OBJECT

public:
    explicit RemoteDialog(RemoteServer* server, int initial_port = 8765, QWidget* parent = nullptr);
    int configuredPort() const;

signals:
    void settingsChanged();

private:
    void buildUi();
    void refreshState();
    void copyToClipboard(const QString& text, QPushButton* feedback_btn, const QString& orig_label);

    RemoteServer* server_ = nullptr;
    int initial_port_ = 8765;
    QString lan_url_;
    QString ts_url_;
    QString pairing_uri_;

    QPushButton* btn_toggle_server_ = nullptr;
    QSpinBox* spin_port_ = nullptr;
    QLineEdit* edit_token_ = nullptr;
    QPushButton* btn_copy_token_ = nullptr;
    QPushButton* btn_regen_token_ = nullptr;

    QLabel* lbl_lan_url_ = nullptr;
    QLabel* lbl_ts_status_ = nullptr;
    QLabel* lbl_tunnel_status_ = nullptr;
    QPushButton* btn_quick_tunnel_ = nullptr;
    QLineEdit* edit_custom_tunnel_ = nullptr;
    QPushButton* btn_save_tunnel_ = nullptr;

    QrCodeWidget* qr_widget_ = nullptr;
    QPushButton* btn_copy_uri_ = nullptr;
};

}  // namespace monoflac
