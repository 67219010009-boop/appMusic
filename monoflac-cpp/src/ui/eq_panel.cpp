#include "ui/eq_panel.hpp"

#include <algorithm>
#include <cmath>

#include <QAbstractItemView>
#include <QFrame>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionComboBox>
#include <QVBoxLayout>

#include "ui/icons.hpp"
#include "ui/theme.hpp"

namespace monoflac {

namespace {

class ChevronComboBox final : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    void paintEvent(QPaintEvent* event) override {
        QComboBox::paintEvent(event);

        QStyleOptionComboBox opt;
        initStyleOption(&opt);
        QRect drop_rect = style()->subControlRect(
            QStyle::CC_ComboBox, &opt, QStyle::SC_ComboBoxArrow, this);
        if (!drop_rect.isValid() || drop_rect.width() < 14) {
            drop_rect = QRect(width() - 24, 0, 24, height());
        }

        QColor chevron_color = theme::textSecondary();
        if (!isEnabled()) {
            chevron_color = theme::textDisabled();
        } else if ((opt.state & QStyle::State_On) || (view() && view()->isVisible())) {
            chevron_color = theme::accent();
        } else if ((opt.state & QStyle::State_MouseOver) || underMouse()) {
            chevron_color = theme::textPrimary();
        }

        QPainter painter(this);
        constexpr qreal kIconSize = 14.0;
        const QRectF drop_f(drop_rect);
        const QRectF icon_rect(
            drop_f.center().x() - kIconSize * 0.5,
            drop_f.center().y() - kIconSize * 0.5,
            kIconSize,
            kIconSize);
        icons::paint(&painter, icon_rect, IconId::ChevronDown, chevron_color);
    }
};

}  // namespace

