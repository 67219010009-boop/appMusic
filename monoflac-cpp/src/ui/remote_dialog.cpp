#include "ui/remote_dialog.hpp"

#include <QApplication>
#include <QClipboard>
#include <QFrame>
#include <QHBoxLayout>
#include <QPainter>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include "ui/icons.hpp"
#include "ui/theme.hpp"

namespace monoflac {

QrCodeWidget::QrCodeWidget(QWidget* parent) : QWidget(parent) {
    setFixedSize(210, 210);
}

void QrCodeWidget::setText(const std::string& text) {
    matrix_ = text.empty() ? QrMatrix{} : encodeQrCode(text);
    update();
}

void QrCodeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawRoundedRect(rect(), 10, 10);

    if (matrix_.size <= 0) {
        p.setPen(QColor("#636D7E"));
        p.drawText(rect(), Qt::AlignCenter, QStringLiteral("Server Off"));
        return;
    }

    p.setRenderHint(QPainter::Antialiasing, false);
    constexpr int kQuietModules = 4;
    const int total = matrix_.size + kQuietModules * 2;
    const double cell = static_cast<double>(std::min(width(), height())) / static_cast<double>(total);
    const double ox = (width() - total * cell) * 0.5;
    const double oy = (height() - total * cell) * 0.5;

    p.setBrush(QColor("#0B0D10"));
    for (int y = 0; y < matrix_.size; ++y) {
        for (int x = 0; x < matrix_.size; ++x) {
            if (!matrix_.get(x, y)) continue;
            const int x0 = static_cast<int>(std::floor(ox + (x + kQuietModules) * cell));
            const int y0 = static_cast<int>(std::floor(oy + (y + kQuietModules) * cell));
            const int x1 = static_cast<int>(std::ceil(ox + (x + kQuietModules + 1) * cell));
            const int y1 = static_cast<int>(std::ceil(oy + (y + kQuietModules + 1) * cell));
            p.drawRect(x0, y0, std::max(1, x1 - x0), std::max(1, y1 - y0));
        }
    }
}

RemoteDialog::RemoteDialog(RemoteServer* server, int initial_port, QWidget* parent)
    : QDialog(parent), server_(server), initial_port_(std::clamp(initial_port, 1024, 65535)) {
    setWindowTitle(QStringLiteral("MonoFLAC Phone Remote & Streaming"));
    setModal(false);
    setFixedWidth(560);
    buildUi();

    if (server_) {
        connect(server_, &RemoteServer::runningChanged, this, [this](bool, quint16) {
            refreshState();
        });
        connect(server_, &RemoteServer::tunnelStateChanged, this, [this](bool, const QString&, const QString& status) {
            if (lbl_tunnel_status_) lbl_tunnel_status_->setText(status);
            refreshState();
        });
    }
    refreshState();
}

int RemoteDialog::configuredPort() const {
    return spin_port_ ? spin_port_->value() : initial_port_;
}

