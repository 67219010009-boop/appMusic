#pragma once

#include <array>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace monoflac {

constexpr int kEqBandCount = 10;
constexpr double kEqMinDb = -12.0;
constexpr double kEqMaxDb = 12.0;

inline constexpr std::array<double, kEqBandCount> kEqBandFreqs = {
    31.0, 62.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0, 8000.0, 16000.0
};

inline constexpr std::array<const char*, kEqBandCount> kEqBandLabels = {
    "31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"
};

struct EqPreset {
    std::string name;
    std::array<double, kEqBandCount> gains;
};

const std::vector<EqPreset>& getEqPresets();

struct EqState {
    bool enabled = false;
    double preamp_db = 0.0;
    std::array<double, kEqBandCount> bands = {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
};

class EqualizerDSP {
public:
    EqualizerDSP();

    void setEnabled(bool enabled);
    void setPreamp(double gain_db);
    void setBandGain(int index, double gain_db);
    void setBands(const std::array<double, kEqBandCount>& gains);
    void reset();
    void resetFilterState();

    bool isBypass() const;
    EqState getState() const;

    // Processes interleaved float32 PCM in-place.
    // When bypassed (EQ OFF or flat), returns immediately without touching samples (bit-perfect).
    void processInterleaved(float* samples, size_t num_frames, int sample_rate, int channels);

private:
    struct BiquadCoeffs {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0;
        double a1 = 0.0, a2 = 0.0;
    };

    static double clampDb(double v);
    static BiquadCoeffs computePeaking(double freq_hz, int sample_rate, double gain_db, double q = 1.41);
    static double softLimit(double x);
    void ensureFormatAndCoeffsLocked(int sample_rate, int channels);
    void snapshotForCrossfadeLocked();
    void clearBandStateLocked(int index);

    mutable std::mutex mutex_;
    bool enabled_ = false;
    double preamp_db_ = 0.0;
    std::array<double, kEqBandCount> bands_{};

    int sample_rate_ = 0;
    int channels_ = 0;
    bool coeffs_dirty_ = true;
    bool has_processed_ = false;
    double active_preamp_lin_ = 1.0;
    std::array<double, kEqBandCount> active_bands_{};
    std::array<BiquadCoeffs, kEqBandCount> coeffs_{};
    std::vector<double> z1_;  // size = kEqBandCount * channels_
    std::vector<double> z2_;  // size = kEqBandCount * channels_

    // ~10 ms click-free crossfade state when EQ parameters change during playback
    bool crossfade_pending_ = false;
    size_t crossfade_pos_ = 0;
    size_t crossfade_total_ = 0;
    double prev_preamp_lin_ = 1.0;
    std::array<double, kEqBandCount> prev_bands_{};
    std::array<BiquadCoeffs, kEqBandCount> prev_coeffs_{};
    std::vector<double> prev_z1_;
    std::vector<double> prev_z2_;
};

}  // namespace monoflac
