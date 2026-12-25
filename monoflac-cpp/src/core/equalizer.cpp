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
    active_bands_.fill(0.0);
    prev_bands_.fill(0.0);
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

void EqualizerDSP::clearBandStateLocked(int index) {
    if (channels_ <= 0) return;
    for (int ch = 0; ch < channels_; ++ch) {
        const size_t st = static_cast<size_t>(index * channels_ + ch);
        if (st < z1_.size()) {
            z1_[st] = 0.0;
            z2_[st] = 0.0;
        }
    }
}

void EqualizerDSP::snapshotForCrossfadeLocked() {
    if (!has_processed_ || sample_rate_ <= 0 || channels_ <= 0) {
        return;
    }
    if (!crossfade_pending_ && (crossfade_total_ == 0 || crossfade_pos_ * 2 >= crossfade_total_)) {
        prev_preamp_lin_ = active_preamp_lin_;
        prev_bands_ = active_bands_;
        prev_coeffs_ = coeffs_;
        prev_z1_ = z1_;
        prev_z2_ = z2_;
        crossfade_pending_ = true;
    }
}

void EqualizerDSP::setEnabled(bool enabled) {
    std::lock_guard<std::mutex> lock(mutex_);
    enabled_ = enabled;
    if (!enabled_) {
        std::fill(z1_.begin(), z1_.end(), 0.0);
        std::fill(z2_.begin(), z2_.end(), 0.0);
        prev_z1_.clear();
        prev_z2_.clear();
        has_processed_ = false;
        crossfade_pending_ = false;
        crossfade_pos_ = 0;
        crossfade_total_ = 0;
    }
}

void EqualizerDSP::setPreamp(double gain_db) {
    std::lock_guard<std::mutex> lock(mutex_);
    const double clamped = clampDb(gain_db);
    if (std::abs(clamped - preamp_db_) <= 1e-6) return;
    snapshotForCrossfadeLocked();
    preamp_db_ = clamped;
}

void EqualizerDSP::setBandGain(int index, double gain_db) {
    if (index < 0 || index >= kEqBandCount) return;
    std::lock_guard<std::mutex> lock(mutex_);
    const double clamped = clampDb(gain_db);
    if (std::abs(clamped - bands_[index]) <= 1e-6) {
        if (std::abs(bands_[index]) <= 1e-4) {
            clearBandStateLocked(index);
        }
        return;
    }
    snapshotForCrossfadeLocked();
    bands_[index] = clamped;
    coeffs_dirty_ = true;
    if (std::abs(bands_[index]) <= 1e-4) {
        clearBandStateLocked(index);
    }
}

void EqualizerDSP::setBands(const std::array<double, kEqBandCount>& gains) {
    std::lock_guard<std::mutex> lock(mutex_);
    bool changed = false;
    for (int i = 0; i < kEqBandCount; ++i) {
        if (std::abs(clampDb(gains[i]) - bands_[i]) > 1e-6) {
            changed = true;
            break;
        }
    }
    if (changed) {
        snapshotForCrossfadeLocked();
    }
    for (int i = 0; i < kEqBandCount; ++i) {
        bands_[i] = clampDb(gains[i]);
        if (std::abs(bands_[i]) <= 1e-4) {
            clearBandStateLocked(i);
        }
    }
    if (changed) {
        coeffs_dirty_ = true;
    }
}

void EqualizerDSP::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    preamp_db_ = 0.0;
    bands_.fill(0.0);
    coeffs_dirty_ = true;
    std::fill(z1_.begin(), z1_.end(), 0.0);
    std::fill(z2_.begin(), z2_.end(), 0.0);
    prev_z1_.clear();
    prev_z2_.clear();
    has_processed_ = false;
    crossfade_pending_ = false;
    crossfade_pos_ = 0;
    crossfade_total_ = 0;
}