void RemoteDialog::buildUi() {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(20, 18, 20, 18);
    root->setSpacing(14);

    // Header
    auto* hdr = new QHBoxLayout();
    hdr->setSpacing(10);
    auto* icon_lbl = new QLabel(this);
    icon_lbl->setFixedSize(26, 26);
    icon_lbl->setPixmap(icons::pixmap(IconId::Remote, 22, theme::accent(), std::max<qreal>(2.0, devicePixelRatioF())));
    hdr->addWidget(icon_lbl, 0, Qt::AlignVCenter);

    auto* title_col = new QVBoxLayout();
    title_col->setSpacing(1);
    auto* title = new QLabel(QStringLiteral("Phone Remote & Streaming"), this);
    title->setObjectName(QStringLiteral("dialogTitle"));
    auto* sub = new QLabel(QStringLiteral("Pair via LAN, Tailscale, or Cloudflare Tunnel to control or stream audio to Android."), this);
    sub->setObjectName(QStringLiteral("dialogSubtitle"));
    sub->setWordWrap(true);
    title_col->addWidget(title);
    title_col->addWidget(sub);
    hdr->addLayout(title_col, 1);
    root->addLayout(hdr);

    // Server toggle + Port + Token row
    auto* body = new QHBoxLayout();
    body->setSpacing(16);

    auto* left = new QVBoxLayout();
    left->setSpacing(10);

    auto* srv_card = new QFrame(this);
    srv_card->setObjectName(QStringLiteral("dialogCard"));
    auto* srv_layout = new QVBoxLayout(srv_card);
    srv_layout->setContentsMargins(12, 10, 12, 10);
    srv_layout->setSpacing(8);

    auto* toggle_row = new QHBoxLayout();
    btn_toggle_server_ = new QPushButton(QStringLiteral("Start Server"), srv_card);
    btn_toggle_server_->setProperty("variant", QStringLiteral("primary"));
    btn_toggle_server_->setCursor(Qt::PointingHandCursor);
    connect(btn_toggle_server_, &QPushButton::clicked, this, [this]() {
        if (!server_) return;
        if (server_->isRunning()) {
            server_->stopQuickTunnel();
            server_->stop();
        } else {
            server_->start(static_cast<quint16>(spin_port_->value()));
        }
        refreshState();
        emit settingsChanged();
    });
    toggle_row->addWidget(btn_toggle_server_);

    toggle_row->addStretch(1);
    auto* port_lbl = new QLabel(QStringLiteral("Port"), srv_card);
    port_lbl->setObjectName(QStringLiteral("metaLabel"));
    toggle_row->addWidget(port_lbl);

    spin_port_ = new QSpinBox(srv_card);
    spin_port_->setRange(1024, 65535);
    spin_port_->setValue(server_ && server_->isRunning() ? server_->port() : initial_port_);
    spin_port_->setFixedWidth(74);
    toggle_row->addWidget(spin_port_);
    srv_layout->addLayout(toggle_row);

    auto* tok_row = new QHBoxLayout();
    tok_row->setSpacing(6);
    auto* tok_lbl = new QLabel(QStringLiteral("Token"), srv_card);
    tok_lbl->setObjectName(QStringLiteral("metaLabel"));
    tok_row->addWidget(tok_lbl);

    edit_token_ = new QLineEdit(srv_card);
    edit_token_->setReadOnly(true);
    tok_row->addWidget(edit_token_, 1);

    btn_copy_token_ = new QPushButton(QStringLiteral("Copy"), srv_card);
    btn_copy_token_->setProperty("variant", QStringLiteral("ghost"));
    btn_copy_token_->setCursor(Qt::PointingHandCursor);
    connect(btn_copy_token_, &QPushButton::clicked, this, [this]() {
        copyToClipboard(edit_token_->text(), btn_copy_token_, QStringLiteral("Copy"));
    });
    tok_row->addWidget(btn_copy_token_);

    btn_regen_token_ = new QPushButton(QStringLiteral("New"), srv_card);
    btn_regen_token_->setProperty("variant", QStringLiteral("ghost"));
    btn_regen_token_->setCursor(Qt::PointingHandCursor);
    connect(btn_regen_token_, &QPushButton::clicked, this, [this]() {
        if (!server_) return;
        server_->setToken(RemoteServer::generateToken(12));
        refreshState();
        emit settingsChanged();
    });
    tok_row->addWidget(btn_regen_token_);
    srv_layout->addLayout(tok_row);
    left->addWidget(srv_card);

    // Connection routes card (LAN + Tailscale + Cloudflare Tunnel)
    auto* routes_card = new QFrame(this);
    routes_card->setObjectName(QStringLiteral("dialogCard"));
    auto* routes_layout = new QVBoxLayout(routes_card);
    routes_layout->setContentsMargins(12, 10, 12, 10);
    routes_layout->setSpacing(8);

    auto* routes_hdr = new QLabel(QStringLiteral("CONNECTION ROUTES"), routes_card);
    routes_hdr->setObjectName(QStringLiteral("sectionHeader"));
    routes_layout->addWidget(routes_hdr);

    lbl_lan_url_ = new QLabel(routes_card);
    lbl_lan_url_->setObjectName(QStringLiteral("dialogSubtitle"));
    lbl_lan_url_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    routes_layout->addWidget(lbl_lan_url_);

    lbl_ts_status_ = new QLabel(routes_card);
    lbl_ts_status_->setObjectName(QStringLiteral("dialogSubtitle"));
    lbl_ts_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lbl_ts_status_->setWordWrap(true);
    routes_layout->addWidget(lbl_ts_status_);

    auto* cf_row = new QHBoxLayout();
    cf_row->setSpacing(6);
    btn_quick_tunnel_ = new QPushButton(QStringLiteral("Start Cloudflare Tunnel"), routes_card);
    btn_quick_tunnel_->setProperty("variant", QStringLiteral("ghost"));
    btn_quick_tunnel_->setCursor(Qt::PointingHandCursor);
    connect(btn_quick_tunnel_, &QPushButton::clicked, this, [this]() {
        if (!server_) return;
        if (server_->isQuickTunnelRunning()) {
            server_->stopQuickTunnel();
        } else {
            server_->startQuickTunnel();
        }
        refreshState();
    });
    cf_row->addWidget(btn_quick_tunnel_);
    lbl_tunnel_status_ = new QLabel(QStringLiteral("Idle"), routes_card);
    lbl_tunnel_status_->setObjectName(QStringLiteral("metaLabel"));
    lbl_tunnel_status_->setWordWrap(true);
    cf_row->addWidget(lbl_tunnel_status_, 1);
    routes_layout->addLayout(cf_row);

    auto* custom_row = new QHBoxLayout();
    custom_row->setSpacing(6);
    edit_custom_tunnel_ = new QLineEdit(routes_card);
    edit_custom_tunnel_->setPlaceholderText(QStringLiteral("Permanent Tunnel URL (e.g. https://music.example.com)"));
    if (server_) edit_custom_tunnel_->setText(QString::fromStdString(server_->customTunnelUrl()));
    custom_row->addWidget(edit_custom_tunnel_, 1);

    btn_save_tunnel_ = new QPushButton(QStringLiteral("Save"), routes_card);
    btn_save_tunnel_->setProperty("variant", QStringLiteral("ghost"));
    btn_save_tunnel_->setCursor(Qt::PointingHandCursor);
    connect(btn_save_tunnel_, &QPushButton::clicked, this, [this]() {
        if (!server_) return;
        server_->setCustomTunnelUrl(edit_custom_tunnel_->text().toStdString());
        refreshState();
        emit settingsChanged();
    });
    custom_row->addWidget(btn_save_tunnel_);
    routes_layout->addLayout(custom_row);

    auto* security_note = new QLabel(
        QStringLiteral("Security note: LAN HTTP is unencrypted — avoid untrusted public Wi-Fi; prefer Tailscale or HTTPS Cloudflare Tunnel."),
        routes_card);
    security_note->setObjectName(QStringLiteral("metaLabel"));
    security_note->setWordWrap(true);
    routes_layout->addWidget(security_note);

    left->addWidget(routes_card);
    left->addStretch(1);

    body->addLayout(left, 1);

    // Right column: QR Code card
    auto* qr_col = new QVBoxLayout();
    qr_col->setSpacing(8);
    qr_col->setAlignment(Qt::AlignTop | Qt::AlignHCenter);

    qr_widget_ = new QrCodeWidget(this);
    qr_col->addWidget(qr_widget_, 0, Qt::AlignCenter);

    btn_copy_uri_ = new QPushButton(QStringLiteral("Copy Pairing Link"), this);
    btn_copy_uri_->setProperty("variant", QStringLiteral("ghost"));
    btn_copy_uri_->setCursor(Qt::PointingHandCursor);
    connect(btn_copy_uri_, &QPushButton::clicked, this, [this]() {
        copyToClipboard(pairing_uri_, btn_copy_uri_, QStringLiteral("Copy Pairing Link"));
    });
    qr_col->addWidget(btn_copy_uri_, 0, Qt::AlignCenter);

    auto* qr_hint = new QLabel(QStringLiteral("Scan with MonoFLAC Android"), this);
    qr_hint->setObjectName(QStringLiteral("metaLabel"));
    qr_col->addWidget(qr_hint, 0, Qt::AlignCenter);

    body->addLayout(qr_col);
    root->addLayout(body);

    auto* footer = new QHBoxLayout();
    footer->addStretch(1);
    auto* btn_close = new QPushButton(QStringLiteral("Close"), this);
    btn_close->setProperty("variant", QStringLiteral("primary"));
    btn_close->setCursor(Qt::PointingHandCursor);
    connect(btn_close, &QPushButton::clicked, this, &QDialog::accept);
    footer->addWidget(btn_close);
    root->addLayout(footer);
}

