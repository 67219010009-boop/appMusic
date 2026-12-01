#include "core/equalizer.hpp"

#include <algorithm>
#include <cmath>

namespace monoflac {

namespace {
constexpr double kPi = 3.14159265358979323846;
}

const std::vector<EqPreset>& getEqPresets() {
    static const std::vector<EqPreset> presets = {
        {"Flat",       { 0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0}},
        {"Clarity",    { 0.5,  0.0, -0.5, -0.5,  0.5,  1.0,  2.0,  2.5,  2.5,  2.0}},
        {"Bass Boost", { 5.5,  4.5,  3.5,  1.5,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0}},
        {"Vocal",      {-2.0, -1.5, -1.0,  1.0,  3.0,  4.0,  3.0,  1.5,  0.0, -1.0}},
        {"Rock",       { 4.0,  3.0,  1.5,  0.0, -1.0,  0.0,  2.0,  3.5,  4.0,  3.0}},
        {"Jazz",       { 3.0,  2.0,  1.0,  1.5, -1.0, -1.0,  0.0,  1.5,  2.5,  3.0}},
        {"Classical",  { 3.0,  2.5,  1.5,  0.0,  0.0,  0.0, -1.0,  1.0,  2.5,  3.5}},
        {"Acoustic",   { 2.5,  2.0,  1.0,  0.5,  1.5,  1.5,  2.0,  2.5,  2.0,  1.0}},
        {"Electronic", { 5.0,  4.0,  1.5,  0.0, -1.5,  0.5,  1.5,  3.0,  4.0,  4.5}},
    };
    return presets;
}

EqualizerDSP::EqualizerDSP() {
    bands_.fill(0.0);
}

double EqualizerDSP::clampDb(double v) {
    return std::clamp(v, kEqMinDb, kEqMaxDb);
}

EqualizerDSP::BiquadCoeffs EqualizerDSP::computePeaking(
    double freq_hz, int sample_rate, double gain_db, double q) {
    BiquadCoeffs c;
    if (sample_rate <= 0 || std::abs(gain_db) < 1e-4) {
        return c;
    }
    const double nyquist = sample_rate * 0.48;
    const double fc = std::min(freq_hz, nyquist);
    if (fc <= 1.0) {
        return c;
    }

    const double A = std::pow(10.0, gain_db / 40.0);
    const double w0 = 2.0 * kPi * fc / static_cast<double>(sample_rate);
    const double cos_w0 = std::cos(w0);
    const double sin_w0 = std::sin(w0);
    const double alpha = sin_w0 / (2.0 * q);

    const double b0 = 1.0 + alpha * A;
    const double b1 = -2.0 * cos_w0;
    const double b2 = 1.0 - alpha * A;
    const double a0 = 1.0 + alpha / A;
    const double a1 = -2.0 * cos_w0;
    const double a2 = 1.0 - alpha / A;

    const double inv_a0 = 1.0 / a0;
    c.b0 = b0 * inv_a0;
    c.b1 = b1 * inv_a0;
    c.b2 = b2 * inv_a0;
    c.a1 = a1 * inv_a0;
    c.a2 = a2 * inv_a0;
    return c;
}

double EqualizerDSP::softLimit(double x) {
    // Transparent unity gain below 0.95; smooth tanh knee above 0.95 prevents harsh clipping
    constexpr double kKnee = 0.95;
    if (x > kKnee) {
        return kKnee + (1.0 - kKnee) * std::tanh((x - kKnee) / (1.0 - kKnee));
    }
    if (x < -kKnee) {
        return -kKnee + (1.0 - kKnee) * std::tanh((x + kKnee) / (1.0 - kKnee));
    }
    return x;
}

void EqualizerDSP::setEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    enabled_ = enabled;
    if (!enabled_) {
        std::fill(z1_.begin(), z1_.end(), 0.0);
        std::fill(z2_.begin(), z2_.end(), 0.0);
    }
}

void EqualizerDSP::setPreamp(double gain_db) {
    std::lock_guard<std::mutex> lock(mutex_);
    preamp_db_ = clampDb(gain_db);
}

