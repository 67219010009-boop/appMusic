#include "ui/track_hover_card.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <utility>

#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QLinearGradient>
#include <QMetaObject>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointer>
#include <QRectF>
#include <QRunnable>
#include <QScreen>
#include <QSizePolicy>
#include <QThreadPool>
#include <QVBoxLayout>

#include "core/fs_utf8.hpp"
#include "ui/theme.hpp"

namespace monoflac {

namespace {
constexpr int kCoverSize = 112;
constexpr int kCoverRadius = theme::kRadiusMd;
constexpr int kCardWidth = 420;
constexpr int kShadowGutter = 6;
constexpr int kTotalWidth = kCardWidth + kShadowGutter * 2;

QFont makeUiFont(int pixel_size, QFont::Weight weight, bool monospace = false) {
    QFont f(monospace ? QStringLiteral("JetBrains Mono") : QStringLiteral("Inter"));
    if (monospace) f.setStyleHint(QFont::Monospace);
    f.setPixelSize(pixel_size);
    f.setWeight(weight);
    return f;
}

QString labelStyleQss(const char* hex_token, int pixel_size, int weight, bool monospace = false) {
    QString qss = QStringLiteral(
                      "background: transparent; border: none; color: %1; "
                      "font-size: %2px; font-weight: %3;")
                      .arg(QLatin1String(hex_token))
                      .arg(pixel_size)
                      .arg(weight);
    if (monospace) {
        qss += QStringLiteral(
            " font-family: \"JetBrains Mono\", \"Fira Code\", \"Cascadia Mono\", monospace;");
    }
    return qss;
}

QString elideTwoLines(const QString& text, const QFontMetrics& fm, int max_width) {
    if (fm.horizontalAdvance(text) <= max_width) return text;

    // Fit line 1 (prefer breaking on whitespace if available; hard-break unspaced strings)
    int cut = text.size();
    for (int i = 1; i <= text.size(); ++i) {
        if (fm.horizontalAdvance(text.left(i)) > max_width) {
            cut = std::max(1, i - 1);
            break;
        }
    }
    int space_pos = text.lastIndexOf(QLatin1Char(' '), cut);
    if (space_pos > cut / 3) {
        QString line1 = text.left(space_pos).trimmed();
        QString rest = text.mid(space_pos + 1).trimmed();
        return line1 + QLatin1Char('\n') + fm.elidedText(rest, Qt::ElideRight, max_width);
    }
    QString line1 = text.left(cut);
    QString rest = text.mid(cut);
    return line1 + QLatin1Char('\n') + fm.elidedText(rest, Qt::ElideRight, max_width);
}
}  // namespace

TrackHoverCard::TrackHoverCard(QWidget* parent)
    : QWidget(
          parent,
          Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus |
              Qt::WindowTransparentForInput),
      cover_cache_(64),
      async_state_(std::make_shared<AsyncState>()) {
    async_state_->target = this;
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFixedWidth(kTotalWidth);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(
        kShadowGutter + theme::kSpaceMd,
        kShadowGutter + theme::kSpaceMd,
        kShadowGutter + theme::kSpaceLg,
        kShadowGutter + theme::kSpaceMd);
    root->setSpacing(theme::kSpaceMd);

    cover_lbl_ = new QLabel(this);
    cover_lbl_->setFixedSize(kCoverSize, kCoverSize);
    cover_lbl_->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    root->addWidget(cover_lbl_, 0, Qt::AlignTop);

    auto* info_col = new QVBoxLayout();
    info_col->setContentsMargins(0, 0, 0, 0);
    info_col->setSpacing(theme::kSpaceXs);

    // Tier 1: Primary bold track title
    title_lbl_ = new QLabel(this);
    title_lbl_->setTextFormat(Qt::PlainText);
    title_lbl_->setFont(makeUiFont(14, QFont::Bold));
    title_lbl_->setStyleSheet(labelStyleQss(theme::kTextPrimary, 14, 700));
    info_col->addWidget(title_lbl_);

    // Tier 2: Secondary artist & album
    artist_lbl_ = new QLabel(this);
    artist_lbl_->setTextFormat(Qt::PlainText);
    artist_lbl_->setFont(makeUiFont(12, QFont::Medium));
    artist_lbl_->setStyleSheet(labelStyleQss(theme::kTextSecondary, 12, 500));
    info_col->addWidget(artist_lbl_);

    album_lbl_ = new QLabel(this);
    album_lbl_->setTextFormat(Qt::PlainText);
    album_lbl_->setFont(makeUiFont(11, QFont::Normal));
    album_lbl_->setStyleSheet(labelStyleQss(theme::kTextSecondary, 11, 400));
    info_col->addWidget(album_lbl_);

    info_col->addSpacing(2);
    auto* sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("hSep"));
    sep->setFrameShape(QFrame::NoFrame);
    sep->setFixedHeight(1);
    info_col->addWidget(sep);
    info_col->addSpacing(2);

