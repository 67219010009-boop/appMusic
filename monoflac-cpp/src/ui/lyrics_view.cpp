#include "ui/lyrics_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <unordered_map>

#include <QColor>
#include <QElapsedTimer>
#include <QFont>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QImage>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QResizeEvent>
#include <QStyle>
#include <QTextLayout>
#include <QTextOption>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "ui/icons.hpp"
#include "ui/theme.hpp"

namespace monoflac {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kInterludeMinGapSec = 3.5;

void repolishWidget(QWidget* w) {
    if (!w || !w->style()) return;
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

// Fast 3-pass separable 5-tap box blur on a small RGB image to produce an Apple Music ambient backdrop.
QPixmap buildAmbientBackdrop(const QImage& cover) {
    if (cover.isNull()) return {};

    constexpr int kSmall = 48;
    QImage img = cover.scaled(kSmall, kSmall, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                     .convertToFormat(QImage::Format_RGB32);
    const int w = img.width();
    const int h = img.height();
    std::vector<uint32_t> tmp(static_cast<size_t>(w * h), 0);

    auto blurPass = [&](bool horizontal) {
        const QRgb* src = reinterpret_cast<const QRgb*>(img.constBits());
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                int r = 0, g = 0, b = 0, count = 0;
                for (int k = -2; k <= 2; ++k) {
                    int nx = horizontal ? std::clamp(x + k, 0, w - 1) : x;
                    int ny = horizontal ? y : std::clamp(y + k, 0, h - 1);
                    QRgb px = src[ny * w + nx];
                    r += qRed(px);
                    g += qGreen(px);
                    b += qBlue(px);
                    ++count;
                }
                tmp[static_cast<size_t>(y * w + x)] = qRgb(r / count, g / count, b / count);
            }
        }
        QRgb* dst = reinterpret_cast<QRgb*>(img.bits());
        for (int i = 0; i < w * h; ++i) dst[i] = tmp[static_cast<size_t>(i)];
    };

    for (int pass = 0; pass < 3; ++pass) {
        blurPass(true);
        blurPass(false);
    }

    // Dark studio contrast floor: mix 0.38 cover + 0.62 #0C0E14
    const QColor base = theme::bgBase();
    const double br = base.red();
    const double bg = base.green();
    const double bb = base.blue();

    for (int y = 0; y < h; ++y) {
        // Gentle vertical darkening near top/bottom edges
        const double vy = static_cast<double>(y) / std::max(1, h - 1);
        const double edge_dim = 1.0 - 0.25 * std::pow(2.0 * vy - 1.0, 2.0);
        const double cover_mix = 0.38 * edge_dim;
        const double base_mix = 1.0 - cover_mix;

        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        for (int x = 0; x < w; ++x) {
            QRgb px = row[x];
            int nr = std::clamp(static_cast<int>(std::llround(qRed(px) * cover_mix + br * base_mix)), 0, 255);
            int ng = std::clamp(static_cast<int>(std::llround(qGreen(px) * cover_mix + bg * base_mix)), 0, 255);
            int nb = std::clamp(static_cast<int>(std::llround(qBlue(px) * cover_mix + bb * base_mix)), 0, 255);
            row[x] = qRgb(nr, ng, nb);
        }
    }

    QImage smooth = img.scaled(256, 256, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return QPixmap::fromImage(smooth);
}

QColor backdropBaseColor(const QPixmap& backdrop) {
    if (backdrop.isNull()) return theme::bgBase();
    QImage sample = backdrop.toImage().scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QColor c = sample.pixelColor(0, 0);
    // Keep top/bottom fade dark enough for crisp edge disappearance
    return QColor(
        std::min(c.red(), 28),
        std::min(c.green(), 32),
        std::min(c.blue(), 42),
        255);
}

struct VisualSpan {
    int row = 0;
    double x = 0.0;
    double width = 0.0;
    QString text;
    double start_sec = 0.0;
    double end_sec = 0.0;
};

struct VisualRow {
    double y_offset = 0.0;
    double width = 0.0;
    double height = 0.0;
    QString text;
};

struct LaidOutBlock {
    int line_index = -1;
    bool right_aligned = false;
    bool has_word_timing = false;
    bool has_romaji_word_timing = false;
    double start_sec = 0.0;
    double end_sec = 0.0;
    double y_top = 0.0;
    double height = 0.0;

    std::vector<VisualRow> primary_rows;
    std::vector<VisualSpan> primary_spans;

    std::vector<VisualRow> romaji_rows;
    std::vector<VisualSpan> romaji_spans;

    std::vector<VisualRow> th_rows;
    std::vector<VisualRow> en_rows;

    double primary_top = 0.0;
    double romaji_top = 0.0;
    double th_top = 0.0;
    double en_top = 0.0;
};

struct InterludeSlot {
    double start_sec = 0.0;
    double end_sec = 0.0;
    double y_center = 0.0;
    bool right_aligned = false;
};

void layoutPlainRows(
    const QString& text,
    const QFont& font,
    double max_width,
    std::vector<VisualRow>& out_rows,
    double& out_total_height) {
    out_rows.clear();
    out_total_height = 0.0;
    if (text.isEmpty()) return;

    QFontMetricsF fm(font);
    const double line_h = fm.height();
    QTextOption opt;
    opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);

    QTextLayout tl(text, font);
    tl.setTextOption(opt);
    tl.beginLayout();
    double y = 0.0;
    while (true) {
        QTextLine line = tl.createLine();
        if (!line.isValid()) break;
        line.setLineWidth(std::max(40.0, max_width));
        const int start = line.textStart();
        const int len = line.textLength();
        QString seg = text.mid(start, len);
        while (!seg.isEmpty() && seg.endsWith(QLatin1Char(' '))) seg.chop(1);
        const double w = fm.horizontalAdvance(seg);
        out_rows.push_back(VisualRow{y, w, line_h, seg});
        y += line_h * 1.12;
    }
    tl.endLayout();

    if (!out_rows.empty()) {
        out_total_height = out_rows.back().y_offset + line_h;
    }
}

// Wraps timed word/syllable spans cleanly, splitting long CJK spans character-by-character if needed.
void layoutWordSpans(
    const std::vector<LyricWord>& words,
    const QFont& font,
    double max_width,
    std::vector<VisualRow>& out_rows,
    std::vector<VisualSpan>& out_spans,
    double& out_total_height) {
    out_rows.clear();
    out_spans.clear();
    out_total_height = 0.0;
    if (words.empty()) return;

    QFontMetricsF fm(font);
    const double line_h = fm.height();
    const double row_step = line_h * 1.16;
    const double safe_w = std::max(40.0, max_width);

    int cur_row = 0;
    double cur_x = 0.0;
    out_rows.push_back(VisualRow{0.0, 0.0, line_h, QString()});

    auto startNewRow = [&]() {
        // Trim trailing space width from previous row
        if (!out_rows.empty()) {
            out_rows.back().width = cur_x;
        }
        ++cur_row;
        cur_x = 0.0;
        out_rows.push_back(VisualRow{cur_row * row_step, 0.0, line_h, QString()});
    };

    for (const auto& w : words) {
        const QString wtext = QString::fromStdString(w.text);
        if (wtext.isEmpty()) continue;

        const double span_w = fm.horizontalAdvance(wtext);
        const double dur = std::max(0.01, w.end_sec - w.start_sec);

        if (cur_x > 0.0 && cur_x + span_w <= safe_w) {
            out_spans.push_back(VisualSpan{cur_row, cur_x, span_w, wtext, w.start_sec, w.end_sec});
            out_rows.back().text += wtext;
            cur_x += span_w;
            out_rows.back().width = cur_x;
            continue;
        }

        if (span_w <= safe_w) {
            if (cur_x > 0.0) {
                startNewRow();
            }
            QString trimmed = wtext;
            if (cur_x == 0.0) {
                while (!trimmed.isEmpty() && trimmed.startsWith(QLatin1Char(' '))) trimmed.remove(0, 1);
            }
            const double tw = fm.horizontalAdvance(trimmed);
            out_spans.push_back(VisualSpan{cur_row, cur_x, tw, trimmed, w.start_sec, w.end_sec});
            out_rows.back().text += trimmed;
            cur_x += tw;
            out_rows.back().width = cur_x;
            continue;
        }

        // Span itself exceeds max_width: break character-by-character preserving interpolated sub-timings
        const int total_chars = wtext.size();
        int chunk_start = 0;
        while (chunk_start < total_chars) {
            if (cur_x == 0.0 && wtext[chunk_start] == QLatin1Char(' ')) {
                ++chunk_start;
                continue;
            }
            int chunk_end = chunk_start;
            double chunk_w = 0.0;
            while (chunk_end < total_chars) {
                QChar ch = wtext[chunk_end];
                // Keep UTF-16 surrogate pair together
                int step = 1;
                if (ch.isHighSurrogate() && chunk_end + 1 < total_chars && wtext[chunk_end + 1].isLowSurrogate()) {
                    step = 2;
                }
                const double cw = fm.horizontalAdvance(wtext.mid(chunk_start, (chunk_end + step) - chunk_start));
                if (cur_x + cw > safe_w && (chunk_end > chunk_start || cur_x > 0.0)) {
                    break;
                }
                chunk_w = cw;
                chunk_end += step;
            }

            if (chunk_end == chunk_start) {
                startNewRow();
                continue;
            }

            QString seg = wtext.mid(chunk_start, chunk_end - chunk_start);
            const double t0 = w.start_sec + dur * (static_cast<double>(chunk_start) / total_chars);
            const double t1 = w.start_sec + dur * (static_cast<double>(chunk_end) / total_chars);
            out_spans.push_back(VisualSpan{cur_row, cur_x, chunk_w, seg, t0, t1});
            out_rows.back().text += seg;
            cur_x += chunk_w;
            out_rows.back().width = cur_x;

            chunk_start = chunk_end;
            if (chunk_start < total_chars) {
                startNewRow();
            }
        }
    }

    // Remove trailing empty row if any
    while (!out_rows.empty() && out_rows.back().text.isEmpty()) {
        out_rows.pop_back();
    }
    if (!out_rows.empty()) {
        out_total_height = out_rows.back().y_offset + line_h;
    }
}

double computeLongSyllableBloom(
    double display_time,
    double start_sec,
    double end_sec,
    bool enable_float,
    const QString& text) {
    if (!enable_float || text.trimmed().isEmpty()) return 0.0;
    const double dur = std::max(0.06, end_sec - start_sec);
    if (dur <= 0.70) return 0.0;
    const double p = std::clamp((display_time - start_sec) / dur, 0.0, 1.0);
    if (p <= 0.0) return 0.0;

    const double t = std::clamp((dur - 0.70) / (1.45 - 0.70), 0.0, 1.0);
    const double emphasis = t * t * (3.0 - 2.0 * t);
    if (p < 1.0) {
        return emphasis * std::pow(std::sin(p * kPi), 0.75);
    }
    const double after = std::clamp(1.0 - (display_time - end_sec) / 0.35, 0.0, 1.0);
    return emphasis * 0.45 * after * after;
}

struct CachedBloom {
    QPixmap pixmap;
    double pad = 0.0;
    double ascent = 0.0;
    double descent = 0.0;
    qreal dpr = 1.0;
};

// Renders a single lyric span into a HiDPI premultiplied white Gaussian-like blurred halo.
// Called at most once per held syllable (cached inside AppleLyricsCanvas).
CachedBloom buildBlurredSpanBloom(
    const QString& text,
    const QFont& font,
    double width,
    double ascent,
    double descent,
    qreal dpr) {
    CachedBloom out;
    constexpr double kPad = 12.0;
    out.pad = kPad;
    out.ascent = ascent;
    out.descent = descent;
    out.dpr = std::max<qreal>(1.0, dpr);

    const int pw = std::max(1, static_cast<int>(std::ceil((std::max(1.0, width) + kPad * 2.0) * out.dpr)));
    const int ph = std::max(1, static_cast<int>(std::ceil((std::max(1.0, ascent + descent) + kPad * 2.0) * out.dpr)));
    QImage img(pw, ph, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(out.dpr);
    img.fill(Qt::transparent);

    {
        QPainter tp(&img);
        tp.setRenderHint(QPainter::Antialiasing, true);
        tp.setRenderHint(QPainter::TextAntialiasing, true);
        tp.setFont(font);
        tp.setPen(Qt::white);
        tp.drawText(QPointF(kPad, kPad + ascent), text);
    }

    // 3-pass separable box blur on alpha channel (O(W*H), premultiplied pure white RGB=A).
    const int w = img.width();
    const int h = img.height();
    const int r = std::clamp(static_cast<int>(std::llround(3.0 * out.dpr)), 2, 10);
    std::vector<uint8_t> a0(static_cast<size_t>(w * h), 0);
    std::vector<uint8_t> a1(static_cast<size_t>(w * h), 0);

    for (int y = 0; y < h; ++y) {
        const QRgb* row = reinterpret_cast<const QRgb*>(img.constScanLine(y));
        const size_t base = static_cast<size_t>(y * w);
        for (int x = 0; x < w; ++x) {
            a0[base + static_cast<size_t>(x)] = static_cast<uint8_t>(qAlpha(row[x]));
        }
    }

    const int div = r * 2 + 1;
    auto blurPass = [&](const std::vector<uint8_t>& src, std::vector<uint8_t>& dst, bool horizontal) {
        if (horizontal) {
            for (int y = 0; y < h; ++y) {
                const size_t row_off = static_cast<size_t>(y * w);
                int sum = 0;
                for (int k = -r; k <= r; ++k) {
                    int cx = std::clamp(k, 0, w - 1);
                    sum += src[row_off + static_cast<size_t>(cx)];
                }
                for (int x = 0; x < w; ++x) {
                    dst[row_off + static_cast<size_t>(x)] = static_cast<uint8_t>(sum / div);
                    int x_sub = std::clamp(x - r, 0, w - 1);
                    int x_add = std::clamp(x + r + 1, 0, w - 1);
                    sum += static_cast<int>(src[row_off + static_cast<size_t>(x_add)]) -
                           static_cast<int>(src[row_off + static_cast<size_t>(x_sub)]);
                }
            }
        } else {
            for (int x = 0; x < w; ++x) {
                int sum = 0;
                for (int k = -r; k <= r; ++k) {
                    int cy = std::clamp(k, 0, h - 1);
                    sum += src[static_cast<size_t>(cy * w + x)];
                }
                for (int y = 0; y < h; ++y) {
                    dst[static_cast<size_t>(y * w + x)] = static_cast<uint8_t>(sum / div);
                    int y_sub = std::clamp(y - r, 0, h - 1);
                    int y_add = std::clamp(y + r + 1, 0, h - 1);
                    sum += static_cast<int>(src[static_cast<size_t>(y_add * w + x)]) -
                           static_cast<int>(src[static_cast<size_t>(y_sub * w + x)]);
                }
            }
        }
    };

    for (int pass = 0; pass < 3; ++pass) {
        blurPass(a0, a1, true);
        blurPass(a1, a0, false);
    }

    for (int y = 0; y < h; ++y) {
        QRgb* row = reinterpret_cast<QRgb*>(img.scanLine(y));
        const size_t base = static_cast<size_t>(y * w);
        for (int x = 0; x < w; ++x) {
            const uint32_t a = a0[base + static_cast<size_t>(x)];
            row[x] = (a << 24) | (a << 16) | (a << 8) | a;
        }
    }

    out.pixmap = QPixmap::fromImage(img);
    out.pixmap.setDevicePixelRatio(out.dpr);
    return out;
}

void drawFeatheredSpan(
    QPainter* painter,
    const QFont& font,
    const VisualSpan& span,
    double base_x,
    double baseline_y,
    double display_time,
    const QColor& unsung_color,
    const QColor& sung_color,
    double block_opacity,
    bool enable_float,
    const CachedBloom* cached_bloom = nullptr) {
    const double dur = std::max(0.06, span.end_sec - span.start_sec);
    const double p = std::clamp((display_time - span.start_sec) / dur, 0.0, 1.0);
    const double bloom = computeLongSyllableBloom(display_time, span.start_sec, span.end_sec, enable_float, span.text);
    const double dy = enable_float
        ? (((p > 0.0 && p < 1.0) ? (-2.0 * std::sin(p * kPi)) : (p >= 1.0 ? -0.8 : 0.0)) - 2.6 * bloom)
        : 0.0;

    painter->save();
    painter->setFont(font);
    if (std::abs(dy) > 0.01) {
        painter->translate(0.0, dy);
    }
    if (bloom > 0.02) {
        const double text_h = (font.pixelSize() > 0)
            ? static_cast<double>(font.pixelSize())
            : (std::max(12.0, font.pointSizeF()) * 1.333);
        const double pivot_x = base_x + span.x + span.width * 0.5;
        const double pivot_y = baseline_y - text_h * 0.35;
        const double scale = 1.0 + 0.065 * bloom;
        painter->translate(pivot_x, pivot_y);
        painter->scale(scale, scale);
        painter->translate(-pivot_x, -pivot_y);
    }

    const QPointF pt(base_x + span.x, baseline_y);

    if (p <= 0.0) {
        QColor c = unsung_color;
        c.setAlphaF(c.alphaF() * block_opacity);
        painter->setPen(c);
        painter->drawText(pt, span.text);
        painter->restore();
        return;
    }

    const bool draw_bloom = (bloom > 0.02 && block_opacity > 0.25 &&
                             cached_bloom != nullptr && !cached_bloom->pixmap.isNull());

    if (p >= 1.0) {
        if (draw_bloom) {
            painter->save();
            painter->setOpacity(std::clamp(0.85 * bloom * block_opacity, 0.0, 1.0));
            painter->drawPixmap(
                QPointF(base_x + span.x - cached_bloom->pad, baseline_y - cached_bloom->ascent - cached_bloom->pad),
                cached_bloom->pixmap);
            painter->restore();
        }
        QColor c = sung_color;
        c.setAlphaF(c.alphaF() * block_opacity);
        painter->setPen(c);
        painter->drawText(pt, span.text);
        painter->restore();
        return;
    }

    // Smooth feathered horizontal sweep (0 < p < 1)
    const double fill_x = base_x + span.x + span.width * p;

    QColor c_sung = sung_color;
    c_sung.setAlphaF(c_sung.alphaF() * block_opacity);
    QColor c_unsung = unsung_color;
    c_unsung.setAlphaF(c_unsung.alphaF() * block_opacity);

    if (draw_bloom) {
        const double bx = base_x + span.x - cached_bloom->pad;
        const double by = baseline_y - cached_bloom->ascent - cached_bloom->pad;
        const double bw = (fill_x - (base_x + span.x)) + cached_bloom->pad + 6.0;
        const double bh = cached_bloom->ascent + cached_bloom->descent + cached_bloom->pad * 2.0;
        painter->save();
        painter->setClipRect(QRectF(bx, by, std::max(0.0, bw), bh));
        painter->setOpacity(std::clamp(0.85 * bloom * block_opacity, 0.0, 1.0));
        painter->drawPixmap(QPointF(bx, by), cached_bloom->pixmap);
        painter->restore();
    }

    QLinearGradient grad(fill_x - 10.0, 0.0, fill_x + 4.0, 0.0);
    grad.setSpread(QGradient::PadSpread);
    grad.setColorAt(0.0, c_sung);
    grad.setColorAt(1.0, c_unsung);
    painter->setPen(QPen(QBrush(grad), 1.0));
    painter->drawText(pt, span.text);

    painter->restore();
}

}  // namespace

// ============================================================================
// LyricsBodyWidget — Paints shared ambient blurred album-art backdrop
// ============================================================================
class LyricsBodyWidget final : public QWidget {
public:
    explicit LyricsBodyWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_OpaquePaintEvent, false);
    }

    void setBackdrop(const QPixmap& pm) {
        backdrop_ = pm;
        fade_color_ = backdropBaseColor(pm);
        rebuildScaledBackdrop();
        update();
    }

    const QPixmap& backdrop() const { return backdrop_; }
    QColor fadeColor() const { return fade_color_; }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        rebuildScaledBackdrop();
    }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        if (!scaled_backdrop_.isNull()) {
            p.drawPixmap(0, 0, scaled_backdrop_);
        } else {
            p.fillRect(rect(), theme::bgBase());
        }

        // Subtle left seam when shown as docked side panel
        if (draw_left_border_) {
            p.fillRect(QRect(0, 0, 1, height()), theme::borderSubtle());
        }
    }

