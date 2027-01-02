#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <mutex>

namespace monoflac {

// Pure C++20 cross-platform binaural virtual surround & headphone crossfeed DSP.
// Zero heap allocations during audio processing.
class SpatialDSP {
public:
    SpatialDSP();

    void setEnabled(bool enabled);
    bool isEnabled() const { return enabled_.load(std::memory_order_acquire); }

    // True while a ~10 ms enable/disable crossfade is active (e.g. fading out to bypass).
    bool isTransitioning() const { return transitioning_.load(std::memory_order_acquire); }

    // Race-free check for AudioEngine 2.0 stereo path: true while enabled, fading, or wet mix > 0.
    bool needsStereoProcessing() const {
        return enabled_.load(std::memory_order_acquire) ||
               mix_active_.load(std::memory_order_acquire) ||
               transitioning_.load(std::memory_order_acquire);
    }

    // Returns true when disabled and input/output are mono or stereo (<= 2ch).
    bool isBypass(int in_channels, int out_channels) const {
        return !enabled_.load(std::memory_order_acquire) && in_channels <= 2 && out_channels <= 2;
    }

    // Multichannel makeup gain (e.g. Dolby Atmos/E-AC3 -18 LUFS normalization; never affects <=2ch bypass).
    void setMultichannelMakeupGain(float gain);
    float multichannelMakeupGain() const { return makeup_gain_.load(std::memory_order_acquire); }

    // Flushes all delay lines and filter states (call on seek, track switch, stop, rate change).
    void resetState();

    // Renders interleaved float32 PCM (`frames` x `in_channels`) to interleaved stereo
    // (`frames` x 2). Safely supports in-place when `in_channels == 2` (`in == out_stereo`),
    // and out-of-place for `in_channels == 1` or `in_channels > 2` (handles 1..12+ channels).
    void processToStereo(const float* in, int in_channels, float* out_stereo, int frames, int sample_rate);

private:
    static constexpr int kMaxChannels = 16;
    static constexpr size_t kItdBufSize = 512;       // Covers >0.7 ms up to >384 kHz
    static constexpr size_t kItdBufMask = kItdBufSize - 1;
    static constexpr size_t kCrossfeedBufSize = 512;
    static constexpr size_t kCrossfeedBufMask = kCrossfeedBufSize - 1;
    static constexpr size_t kErBufSize = 4096;       // Covers ~21 ms at 192 kHz (scales for higher rates)
    static constexpr size_t kErBufMask = kErBufSize - 1;

    struct Biquad {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f;
        float a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;

        void reset() { z1 = 0.0f; z2 = 0.0f; }
        float process(float x);
    };

    struct ChannelParams {
        bool active = false;
        bool is_lfe = false;
        bool is_height = false;
        bool delay_right = true;
        float delay_samples = 0.0f;
        float gain_l = 0.0f;
        float gain_r = 0.0f;
        float fold_l = 0.0f;
        float fold_r = 0.0f;
        float shadow_alpha = 1.0f;   // 1-pole LPF coeff on contralateral ear
        float er_send = 0.0f;
    };

    static float sanitizeSample(float x);
    static float softLimit(float x);
    static float onePoleCoeff(float cutoff_hz, int sample_rate);
    static Biquad makePeaking(float freq_hz, int sample_rate, float gain_db, float q);
    static Biquad makeHighShelf(float freq_hz, int sample_rate, float gain_db);

    void resetFilterStateLocked();
    void configureLayoutLocked(int in_channels, int sample_rate);

    std::atomic<bool> enabled_{false};
    std::atomic<bool> mix_active_{false};
    std::atomic<bool> transitioning_{false};
    std::atomic<bool> has_processed_{false};
    std::atomic<float> makeup_gain_{1.0f};

    mutable std::mutex mutex_;
    int last_sample_rate_ = 0;
    int last_channels_ = 0;
    bool target_enabled_ = false;
    float current_mix_ = 0.0f;       // 0.0 = dry (bypass / BS.775), 1.0 = wet (spatial / binaural)
    int fade_total_ = 0;
    int fade_pos_ = 0;
    float fade_start_mix_ = 0.0f;
    float fold_norm_ = 1.0f;
    float wet_norm_ = 1.0f;

    // 2.0 stereo crossfeed state
    float cf_delay_samples_ = 12.0f;
    float cf_lpf_alpha_ = 0.1f;
    float cf_hp_alpha_ = 0.8f;
    float cf_lpf_l_ = 0.0f;
    float cf_lpf_r_ = 0.0f;
    float cf_hp_prev_in_ = 0.0f;
    float cf_hp_prev_out_ = 0.0f;
    size_t cf_write_ = 0;
    std::array<float, kCrossfeedBufSize> cf_buf_l_{};
    std::array<float, kCrossfeedBufSize> cf_buf_r_{};

    // Multichannel binaural state
    std::array<ChannelParams, kMaxChannels> ch_params_{};
    std::array<std::array<float, kItdBufSize>, kMaxChannels> itd_buf_{};
    std::array<size_t, kMaxChannels> itd_write_{};
    std::array<float, kMaxChannels> shadow_state_{};
    std::array<Biquad, kMaxChannels> pinna_filter_{};

    // LFE low-pass states (separate for wet & dry so fold-down and binaural stay clean)
    float lfe_alpha_ = 0.02f;
    float lfe_state_wet_ = 0.0f;
    float lfe_state_dry_ = 0.0f;

    // Subtle early reflections for externalization
    std::array<float, kErBufSize> er_buf_l_{};
    std::array<float, kErBufSize> er_buf_r_{};
    size_t er_write_ = 0;
    size_t er_tap1_ = 480;
    size_t er_tap2_ = 768;
    float er_lpf_alpha_ = 0.35f;
    float er_lpf_l_ = 0.0f;
    float er_lpf_r_ = 0.0f;
};

}  // namespace monoflac