    // Monospace #specBadge technical format pill styled by kSleekDarkQss (NO [HI-RES] text badge)
    format_lbl_ = new QLabel(this);
    format_lbl_->setObjectName(QStringLiteral("specBadge"));
    format_lbl_->setTextFormat(Qt::PlainText);
    format_lbl_->setFont(makeUiFont(11, QFont::DemiBold, true));
    format_lbl_->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    info_col->addWidget(format_lbl_, 0, Qt::AlignLeft);

    // Tier 3: Muted duration / channel / size & filename
    details_lbl_ = new QLabel(this);
    details_lbl_->setTextFormat(Qt::PlainText);
    details_lbl_->setFont(makeUiFont(11, QFont::Normal, true));
    details_lbl_->setStyleSheet(labelStyleQss(theme::kTextMuted, 11, 400, true));
    info_col->addWidget(details_lbl_);

    filename_lbl_ = new QLabel(this);
    filename_lbl_->setTextFormat(Qt::PlainText);
    filename_lbl_->setFont(makeUiFont(10, QFont::Normal, true));
    filename_lbl_->setStyleSheet(labelStyleQss(theme::kTextMuted, 10, 400, true));
    info_col->addWidget(filename_lbl_);

    info_col->addStretch(1);
    root->addLayout(info_col, 1);
}

TrackHoverCard::~TrackHoverCard() {
    async_state_->latest_request_id.store(0, std::memory_order_release);
    std::lock_guard<std::mutex> lock(async_state_->invoke_mutex);
    async_state_->target = nullptr;
}