public:
    bool draw_left_border_ = true;

private:
    void rebuildScaledBackdrop() {
        if (backdrop_.isNull() || width() <= 0 || height() <= 0) {
            scaled_backdrop_ = {};
            return;
        }
        const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
        const int pw = std::max(1, static_cast<int>(std::llround(width() * dpr)));
        const int ph = std::max(1, static_cast<int>(std::llround(height() * dpr)));
        QPixmap canvas(pw, ph);
        canvas.setDevicePixelRatio(dpr);
        canvas.fill(theme::bgBase());

        QPainter bp(&canvas);
        bp.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QSize src_sz = backdrop_.size();
        const qreal sx = static_cast<qreal>(width()) / std::max(1, src_sz.width());
        const qreal sy = static_cast<qreal>(height()) / std::max(1, src_sz.height());
        const qreal scale = std::max(sx, sy);
        const qreal dw = src_sz.width() * scale;
        const qreal dh = src_sz.height() * scale;
        const QRectF dst((width() - dw) * 0.5, (height() - dh) * 0.5, dw, dh);
        bp.drawPixmap(dst, backdrop_, QRectF(backdrop_.rect()));
        bp.end();

        scaled_backdrop_ = std::move(canvas);
    }

    QPixmap backdrop_;
    QPixmap scaled_backdrop_;
    QColor fade_color_ = theme::bgBase();
};

