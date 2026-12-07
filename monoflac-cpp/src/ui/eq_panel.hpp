#pragma once

#include <array>
#include <string>

#include <QComboBox>
#include <QEvent>
#include <QLabel>
#include <QPushButton>
#include <QSlider>
#include <QWidget>

#include "core/equalizer.hpp"

namespace monoflac {

class EqPanel : public QWidget {
    Q_OBJECT

public:
    explicit EqPanel(QWidget* parent = nullptr);

    void setState(bool enabled, double preamp_db,
                  const std::array<double, kEqBandCount>& bands,
                  const std::string& preset_name);
    std::string presetName() const;

signals:
    void enabledChanged(bool enabled);
    void preampChanged(double gain_db);
    void bandChanged(int index, double gain_db);
    void bandsChanged(const std::array<double, kEqBandCount>& gains);
    void resetRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    static QString formatDb(double v);
    void updateDbLabel(QLabel* lbl, double db);
    void updateEnableStyle();
    void selectPresetCombo(const std::string& name);

    bool enabled_ = false;
    bool syncing_ = false;
    std::string preset_name_ = "Flat";

    QLabel* lbl_header_icon_ = nullptr;
    QLabel* lbl_mode_badge_ = nullptr;
    QPushButton* btn_enable_ = nullptr;
    QComboBox* preset_combo_ = nullptr;
    QPushButton* btn_reset_ = nullptr;
    QSlider* preamp_slider_ = nullptr;
    QLabel* preamp_db_lbl_ = nullptr;
    std::array<QSlider*, kEqBandCount> band_sliders_{};
    std::array<QLabel*, kEqBandCount> band_db_lbls_{};
};

}  // namespace monoflac