EqPanel::EqPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("eqPanel"));
    setAttribute(Qt::WA_StyledBackground, true);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(theme::kSpaceMd, theme::kSpaceSm, theme::kSpaceMd, theme::kSpaceSm);
    root->setSpacing(theme::kSpaceSm);

    // Header row
    auto* header = new QHBoxLayout();
    header->setSpacing(theme::kSpaceSm);

    lbl_header_icon_ = new QLabel(this);
    lbl_header_icon_->setFixedSize(16, 16);
    lbl_header_icon_->setAlignment(Qt::AlignCenter);
    header->addWidget(lbl_header_icon_);

    auto* title_lbl = new QLabel(QStringLiteral("EQUALIZER"), this);
    title_lbl->setObjectName(QStringLiteral("sectionHeader"));
    header->addWidget(title_lbl);

    auto* header_sep = new QFrame(this);
    header_sep->setObjectName(QStringLiteral("vSep"));
    header_sep->setFrameShape(QFrame::NoFrame);
    header->addWidget(header_sep);

    btn_enable_ = new QPushButton(QStringLiteral("EQ Off"), this);
    btn_enable_->setFocusPolicy(Qt::NoFocus);
    btn_enable_->setCursor(Qt::PointingHandCursor);
    btn_enable_->setIconSize(QSize(14, 14));
    btn_enable_->setToolTip(QStringLiteral("Toggle Equalizer On/Off (Off = Bit-Perfect Pure Direct)"));
    connect(btn_enable_, &QPushButton::clicked, this, [this]() {
        enabled_ = !enabled_;
        updateEnableStyle();
        emit enabledChanged(enabled_);
    });
    header->addWidget(btn_enable_);

    auto* preset_lbl = new QLabel(QStringLiteral("Preset"), this);
    preset_lbl->setObjectName(QStringLiteral("metaLabel"));
    header->addWidget(preset_lbl);

    preset_combo_ = new ChevronComboBox(this);
    preset_combo_->setCursor(Qt::PointingHandCursor);
    preset_combo_->setMinimumWidth(124);
    for (const auto& p : getEqPresets()) {
        preset_combo_->addItem(QString::fromStdString(p.name));
    }
    preset_combo_->addItem(QStringLiteral("Custom"));
    connect(preset_combo_, &QComboBox::currentTextChanged, this, [this](const QString& text) {
        if (syncing_) return;
        std::string name = text.toStdString();
        for (const auto& p : getEqPresets()) {
            if (p.name == name) {
                preset_name_ = name;
                syncing_ = true;
                for (int i = 0; i < kEqBandCount; ++i) {
                    band_sliders_[i]->setValue(static_cast<int>(std::llround(p.gains[i] * 2.0)));
                    updateDbLabel(band_db_lbls_[i], p.gains[i]);
                }
                syncing_ = false;
                emit bandsChanged(p.gains);
                break;
            }
        }
    });
    header->addWidget(preset_combo_);

    btn_reset_ = new QPushButton(QStringLiteral("Reset"), this);
    btn_reset_->setProperty("variant", QStringLiteral("ghost"));
    btn_reset_->setFocusPolicy(Qt::NoFocus);
    btn_reset_->setCursor(Qt::PointingHandCursor);
    btn_reset_->setIcon(icons::icon(IconId::Reset, theme::textSecondary(), 14));
    btn_reset_->setIconSize(QSize(14, 14));
    btn_reset_->setToolTip(QStringLiteral("Reset all bands and preamp to 0.0 dB (or double-click any slider)"));
    connect(btn_reset_, &QPushButton::clicked, this, [this]() {
        syncing_ = true;
        preamp_slider_->setValue(0);
        updateDbLabel(preamp_db_lbl_, 0.0);
        for (int i = 0; i < kEqBandCount; ++i) {
            band_sliders_[i]->setValue(0);
            updateDbLabel(band_db_lbls_[i], 0.0);
        }
        selectPresetCombo("Flat");
        syncing_ = false;
        emit resetRequested();
    });
    header->addWidget(btn_reset_);

    header->addStretch(1);

    lbl_mode_badge_ = new QLabel(this);
    lbl_mode_badge_->setObjectName(QStringLiteral("modeBadge"));
    header->addWidget(lbl_mode_badge_);

    root->addLayout(header);

    // Recessed EQ Deck
    auto* deck = new QFrame(this);
    deck->setObjectName(QStringLiteral("eqDeck"));

    auto* sliders_row = new QHBoxLayout(deck);
    sliders_row->setContentsMargins(theme::kSpaceMd, theme::kSpaceSm + 2, theme::kSpaceMd, theme::kSpaceSm + 2);
    sliders_row->setSpacing(theme::kSpaceSm);

    constexpr int kSliderHeight = 104;
    constexpr int kReadoutHeight = 16;

    // Left scale legend (+12 / 0 / -12 dB)
    {
        auto* legend_col = new QVBoxLayout();
        legend_col->setSpacing(theme::kSpaceXs);

        auto* unit_db = new QLabel(QStringLiteral("dB"), deck);
        unit_db->setObjectName(QStringLiteral("eqLabel"));
        unit_db->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        unit_db->setFixedHeight(kReadoutHeight);
        legend_col->addWidget(unit_db);

        auto* scale_box = new QWidget(deck);
        scale_box->setFixedHeight(kSliderHeight);
        auto* scale_layout = new QVBoxLayout(scale_box);
        scale_layout->setContentsMargins(0, 0, 0, 0);
        scale_layout->setSpacing(0);

        auto makeScaleTick = [&](const QString& text) {
            auto* lbl = new QLabel(text, scale_box);
            lbl->setObjectName(QStringLiteral("eqLabel"));
            lbl->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            return lbl;
        };

        scale_layout->addWidget(makeScaleTick(QStringLiteral("+12")));
        scale_layout->addStretch(1);
        scale_layout->addWidget(makeScaleTick(QStringLiteral("0")));
        scale_layout->addStretch(1);
        scale_layout->addWidget(makeScaleTick(QStringLiteral("-12")));
        legend_col->addWidget(scale_box);

        auto* unit_hz = new QLabel(QStringLiteral("Hz"), deck);
        unit_hz->setObjectName(QStringLiteral("eqLabel"));
        unit_hz->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        unit_hz->setFixedHeight(kReadoutHeight);
        legend_col->addWidget(unit_hz);

        sliders_row->addLayout(legend_col);
    }

    auto makeSliderCol = [&](const QString& label, QSlider*& slider_out, QLabel*& db_out) {
        auto* col = new QVBoxLayout();
        col->setSpacing(theme::kSpaceXs);
        col->setAlignment(Qt::AlignHCenter);

        db_out = new QLabel(QStringLiteral("0.0"), deck);
        db_out->setObjectName(QStringLiteral("eqDbLabel"));
        db_out->setAlignment(Qt::AlignCenter);
        db_out->setFixedHeight(kReadoutHeight);
        db_out->setMinimumWidth(34);
        col->addWidget(db_out);

        slider_out = new QSlider(Qt::Vertical, deck);
        slider_out->setRange(-24, 24);  // 0.5 dB steps (-12.0 to +12.0 dB)
        slider_out->setValue(0);
        slider_out->setFixedHeight(kSliderHeight);
        slider_out->setCursor(Qt::PointingHandCursor);
        slider_out->setToolTip(QStringLiteral("Drag to adjust gain (double-click to reset to 0.0 dB)"));
        slider_out->installEventFilter(this);
        col->addWidget(slider_out, 0, Qt::AlignHCenter);

        auto* freq_lbl = new QLabel(label, deck);
        freq_lbl->setObjectName(QStringLiteral("eqLabel"));
        freq_lbl->setAlignment(Qt::AlignCenter);
        freq_lbl->setFixedHeight(kReadoutHeight);
        col->addWidget(freq_lbl);
        return col;
    };

    sliders_row->addLayout(makeSliderCol(QStringLiteral("Pre"), preamp_slider_, preamp_db_lbl_));
    connect(preamp_slider_, &QSlider::valueChanged, this, [this](int v) {
        double db = v / 2.0;
        updateDbLabel(preamp_db_lbl_, db);
        if (!syncing_) emit preampChanged(db);
    });

    auto* sep = new QFrame(deck);
    sep->setObjectName(QStringLiteral("vSep"));
    sep->setFrameShape(QFrame::NoFrame);
    sliders_row->addWidget(sep);

    for (int i = 0; i < kEqBandCount; ++i) {
        sliders_row->addLayout(
            makeSliderCol(QString::fromLatin1(kEqBandLabels[i]), band_sliders_[i], band_db_lbls_[i]),
            1);
        connect(band_sliders_[i], &QSlider::valueChanged, this, [this, i](int v) {
            double db = v / 2.0;
            updateDbLabel(band_db_lbls_[i], db);
            if (syncing_) return;
            selectPresetCombo("Custom");
            emit bandChanged(i, db);
        });
    }

    root->addWidget(deck);
    updateEnableStyle();
}