// ============================================================================
// ImmersiveArtWidget — Left column in expanded Apple Music mode
// ============================================================================
class ImmersiveArtWidget final : public QWidget {
public:
    explicit ImmersiveArtWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setAttribute(Qt::WA_TranslucentBackground, true);
    }

    void setTrackInfo(const QString& title, const QString& artist,
                      const QString& album, const QImage& cover) {
        title_ = title;
        artist_ = artist;
        album_ = album;
        cover_ = cover;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const int pad = 24;
        const int art_size = std::clamp(std::min(width() - pad * 2, height() - 180), 140, 220);

        QFont title_font = font();
        title_font.setPixelSize(18);
        title_font.setBold(true);
        QFontMetricsF tfm(title_font);

        QFont artist_font = font();
        artist_font.setPixelSize(13);
        artist_font.setWeight(QFont::Medium);
        QFontMetricsF afm(artist_font);

        QFont album_font = font();
        album_font.setPixelSize(11);
        QFontMetricsF lfm(album_font);

        const int text_w = std::max(120, width() - 40);
        const QString disp_title = title_.isEmpty() ? QStringLiteral("MonoFLAC") : title_;
        const QRectF tbox = tfm.boundingRect(QRectF(0, 0, text_w, 120), Qt::AlignHCenter | Qt::TextWordWrap, disp_title);
        const QRectF abox = artist_.isEmpty() ? QRectF()
            : afm.boundingRect(QRectF(0, 0, text_w, 60), Qt::AlignHCenter | Qt::TextWordWrap, artist_);
        const QRectF lbox = album_.isEmpty() ? QRectF()
            : lfm.boundingRect(QRectF(0, 0, text_w, 60), Qt::AlignHCenter | Qt::TextWordWrap, album_);

        const double total_h = art_size + 22.0 + tbox.height()
            + (abox.isNull() ? 0.0 : (6.0 + abox.height()))
            + (lbox.isNull() ? 0.0 : (4.0 + lbox.height()));

        double y = std::max(24.0, (height() - total_h) * 0.5);
        const double art_x = (width() - art_size) * 0.5;
        const QRectF art_rect(art_x, y, art_size, art_size);
        constexpr qreal kRadius = 14.0;

        // Soft layered drop shadow behind album cover
        for (int s = 3; s >= 1; --s) {
            QColor shadow(0, 0, 0, 26 + (4 - s) * 14);
            QPainterPath sp;
            sp.addRoundedRect(art_rect.adjusted(-s * 2.5, s * 2.5, s * 2.5, s * 4.5), kRadius + s * 1.5, kRadius + s * 1.5);
            p.fillPath(sp, shadow);
        }

        // Clipped rounded album art (or studio vinyl placeholder)
        QPainterPath clip;
        clip.addRoundedRect(art_rect, kRadius, kRadius);
        p.save();
        p.setClipPath(clip);
        if (!cover_.isNull()) {
            const qreal sx = art_rect.width() / std::max(1, cover_.width());
            const qreal sy = art_rect.height() / std::max(1, cover_.height());
            const qreal sc = std::max(sx, sy);
            const qreal dw = cover_.width() * sc;
            const qreal dh = cover_.height() * sc;
            QRectF src_dst(art_rect.center().x() - dw * 0.5, art_rect.center().y() - dh * 0.5, dw, dh);
            p.drawImage(src_dst, cover_);
        } else {
            p.fillRect(art_rect, theme::bgElevated());
            const double icon_s = art_size * 0.34;
            QRectF ir(art_rect.center().x() - icon_s * 0.5, art_rect.center().y() - icon_s * 0.5, icon_s, icon_s);
            icons::paint(&p, ir, IconId::MusicNote, theme::textDisabled());
        }
        p.restore();

        // Crisp subtle rim highlight
        p.setPen(QPen(QColor(255, 255, 255, 28), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawPath(clip);

        y += art_size + 22.0;

        // Track title
        p.setFont(title_font);
        p.setPen(QColor(248, 250, 252));
        QRectF trect((width() - text_w) * 0.5, y, text_w, tbox.height() + 4.0);
        p.drawText(trect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, disp_title);
        y += tbox.height() + 6.0;

        // Artist
        if (!artist_.isEmpty()) {
            p.setFont(artist_font);
            p.setPen(QColor(203, 213, 225));
            QRectF arect((width() - text_w) * 0.5, y, text_w, abox.height() + 4.0);
            p.drawText(arect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, artist_);
            y += abox.height() + 4.0;
        }

        // Album
        if (!album_.isEmpty()) {
            p.setFont(album_font);
            p.setPen(QColor(148, 163, 184));
            QRectF lrect((width() - text_w) * 0.5, y, text_w, lbox.height() + 4.0);
            p.drawText(lrect, Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, album_);
        }
    }

private:
    QString title_;
    QString artist_;
    QString album_;
    QImage cover_;
};

// ============================================================================
// AppleLyricsCanvas — 60 FPS Syllable Karaoke, Spring Scroll & Interlude Dots
// ============================================================================
class AppleLyricsCanvas final : public QWidget {
public:
    std::function<void(double)> on_line_clicked;

    explicit AppleLyricsCanvas(LyricsBodyWidget* body, QWidget* parent = nullptr)
        : QWidget(parent), body_(body) {
        setAttribute(Qt::WA_TranslucentBackground, true);
        setMouseTracking(true);

        anim_timer_.setInterval(16);
        anim_timer_.setTimerType(Qt::PreciseTimer);
        connect(&anim_timer_, &QTimer::timeout, this, &AppleLyricsCanvas::onFrame);
        clock_elapsed_.start();
        frame_elapsed_.start();
    }

    void setLyrics(const std::vector<LyricLine>& lines) {
        lines_ = lines;
        synced_ = !lines_.empty() && std::any_of(lines_.begin(), lines_.end(),
            [](const LyricLine& l) { return l.time_sec >= 0.0; });
        active_index_ = -1;
        hovered_index_ = -1;
        scroll_y_ = 0.0;
        target_scroll_y_ = 0.0;
        manual_scroll_until_ms_ = 0;
        anchor_time_ = 0.0;
        display_time_ = 0.0;
        clock_elapsed_.restart();
        unsetCursor();
        rebuildLayout();
        ensureAnimating();
        update();
    }

    void setSubtitleVisibility(bool show_ro, bool show_th, bool show_en) {
        if (show_ro_ == show_ro && show_th_ == show_th && show_en_ == show_en) return;
        show_ro_ = show_ro;
        show_th_ = show_th;
        show_en_ = show_en;
        rebuildLayout();
        updateTargetScroll(true);
        ensureAnimating();
        update();
    }

    void setExpanded(bool expanded) {
        if (expanded_ == expanded) return;
        expanded_ = expanded;
        rebuildLayout();
        updateTargetScroll(true);
        ensureAnimating();
        update();
    }

    void setPlaybackClock(double time_sec, bool playing) {
        const double jump = std::abs(time_sec - display_time_);
        anchor_time_ = std::max(0.0, time_sec);
        display_time_ = anchor_time_;
        playing_ = playing;
        clock_elapsed_.restart();

        const int prev_idx = active_index_;
        active_index_ = findCurrentLineIndex(display_time_);
        if (jump > 0.35 || prev_idx != active_index_) {
            if (jump > 0.35) {
                manual_scroll_until_ms_ = 0;
            }
            updateTargetScroll(jump > 1.2);
        }
        ensureAnimating();
        update();
    }

protected:
    void showEvent(QShowEvent* event) override {
        QWidget::showEvent(event);
        rebuildLayout();
        updateTargetScroll(true);
        ensureAnimating();
    }

    void hideEvent(QHideEvent* event) override {
        anim_timer_.stop();
        QWidget::hideEvent(event);
    }

    void resizeEvent(QResizeEvent* event) override {
        QWidget::resizeEvent(event);
        rebuildLayout();
        updateTargetScroll(true);
        update();
    }

    void wheelEvent(QWheelEvent* event) override {
        if (lines_.empty()) return;
        const double max_scroll = std::max(0.0, content_height_ - height());
        if (max_scroll <= 0.0) return;

        double delta_px = 0.0;
        const int angle_y = event->angleDelta().y();
        if (std::abs(angle_y) >= 60) {
            // Discrete mouse wheel notch (avoid Wayland reporting tiny pixelDelta alongside angleDelta)
            delta_px = angle_y * 1.65;
        } else if (!event->pixelDelta().isNull()) {
            // Smooth touchpad / high-res scroll
            delta_px = event->pixelDelta().y() * 2.5;
        } else {
            delta_px = angle_y * 1.65;
        }
        target_scroll_y_ = std::clamp(target_scroll_y_ - delta_px, 0.0, max_scroll);
        manual_scroll_until_ms_ = nowMs() + 3500;
        ensureAnimating();
        event->accept();
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        int hit = hitTestLine(event->pos());
        if (hit != hovered_index_) {
            hovered_index_ = hit;
            update();
        }
        const bool clickable = (hit >= 0 && hit < static_cast<int>(lines_.size()) && lines_[hit].time_sec >= 0.0);
        setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    }

    void leaveEvent(QEvent*) override {
        if (hovered_index_ != -1) {
            hovered_index_ = -1;
            update();
        }
        unsetCursor();
    }

    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() != Qt::LeftButton) return;
        int hit = hitTestLine(event->pos());
        if (hit >= 0 && hit < static_cast<int>(lines_.size()) && lines_[hit].time_sec >= 0.0) {
            manual_scroll_until_ms_ = 0;
            if (on_line_clicked) {
                on_line_clicked(lines_[hit].time_sec);
            }
        }
    }

    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        painter.setRenderHint(QPainter::TextAntialiasing, true);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

        if (lines_.empty()) {
            paintEmptyState(&painter);
            return;
        }

        const double view_h = height();
        const double view_w = width();
        const double h_pad = expanded_ ? 34.0 : 20.0;
        const double content_left = h_pad;
        const double content_right = std::max(content_left + 40.0, view_w - h_pad);

        // Determine active interlude slot if any
        const InterludeSlot* active_interlude = findActiveInterlude(display_time_);

        const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
        const double render_scroll = (std::abs(target_scroll_y_ - scroll_y_) <= 0.35)
            ? (std::round(scroll_y_ * dpr) / dpr)
            : scroll_y_;

        painter.save();
        painter.translate(0.0, -render_scroll);

        // Viewport culling
        const double vis_top = render_scroll - 60.0;
        const double vis_bot = render_scroll + view_h + 60.0;

        for (const auto& blk : blocks_) {
            if (blk.y_top + blk.height < vis_top || blk.y_top > vis_bot) continue;

            const bool is_hovered = (blk.line_index == hovered_index_);
            const bool is_active = synced_ && (blk.line_index == active_index_);
            const bool is_in_interlude_dim = (active_interlude != nullptr) && is_active
                && display_time_ > blk.end_sec + 0.6;

            double dist_opacity = 1.0;
            if (synced_) {
                if (is_active && !is_in_interlude_dim) {
                    dist_opacity = 1.0;
                } else if (is_hovered) {
                    dist_opacity = 0.88;
                } else if (active_index_ >= 0) {
                    const int dist = std::abs(blk.line_index - active_index_);
                    if (is_in_interlude_dim) {
                        dist_opacity = 0.42;
                    } else if (dist == 1) {
                        dist_opacity = 0.46;
                    } else if (dist == 2) {
                        dist_opacity = 0.30;
                    } else {
                        dist_opacity = 0.19;
                    }
                } else {
                    dist_opacity = (blk.line_index <= 1) ? 0.48 : 0.28;
                }
            } else {
                // Static unsynced lyrics: crisp readable presentation
                dist_opacity = is_hovered ? 1.0 : 0.86;
            }

            // Subtle hover backing pill for clickable lines
            if (is_hovered && synced_) {
                QRectF hrect(content_left - 10.0, blk.y_top - 6.0,
                             (content_right - content_left) + 20.0, blk.height + 12.0);
                QPainterPath hpath;
                hpath.addRoundedRect(hrect, 8.0, 8.0);
                painter.fillPath(hpath, QColor(255, 255, 255, 16));
            }

            painter.save();
            // 1. Primary lyric line (crisp 1.0x scale; long syllables bloom cleanly via cached Gaussian halo)
            paintPrimaryBlock(&painter, blk, content_left, content_right, is_active && !is_in_interlude_dim, dist_opacity);

            // 2. Romaji subtitle
            if (show_ro_ && !blk.romaji_rows.empty()) {
                paintRomajiBlock(&painter, blk, content_left, content_right, is_active && !is_in_interlude_dim, dist_opacity);
            }

            // 3. Thai translation
            if (show_th_ && !blk.th_rows.empty()) {
                QColor tc = (is_active && !is_in_interlude_dim)
                    ? QColor(241, 245, 249, 212)
                    : QColor(226, 232, 240, static_cast<int>(std::llround(215 * dist_opacity)));
                paintPlainBlock(&painter, th_font_, blk.th_rows, blk.th_top, content_left, content_right, blk.right_aligned, tc);
            }

            // 4. English translation
            if (show_en_ && !blk.en_rows.empty()) {
                QColor ec = (is_active && !is_in_interlude_dim)
                    ? QColor(203, 213, 225, 192)
                    : QColor(203, 213, 225, static_cast<int>(std::llround(190 * dist_opacity)));
                paintPlainBlock(&painter, en_font_, blk.en_rows, blk.en_top, content_left, content_right, blk.right_aligned, ec);
            }

            painter.restore();
        }

        // Paint breathing interlude dots (• • •)
        if (active_interlude != nullptr) {
            paintInterludeDots(&painter, *active_interlude, content_left, content_right);
        }

        painter.restore();

        // Top & bottom fade vignette matching backdrop base color
        const QColor fade = body_ ? body_->fadeColor() : theme::bgBase();
        const QColor fade_clear(fade.red(), fade.green(), fade.blue(), 0);
        const QColor fade_solid(fade.red(), fade.green(), fade.blue(), 235);

        QLinearGradient top_grad(0, 0, 0, 32);
        top_grad.setColorAt(0.0, fade_solid);
        top_grad.setColorAt(1.0, fade_clear);
        painter.fillRect(QRectF(0, 0, view_w, 32), top_grad);

        QLinearGradient bot_grad(0, view_h - 48, 0, view_h);
        bot_grad.setColorAt(0.0, fade_clear);
        bot_grad.setColorAt(1.0, fade_solid);
        painter.fillRect(QRectF(0, view_h - 48, view_w, 48), bot_grad);
    }