void EqualizerDSP::setBandGain(int index, double gain_db) {
    if (index < 0 || index >= kEqBandCount) return;
    std::lock_guard<std::mutex> lock(mutex_);
    bands_[index] = clampDb(gain_db);
    coeffs_dirty_ = true;
    if (std::abs(bands_[index]) <= 1e-4 && channels_ > 0) {
        for (int ch = 0; ch < channels_; ++ch) {
            const size_t st = static_cast<size_t>(index * channels_ + ch);
            if (st < z1_.size()) {
                z1_[st] = 0.0;
                z2_[st] = 0.0;
            }
        }
    }
}

void EqualizerDSP::setBands(const std::array<double, kEqBandCount>& gains) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (int i = 0; i < kEqBandCount; ++i) {
        bands_[i] = clampDb(gains[i]);
    }
    coeffs_dirty_ = true;
}

void EqualizerDSP::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    preamp_db_ = 0.0;
    bands_.fill(0.0);
    coeffs_dirty_ = true;
    std::fill(z1_.begin(), z1_.end(), 0.0);
    std::fill(z2_.begin(), z2_.end(), 0.0);
}

void EqualizerDSP::resetFilterState() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::fill(z1_.begin(), z1_.end(), 0.0);
    std::fill(z2_.begin(), z2_.end(), 0.0);
}

bool EqualizerDSP::isBypass() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!enabled_) return true;
    if (std::abs(preamp_db_) > 1e-4) return false;
    for (double g : bands_) {
        if (std::abs(g) > 1e-4) return false;
    }
    return true;
}

EqState EqualizerDSP::getState() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return EqState{enabled_, preamp_db_, bands_};
}

void EqualizerDSP::ensureFormatAndCoeffsLocked(int sample_rate, int channels) {
    if (sample_rate != sample_rate_ || coeffs_dirty_) {
        sample_rate_ = sample_rate;
        for (int b = 0; b < kEqBandCount; ++b) {
            coeffs_[b] = computePeaking(kEqBandFreqs[b], sample_rate, bands_[b]);
        }
        coeffs_dirty_ = false;
    }
    if (channels != channels_) {
        channels_ = channels;
        z1_.assign(static_cast<size_t>(kEqBandCount * channels), 0.0);
        z2_.assign(static_cast<size_t>(kEqBandCount * channels), 0.0);
    }
}

void EqualizerDSP::processInterleaved(
    float* samples, size_t num_frames, int sample_rate, int channels) {
    if (!samples || num_frames == 0 || sample_rate <= 0 || channels <= 0) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (!enabled_) {
        return;  // True bit-perfect bypass
    }

    bool any_band = false;
    for (double g : bands_) {
        if (std::abs(g) > 1e-4) {
            any_band = true;
            break;
        }
    }
    if (!any_band && std::abs(preamp_db_) <= 1e-4) {
        return;  // Flat bypass
    }

    ensureFormatAndCoeffsLocked(sample_rate, channels);
    const double preamp_lin =
        (std::abs(preamp_db_) > 1e-4) ? std::pow(10.0, preamp_db_ / 20.0) : 1.0;

    for (size_t f = 0; f < num_frames; ++f) {
        for (int ch = 0; ch < channels; ++ch) {
            double x = static_cast<double>(samples[f * static_cast<size_t>(channels) + ch]) * preamp_lin;
            for (int b = 0; b < kEqBandCount; ++b) {
                if (std::abs(bands_[b]) <= 1e-4) continue;
                const auto& c = coeffs_[b];
                const size_t st = static_cast<size_t>(b * channels + ch);
                const double y = c.b0 * x + z1_[st];
                z1_[st] = c.b1 * x - c.a1 * y + z2_[st];
                z2_[st] = c.b2 * x - c.a2 * y;
                x = y;
            }
            samples[f * static_cast<size_t>(channels) + ch] = static_cast<float>(softLimit(x));
        }
    }
}

}  // namespace monoflac
