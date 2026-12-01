#include "ui/eq_panel.hpp"

#include <cmath>

#include <QFrame>
#include <QHBoxLayout>
#include <QStyle>
#include <QVBoxLayout>

namespace monoflac {

EqPanel::EqPanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("eqPanel"));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(10, 8, 10, 8);
    root->setSpacing(6);

    // Header row
    auto* header = new QHBoxLayout();
    header->setSpacing(8);

    btn_enable_ = new QPushButton(QStringLiteral("EQ: OFF"), this);
    btn_enable_->setFocusPolicy(Qt::NoFocus);
    btn_enable_->setToolTip(QStringLiteral("Toggle Equalizer On/Off (Off = Bit-Perfect Pure Path)"));
    connect(btn_enable_, &QPushButton::clicked, this, [this]() {
        enabled_ = !enabled_;
        updateEnableStyle();
        emit enabledChanged(enabled_);
    });
    header->addWidget(btn_enable_);

    auto* preset_lbl = new QLabel(QStringLiteral("Preset:"), this);
    preset_lbl->setObjectName(QStringLiteral("metaLabel"));
    header->addWidget(preset_lbl);

    preset_combo_ = new QComboBox(this);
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
                    band_db_lbls_[i]->setText(formatDb(p.gains[i]));
                }
                syncing_ = false;
                emit bandsChanged(p.gains);
                break;
            }
        }
    });
    header->addWidget(preset_combo_);

    btn_reset_ = new QPushButton(QStringLiteral("Reset"), this);
    btn_reset_->setFocusPolicy(Qt::NoFocus);
    btn_reset_->setToolTip(QStringLiteral("Reset all bands and preamp to 0.0 dB"));
    connect(btn_reset_, &QPushButton::clicked, this, [this]() {
        syncing_ = true;
        preamp_slider_->setValue(0);
        preamp_db_lbl_->setText(QStringLiteral("0.0"));
        for (int i = 0; i < kEqBandCount; ++i) {
            band_sliders_[i]->setValue(0);
            band_db_lbls_[i]->setText(QStringLiteral("0.0"));
        }
        selectPresetCombo("Flat");
        syncing_ = false;
        emit resetRequested();
    });
    header->addWidget(btn_reset_);

    header->addStretch(1);

    auto* info_lbl = new QLabel(QStringLiteral("10-Band EQ (64-bit Float • OFF = Pure Direct)"), this);
    info_lbl->setObjectName(QStringLiteral("eqLabel"));
    header->addWidget(info_lbl);

    root->addLayout(header);

    // Sliders row
    auto* sliders_row = new QHBoxLayout();
    sliders_row->setSpacing(6);

    auto makeSliderCol = [&](const QString& label, QSlider*& slider_out, QLabel*& db_out) {
        auto* col = new QVBoxLayout();
        col->setSpacing(2);
        col->setAlignment(Qt::AlignHCenter);

        db_out = new QLabel(QStringLiteral("0.0"), this);
        db_out->setObjectName(QStringLiteral("eqDbLabel"));
        db_out->setAlignment(Qt::AlignHCenter);
        col->addWidget(db_out);

        slider_out = new QSlider(Qt::Vertical, this);
        slider_out->setRange(-24, 24);  // 0.5 dB steps (-12.0 to +12.0 dB)
        slider_out->setValue(0);
        slider_out->setFixedHeight(92);
        col->addWidget(slider_out, 0, Qt::AlignHCenter);

        auto* freq_lbl = new QLabel(label, this);
        freq_lbl->setObjectName(QStringLiteral("eqLabel"));
        freq_lbl->setAlignment(Qt::AlignHCenter);
        col->addWidget(freq_lbl);
        return col;
    };

    sliders_row->addLayout(makeSliderCol(QStringLiteral("Pre"), preamp_slider_, preamp_db_lbl_));
    connect(preamp_slider_, &QSlider::valueChanged, this, [this](int v) {
        double db = v / 2.0;
        preamp_db_lbl_->setText(formatDb(db));
        if (!syncing_) emit preampChanged(db);
    });

    auto* sep = new QFrame(this);
    sep->setFrameShape(QFrame::VLine);
    sep->setStyleSheet(QStringLiteral("color: #262626;"));
    sliders_row->addWidget(sep);

    for (int i = 0; i < kEqBandCount; ++i) {
        sliders_row->addLayout(
            makeSliderCol(QString::fromLatin1(kEqBandLabels[i]), band_sliders_[i], band_db_lbls_[i]),
            1);
        connect(band_sliders_[i], &QSlider::valueChanged, this, [this, i](int v) {
            double db = v / 2.0;
            band_db_lbls_[i]->setText(formatDb(db));
            if (syncing_) return;
            selectPresetCombo("Custom");
            emit bandChanged(i, db);
        });
    }

    root->addLayout(sliders_row);
    updateEnableStyle();
}

QString EqPanel::formatDb(double v) {
    if (std::abs(v) < 0.05) return QStringLiteral("0.0");
    return QString::asprintf("%+.1f", v);
}

void EqPanel::updateEnableStyle() {
    btn_enable_->setText(enabled_ ? QStringLiteral("EQ: ON") : QStringLiteral("EQ: OFF"));
    btn_enable_->setProperty("active", enabled_);
    btn_enable_->style()->unpolish(btn_enable_);
    btn_enable_->style()->polish(btn_enable_);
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
    preamp_db_lbl_->setText(formatDb(preamp_db));
    for (int i = 0; i < kEqBandCount; ++i) {
        band_sliders_[i]->setValue(static_cast<int>(std::llround(bands[i] * 2.0)));
        band_db_lbls_[i]->setText(formatDb(bands[i]));
    }
    selectPresetCombo(preset_name);
    syncing_ = false;
}

std::string EqPanel::presetName() const {
    return preset_name_;
}

}  // namespace monoflac