private:
    static qint64 nowMs() {
        static QElapsedTimer epoch = []() {
            QElapsedTimer t;
            t.start();
            return t;
        }();
        return epoch.elapsed();
    }

    int findCurrentLineIndex(double t) const {
        if (!synced_ || lines_.empty()) return -1;
        int active = -1;
        for (int i = 0; i < static_cast<int>(lines_.size()); ++i) {
            if (lines_[i].time_sec <= t + 0.04) {
                active = i;
            } else {
                break;
            }
        }
        return active;
    }

    const InterludeSlot* findActiveInterlude(double t) const {
        if (!synced_) return nullptr;
        for (const auto& slot : interludes_) {
            if (t >= slot.start_sec && t < slot.end_sec) {
                return &slot;
            }
        }
        return nullptr;
    }

    void rebuildLayout() {
        blocks_.clear();
        interludes_.clear();
        bloom_cache_.clear();

        auto configureCrispFont = [](QFont& f, int pixel_size, QFont::Weight weight) {
            f.setPixelSize(pixel_size);
            f.setWeight(weight);
            f.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::PreferQuality));
            f.setHintingPreference(QFont::PreferNoHinting);
        };

        primary_font_ = font();
        configureCrispFont(primary_font_, expanded_ ? 25 : 19, QFont::Bold);

        romaji_font_ = font();
        configureCrispFont(romaji_font_, expanded_ ? 14 : 12, QFont::Medium);

        en_font_ = font();
        configureCrispFont(en_font_, expanded_ ? 14 : 12, QFont::Normal);

        th_font_ = font();
        configureCrispFont(th_font_, expanded_ ? 15 : 13, QFont::Normal);

        if (lines_.empty()) {
            content_height_ = height();
            return;
        }

        const double h_pad = expanded_ ? 34.0 : 20.0;
        const double max_w = std::max(80.0, static_cast<double>(width()) - h_pad * 2.0);
        const double block_gap = expanded_ ? 34.0 : 26.0;
        const double interlude_h = 34.0;
        const double top_pad = std::max(60.0, height() * 0.28);
        const double bot_pad = std::max(80.0, height() * 0.42);

        double y = top_pad;

        // Intro interlude before first line if >= 3.5s
        if (synced_ && lines_.front().time_sec >= kInterludeMinGapSec) {
            interludes_.push_back(InterludeSlot{
                0.0, lines_.front().time_sec, y + interlude_h * 0.42, false
            });
            y += interlude_h + 10.0;
        }

        blocks_.reserve(lines_.size());
        for (int i = 0; i < static_cast<int>(lines_.size()); ++i) {
            const auto& l = lines_[i];
            LaidOutBlock blk;
            blk.line_index = i;
            blk.right_aligned = (l.voice == "v2" || l.voice == "f");
            blk.has_word_timing = !l.words.empty();
            blk.has_romaji_word_timing = !l.romaji_words.empty();
            blk.start_sec = l.time_sec;
            blk.end_sec = l.end_sec;
            blk.y_top = y;

            double local_y = 0.0;
            double h_part = 0.0;

            // Primary line
            blk.primary_top = y + local_y;
            if (blk.has_word_timing) {
                layoutWordSpans(l.words, primary_font_, max_w, blk.primary_rows, blk.primary_spans, h_part);
            } else {
                const QString text = l.text.empty() ? QStringLiteral("—") : QString::fromStdString(l.text);
                layoutPlainRows(text, primary_font_, max_w, blk.primary_rows, h_part);
            }
            local_y += h_part;

            // Romaji
            if (show_ro_ && !l.romaji.empty()) {
                local_y += 4.0;
                blk.romaji_top = y + local_y;
                if (blk.has_romaji_word_timing) {
                    layoutWordSpans(l.romaji_words, romaji_font_, max_w, blk.romaji_rows, blk.romaji_spans, h_part);
                } else {
                    layoutPlainRows(QString::fromStdString(l.romaji), romaji_font_, max_w, blk.romaji_rows, h_part);
                }
                local_y += h_part;
            }

            // Thai translation
            if (show_th_ && !l.translation_th.empty()) {
                local_y += 5.0;
                blk.th_top = y + local_y;
                layoutPlainRows(QString::fromStdString(l.translation_th), th_font_, max_w, blk.th_rows, h_part);
                local_y += h_part;
            }

            // English translation
            if (show_en_ && !l.translation_en.empty()) {
                local_y += (show_th_ && !l.translation_th.empty()) ? 3.0 : 5.0;
                blk.en_top = y + local_y;
                layoutPlainRows(QString::fromStdString(l.translation_en), en_font_, max_w, blk.en_rows, h_part);
                local_y += h_part;
            }

            blk.height = std::max(24.0, local_y);
            y += blk.height;
            blocks_.push_back(std::move(blk));

            // Interlude gap between line i and line i+1
            if (synced_ && i + 1 < static_cast<int>(lines_.size())) {
                const double gap_start = l.end_sec;
                const double gap_end = lines_[i + 1].time_sec;
                if (gap_end - gap_start >= kInterludeMinGapSec) {
                    y += 12.0;
                    interludes_.push_back(InterludeSlot{
                        gap_start, gap_end, y + interlude_h * 0.42, false
                    });
                    y += interlude_h + 10.0;
                } else {
                    y += block_gap;
                }
            } else {
                y += block_gap;
            }
        }

        content_height_ = y + bot_pad;
        const double max_scroll = std::max(0.0, content_height_ - height());
        scroll_y_ = std::clamp(scroll_y_, 0.0, max_scroll);
        target_scroll_y_ = std::clamp(target_scroll_y_, 0.0, max_scroll);
    }

    void updateTargetScroll(bool snap_immediately) {
        if (!synced_ || blocks_.empty() || height() <= 0) return;
        if (nowMs() < manual_scroll_until_ms_ && !snap_immediately) return;

        double focus_y = -1.0;
        const InterludeSlot* interlude = findActiveInterlude(display_time_);
        if (interlude != nullptr && (active_index_ < 0 || display_time_ > lines_[active_index_].end_sec + 0.6)) {
            focus_y = interlude->y_center;
        } else if (active_index_ >= 0 && active_index_ < static_cast<int>(blocks_.size())) {
            const auto& blk = blocks_[active_index_];
            focus_y = blk.y_top + blk.height * 0.45;
        } else {
            focus_y = blocks_.front().y_top;
        }

        const double max_scroll = std::max(0.0, content_height_ - height());
        target_scroll_y_ = std::clamp(focus_y - height() * 0.38, 0.0, max_scroll);
        if (snap_immediately) {
            scroll_y_ = target_scroll_y_;
        }
    }

    void ensureAnimating() {
        if (!isVisible()) {
            anim_timer_.stop();
            return;
        }
        if (!anim_timer_.isActive()) {
            frame_elapsed_.restart();
            anim_timer_.start();
        }
    }

    void onFrame() {
        if (!isVisible()) {
            anim_timer_.stop();
            return;
        }
        const double dt = std::clamp(frame_elapsed_.restart() / 1000.0, 0.001, 0.1);

        if (playing_) {
            display_time_ = anchor_time_ + clock_elapsed_.elapsed() / 1000.0;
        }

        const int new_idx = findCurrentLineIndex(display_time_);
        const bool idx_changed = (new_idx != active_index_);
        if (idx_changed) {
            active_index_ = new_idx;
            updateTargetScroll(false);
        } else if (playing_ && nowMs() >= manual_scroll_until_ms_) {
            // Keep scroll target aligned when entering/exiting interludes
            updateTargetScroll(false);
        }

        // Exponential spring scroll smoothing (snappy for manual wheel, silky for auto-follow)
        const double diff = target_scroll_y_ - scroll_y_;
        const bool scroll_moving = std::abs(diff) > 0.35;
        if (scroll_moving) {
            const double rate = (nowMs() < manual_scroll_until_ms_) ? 20.0 : 9.0;
            const double alpha = 1.0 - std::exp(-rate * dt);
            scroll_y_ += diff * alpha;
        } else {
            scroll_y_ = target_scroll_y_;
        }

        const bool active_has_words =
            (active_index_ >= 0 && active_index_ < static_cast<int>(blocks_.size()) &&
             (blocks_[static_cast<size_t>(active_index_)].has_word_timing ||
              (show_ro_ && blocks_[static_cast<size_t>(active_index_)].has_romaji_word_timing)));
        const bool in_interlude = (findActiveInterlude(display_time_) != nullptr);

        if (scroll_moving || idx_changed || (playing_ && (active_has_words || in_interlude))) {
            update();
        }

        // Stop timer cleanly when paused and scroll has settled (0% idle CPU)
        if (!playing_ && !scroll_moving) {
            anim_timer_.stop();
        }
    }

    int hitTestLine(const QPoint& pos) const {
        if (!synced_ || blocks_.empty()) return -1;
        const double y = pos.y() + scroll_y_;
        for (const auto& blk : blocks_) {
            if (y >= blk.y_top - 8.0 && y <= blk.y_top + blk.height + 8.0) {
                return blk.line_index;
            }
        }
        return -1;
    }

    void paintPrimaryBlock(
        QPainter* painter,
        const LaidOutBlock& blk,
        double content_left,
        double content_right,
        bool active_highlight,
        double opacity) {
        QFontMetricsF fm(primary_font_);
        const double ascent = fm.ascent();

        if (active_highlight && blk.has_word_timing && !blk.primary_spans.empty()) {
            const QColor unsung(255, 255, 255, 92);
            const QColor sung(255, 255, 255, 255);
            const double descent = fm.descent();
            const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
            for (size_t si = 0; si < blk.primary_spans.size(); ++si) {
                const auto& sp = blk.primary_spans[si];
                const auto& row = blk.primary_rows[static_cast<size_t>(sp.row)];
                const double base_x = blk.right_aligned ? (content_right - row.width) : content_left;
                const double baseline_y = blk.primary_top + row.y_offset + ascent;

                const CachedBloom* bloom_ptr = nullptr;
                const double bloom = computeLongSyllableBloom(display_time_, sp.start_sec, sp.end_sec, true, sp.text);
                if (bloom > 0.02 && opacity > 0.25) {
                    const uint64_t key = (static_cast<uint64_t>(blk.line_index) << 32) | static_cast<uint32_t>(si);
                    auto it = bloom_cache_.find(key);
                    if (it == bloom_cache_.end() || std::abs(it->second.dpr - dpr) > 0.01) {
                        it = bloom_cache_.insert_or_assign(
                            key, buildBlurredSpanBloom(sp.text, primary_font_, sp.width, ascent, descent, dpr)).first;
                    }
                    bloom_ptr = &it->second;
                }

                drawFeatheredSpan(
                    painter, primary_font_, sp, base_x, baseline_y, display_time_,
                    unsung, sung, opacity, true, bloom_ptr);
            }
            return;
        }

        painter->setFont(primary_font_);
        if (active_highlight) {
            const QColor main_c(255, 255, 255, static_cast<int>(std::llround(255 * opacity)));
            painter->setPen(main_c);
            for (const auto& row : blk.primary_rows) {
                const double x = blk.right_aligned ? (content_right - row.width) : content_left;
                painter->drawText(QPointF(x, blk.primary_top + row.y_offset + ascent), row.text);
            }
        } else {
            const QColor c(255, 255, 255, static_cast<int>(std::llround(230 * opacity)));
            painter->setPen(c);
            for (const auto& row : blk.primary_rows) {
                const double x = blk.right_aligned ? (content_right - row.width) : content_left;
                painter->drawText(QPointF(x, blk.primary_top + row.y_offset + ascent), row.text);
            }
        }
    }

    void paintRomajiBlock(
        QPainter* painter,
        const LaidOutBlock& blk,
        double content_left,
        double content_right,
        bool active_highlight,
        double opacity) {
        QFontMetricsF fm(romaji_font_);
        const double ascent = fm.ascent();

        if (active_highlight && blk.has_romaji_word_timing && !blk.romaji_spans.empty()) {
            const QColor unsung(186, 230, 253, 92);
            const QColor sung(186, 230, 253, 224);
            for (const auto& sp : blk.romaji_spans) {
                const auto& row = blk.romaji_rows[static_cast<size_t>(sp.row)];
                const double base_x = blk.right_aligned ? (content_right - row.width) : content_left;
                const double baseline_y = blk.romaji_top + row.y_offset + ascent;
                drawFeatheredSpan(
                    painter, romaji_font_, sp, base_x, baseline_y, display_time_,
                    unsung, sung, opacity, false);
            }
            return;
        }

        const QColor c = active_highlight
            ? QColor(186, 230, 253, 214)
            : QColor(186, 230, 253, static_cast<int>(std::llround(195 * opacity)));
        paintPlainBlock(painter, romaji_font_, blk.romaji_rows, blk.romaji_top, content_left, content_right, blk.right_aligned, c);
    }

    void paintPlainBlock(
        QPainter* painter,
        const QFont& f,
        const std::vector<VisualRow>& rows,
        double top_y,
        double content_left,
        double content_right,
        bool right_aligned,
        const QColor& color) {
        painter->setFont(f);
        painter->setPen(color);
        QFontMetricsF fm(f);
        const double ascent = fm.ascent();
        for (const auto& row : rows) {
            const double x = right_aligned ? (content_right - row.width) : content_left;
            painter->drawText(QPointF(x, top_y + row.y_offset + ascent), row.text);
        }
    }

    void paintInterludeDots(
        QPainter* painter,
        const InterludeSlot& slot,
        double content_left,
        double content_right) {
        const double dur = std::max(0.5, slot.end_sec - slot.start_sec);
        const double elapsed = display_time_ - slot.start_sec;
        const double g = std::clamp(elapsed / dur, 0.0, 1.0);
        const double remaining = slot.end_sec - display_time_;
        const double fade_in = std::clamp(elapsed / 0.35, 0.0, 1.0);
        const double fade_out = std::clamp(remaining / 0.4, 0.0, 1.0);
        const double master_alpha = fade_in * fade_out;
        if (master_alpha <= 0.01) return;

        constexpr double kSpacing = 15.0;
        constexpr double kBaseRadius = 4.2;
        const double start_x = slot.right_aligned ? (content_right - 2.0 * kSpacing - kBaseRadius) : (content_left + kBaseRadius);

        painter->setPen(Qt::NoPen);
        for (int k = 0; k < 3; ++k) {
            const double seg_start = static_cast<double>(k) / 3.0;
            const double seg_fill = std::clamp((g - seg_start) * 3.0, 0.0, 1.0);
            const double pulse = 0.08 * std::sin(display_time_ * 3.6 - k * 0.7);
            const double lit = std::clamp(0.28 + 0.72 * seg_fill + pulse, 0.18, 1.0);
            const double radius = kBaseRadius * (0.92 + 0.22 * seg_fill + 0.05 * std::sin(display_time_ * 3.6 - k * 0.7));

            QColor dot_c(255, 255, 255, static_cast<int>(std::llround(240 * lit * master_alpha)));
            painter->setBrush(dot_c);
            painter->drawEllipse(QPointF(start_x + k * kSpacing, slot.y_center), radius, radius);
        }
    }

    void paintEmptyState(QPainter* painter) {
        const QRect bounds = rect().adjusted(theme::kSpaceLg, theme::kSpaceLg,
                                             -theme::kSpaceLg, -theme::kSpaceLg);
        const int max_text_w = std::max(100, std::min(240, bounds.width()));

        QFont title_font = font();
        title_font.setPixelSize(13);
        title_font.setWeight(QFont::DemiBold);
        QFontMetricsF title_fm(title_font);

        QFont hint_font = font();
        hint_font.setPixelSize(11);
        QFontMetricsF hint_fm(hint_font);

        const QString title_text = QStringLiteral("No lyrics available");
        const QString hint_text = QStringLiteral("Add a matching .lrc file or embedded lyrics tag");

        const QRectF title_box = title_fm.boundingRect(
            QRectF(0, 0, max_text_w, 200), Qt::AlignHCenter | Qt::TextWordWrap, title_text);
        const QRectF hint_box = hint_fm.boundingRect(
            QRectF(0, 0, max_text_w, 200), Qt::AlignHCenter | Qt::TextWordWrap, hint_text);

        constexpr int kBadgeSize = 48;
        constexpr int kIconSize = 24;
        const double total_h = kBadgeSize + theme::kSpaceMd + title_box.height() +
                               theme::kSpaceXs + hint_box.height();
        double y = bounds.top() + std::max(0.0, (bounds.height() - total_h) * 0.5);

        const QRectF badge_rect(
            bounds.center().x() - kBadgeSize * 0.5, y, kBadgeSize, kBadgeSize);
        painter->setPen(QPen(theme::borderSubtle(), 1.0));
        painter->setBrush(theme::bgElevated());
        painter->drawEllipse(badge_rect);

        const QRectF icon_rect(
            badge_rect.center().x() - kIconSize * 0.5,
            badge_rect.center().y() - kIconSize * 0.5,
            kIconSize, kIconSize);
        icons::paint(painter, icon_rect, IconId::MusicNote, theme::textDisabled());

        y += kBadgeSize + theme::kSpaceMd;

        painter->setFont(title_font);
        painter->setPen(theme::textSecondary());
        painter->drawText(
            QRectF(bounds.center().x() - max_text_w * 0.5, y, max_text_w, title_box.height() + 4.0),
            Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, title_text);

        y += title_box.height() + theme::kSpaceXs;

        painter->setFont(hint_font);
        painter->setPen(theme::textMuted());
        painter->drawText(
            QRectF(bounds.center().x() - max_text_w * 0.5, y, max_text_w, hint_box.height() + 4.0),
            Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, hint_text);
    }

    LyricsBodyWidget* body_ = nullptr;
    std::vector<LyricLine> lines_;
    std::vector<LaidOutBlock> blocks_;
    std::vector<InterludeSlot> interludes_;
    mutable std::unordered_map<uint64_t, CachedBloom> bloom_cache_;

    QFont primary_font_;
    QFont romaji_font_;
    QFont th_font_;
    QFont en_font_;

    bool synced_ = false;
    bool expanded_ = false;
    bool show_ro_ = true;
    bool show_th_ = true;
    bool show_en_ = false;
    bool playing_ = false;

    double anchor_time_ = 0.0;
    double display_time_ = 0.0;
    double scroll_y_ = 0.0;
    double target_scroll_y_ = 0.0;
    double content_height_ = 0.0;
    qint64 manual_scroll_until_ms_ = 0;

    int active_index_ = -1;
    int hovered_index_ = -1;

    QTimer anim_timer_;
    QElapsedTimer clock_elapsed_;
    QElapsedTimer frame_elapsed_;
};