void EqualizerDSP::resetFilterState() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::fill(z1_.begin(), z1_.end(), 0.0);
    std::fill(z2_.begin(), z2_.end(), 0.0);
    prev_z1_.clear();
    prev_z2_.clear();
    has_processed_ = false;
    crossfade_pending_ = false;
    crossfade_pos_ = 0;
    crossfade_total_ = 0;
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
    const bool format_changed = (sample_rate != sample_rate_ || channels != channels_);
    if (format_changed) {
        crossfade_pending_ = false;
        crossfade_pos_ = 0;
        crossfade_total_ = 0;
        prev_z1_.clear();
        prev_z2_.clear();
        has_processed_ = false;
    }
    if (sample_rate != sample_rate_ || coeffs_dirty_) {
        sample_rate_ = sample_rate;
        for (int b = 0; b < kEqBandCount; ++b) {
            coeffs_[b] = computePeaking(kEqBandFreqs[b], sample_rate, bands_[b]);
        }
        active_bands_ = bands_;
        coeffs_dirty_ = false;
    }
    active_preamp_lin_ =
        (std::abs(preamp_db_) > 1e-4) ? std::pow(10.0, preamp_db_ / 20.0) : 1.0;
    if (channels != channels_) {
        channels_ = channels;
        z1_.assign(static_cast<size_t>(kEqBandCount * channels), 0.0);
        z2_.assign(static_cast<size_t>(kEqBandCount * channels), 0.0);
    }
    if (crossfade_pending_) {
        crossfade_pending_ = false;
        if (prev_z1_.size() == z1_.size() && prev_z2_.size() == z2_.size()) {
            crossfade_pos_ = 0;
            crossfade_total_ = std::max<size_t>(1, static_cast<size_t>(sample_rate) / 100);
        } else {
            crossfade_pos_ = 0;
            crossfade_total_ = 0;
        }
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
    const bool is_flat = (!any_band && std::abs(preamp_db_) <= 1e-4);
    if (is_flat && !crossfade_pending_ && crossfade_pos_ >= crossfade_total_) {
        has_processed_ = false;
        return;  // True bit-perfect flat bypass
    }

    ensureFormatAndCoeffsLocked(sample_rate, channels);
    const double preamp_lin = active_preamp_lin_;

    for (size_t f = 0; f < num_frames; ++f) {
        const bool fading = (crossfade_pos_ < crossfade_total_);
        if (is_flat && !fading) {
            break;  // Remainder of buffer stays untouched (bit-perfect flat bypass)
        }
        double fade_alpha = 1.0;
        if (fading) {
            const double t =
                static_cast<double>(crossfade_pos_ + 1) / static_cast<double>(crossfade_total_);
            fade_alpha = 0.5 - 0.5 * std::cos(kPi * t);
            ++crossfade_pos_;
        }

        for (int ch = 0; ch < channels; ++ch) {
            const size_t sample_idx = f * static_cast<size_t>(channels) + static_cast<size_t>(ch);
            const double raw_in = static_cast<double>(samples[sample_idx]);

            double x = raw_in * preamp_lin;
            for (int b = 0; b < kEqBandCount; ++b) {
                if (std::abs(active_bands_[b]) <= 1e-4) continue;
                const auto& c = coeffs_[b];
                const size_t st = static_cast<size_t>(b * channels + ch);
                const double y = c.b0 * x + z1_[st];
                z1_[st] = c.b1 * x - c.a1 * y + z2_[st];
                z2_[st] = c.b2 * x - c.a2 * y;
                x = y;
            }

            if (fading) {
                double prev_x = raw_in * prev_preamp_lin_;
                for (int b = 0; b < kEqBandCount; ++b) {
                    if (std::abs(prev_bands_[b]) <= 1e-4) continue;
                    const auto& pc = prev_coeffs_[b];
                    const size_t st = static_cast<size_t>(b * channels + ch);
                    const double py = pc.b0 * prev_x + prev_z1_[st];
                    prev_z1_[st] = pc.b1 * prev_x - pc.a1 * py + prev_z2_[st];
                    prev_z2_[st] = pc.b2 * prev_x - pc.a2 * py;
                    prev_x = py;
                }
                x = prev_x * (1.0 - fade_alpha) + x * fade_alpha;
            }

            samples[sample_idx] = static_cast<float>(softLimit(x));
        }
    }

    if (crossfade_pos_ >= crossfade_total_) {
        crossfade_pos_ = 0;
        crossfade_total_ = 0;
        has_processed_ = !is_flat;
    } else {
        has_processed_ = true;
    }
}

}  // namespace monoflac