QPixmap TrackHoverCard::makeRoundedCover(const QPixmap& src, int size, int radius, qreal dpr) {
    const int px = std::max(1, static_cast<int>(std::llround(size * dpr)));
    QPixmap scaled = src.scaled(px, px, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    int sx = (scaled.width() - px) / 2;
    int sy = (scaled.height() - px) / 2;
    QPixmap cropped = scaled.copy(sx, sy, px, px);
    cropped.setDevicePixelRatio(dpr);

    QPixmap out(px, px);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    QPainterPath clip;
    clip.addRoundedRect(QRectF(0.5, 0.5, size - 1.0, size - 1.0), radius, radius);
    p.setClipPath(clip);
    p.drawPixmap(0, 0, cropped);

    p.setClipping(false);
    QColor rim = theme::borderStrong();
    rim.setAlpha(190);
    p.setPen(QPen(rim, 1.0));
    p.drawPath(clip);
    return out;
}

QPixmap TrackHoverCard::makePlaceholderVinyl(int size, int radius, qreal dpr) {
    const int px = std::max(1, static_cast<int>(std::llround(size * dpr)));
    QPixmap out(px, px);
    out.setDevicePixelRatio(dpr);
    out.fill(Qt::transparent);

    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);

    QPainterPath card;
    card.addRoundedRect(QRectF(0.5, 0.5, size - 1.0, size - 1.0), radius, radius);
    QLinearGradient bg(0.0, 0.0, 0.0, static_cast<qreal>(size));
    bg.setColorAt(0.0, theme::bgElevated());
    bg.setColorAt(1.0, theme::bgBase());
    p.fillPath(card, bg);

    const QPointF center(size * 0.5, size * 0.5);

    // Outer matte vinyl platter
    QColor disc_rim = theme::borderStrong();
    disc_rim.setAlpha(185);
    p.setPen(QPen(disc_rim, 1.2));
    p.setBrush(theme::bgBase());
    p.drawEllipse(center, size * 0.37, size * 0.37);

    // Concentric micro-grooves
    QColor groove = theme::borderDefault();
    groove.setAlpha(140);
    p.setPen(QPen(groove, 0.9));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(center, size * 0.30, size * 0.30);
    p.drawEllipse(center, size * 0.23, size * 0.23);

    // Subtle accent halo & center ring
    QColor accent_glow = theme::accent();
    accent_glow.setAlpha(46);
    p.setPen(QPen(accent_glow, 2.0));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(center, size * 0.145, size * 0.145);

    QColor accent_ring = theme::accent();
    accent_ring.setAlpha(210);
    p.setPen(QPen(accent_ring, 1.35));
    p.setBrush(theme::accentSoft());
    p.drawEllipse(center, size * 0.135, size * 0.135);

    // Spindle hole
    p.setPen(QPen(theme::borderDefault(), 0.8));
    p.setBrush(theme::bgBase());
    p.drawEllipse(center, 3.2, 3.2);

    // Outer cover rim
    p.setPen(QPen(theme::borderDefault(), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(card);
    return out;
}

void TrackHoverCard::ensurePlaceholderForDpr(qreal dpr) {
    if (std::abs(placeholder_dpr_ - dpr) > 0.01) {
        placeholder_dpr_ = dpr;
        placeholder_pixmap_ = makePlaceholderVinyl(kCoverSize, kCoverRadius, dpr);
        cover_cache_.clear();
    }
}

void TrackHoverCard::requestCoverArt(const std::string& file_path, qreal dpr) {
    ensurePlaceholderForDpr(dpr);

    const uint64_t req_id = ++cover_request_id_;
    async_state_->latest_request_id.store(req_id, std::memory_order_release);

    const QString key = QString::fromStdString(file_path);
    if (QPixmap* cached = cover_cache_.object(key)) {
        cover_lbl_->setPixmap(*cached);
        return;
    }

    cover_lbl_->setPixmap(placeholder_pixmap_);
    if (file_path.empty()) {
        return;
    }

    QPointer<TrackHoverCard> self(this);
    auto state = async_state_;
    std::string path = file_path;

    QThreadPool::globalInstance()->start(QRunnable::create(
        [self, state, req_id, path = std::move(path), dpr]() mutable {
            if (state->latest_request_id.load(std::memory_order_acquire) != req_id) {
                return;
            }

            const auto bytes = extractCoverArtBytes(path);
            QImage img;
            if (!bytes.empty()) {
                QImage decoded;
                if (decoded.loadFromData(bytes.data(), static_cast<int>(bytes.size()))) {
                    const int max_dim = std::max(1, static_cast<int>(std::llround(kCoverSize * dpr * 2.0)));
                    if (decoded.width() > max_dim && decoded.height() > max_dim) {
                        decoded = decoded.scaled(
                            max_dim, max_dim, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                    }
                    img = std::move(decoded);
                }
            }

            std::lock_guard<std::mutex> lock(state->invoke_mutex);
            if (!state->target || state->latest_request_id.load(std::memory_order_acquire) == 0) {
                return;
            }

            QMetaObject::invokeMethod(
                state->target,
                [self, req_id, path = std::move(path), dpr, img = std::move(img)]() {
                    if (!self) return;

                    const bool dpr_matches = std::abs(self->placeholder_dpr_ - dpr) <= 0.01;
                    const bool should_display =
                        self->isVisible() && self->cover_request_id_ == req_id && self->last_path_ == path;
                    if (!dpr_matches && !should_display) {
                        return;
                    }

                    QPixmap result;
                    if (!img.isNull()) {
                        result = makeRoundedCover(QPixmap::fromImage(img), kCoverSize, kCoverRadius, dpr);
                    } else {
                        result = dpr_matches
                            ? self->placeholder_pixmap_
                            : makePlaceholderVinyl(kCoverSize, kCoverRadius, dpr);
                    }

                    if (dpr_matches) {
                        self->cover_cache_.insert(QString::fromStdString(path), new QPixmap(result));
                    }

                    if (should_display) {
                        self->cover_lbl_->setPixmap(result);
                    }
                },
                Qt::QueuedConnection);
        }));
}

void TrackHoverCard::populateTextFields(const TrackInfo& track) {
    const int text_max_w = kCardWidth - kCoverSize - theme::kSpaceMd - theme::kSpaceMd - theme::kSpaceLg;
    const int badge_text_max_w = std::max(60, text_max_w - 18);

    QString title = QString::fromStdString(track.title.empty() ? "Unknown Title" : track.title);
    QFontMetrics title_fm(title_lbl_->font());
    title_lbl_->setText(elideTwoLines(title, title_fm, text_max_w));

    QString artist = QString::fromStdString(track.artist.empty() ? "Unknown Artist" : track.artist);
    QFontMetrics artist_fm(artist_lbl_->font());
    artist_lbl_->setText(artist_fm.elidedText(artist, Qt::ElideRight, text_max_w));

    std::string album_str = track.album.empty() ? "Unknown Album" : track.album;
    if (!track.year.empty()) {
        album_str += " (" + track.year + ")";
    }
    QFontMetrics album_fm(album_lbl_->font());
    album_lbl_->setText(album_fm.elidedText(QString::fromStdString(album_str), Qt::ElideRight, text_max_w));

    // Clean technical format pill (NO [HI-RES] badge)
    std::string codec = track.codec;
    if (codec.empty()) {
        std::string ext = pathToUtf8(utf8Path(track.path).extension());
        if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
        for (char& c : ext) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        codec = ext.empty() ? "AUDIO" : ext;
    }
    std::string spec = track.formatSpec();
    auto toLowerCopy = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(),
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    const std::string codec_low = toLowerCopy(codec);
    const std::string spec_low = toLowerCopy(spec);
    std::string fmt_line;
    if (spec == codec || spec_low.find(codec_low) != std::string::npos ||
        (codec_low.find("atmos") != std::string::npos && spec_low.find("atmos") != std::string::npos)) {
        fmt_line = spec;
    } else {
        fmt_line = codec + " • " + spec;
    }
    QFontMetrics fmt_fm(format_lbl_->font());
    format_lbl_->setText(fmt_fm.elidedText(QString::fromStdString(fmt_line), Qt::ElideRight, badge_text_max_w));

    std::string dur_str = (track.duration > 0.0) ? formatSeconds(track.duration) : "--:--";
    std::string details = formatChannelLayout(track.channels)
        + " • " + dur_str
        + " • " + formatFileSize(track.file_size);
    QFontMetrics det_fm(details_lbl_->font());
    details_lbl_->setText(det_fm.elidedText(QString::fromStdString(details), Qt::ElideRight, text_max_w));

    std::string fname = pathToUtf8(utf8Path(track.path).filename());
    QFontMetrics fn_fm(filename_lbl_->font());
    filename_lbl_->setText(fn_fm.elidedText(QString::fromStdString(fname), Qt::ElideMiddle, text_max_w));
}

void TrackHoverCard::clampCurrentPosition() {
    const int margin = std::max(2, theme::kSpaceSm - kShadowGutter);
    if (QWidget* parent = parentWidget()) {
        const int pw = parent->width();
        const int ph = parent->height();
        QPoint clamped(
            std::clamp(last_local_pos_.x(), margin, std::max(margin, pw - width() - margin)),
            std::clamp(last_local_pos_.y(), margin, std::max(margin, ph - height() - margin)));
        if (clamped != last_local_pos_) {
            last_local_pos_ = clamped;
            move(parent->mapToGlobal(last_local_pos_));
        }
    } else if (QScreen* screen = QGuiApplication::screenAt(last_local_pos_)) {
        const QRect avail = screen->availableGeometry();
        QPoint clamped(
            std::clamp(last_local_pos_.x(), avail.left() + margin,
                       std::max(avail.left() + margin, avail.right() - width() - margin)),
            std::clamp(last_local_pos_.y(), avail.top() + margin,
                       std::max(avail.top() + margin, avail.bottom() - height() - margin)));
        if (clamped != last_local_pos_) {
            last_local_pos_ = clamped;
            move(last_local_pos_);
        }
    }
}

void TrackHoverCard::showForTrack(const TrackInfo& track, const QPoint& anchor_in_parent) {
    const qreal dpr = parentWidget() ? parentWidget()->devicePixelRatioF() : devicePixelRatioF();

    if (last_path_ != track.path || !isVisible()) {
        last_path_ = track.path;
        requestCoverArt(track.path, dpr);
        populateTextFields(track);
        adjustSize();
    }

    // Compute popup position cleanly inside parent window bounds (safe on Wayland/Hyprland + X11)
    const int margin = std::max(2, theme::kSpaceSm - kShadowGutter);
    QPoint local_pos(anchor_in_parent.x() + 18 - kShadowGutter,
                     anchor_in_parent.y() + 16 - kShadowGutter);
    if (QWidget* parent = parentWidget()) {
        const int pw = parent->width();
        const int ph = parent->height();
        if (local_pos.x() + width() > pw - margin) {
            local_pos.setX(anchor_in_parent.x() - width() - 16 + kShadowGutter);
        }
        if (local_pos.y() + height() > ph - margin) {
            local_pos.setY(anchor_in_parent.y() - height() - 12 + kShadowGutter);
        }
        local_pos.setX(std::clamp(local_pos.x(), margin, std::max(margin, pw - width() - margin)));
        local_pos.setY(std::clamp(local_pos.y(), margin, std::max(margin, ph - height() - margin)));
        last_local_pos_ = local_pos;
        move(parent->mapToGlobal(local_pos));
    } else {
        if (QScreen* screen = QGuiApplication::screenAt(anchor_in_parent)) {
            const QRect avail = screen->availableGeometry();
            if (local_pos.x() + width() > avail.right() - margin) {
                local_pos.setX(anchor_in_parent.x() - width() - 16 + kShadowGutter);
            }
            if (local_pos.y() + height() > avail.bottom() - margin) {
                local_pos.setY(anchor_in_parent.y() - height() - 12 + kShadowGutter);
            }
            local_pos.setX(std::clamp(local_pos.x(), avail.left() + margin,
                                      std::max(avail.left() + margin, avail.right() - width() - margin)));
            local_pos.setY(std::clamp(local_pos.y(), avail.top() + margin,
                                      std::max(avail.top() + margin, avail.bottom() - height() - margin)));
        }
        last_local_pos_ = local_pos;
        move(local_pos);
    }

    if (!isVisible()) {
        show();
    }
}

void TrackHoverCard::updateTrackMetadata(const TrackInfo& track) {
    if (!isVisible() || last_path_ != track.path) {
        return;
    }
    populateTextFields(track);
    adjustSize();
    clampCurrentPosition();
}

void TrackHoverCard::hideCard() {
    const uint64_t next = ++cover_request_id_;
    async_state_->latest_request_id.store(next, std::memory_order_release);
    if (isVisible()) {
        hide();
    }
}

void TrackHoverCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF card_rect(
        kShadowGutter + 0.5,
        kShadowGutter + 0.5,
        width() - kShadowGutter * 2.0 - 1.0,
        height() - kShadowGutter * 2.0 - 1.0);
    const qreal radius = static_cast<qreal>(theme::kRadiusLg);

    // Soft 3-pass rounded drop shadow within the 6px transparent shadow gutter
    p.setPen(Qt::NoPen);
    const struct ShadowPass {
        qreal left_right;
        qreal top;
        qreal bottom;
        int alpha;
    } passes[3] = {
        {4.5, 3.5, 5.5, 28},
        {2.5, 1.5, 3.5, 48},
        {1.0, 0.5, 1.5, 72},
    };
    for (const auto& pass : passes) {
        QColor shadow = theme::onAccent();
        shadow.setAlpha(pass.alpha);
        p.setBrush(shadow);
        const QRectF sr = card_rect.adjusted(-pass.left_right, -pass.top, pass.left_right, pass.bottom);
        p.drawRoundedRect(sr, radius + pass.left_right, radius + pass.left_right);
    }

    // Layered dark card surface (bgCard -> bgElevated)
    QPainterPath card_path;
    card_path.addRoundedRect(card_rect, radius, radius);

    QColor top_bg = theme::bgCard();
    top_bg.setAlpha(250);
    QColor bot_bg = theme::bgElevated();
    bot_bg.setAlpha(252);
    QLinearGradient bg(card_rect.topLeft(), card_rect.bottomLeft());
    bg.setColorAt(0.0, top_bg);
    bg.setColorAt(1.0, bot_bg);
    p.fillPath(card_path, bg);

    // Subtle top edge highlight
    QColor sheen = theme::textPrimary();
    sheen.setAlpha(18);
    p.setPen(QPen(sheen, 1.0));
    p.drawLine(QPointF(card_rect.left() + radius, card_rect.top() + 1.0),
               QPointF(card_rect.right() - radius, card_rect.top() + 1.0));

    // Crisp elevated card rim
    p.setPen(QPen(theme::borderStrong(), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(card_path);
}

}  // namespace monoflac