// ============================================================================
// LyricsView — Header + Shared Ambient Backdrop + Art Column + Lyrics Canvas
// ============================================================================
LyricsView::LyricsView(QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // Header Bar
    auto* header = new QWidget(this);
    header->setObjectName(QStringLiteral("lyricsHeader"));
    header->setAttribute(Qt::WA_StyledBackground, true);

    auto* header_layout = new QHBoxLayout(header);
    header_layout->setContentsMargins(theme::kSpaceMd, theme::kSpaceSm, theme::kSpaceSm, theme::kSpaceSm);
    header_layout->setSpacing(6);

    lbl_header_icon_ = new QLabel(header);
    lbl_header_icon_->setFixedSize(16, 16);
    lbl_header_icon_->setAlignment(Qt::AlignCenter);
    header_layout->addWidget(lbl_header_icon_);

    auto* title_lbl = new QLabel(QStringLiteral("LYRICS"), header);
    title_lbl->setObjectName(QStringLiteral("sectionHeader"));
    header_layout->addWidget(title_lbl);

    lbl_status_badge_ = new QLabel(header);
    lbl_status_badge_->setObjectName(QStringLiteral("modeBadge"));
    header_layout->addWidget(lbl_status_badge_);

    header_layout->addStretch(1);

    auto makeChip = [&](const QString& text, const QString& tip) {
        auto* btn = new QPushButton(text, header);
        btn->setObjectName(QStringLiteral("lyricChip"));
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setToolTip(tip);
        btn->setVisible(false);
        return btn;
    };

    btn_ro_ = makeChip(QStringLiteral("RO"), QStringLiteral("Toggle Romaji reading"));
    btn_th_ = makeChip(QStringLiteral("TH"), QStringLiteral("Toggle Thai translation"));
    btn_en_ = makeChip(QStringLiteral("EN"), QStringLiteral("Toggle English translation"));

    connect(btn_ro_, &QPushButton::clicked, this, [this]() {
        show_romaji_ = !show_romaji_;
        updateSubtitleButtons();
        applyEffectiveSubtitleVisibility();
        emit subtitlePrefsChanged(show_romaji_, show_th_, show_en_);
    });
    connect(btn_th_, &QPushButton::clicked, this, [this]() {
        show_th_ = !show_th_;
        updateSubtitleButtons();
        applyEffectiveSubtitleVisibility();
        emit subtitlePrefsChanged(show_romaji_, show_th_, show_en_);
    });
    connect(btn_en_, &QPushButton::clicked, this, [this]() {
        if (!has_th_ && has_en_ && !show_en_ && !en_fallback_dismissed_) {
            en_fallback_dismissed_ = true;
        } else {
            en_fallback_dismissed_ = false;
            show_en_ = !show_en_;
        }
        updateSubtitleButtons();
        applyEffectiveSubtitleVisibility();
        emit subtitlePrefsChanged(show_romaji_, show_th_, show_en_);
    });

    header_layout->addWidget(btn_ro_);
    header_layout->addWidget(btn_th_);
    header_layout->addWidget(btn_en_);

    btn_expand_ = new QPushButton(header);
    btn_expand_->setObjectName(QStringLiteral("lyricExpandBtn"));
    btn_expand_->setFocusPolicy(Qt::NoFocus);
    btn_expand_->setCursor(Qt::PointingHandCursor);
    btn_expand_->setIconSize(QSize(14, 14));
    connect(btn_expand_, &QPushButton::clicked, this, [this]() {
        setExpanded(!expanded_);
        emit expandToggled(expanded_);
    });
    header_layout->addWidget(btn_expand_);

    root->addWidget(header);

    // Body with shared ambient blurred backdrop
    body_ = new LyricsBodyWidget(this);
    auto* body_layout = new QHBoxLayout(body_);
    body_layout->setContentsMargins(0, 0, 0, 0);
    body_layout->setSpacing(0);

    art_panel_ = new ImmersiveArtWidget(body_);
    art_panel_->setVisible(false);
    art_panel_->setFixedWidth(300);
    body_layout->addWidget(art_panel_);

    canvas_ = new AppleLyricsCanvas(body_, body_);
    canvas_->on_line_clicked = [this](double ts) {
        emit lineClicked(ts);
    };
    body_layout->addWidget(canvas_, 1);

    root->addWidget(body_, 1);

    updateExpandButton();
    setLyrics({});
}