bool EqPanel::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonDblClick) {
        auto* me = static_cast<QMouseEvent*>(event);
        if (me->button() == Qt::LeftButton) {
            if (watched == preamp_slider_) {
                preamp_slider_->setValue(0);
                return true;
            }
            for (QSlider* slider : band_sliders_) {
                if (watched == slider) {
                    slider->setValue(0);
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

QString EqPanel::formatDb(double v) {
    if (std::abs(v) < 0.05) return QStringLiteral("0.0");
    return QString::asprintf("%+.1f", v);
}

void EqPanel::updateDbLabel(QLabel* lbl, double db) {
    if (!lbl) return;
    lbl->setText(formatDb(db));
    const bool non_zero = std::abs(db) >= 0.05;
    if (lbl->property("active").toBool() != non_zero) {
        lbl->setProperty("active", non_zero);
        lbl->style()->unpolish(lbl);
        lbl->style()->polish(lbl);
    }
}

void EqPanel::updateEnableStyle() {
    btn_enable_->setText(enabled_ ? QStringLiteral("EQ On") : QStringLiteral("EQ Off"));
    btn_enable_->setIcon(icons::icon(
        IconId::Power,
        enabled_ ? theme::accentHover() : theme::textSecondary(),
        14));
    btn_enable_->setProperty("active", enabled_);
    btn_enable_->style()->unpolish(btn_enable_);
    btn_enable_->style()->polish(btn_enable_);

    lbl_header_icon_->setPixmap(icons::pixmap(
        IconId::Equalizer,
        14,
        enabled_ ? theme::accent() : theme::textMuted(),
        std::max<qreal>(2.0, devicePixelRatioF())));

    lbl_mode_badge_->setText(enabled_
        ? QStringLiteral("64-bit Float DSP Active")
        : QStringLiteral("Pure Direct (Bypass)"));
    lbl_mode_badge_->setProperty("active", enabled_);
    lbl_mode_badge_->style()->unpolish(lbl_mode_badge_);
    lbl_mode_badge_->style()->polish(lbl_mode_badge_);
}

void EqPanel::selectPresetCombo(const std::string& name) {
    preset_name_ = name;
    int idx = preset_combo_->findText(QString::fromStdString(name));
    if (idx < 0) idx = preset_combo_->findText(QStringLiteral("Custom"));
    if (idx >= 0) {
        bool prev = syncing_;
        syncing_ = true;
        preset_combo_->setCurrentIndex(idx);
        syncing_ = prev;
    }
}

void EqPanel::setState(bool enabled, double preamp_db,
                       const std::array<double, kEqBandCount>& bands,
                       const std::string& preset_name) {
    syncing_ = true;
    enabled_ = enabled;
    updateEnableStyle();
    preamp_slider_->setValue(static_cast<int>(std::llround(preamp_db * 2.0)));
    updateDbLabel(preamp_db_lbl_, preamp_db);
    for (int i = 0; i < kEqBandCount; ++i) {
        band_sliders_[i]->setValue(static_cast<int>(std::llround(bands[i] * 2.0)));
        updateDbLabel(band_db_lbls_[i], bands[i]);
    }
    selectPresetCombo(preset_name);
    syncing_ = false;
}

std::string EqPanel::presetName() const {
    return preset_name_;
}

}  // namespace monoflac
