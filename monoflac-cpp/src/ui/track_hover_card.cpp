#include "ui/track_hover_card.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>

#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>

namespace monoflac {

namespace {
constexpr int kCoverSize = 108;
constexpr int kCoverRadius = 6;
constexpr int kCardWidth = 404;

QFont makeUiFont(int pixel_size, bool bold, bool monospace = false) {
    QFont f(monospace ? QStringLiteral("monospace") : QStringLiteral("Inter"));
    if (monospace) f.setStyleHint(QFont::Monospace);
    f.setPixelSize(pixel_size);
    f.setBold(bold);
    return f;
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
      cover_cache_(64) {
    setAttribute(Qt::WA_ShowWithoutActivating, true);
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFixedWidth(kCardWidth);

    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(12, 12, 14, 12);
    root->setSpacing(12);

    cover_lbl_ = new QLabel(this);
    cover_lbl_->setFixedSize(kCoverSize, kCoverSize);
    cover_lbl_->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    root->addWidget(cover_lbl_, 0, Qt::AlignTop);

    auto* info_col = new QVBoxLayout();
    info_col->setContentsMargins(0, 0, 0, 0);
    info_col->setSpacing(3);

    title_lbl_ = new QLabel(this);
    title_lbl_->setTextFormat(Qt::PlainText);
    title_lbl_->setFont(makeUiFont(13, true));
    title_lbl_->setStyleSheet(QStringLiteral("background: transparent; color: #ffffff;"));
    info_col->addWidget(title_lbl_);

    artist_lbl_ = new QLabel(this);
    artist_lbl_->setTextFormat(Qt::PlainText);
    artist_lbl_->setFont(makeUiFont(12, false));
    artist_lbl_->setStyleSheet(QStringLiteral("background: transparent; color: #cfd8e8;"));
    info_col->addWidget(artist_lbl_);

    album_lbl_ = new QLabel(this);
    album_lbl_->setTextFormat(Qt::PlainText);
    album_lbl_->setFont(makeUiFont(11, false));
    album_lbl_->setStyleSheet(QStringLiteral("background: transparent; color: #8c97ad;"));
    info_col->addWidget(album_lbl_);

    info_col->addSpacing(3);
    auto* sep = new QFrame(this);
    sep->setFrameShape(QFrame::NoFrame);
    sep->setFixedHeight(1);
    sep->setStyleSheet(QStringLiteral("background-color: #2c3447; border: none;"));
    info_col->addWidget(sep);
    info_col->addSpacing(3);

    format_lbl_ = new QLabel(this);
    format_lbl_->setTextFormat(Qt::PlainText);
    format_lbl_->setFont(makeUiFont(11, true, true));
    format_lbl_->setStyleSheet(QStringLiteral("background: transparent; color: #dce4f2;"));
    info_col->addWidget(format_lbl_);

    details_lbl_ = new QLabel(this);
    details_lbl_->setTextFormat(Qt::PlainText);
    details_lbl_->setFont(makeUiFont(11, false, true));
    details_lbl_->setStyleSheet(QStringLiteral("background: transparent; color: #9ea9bf;"));
    info_col->addWidget(details_lbl_);

    filename_lbl_ = new QLabel(this);
    filename_lbl_->setTextFormat(Qt::PlainText);
    filename_lbl_->setFont(makeUiFont(10, false, true));
    filename_lbl_->setStyleSheet(QStringLiteral("background: transparent; color: #717b91;"));
    info_col->addWidget(filename_lbl_);

    info_col->addStretch(1);
    root->addLayout(info_col, 1);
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
    p.setPen(QPen(QColor(95, 108, 138, 165), 1.0));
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
    QLinearGradient bg(0, 0, 0, size);
    bg.setColorAt(0.0, QColor("#1b202c"));
    bg.setColorAt(1.0, QColor("#0d0f15"));
    p.fillPath(card, bg);

    QPointF center(size / 2.0, size / 2.0);
    p.setPen(QPen(QColor(72, 82, 104, 150), 1.2));
    p.setBrush(QColor("#11141c"));
    p.drawEllipse(center, size * 0.36, size * 0.36);

    p.setPen(QPen(QColor(55, 63, 82, 120), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(center, size * 0.28, size * 0.28);
    p.drawEllipse(center, size * 0.20, size * 0.20);

    p.setPen(QPen(QColor(180, 194, 218, 180), 1.0));
    p.setBrush(QColor("#232938"));
    p.drawEllipse(center, size * 0.11, size * 0.11);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#0a0c11"));
    p.drawEllipse(center, 3.0, 3.0);

    p.setPen(QPen(QColor(68, 78, 100, 150), 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(card);
    return out;
}

QPixmap TrackHoverCard::loadOrBuildCoverPixmap(const std::string& file_path, qreal dpr) {
    if (std::abs(placeholder_dpr_ - dpr) > 0.01) {
        placeholder_dpr_ = dpr;
        placeholder_pixmap_ = makePlaceholderVinyl(kCoverSize, kCoverRadius, dpr);
        cover_cache_.clear();
    }

    QString key = QString::fromStdString(file_path);
    if (QPixmap* cached = cover_cache_.object(key)) {
        return *cached;
    }

    auto bytes = extractCoverArtBytes(file_path);
    QPixmap result = placeholder_pixmap_;
    if (!bytes.empty()) {
        QImage img;
        if (img.loadFromData(bytes.data(), static_cast<int>(bytes.size()))) {
            result = makeRoundedCover(QPixmap::fromImage(img), kCoverSize, kCoverRadius, dpr);
        }
    }

    cover_cache_.insert(key, new QPixmap(result));
    return result;
}

void TrackHoverCard::showForTrack(const TrackInfo& track, const QPoint& anchor_in_parent) {
    const int text_max_w = kCardWidth - kCoverSize - 42;
    const qreal dpr = parentWidget() ? parentWidget()->devicePixelRatioF() : devicePixelRatioF();

    if (last_path_ != track.path || !isVisible()) {
        last_path_ = track.path;
        cover_lbl_->setPixmap(loadOrBuildCoverPixmap(track.path, dpr));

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

        // Clean technical format line (NO [HI-RES] badge)
        std::string codec = track.codec;
        if (codec.empty()) {
            std::string ext = std::filesystem::path(track.path).extension().string();
            if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
            for (char& c : ext) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            codec = ext.empty() ? "AUDIO" : ext;
        }
        std::string spec = track.formatSpec();
        std::string fmt_line = (spec == codec) ? codec : (codec + " • " + spec);
        QFontMetrics fmt_fm(format_lbl_->font());
        format_lbl_->setText(fmt_fm.elidedText(QString::fromStdString(fmt_line), Qt::ElideRight, text_max_w));

        std::string dur_str = (track.duration > 0.0) ? formatSeconds(track.duration) : "--:--";
        std::string details = formatChannelLayout(track.channels)
            + " • " + dur_str
            + " • " + formatFileSize(track.file_size);
        details_lbl_->setText(QString::fromStdString(details));

        std::string fname = std::filesystem::path(track.path).filename().string();
        QFontMetrics fn_fm(filename_lbl_->font());
        filename_lbl_->setText(fn_fm.elidedText(QString::fromStdString(fname), Qt::ElideMiddle, text_max_w));

        adjustSize();
    }

    // Compute popup position cleanly inside parent window bounds (100% safe on Wayland/Hyprland + X11)
    QPoint local_pos(anchor_in_parent.x() + 18, anchor_in_parent.y() + 16);
    if (QWidget* parent = parentWidget()) {
        const int pw = parent->width();
        const int ph = parent->height();
        if (local_pos.x() + width() > pw - 8) {
            local_pos.setX(std::max(8, anchor_in_parent.x() - width() - 16));
        }
        if (local_pos.y() + height() > ph - 8) {
            local_pos.setY(std::max(8, anchor_in_parent.y() - height() - 12));
        }
        move(parent->mapToGlobal(local_pos));
    } else {
        move(local_pos);
    }

    if (!isVisible()) {
        show();
    }
}

void TrackHoverCard::hideCard() {
    if (isVisible()) {
        hide();
    }
}

void TrackHoverCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QRectF r(0.5, 0.5, width() - 1.0, height() - 1.0);
    QPainterPath path;
    path.addRoundedRect(r, 8.0, 8.0);

    QLinearGradient bg(0, 0, 0, height());
    bg.setColorAt(0.0, QColor(28, 33, 44, 248));
    bg.setColorAt(0.5, QColor(18, 21, 29, 248));
    bg.setColorAt(1.0, QColor(13, 15, 21, 250));
    p.fillPath(path, bg);

    p.setPen(QPen(QColor(115, 130, 164, 90), 1.0));
    p.drawLine(QPointF(10, 1.5), QPointF(width() - 10, 1.5));

    p.setPen(QPen(QColor(64, 74, 98, 220), 1.0));
    p.drawPath(path);
}

}  // namespace monoflac