void LyricsView::setLyrics(const std::vector<LyricLine>& lines) {
    lines_ = lines;
    en_fallback_dismissed_ = false;
    has_romaji_ = std::any_of(lines_.begin(), lines_.end(), [](const LyricLine& l) { return !l.romaji.empty(); });
    has_th_ = std::any_of(lines_.begin(), lines_.end(), [](const LyricLine& l) { return !l.translation_th.empty(); });
    has_en_ = std::any_of(lines_.begin(), lines_.end(), [](const LyricLine& l) { return !l.translation_en.empty(); });

    updateHeaderStatus();
    updateSubtitleButtons();
    applyEffectiveSubtitleVisibility();
    canvas_->setLyrics(lines_);
}

void LyricsView::setTrackVisuals(
    const QString& title,
    const QString& artist,
    const QString& album,
    const std::vector<uint8_t>& cover_bytes) {
    QImage cover;
    if (!cover_bytes.empty()) {
        cover.loadFromData(cover_bytes.data(), static_cast<int>(cover_bytes.size()));
    }
    art_panel_->setTrackInfo(title, artist, album, cover);
    body_->setBackdrop(buildAmbientBackdrop(cover));
    canvas_->update();
}

void LyricsView::setPlaybackClock(double time_sec, bool playing) {
    playing_ = playing;
    canvas_->setPlaybackClock(time_sec, playing);
}

