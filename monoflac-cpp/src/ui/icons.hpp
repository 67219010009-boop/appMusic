#pragma once

#include <algorithm>
#include <cmath>

#include <QColor>
#include <QIcon>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSize>

#include "ui/theme.hpp"

namespace monoflac {

enum class IconId {
    Play,
    Pause,
    Stop,
    Prev,
    Next,
    VolumeHigh,
    VolumeLow,
    VolumeMute,
    Equalizer,
    Lyrics,
    Plus,
    Minus,
    Trash,
    ArrowUp,
    ArrowDown,
    FilePlus,
    FolderPlus,
    Repeat,
    RepeatOne,
    Shuffle,
    Speaker,
    Headphones,
    ChevronDown,
    Check,
    Clipboard,
    Reset,
    Power,
    Info,
    MusicNote,
    NowPlaying,
    Expand,
    Collapse,
    BoxSelect,
    Remote,
    Spatial
};

namespace icons {

// Paints a crisp vector icon on a normalized 24x24 grid into `rect`.
// Outlined icons use a uniform 1.75px rounded stroke; primary transport glyphs
// use clean rounded fills for instant scan speed.
inline void paint(QPainter* painter, const QRectF& rect, IconId id, const QColor& color) {
    if (!painter || rect.width() <= 0.0 || rect.height() <= 0.0) return;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const qreal side = std::min(rect.width(), rect.height());
    const qreal ox = rect.x() + (rect.width() - side) * 0.5;
    const qreal oy = rect.y() + (rect.height() - side) * 0.5;
    painter->translate(ox, oy);
    painter->scale(side / 24.0, side / 24.0);

    QPen stroke(color, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter->setPen(stroke);
    painter->setBrush(Qt::NoBrush);

    auto drawSpeakerCone = [&]() {
        QPainterPath cone;
        cone.moveTo(3.5, 9.5);
        cone.lineTo(7.2, 9.5);
        cone.lineTo(11.6, 5.5);
        cone.lineTo(11.6, 18.5);
        cone.lineTo(7.2, 14.5);
        cone.lineTo(3.5, 14.5);
        cone.closeSubpath();
        painter->drawPath(cone);
    };

    switch (id) {
        case IconId::Play: {
            painter->setPen(QPen(color, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(color);
            QPainterPath p;
            p.moveTo(7.8, 5.4);
            p.lineTo(18.6, 12.0);
            p.lineTo(7.8, 18.6);
            p.closeSubpath();
            painter->drawPath(p);
            break;
        }
        case IconId::Pause: {
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            painter->drawRoundedRect(QRectF(6.2, 5.0, 4.2, 14.0), 1.4, 1.4);
            painter->drawRoundedRect(QRectF(13.6, 5.0, 4.2, 14.0), 1.4, 1.4);
            break;
        }
        case IconId::Stop: {
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            painter->drawRoundedRect(QRectF(6.0, 6.0, 12.0, 12.0), 2.4, 2.4);
            break;
        }
        case IconId::Prev: {
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            painter->drawRoundedRect(QRectF(5.2, 5.4, 2.5, 13.2), 1.2, 1.2);
            painter->setPen(QPen(color, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            QPainterPath tri;
            tri.moveTo(18.2, 6.0);
            tri.lineTo(9.8, 12.0);
            tri.lineTo(18.2, 18.0);
            tri.closeSubpath();
            painter->drawPath(tri);
            break;
        }
        case IconId::Next: {
            painter->setPen(QPen(color, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(color);
            QPainterPath tri;
            tri.moveTo(5.8, 6.0);
            tri.lineTo(14.2, 12.0);
            tri.lineTo(5.8, 18.0);
            tri.closeSubpath();
            painter->drawPath(tri);
            painter->setPen(Qt::NoPen);
            painter->drawRoundedRect(QRectF(16.3, 5.4, 2.5, 13.2), 1.2, 1.2);
            break;
        }
        case IconId::VolumeHigh: {
            drawSpeakerCone();
            painter->drawArc(QRectF(12.2, 8.2, 4.6, 7.6), -52 * 16, 104 * 16);
            painter->drawArc(QRectF(13.8, 5.2, 6.8, 13.6), -56 * 16, 112 * 16);
            break;
        }
        case IconId::VolumeLow: {
            drawSpeakerCone();
            painter->drawArc(QRectF(12.4, 8.2, 4.8, 7.6), -52 * 16, 104 * 16);
            break;
        }
        case IconId::VolumeMute: {
            drawSpeakerCone();
            painter->drawLine(QPointF(15.5, 9.5), QPointF(20.5, 14.5));
            painter->drawLine(QPointF(20.5, 9.5), QPointF(15.5, 14.5));
            break;
        }
        case IconId::Equalizer: {
            // Three vertical fader tracks with offset circular knobs
            painter->drawLine(QPointF(6.0, 4.0), QPointF(6.0, 12.6));
            painter->drawLine(QPointF(6.0, 17.4), QPointF(6.0, 20.0));
            painter->drawEllipse(QPointF(6.0, 15.0), 2.2, 2.2);

            painter->drawLine(QPointF(12.0, 4.0), QPointF(12.0, 6.6));
            painter->drawLine(QPointF(12.0, 11.4), QPointF(12.0, 20.0));
            painter->drawEllipse(QPointF(12.0, 9.0), 2.2, 2.2);

            painter->drawLine(QPointF(18.0, 4.0), QPointF(18.0, 10.6));
            painter->drawLine(QPointF(18.0, 15.4), QPointF(18.0, 20.0));
            painter->drawEllipse(QPointF(18.0, 13.0), 2.2, 2.2);
            break;
        }
        case IconId::Lyrics: {
            // Lyric text lines + small musical note accent on bottom-right
            painter->drawLine(QPointF(4.0, 6.5), QPointF(19.0, 6.5));
            painter->drawLine(QPointF(4.0, 11.5), QPointF(15.0, 11.5));
            painter->drawLine(QPointF(4.0, 16.5), QPointF(11.0, 16.5));
            painter->drawLine(QPointF(17.5, 11.0), QPointF(17.5, 17.5));
            painter->drawLine(QPointF(17.5, 11.0), QPointF(20.5, 12.0));
            painter->setBrush(color);
            painter->setPen(Qt::NoPen);
            painter->drawEllipse(QPointF(15.8, 17.8), 2.1, 1.7);
            break;
        }
        case IconId::Plus: {
            painter->drawLine(QPointF(5.0, 12.0), QPointF(19.0, 12.0));
            painter->drawLine(QPointF(12.0, 5.0), QPointF(12.0, 19.0));
            break;
        }
        case IconId::Minus: {
            painter->drawLine(QPointF(5.0, 12.0), QPointF(19.0, 12.0));
            break;
        }
        case IconId::Trash: {
            painter->drawLine(QPointF(4.5, 7.0), QPointF(19.5, 7.0));
            QPainterPath handle;
            handle.moveTo(9.2, 7.0);
            handle.lineTo(9.2, 4.8);
            handle.quadTo(9.2, 4.0, 10.2, 4.0);
            handle.lineTo(13.8, 4.0);
            handle.quadTo(14.8, 4.0, 14.8, 4.8);
            handle.lineTo(14.8, 7.0);
            painter->drawPath(handle);

            QPainterPath bin;
            bin.moveTo(6.3, 7.0);
            bin.lineTo(7.2, 18.6);
            bin.quadTo(7.4, 20.0, 8.8, 20.0);
            bin.lineTo(15.2, 20.0);
            bin.quadTo(16.6, 20.0, 16.8, 18.6);
            bin.lineTo(17.7, 7.0);
            painter->drawPath(bin);

            painter->drawLine(QPointF(10.2, 10.6), QPointF(10.5, 16.4));
            painter->drawLine(QPointF(13.8, 10.6), QPointF(13.5, 16.4));
            break;
        }
        case IconId::ArrowUp: {
            painter->drawLine(QPointF(12.0, 19.0), QPointF(12.0, 5.5));
            QPainterPath head;
            head.moveTo(6.5, 11.0);
            head.lineTo(12.0, 5.5);
            head.lineTo(17.5, 11.0);
            painter->drawPath(head);
            break;
        }
        case IconId::ArrowDown: {
            painter->drawLine(QPointF(12.0, 5.0), QPointF(12.0, 18.5));
            QPainterPath head;
            head.moveTo(6.5, 13.0);
            head.lineTo(12.0, 18.5);
            head.lineTo(17.5, 13.0);
            painter->drawPath(head);
            break;
        }
        case IconId::FilePlus: {
            QPainterPath doc;
            doc.moveTo(6.0, 4.2);
            doc.quadTo(6.0, 3.2, 7.2, 3.2);
            doc.lineTo(13.8, 3.2);
            doc.lineTo(18.5, 7.8);
            doc.lineTo(18.5, 19.6);
            doc.quadTo(18.5, 20.8, 17.3, 20.8);
            doc.lineTo(7.2, 20.8);
            doc.quadTo(6.0, 20.8, 6.0, 19.6);
            doc.closeSubpath();
            painter->drawPath(doc);

            QPainterPath fold;
            fold.moveTo(13.8, 3.2);
            fold.lineTo(13.8, 7.8);
            fold.lineTo(18.5, 7.8);
            painter->drawPath(fold);

            painter->drawLine(QPointF(9.5, 14.5), QPointF(15.0, 14.5));
            painter->drawLine(QPointF(12.25, 11.75), QPointF(12.25, 17.25));
            break;
        }
        case IconId::FolderPlus: {
            QPainterPath folder;
            folder.moveTo(3.5, 7.2);
            folder.quadTo(3.5, 5.8, 4.9, 5.8);
            folder.lineTo(9.4, 5.8);
            folder.lineTo(11.4, 8.2);
            folder.lineTo(19.1, 8.2);
            folder.quadTo(20.5, 8.2, 20.5, 9.6);
            folder.lineTo(20.5, 17.8);
            folder.quadTo(20.5, 19.2, 19.1, 19.2);
            folder.lineTo(4.9, 19.2);
            folder.quadTo(3.5, 19.2, 3.5, 17.8);
            folder.closeSubpath();
            painter->drawPath(folder);

            painter->drawLine(QPointF(9.4, 13.7), QPointF(14.6, 13.7));
            painter->drawLine(QPointF(12.0, 11.1), QPointF(12.0, 16.3));
            break;
        }
        case IconId::Repeat:
        case IconId::RepeatOne: {
            QPainterPath top_loop;
            top_loop.moveTo(4.5, 11.0);
            top_loop.lineTo(4.5, 9.2);
            top_loop.quadTo(4.5, 6.5, 7.2, 6.5);
            top_loop.lineTo(19.0, 6.5);
            painter->drawPath(top_loop);

            QPainterPath top_arrow;
            top_arrow.moveTo(16.4, 4.0);
            top_arrow.lineTo(19.2, 6.5);
            top_arrow.lineTo(16.4, 9.0);
            painter->drawPath(top_arrow);

            QPainterPath bot_loop;
            bot_loop.moveTo(19.5, 13.0);
            bot_loop.lineTo(19.5, 14.8);
            bot_loop.quadTo(19.5, 17.5, 16.8, 17.5);
            bot_loop.lineTo(5.0, 17.5);
            painter->drawPath(bot_loop);

            QPainterPath bot_arrow;
            bot_arrow.moveTo(7.6, 15.0);
            bot_arrow.lineTo(4.8, 17.5);
            bot_arrow.lineTo(7.6, 20.0);
            painter->drawPath(bot_arrow);

            if (id == IconId::RepeatOne) {
                QPen thin(color, 1.65, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
                painter->setPen(thin);
                painter->drawLine(QPointF(12.2, 9.6), QPointF(12.2, 14.4));
                painter->drawLine(QPointF(10.8, 10.8), QPointF(12.2, 9.6));
            }
            break;
        }
        case IconId::Shuffle: {
            QPainterPath p1;
            p1.moveTo(4.0, 7.2);
            p1.lineTo(7.2, 7.2);
            p1.cubicTo(11.5, 7.2, 12.5, 16.8, 16.8, 16.8);
            p1.lineTo(19.5, 16.8);
            painter->drawPath(p1);

            QPainterPath p2;
            p2.moveTo(4.0, 16.8);
            p2.lineTo(7.2, 16.8);
            p2.cubicTo(11.5, 16.8, 12.5, 7.2, 16.8, 7.2);
            p2.lineTo(19.5, 7.2);
            painter->drawPath(p2);

            QPainterPath a1;
            a1.moveTo(17.2, 4.9);
            a1.lineTo(19.7, 7.2);
            a1.lineTo(17.2, 9.5);
            painter->drawPath(a1);

            QPainterPath a2;
            a2.moveTo(17.2, 14.5);
            a2.lineTo(19.7, 16.8);
            a2.lineTo(17.2, 19.1);
            painter->drawPath(a2);
            break;
        }
        case IconId::Speaker: {
            painter->drawRoundedRect(QRectF(5.5, 3.5, 13.0, 17.0), 2.4, 2.4);
            painter->drawEllipse(QPointF(12.0, 14.6), 3.1, 3.1);
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            painter->drawEllipse(QPointF(12.0, 7.7), 1.25, 1.25);
            break;
        }
        case IconId::Headphones: {
            painter->drawArc(QRectF(4.2, 4.2, 15.6, 15.6), 0, 180 * 16);
            painter->drawRoundedRect(QRectF(3.8, 12.2, 3.6, 7.0), 1.6, 1.6);
            painter->drawRoundedRect(QRectF(16.6, 12.2, 3.6, 7.0), 1.6, 1.6);
            break;
        }
        case IconId::ChevronDown: {
            QPainterPath chev;
            chev.moveTo(6.5, 9.2);
            chev.lineTo(12.0, 14.8);
            chev.lineTo(17.5, 9.2);
            painter->drawPath(chev);
            break;
        }
        case IconId::Check: {
            QPainterPath chk;
            chk.moveTo(5.0, 12.4);
            chk.lineTo(9.6, 17.0);
            chk.lineTo(19.0, 7.4);
            painter->drawPath(chk);
            break;
        }
        case IconId::Clipboard: {
            painter->drawRoundedRect(QRectF(8.8, 3.2, 6.4, 3.4), 1.2, 1.2);
            QPainterPath board;
            board.moveTo(8.8, 5.2);
            board.lineTo(6.8, 5.2);
            board.quadTo(5.5, 5.2, 5.5, 6.6);
            board.lineTo(5.5, 19.2);
            board.quadTo(5.5, 20.6, 6.8, 20.6);
            board.lineTo(17.2, 20.6);
            board.quadTo(18.5, 20.6, 18.5, 19.2);
            board.lineTo(18.5, 6.6);
            board.quadTo(18.5, 5.2, 17.2, 5.2);
            board.lineTo(15.2, 5.2);
            painter->drawPath(board);
            break;
        }
        case IconId::Reset: {
            painter->drawArc(QRectF(4.8, 4.8, 14.4, 14.4), 150 * 16, -290 * 16);
            QPainterPath head;
            head.moveTo(5.76, 4.4);
            head.lineTo(5.76, 8.4);
            head.lineTo(9.76, 8.4);
            painter->drawPath(head);
            break;
        }
        case IconId::Power: {
            painter->drawLine(QPointF(12.0, 3.6), QPointF(12.0, 11.4));
            painter->drawArc(QRectF(4.8, 5.2, 14.4, 14.4), 130 * 16, 280 * 16);
            break;
        }
        case IconId::Info: {
            painter->drawEllipse(QPointF(12.0, 12.0), 8.6, 8.6);
            painter->drawLine(QPointF(12.0, 11.2), QPointF(12.0, 16.4));
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            painter->drawEllipse(QPointF(12.0, 7.8), 1.15, 1.15);
            break;
        }
        case IconId::MusicNote: {
            painter->drawLine(QPointF(9.6, 17.0), QPointF(9.6, 6.2));
            painter->drawLine(QPointF(18.6, 15.0), QPointF(18.6, 4.4));
            painter->drawLine(QPointF(9.6, 6.2), QPointF(18.6, 4.4));
            painter->drawEllipse(QPointF(7.3, 17.5), 2.3, 1.9);
            painter->drawEllipse(QPointF(16.3, 15.5), 2.3, 1.9);
            break;
        }
        case IconId::NowPlaying: {
            painter->setPen(Qt::NoPen);
            painter->setBrush(color);
            painter->drawRoundedRect(QRectF(4.2, 10.5, 3.4, 9.0), 1.7, 1.7);
            painter->drawRoundedRect(QRectF(10.3, 4.5, 3.4, 15.0), 1.7, 1.7);
            painter->drawRoundedRect(QRectF(16.4, 8.0, 3.4, 11.5), 1.7, 1.7);
            break;
        }
        case IconId::Expand: {
            painter->drawLine(QPointF(14.5, 4.5), QPointF(19.5, 4.5));
            painter->drawLine(QPointF(19.5, 4.5), QPointF(19.5, 9.5));
            painter->drawLine(QPointF(19.5, 4.5), QPointF(13.5, 10.5));
            painter->drawLine(QPointF(9.5, 19.5), QPointF(4.5, 19.5));
            painter->drawLine(QPointF(4.5, 19.5), QPointF(4.5, 14.5));
            painter->drawLine(QPointF(4.5, 19.5), QPointF(10.5, 13.5));
            break;
        }
        case IconId::Collapse: {
            painter->drawLine(QPointF(13.5, 5.5), QPointF(13.5, 10.5));
            painter->drawLine(QPointF(13.5, 10.5), QPointF(18.5, 10.5));
            painter->drawLine(QPointF(19.5, 4.5), QPointF(13.5, 10.5));
            painter->drawLine(QPointF(10.5, 18.5), QPointF(10.5, 13.5));
            painter->drawLine(QPointF(10.5, 13.5), QPointF(5.5, 13.5));
            painter->drawLine(QPointF(4.5, 19.5), QPointF(10.5, 13.5));
            break;
        }
        case IconId::BoxSelect: {
            // Dashed corner-bracket marquee selection icon
            painter->drawLine(QPointF(4.5, 8.5), QPointF(4.5, 4.5));
            painter->drawLine(QPointF(4.5, 4.5), QPointF(8.5, 4.5));
            painter->drawLine(QPointF(15.5, 4.5), QPointF(19.5, 4.5));
            painter->drawLine(QPointF(19.5, 4.5), QPointF(19.5, 8.5));
            painter->drawLine(QPointF(19.5, 15.5), QPointF(19.5, 19.5));
            painter->drawLine(QPointF(19.5, 19.5), QPointF(15.5, 19.5));
            painter->drawLine(QPointF(8.5, 19.5), QPointF(4.5, 19.5));
            painter->drawLine(QPointF(4.5, 19.5), QPointF(4.5, 15.5));
            QColor fill = color;
            fill.setAlpha(45);
            painter->setPen(Qt::NoPen);
            painter->setBrush(fill);
            painter->drawRoundedRect(QRectF(8.0, 8.0, 8.0, 8.0), 1.5, 1.5);
            break;
        }
        case IconId::Remote: {
            // Smartphone + wireless wave glyph
            painter->drawRoundedRect(QRectF(4.0, 4.5, 10.0, 15.0), 2.0, 2.0);
            painter->drawLine(QPointF(8.0, 16.5), QPointF(10.0, 16.5));
            painter->drawArc(QRectF(12.2, 8.5, 5.6, 5.6), -45 * 16, 90 * 16);
            painter->drawArc(QRectF(12.2, 5.5, 9.6, 11.6), -45 * 16, 90 * 16);
            break;
        }
        case IconId::Spatial: {
            // Centered headphones with symmetrical 3D spatial soundwave arcs
            painter->drawArc(QRectF(6.5, 5.6, 11.0, 11.4), 0, 180 * 16);
            painter->drawRoundedRect(QRectF(6.0, 11.3, 2.8, 5.8), 1.3, 1.3);
            painter->drawRoundedRect(QRectF(15.2, 11.3, 2.8, 5.8), 1.3, 1.3);
            painter->drawArc(QRectF(2.0, 9.2, 5.0, 10.0), 125 * 16, 110 * 16);
            painter->drawArc(QRectF(17.0, 9.2, 5.0, 10.0), -55 * 16, 110 * 16);
            painter->drawArc(QRectF(5.5, 2.6, 13.0, 8.0), 40 * 16, 100 * 16);
            break;
        }
    }

    painter->restore();
}

namespace detail {

class VectorIconEngine final : public QIconEngine {
public:
    VectorIconEngine(IconId id, const QColor& color, int logical_size)
        : id_(id), color_(color), logical_size_(logical_size) {}

    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override {
        (void)state;
        QColor effective = color_;
        if (mode == QIcon::Disabled) {
            effective = QColor(color_.red(), color_.green(), color_.blue(), 95);
        } else if (mode == QIcon::Active) {
            effective = color_.lighter(112);
        }
        icons::paint(painter, QRectF(rect), id_, effective);
    }

    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override {
        const qreal dpr = std::max<qreal>(1.0, scale);
        const QSize target = size.isValid() ? size : QSize(logical_size_, logical_size_);
        const int pw = std::max(1, static_cast<int>(std::llround(target.width() * dpr)));
        const int ph = std::max(1, static_cast<int>(std::llround(target.height() * dpr)));

        QPixmap pm(pw, ph);
        pm.setDevicePixelRatio(dpr);
        pm.fill(Qt::transparent);

        QPainter p(&pm);
        paint(&p, QRect(0, 0, target.width(), target.height()), mode, state);
        return pm;
    }

    QSize actualSize(const QSize& size, QIcon::Mode mode, QIcon::State state) override {
        (void)mode;
        (void)state;
        return size.isValid() ? size : QSize(logical_size_, logical_size_);
    }

    QIconEngine* clone() const override {
        return new VectorIconEngine(id_, color_, logical_size_);
    }

private:
    IconId id_;
    QColor color_;
    int logical_size_;
};

}  // namespace detail

inline QPixmap pixmap(IconId id, int logical_size, const QColor& color = theme::textPrimary(), qreal dpr = 1.0) {
    const qreal effective_dpr = std::max<qreal>(1.0, dpr);
    const int side = std::max(1, logical_size);
    const int px = std::max(1, static_cast<int>(std::llround(side * effective_dpr)));
    QPixmap pm(px, px);
    pm.setDevicePixelRatio(effective_dpr);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    paint(&p, QRectF(0.0, 0.0, side, side), id, color);
    return pm;
}

inline QIcon icon(IconId id, const QColor& color = theme::textPrimary(), int logical_size = 16) {
    return QIcon(new detail::VectorIconEngine(id, color, logical_size));
}

}  // namespace icons

}  // namespace monoflac