void RemoteDialog::copyToClipboard(const QString& text, QPushButton* feedback_btn, const QString& orig_label) {
    if (text.isEmpty()) return;
    if (QClipboard* cb = QApplication::clipboard()) {
        cb->setText(text);
    }
    if (feedback_btn) {
        feedback_btn->setText(QStringLiteral("Copied!"));
        QTimer::singleShot(1400, feedback_btn, [feedback_btn, orig_label]() {
            feedback_btn->setText(orig_label);
        });
    }
}

void RemoteDialog::refreshState() {
    if (!server_) return;
    const bool running = server_->isRunning();
    const quint16 port = running ? server_->port() : static_cast<quint16>(spin_port_->value());

    btn_toggle_server_->setText(running ? QStringLiteral("Stop Server") : QStringLiteral("Start Server"));
    btn_toggle_server_->setProperty("variant", running ? QStringLiteral("danger") : QStringLiteral("primary"));
    if (QStyle* s = btn_toggle_server_->style()) {
        s->unpolish(btn_toggle_server_);
        s->polish(btn_toggle_server_);
    }
    btn_toggle_server_->update();
    spin_port_->setEnabled(!running);
    if (running) spin_port_->setValue(port);

    const std::string token = server_->token();
    edit_token_->setText(QString::fromStdString(token));

    const std::string lan_ip = RemoteServer::detectLanIp();
    const std::string ts_ip = RemoteServer::detectTailscaleIp();
    const std::string lan_url = lan_ip.empty() ? "" : ("http://" + lan_ip + ":" + std::to_string(port));
    const std::string ts_url = ts_ip.empty() ? "" : ("http://" + ts_ip + ":" + std::to_string(port));
    const std::string tunnel_url = server_->activeTunnelUrl();

    lan_url_ = QString::fromStdString(lan_url);
    ts_url_ = QString::fromStdString(ts_url);

    lbl_lan_url_->setText(lan_url.empty()
                              ? QStringLiteral("LAN: Not detected")
                              : QStringLiteral("LAN: %1").arg(QString::fromStdString(lan_url)));
    lbl_ts_status_->setText(ts_url.empty()
                                ? QStringLiteral("Tailscale: Not detected (install Tailscale for wireguard 100.x access)")
                                : QStringLiteral("Tailscale: %1").arg(QString::fromStdString(ts_url)));

    const bool tunnel_running = server_->isQuickTunnelRunning();
    btn_quick_tunnel_->setEnabled(running || tunnel_running);
    btn_quick_tunnel_->setText(tunnel_running ? QStringLiteral("Stop Tunnel") : QStringLiteral("Start Cloudflare Tunnel"));
    if (!tunnel_url.empty()) {
        lbl_tunnel_status_->setText(QString::fromStdString(tunnel_url));
    } else if (!tunnel_running) {
        lbl_tunnel_status_->setText(QStringLiteral("Idle"));
    }

    if (running) {
        const std::string uri = RemoteServer::buildPairingUri(lan_url, ts_url, tunnel_url, token);
        pairing_uri_ = QString::fromStdString(uri);
        qr_widget_->setText(uri);
        btn_copy_uri_->setEnabled(true);
    } else {
        pairing_uri_.clear();
        qr_widget_->setText("");
        btn_copy_uri_->setEnabled(false);
    }
}

}  // namespace monoflac