void LyricsView::setActiveTime(double time_sec) {
    canvas_->setPlaybackClock(time_sec, playing_);
}

void LyricsView::setSubtitlePrefs(bool show_romaji, bool show_th, bool show_en) {
    show_romaji_ = show_romaji;
    show_th_ = show_th;
    show_en_ = show_en;
    updateSubtitleButtons();
    applyEffectiveSubtitleVisibility();
}

void LyricsView::setExpanded(bool expanded) {
    if (expanded_ == expanded) return;
    expanded_ = expanded;
    body_->draw_left_border_ = !expanded_;
    body_->update();
    art_panel_->setVisible(expanded_);
    updateResponsiveArtPanel();
    canvas_->setExpanded(expanded_);
    updateExpandButton();
}

void LyricsView::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (expanded_) {
        updateResponsiveArtPanel();
    }
}

void LyricsView::updateResponsiveArtPanel() {
    if (!art_panel_) return;
    const int target_w = (width() < 860) ? 260 : 300;
    if (art_panel_->width() != target_w) {
        art_panel_->setFixedWidth(target_w);
    }
}

void LyricsView::updateHeaderStatus() {
    const bool has_lyrics = !lines_.empty();
    const bool has_synced = std::any_of(lines_.begin(), lines_.end(),
        [](const LyricLine& l) { return l.time_sec >= 0.0; });
    const bool has_syllable = hasWordTiming(lines_);

    QColor icon_color = theme::textMuted();
    if (has_lyrics) {
        icon_color = has_synced ? theme::accent() : theme::textSecondary();
    }
    lbl_header_icon_->setPixmap(icons::pixmap(
        IconId::Lyrics, 14, icon_color, std::max<qreal>(2.0, devicePixelRatioF())));

    if (!has_lyrics) {
        lbl_status_badge_->setVisible(false);
        return;
    }

    lbl_status_badge_->setVisible(true);
    if (has_syllable) {
        lbl_status_badge_->setText(QStringLiteral("Syllable"));
    } else if (has_synced) {
        lbl_status_badge_->setText(QStringLiteral("Synced"));
    } else {
        lbl_status_badge_->setText(QStringLiteral("Static"));
    }
    lbl_status_badge_->setProperty("active", has_synced);
    repolishWidget(lbl_status_badge_);
}

void LyricsView::updateSubtitleButtons() {
    const bool effective_en = show_en_ || (has_en_ && !has_th_ && !en_fallback_dismissed_);
    btn_ro_->setVisible(has_romaji_);
    btn_th_->setVisible(has_th_);
    btn_en_->setVisible(has_en_);

    btn_ro_->setProperty("active", show_romaji_);
    btn_th_->setProperty("active", show_th_);
    btn_en_->setProperty("active", effective_en);
    repolishWidget(btn_ro_);
    repolishWidget(btn_th_);
    repolishWidget(btn_en_);
}

void LyricsView::applyEffectiveSubtitleVisibility() {
    // Smart fallback: if a track has EN translations but NO TH translations,
    // show EN automatically for that track without mutating saved show_en_.
    const bool effective_en = show_en_ || (has_en_ && !has_th_ && !en_fallback_dismissed_);
    canvas_->setSubtitleVisibility(
        has_romaji_ && show_romaji_,
        has_th_ && show_th_,
        has_en_ && effective_en);
}

void LyricsView::updateExpandButton() {
    btn_expand_->setProperty("active", expanded_);
    repolishWidget(btn_expand_);
    btn_expand_->setIcon(icons::icon(
        expanded_ ? IconId::Collapse : IconId::Expand,
        expanded_ ? theme::accent() : theme::textSecondary(),
        14));
    btn_expand_->setToolTip(
        expanded_ ? QStringLiteral("Return to Split View")
                  : QStringLiteral("Expand Apple Music Lyrics View"));
}

}  // namespace monoflac
