#include "core/spatial_dsp.hpp"

#include <algorithm>
#include <cmath>

namespace monoflac {

namespace {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kInvSqrt2 = 0.70710678118654752440f;
constexpr float kHeadRadiusM = 0.0875f;
constexpr float kSpeedOfSoundMs = 343.0f;
constexpr float kDenormalThreshold = 1e-20f;
constexpr float kSoftClipKnee = 0.95f;

struct SpeakerAngle {
    float azimuth_deg;   // 0 = front, -90 = left, +90 = right, 180 = rear
    float elevation_deg; // 0 = ear level, +45 = top height
    bool is_lfe;
    float fold_l;
    float fold_r;
};

SpeakerAngle speakerForChannel(int in_channels, int ch) {
    // SMPTE / FFmpeg channel ordering
    if (in_channels == 3) {  // 2.1: FL, FR, LFE
        switch (ch) {
            case 0: return {-30.0f, 0.0f, false, 1.0f, 0.0f};
            case 1: return { 30.0f, 0.0f, false, 0.0f, 1.0f};
            default: return {0.0f, 0.0f, true, 0.25f, 0.25f};
        }
    }
    if (in_channels == 4) {  // Quad: FL, FR, BL, BR
        switch (ch) {
            case 0: return { -30.0f, 0.0f, false, 1.0f, 0.0f};
            case 1: return {  30.0f, 0.0f, false, 0.0f, 1.0f};
            case 2: return {-115.0f, 0.0f, false, kInvSqrt2, 0.0f};
            default: return {115.0f, 0.0f, false, 0.0f, kInvSqrt2};
        }
    }
    if (in_channels == 5) {  // 5.0: FL, FR, FC, BL, BR
        switch (ch) {
            case 0: return { -30.0f, 0.0f, false, 1.0f, 0.0f};
            case 1: return {  30.0f, 0.0f, false, 0.0f, 1.0f};
            case 2: return {   0.0f, 0.0f, false, kInvSqrt2, kInvSqrt2};
            case 3: return {-110.0f, 0.0f, false, kInvSqrt2, 0.0f};
            default: return {110.0f, 0.0f, false, 0.0f, kInvSqrt2};
        }
    }
    if (in_channels == 6) {  // 5.1: FL, FR, FC, LFE, BL, BR
        switch (ch) {
            case 0: return { -30.0f, 0.0f, false, 1.0f, 0.0f};
            case 1: return {  30.0f, 0.0f, false, 0.0f, 1.0f};
            case 2: return {   0.0f, 0.0f, false, kInvSqrt2, kInvSqrt2};
            case 3: return {   0.0f, 0.0f, true,  0.25f, 0.25f};
            case 4: return {-110.0f, 0.0f, false, kInvSqrt2, 0.0f};
            default: return {110.0f, 0.0f, false, 0.0f, kInvSqrt2};
        }
    }
    if (in_channels == 7) {  // 6.1: FL, FR, FC, LFE, BC, SL, SR
        switch (ch) {
            case 0: return { -30.0f, 0.0f, false, 1.0f, 0.0f};
            case 1: return {  30.0f, 0.0f, false, 0.0f, 1.0f};
            case 2: return {   0.0f, 0.0f, false, kInvSqrt2, kInvSqrt2};
            case 3: return {   0.0f, 0.0f, true,  0.25f, 0.25f};
            case 4: return { 180.0f, 0.0f, false, 0.5f, 0.5f};
            case 5: return { -90.0f, 0.0f, false, kInvSqrt2, 0.0f};
            default: return { 90.0f, 0.0f, false, 0.0f, kInvSqrt2};
        }
    }
    // 7.1 (8ch) and Atmos 7.1.2 (10ch) / 7.1.4 (12ch) / 9+ch:
    switch (ch) {
        case 0:  return { -30.0f,  0.0f, false, 1.0f, 0.0f};       // FL
        case 1:  return {  30.0f,  0.0f, false, 0.0f, 1.0f};       // FR
        case 2:  return {   0.0f,  0.0f, false, kInvSqrt2, kInvSqrt2}; // FC
        case 3:  return {   0.0f,  0.0f, true,  0.25f, 0.25f};     // LFE
        case 4:  return {-135.0f,  0.0f, false, 0.55f, 0.0f};      // BL
        case 5:  return { 135.0f,  0.0f, false, 0.0f, 0.55f};      // BR
        case 6:  return { -90.0f,  0.0f, false, 0.55f, 0.0f};      // SL
        case 7:  return {  90.0f,  0.0f, false, 0.0f, 0.55f};      // SR
        case 8:  return { -45.0f, 45.0f, false, 0.35f, 0.0f};      // TFL / TML
        case 9:  return {  45.0f, 45.0f, false, 0.0f, 0.35f};      // TFR
        case 10: return {-135.0f, 45.0f, false, 0.35f, 0.0f};      // TBL
        case 11: return { 135.0f, 45.0f, false, 0.0f, 0.35f};      // TBR
        default: {
            const bool is_left = (ch % 2) == 0;
            return {is_left ? -60.0f : 60.0f, 35.0f, false, is_left ? 0.20f : 0.0f, is_left ? 0.0f : 0.20f};
        }
    }
}

}  // namespace

SpatialDSP::SpatialDSP() = default;

float SpatialDSP::Biquad::process(float x) {
    const float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    if (std::fabs(z1) < kDenormalThreshold || !std::isfinite(z1)) z1 = 0.0f;
    if (std::fabs(z2) < kDenormalThreshold || !std::isfinite(z2)) z2 = 0.0f;
    return sanitizeSample(y);
}

float SpatialDSP::sanitizeSample(float x) {
    if (!std::isfinite(x)) return 0.0f;
    if (std::fabs(x) < kDenormalThreshold) return 0.0f;
    return x;
}

float SpatialDSP::softLimit(float x) {
    x = sanitizeSample(x);
    constexpr float kHead = 1.0f - kSoftClipKnee;
    if (x > kSoftClipKnee) {
        return kSoftClipKnee + kHead * std::tanh((x - kSoftClipKnee) / kHead);
    }
    if (x < -kSoftClipKnee) {
        return -kSoftClipKnee + kHead * std::tanh((x + kSoftClipKnee) / kHead);
    }
    return x;
}

float SpatialDSP::onePoleCoeff(float cutoff_hz, int sample_rate) {
    if (sample_rate <= 0) return 1.0f;
    const float clamped = std::clamp(cutoff_hz, 10.0f, static_cast<float>(sample_rate) * 0.45f);
    return 1.0f - std::exp(-2.0f * kPi * clamped / static_cast<float>(sample_rate));
}

SpatialDSP::Biquad SpatialDSP::makePeaking(float freq_hz, int sample_rate, float gain_db, float q) {
    Biquad c;
    if (sample_rate <= 0 || std::fabs(gain_db) < 0.05f) return c;
    const float fc = std::clamp(freq_hz, 20.0f, static_cast<float>(sample_rate) * 0.45f);
    const float A = std::pow(10.0f, gain_db / 40.0f);
    const float w0 = 2.0f * kPi * fc / static_cast<float>(sample_rate);
    const float cos_w0 = std::cos(w0);
    const float alpha = std::sin(w0) / (2.0f * std::max(0.1f, q));
    const float a0 = 1.0f + alpha / A;
    const float inv_a0 = 1.0f / a0;
    c.b0 = (1.0f + alpha * A) * inv_a0;
    c.b1 = (-2.0f * cos_w0) * inv_a0;
    c.b2 = (1.0f - alpha * A) * inv_a0;
    c.a1 = (-2.0f * cos_w0) * inv_a0;
    c.a2 = (1.0f - alpha / A) * inv_a0;
    return c;
}

SpatialDSP::Biquad SpatialDSP::makeHighShelf(float freq_hz, int sample_rate, float gain_db) {
    Biquad c;
    if (sample_rate <= 0 || std::fabs(gain_db) < 0.05f) return c;
    const float fc = std::clamp(freq_hz, 20.0f, static_cast<float>(sample_rate) * 0.45f);
    const float A = std::pow(10.0f, gain_db / 40.0f);
    const float w0 = 2.0f * kPi * fc / static_cast<float>(sample_rate);
    const float cos_w0 = std::cos(w0);
    const float alpha = std::sin(w0) * 0.5f * std::sqrt(2.0f);  // S = 1.0
    const float two_sqrt_a_alpha = 2.0f * std::sqrt(A) * alpha;
    const float a0 = (A + 1.0f) - (A - 1.0f) * cos_w0 + two_sqrt_a_alpha;
    const float inv_a0 = 1.0f / a0;
    c.b0 = A * ((A + 1.0f) + (A - 1.0f) * cos_w0 + two_sqrt_a_alpha) * inv_a0;
    c.b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * cos_w0) * inv_a0;
    c.b2 = A * ((A + 1.0f) + (A - 1.0f) * cos_w0 - two_sqrt_a_alpha) * inv_a0;
    c.a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * cos_w0) * inv_a0;
    c.a2 = ((A + 1.0f) - (A - 1.0f) * cos_w0 - two_sqrt_a_alpha) * inv_a0;
    return c;
}

void SpatialDSP::setEnabled(bool enabled) {
    const bool prev = enabled_.exchange(enabled, std::memory_order_acq_rel);
    if (prev != enabled && has_processed_.load(std::memory_order_acquire)) {
        transitioning_.store(true, std::memory_order_release);
    }
}

void SpatialDSP::setMultichannelMakeupGain(float gain) {
    if (!std::isfinite(gain)) {
        gain = 1.0f;
    }
    makeup_gain_.store(std::clamp(gain, 0.5f, 3.0f), std::memory_order_release);
}

void SpatialDSP::resetState() {
    std::lock_guard<std::mutex> lock(mutex_);
    resetFilterStateLocked();
    has_processed_.store(false, std::memory_order_release);
    mix_active_.store(false, std::memory_order_release);
    transitioning_.store(false, std::memory_order_release);
    fade_pos_ = 0;
    fade_total_ = 0;
    target_enabled_ = enabled_.load(std::memory_order_acquire);
    current_mix_ = target_enabled_ ? 1.0f : 0.0f;
    fade_start_mix_ = current_mix_;
}

void SpatialDSP::resetFilterStateLocked() {
    cf_lpf_l_ = 0.0f;
    cf_lpf_r_ = 0.0f;
    cf_hp_prev_in_ = 0.0f;
    cf_hp_prev_out_ = 0.0f;
    cf_write_ = 0;
    cf_buf_l_.fill(0.0f);
    cf_buf_r_.fill(0.0f);

    for (auto& buf : itd_buf_) buf.fill(0.0f);
    itd_write_.fill(0);
    shadow_state_.fill(0.0f);
    for (auto& pf : pinna_filter_) pf.reset();

    lfe_state_wet_ = 0.0f;
    lfe_state_dry_ = 0.0f;

    er_buf_l_.fill(0.0f);
    er_buf_r_.fill(0.0f);
    er_write_ = 0;
    er_lpf_l_ = 0.0f;
    er_lpf_r_ = 0.0f;
}

void SpatialDSP::configureLayoutLocked(int in_channels, int sample_rate) {
    last_sample_rate_ = sample_rate;
    last_channels_ = in_channels;

    // 2.0 stereo crossfeed parameters
    cf_delay_samples_ = std::clamp(0.00028f * static_cast<float>(sample_rate), 1.0f,
                                   static_cast<float>(kCrossfeedBufSize - 4));
    cf_lpf_alpha_ = onePoleCoeff(700.0f, sample_rate);
    cf_hp_alpha_ = std::exp(-2.0f * kPi * std::min(2200.0f, sample_rate * 0.4f) / static_cast<float>(sample_rate));

    // LFE 120 Hz gentle low-pass
    lfe_alpha_ = onePoleCoeff(120.0f, sample_rate);

    // Early reflection taps (~11 ms & ~17 ms, clamped to fixed buffer)
    er_tap1_ = std::clamp(static_cast<size_t>(std::llround(0.011 * sample_rate)), size_t{16}, kErBufSize - 8);
    er_tap2_ = std::clamp(static_cast<size_t>(std::llround(0.017 * sample_rate)), size_t{32}, kErBufSize - 4);
    er_lpf_alpha_ = onePoleCoeff(3800.0f, sample_rate);

    // Global headroom normalization
    if (in_channels <= 2) {
        fold_norm_ = 1.0f;
        wet_norm_ = 1.0f;
    } else if (in_channels <= 6) {
        fold_norm_ = 0.95f;
        wet_norm_ = 0.92f;
    } else if (in_channels <= 8) {
        fold_norm_ = 0.88f;
        wet_norm_ = 0.85f;
    } else {
        fold_norm_ = 0.82f;
        wet_norm_ = 0.78f;
    }

    const int active_ch = std::min(in_channels, kMaxChannels);
    for (int ch = 0; ch < kMaxChannels; ++ch) {
        ChannelParams p;
        if (ch < active_ch && in_channels > 2) {
            const SpeakerAngle sp = speakerForChannel(in_channels, ch);
            p.active = true;
            p.is_lfe = sp.is_lfe;
            p.is_height = (sp.elevation_deg > 20.0f);
            p.fold_l = sp.fold_l;
            p.fold_r = sp.fold_r;

            if (sp.is_lfe) {
                p.delay_right = false;
                p.delay_samples = 0.0f;
                p.gain_l = 0.28f;
                p.gain_r = 0.28f;
                p.shadow_alpha = 1.0f;
                p.er_send = 0.0f;
                pinna_filter_[ch] = Biquad{};
            } else {
                const float az_rad = sp.azimuth_deg * (kPi / 180.0f);
                const float sin_az = std::sin(az_rad);
                const float cos_az = std::cos(az_rad);
                const float abs_sin = std::fabs(sin_az);
                // Effective lateral angle in [0, pi/2] for symmetric front/rear Woodworth ITD
                const float lat_angle = std::asin(std::clamp(abs_sin, 0.0f, 1.0f));
                const float itd_sec = (kHeadRadiusM / kSpeedOfSoundMs) * (lat_angle + abs_sin);
                p.delay_samples = std::clamp(itd_sec * static_cast<float>(sample_rate), 0.0f,
                                             static_cast<float>(kItdBufSize - 4));
                constexpr float kEps = 1e-5f;
                p.delay_right = (sin_az < -kEps);  // Left-side speaker delays right ear

                // ILD: stronger lateralization for side/front-left/right, gentle center/rear balance
                const float ipsi = 1.0f + 0.14f * abs_sin;
                const float contra = 1.0f - 0.50f * abs_sin;
                if (sin_az < -kEps) {
                    p.gain_l = ipsi;
                    p.gain_r = contra;
                } else if (sin_az > kEps) {
                    p.gain_l = contra;
                    p.gain_r = ipsi;
                } else {
                    p.gain_l = kInvSqrt2;
                    p.gain_r = kInvSqrt2;
                }

                // Height channels attenuate slightly relative to ear-level bed for clean Atmos balance
                if (p.is_height) {
                    p.gain_l *= 0.80f;
                    p.gain_r *= 0.80f;
                } else if (cos_az < -0.2f) {
                    // Subtle rear distance attenuation
                    p.gain_l *= 0.90f;
                    p.gain_r *= 0.90f;
                }

                // Head-shadow LPF cutoff on contralateral ear: bypass for center, ~16 kHz -> ~1.8 kHz toward side
                if (abs_sin <= kEps) {
                    p.delay_samples = 0.0f;
                    p.shadow_alpha = 1.0f;
                } else {
                    const float shadow_cutoff = 1800.0f + (1.0f - abs_sin) * 14200.0f;
                    p.shadow_alpha = onePoleCoeff(shadow_cutoff, sample_rate);
                }

                // Externalization early reflection send
                p.er_send = p.is_height ? 0.18f : ((cos_az < -0.2f) ? 0.14f : 0.10f);

                // Pinna cue: height air/notch, rear notch (front-back differentiation), or front presence
                if (p.is_height) {
                    pinna_filter_[ch] = makeHighShelf(7500.0f, sample_rate, 3.2f);
                } else if (cos_az < -0.2f) {
                    pinna_filter_[ch] = makePeaking(6500.0f, sample_rate, -5.0f, 2.2f);
                } else if (cos_az > 0.3f) {
                    pinna_filter_[ch] = makePeaking(3500.0f, sample_rate, 1.5f, 1.2f);
                } else {
                    pinna_filter_[ch] = Biquad{};
                }
            }
        } else {
            pinna_filter_[ch] = Biquad{};
        }
        ch_params_[ch] = p;
    }

    resetFilterStateLocked();
}

void SpatialDSP::processToStereo(
    const float* in, int in_channels, float* out_stereo, int frames, int sample_rate) {
    if (!in || !out_stereo || frames <= 0 || in_channels <= 0) return;
    if (sample_rate <= 0) sample_rate = 48000;

    std::lock_guard<std::mutex> lock(mutex_);

    if (sample_rate != last_sample_rate_ || in_channels != last_channels_) {
        configureLayoutLocked(in_channels, sample_rate);
    }

    const bool req_enabled = enabled_.load(std::memory_order_acquire);
    const bool first_block = !has_processed_.load(std::memory_order_acquire);

    if (first_block) {
        target_enabled_ = req_enabled;
        current_mix_ = req_enabled ? 1.0f : 0.0f;
        fade_start_mix_ = current_mix_;
        fade_pos_ = 0;
        fade_total_ = 0;
        mix_active_.store(req_enabled, std::memory_order_release);
        has_processed_.store(true, std::memory_order_release);
        if (enabled_.load(std::memory_order_acquire) == target_enabled_) {
            transitioning_.store(false, std::memory_order_release);
        }
    } else if (req_enabled != target_enabled_) {
        if (req_enabled && current_mix_ == 0.0f) {
            // Avoid replaying stale delay-line audio from before bypass
            resetFilterStateLocked();
        }
        target_enabled_ = req_enabled;
        fade_start_mix_ = current_mix_;
        fade_total_ = std::max(1, static_cast<int>(std::llround(sample_rate * 0.010)));  // ~10 ms
        fade_pos_ = 0;
        mix_active_.store(true, std::memory_order_release);
        transitioning_.store(true, std::memory_order_release);
    }

    const float target_mix = target_enabled_ ? 1.0f : 0.0f;
    const bool is_fading = (fade_pos_ < fade_total_);

    // Fast path: settled true bit-perfect bypass for mono / stereo
    if (!is_fading && current_mix_ == 0.0f && in_channels <= 2) {
        mix_active_.store(false, std::memory_order_release);
        if (enabled_.load(std::memory_order_acquire) == target_enabled_) {
            transitioning_.store(false, std::memory_order_release);
        }
        if (in_channels == 2) {
            if (in != out_stereo) {
                std::copy_n(in, static_cast<size_t>(frames) * 2, out_stereo);
            }
        } else {  // 1ch -> exact L=R copy
            for (int i = 0; i < frames; ++i) {
                const float s = in[i];
                out_stereo[2 * i] = s;
                out_stereo[2 * i + 1] = s;
            }
        }
        return;
    }

    auto nextMix = [&]() -> float {
        if (fade_pos_ < fade_total_) {
            ++fade_pos_;
            const float t = static_cast<float>(fade_pos_) / static_cast<float>(fade_total_);
            const float ease = 0.5f * (1.0f - std::cos(kPi * t));
            current_mix_ = fade_start_mix_ + (target_mix - fade_start_mix_) * ease;
            if (fade_pos_ >= fade_total_) {
                current_mix_ = target_mix;
                if (target_mix == 0.0f) {
                    mix_active_.store(false, std::memory_order_release);
                }
                if (enabled_.load(std::memory_order_acquire) == target_enabled_) {
                    transitioning_.store(false, std::memory_order_release);
                }
            }
        }
        return current_mix_;
    };

    // Mono with spatial ON (or fading): exact centered stereo with subtle externalization
    if (in_channels == 1) {
        for (int i = 0; i < frames; ++i) {
            const float s = sanitizeSample(in[i]);
            const float mix = nextMix();

            const float er_l = er_buf_l_[(er_write_ + kErBufSize - er_tap1_) & kErBufMask];
            const float er_r = er_buf_r_[(er_write_ + kErBufSize - er_tap2_) & kErBufMask];
            er_lpf_l_ = sanitizeSample(er_lpf_l_ + er_lpf_alpha_ * (s - er_lpf_l_));
            er_lpf_r_ = sanitizeSample(er_lpf_r_ + er_lpf_alpha_ * (s - er_lpf_r_));
            er_buf_l_[er_write_] = er_lpf_l_;
            er_buf_r_[er_write_] = er_lpf_r_;
            er_write_ = (er_write_ + 1) & kErBufMask;

            const float wet_l = s * 0.94f + er_l * 0.08f;
            const float wet_r = s * 0.94f + er_r * 0.08f;
            out_stereo[2 * i] = softLimit(s + (wet_l - s) * mix);
            out_stereo[2 * i + 1] = softLimit(s + (wet_r - s) * mix);
        }
        return;
    }

    // 2.0 Stereo: subtle headphone crossfeed + mild HF width enhancement
    if (in_channels == 2) {
        const size_t d_int = static_cast<size_t>(cf_delay_samples_);
        const float d_frac = cf_delay_samples_ - static_cast<float>(d_int);

        for (int i = 0; i < frames; ++i) {
            const float dry_l = sanitizeSample(in[2 * i]);
            const float dry_r = sanitizeSample(in[2 * i + 1]);
            const float mix = nextMix();

            cf_buf_l_[cf_write_] = dry_l;
            cf_buf_r_[cf_write_] = dry_r;

            const size_t idx0 = (cf_write_ + kCrossfeedBufSize - d_int) & kCrossfeedBufMask;
            const size_t idx1 = (idx0 + kCrossfeedBufSize - 1) & kCrossfeedBufMask;
            const float dl = cf_buf_l_[idx0] + (cf_buf_l_[idx1] - cf_buf_l_[idx0]) * d_frac;
            const float dr = cf_buf_r_[idx0] + (cf_buf_r_[idx1] - cf_buf_r_[idx0]) * d_frac;
            cf_write_ = (cf_write_ + 1) & kCrossfeedBufMask;

            // Low-passed contralateral crossfeed (keeps bass grounded, softens hard stereo panning)
            cf_lpf_l_ = sanitizeSample(cf_lpf_l_ + cf_lpf_alpha_ * (dl - cf_lpf_l_));
            cf_lpf_r_ = sanitizeSample(cf_lpf_r_ + cf_lpf_alpha_ * (dr - cf_lpf_r_));

            // Mild HF side-air lift so soundstage widens slightly without phase smear
            const float mid = 0.5f * (dry_l + dry_r);
            const float side = 0.5f * (dry_l - dry_r);
            const float side_hp = sanitizeSample(cf_hp_alpha_ * (cf_hp_prev_out_ + side - cf_hp_prev_in_));
            cf_hp_prev_in_ = side;
            cf_hp_prev_out_ = side_hp;

            const float cf_amount = 0.22f;
            const float width_lift = 0.14f;
            const float wet_l = (mid + side + side_hp * width_lift) * 0.88f + cf_lpf_r_ * cf_amount;
            const float wet_r = (mid - side - side_hp * width_lift) * 0.88f + cf_lpf_l_ * cf_amount;

            out_stereo[2 * i] = softLimit(dry_l + (wet_l - dry_l) * mix);
            out_stereo[2 * i + 1] = softLimit(dry_r + (wet_r - dry_r) * mix);
        }
        return;
    }

    // Multichannel (3..12+ channels): binaural virtual surround (wet) & ITU-R BS.775 fold-down (dry)
    const int proc_ch = std::min(in_channels, kMaxChannels);
    for (int i = 0; i < frames; ++i) {
        const float* frame_in = in + static_cast<size_t>(i) * static_cast<size_t>(in_channels);
        const float mix = nextMix();

        float dry_l = 0.0f;
        float dry_r = 0.0f;
        float wet_l = 0.0f;
        float wet_r = 0.0f;
        float er_in_l = 0.0f;
        float er_in_r = 0.0f;

        for (int ch = 0; ch < proc_ch; ++ch) {
            const float raw = sanitizeSample(frame_in[ch]);
            const ChannelParams& cp = ch_params_[ch];

            if (cp.is_lfe) {
                if (mix < 0.9999f) {
                    lfe_state_dry_ = sanitizeSample(lfe_state_dry_ + lfe_alpha_ * (raw - lfe_state_dry_));
                    dry_l += lfe_state_dry_ * cp.fold_l;
                    dry_r += lfe_state_dry_ * cp.fold_r;
                }
                if (mix > 0.0001f) {
                    lfe_state_wet_ = sanitizeSample(lfe_state_wet_ + lfe_alpha_ * (raw - lfe_state_wet_));
                    wet_l += lfe_state_wet_ * cp.gain_l;
                    wet_r += lfe_state_wet_ * cp.gain_r;
                }
                continue;
            }

            // Dry ITU-R BS.775 fold-down accumulation
            dry_l += raw * cp.fold_l;
            dry_r += raw * cp.fold_r;

            // Wet binaural virtual speaker rendering
            if (mix > 0.0001f || is_fading) {
                const float shaped = pinna_filter_[ch].process(raw);

                // Write into per-channel ITD circular delay buffer
                const size_t w = itd_write_[ch];
                itd_buf_[ch][w] = shaped;
                const size_t d_int = static_cast<size_t>(cp.delay_samples);
                const float d_frac = cp.delay_samples - static_cast<float>(d_int);
                const size_t r0 = (w + kItdBufSize - d_int) & kItdBufMask;
                const size_t r1 = (r0 + kItdBufSize - 1) & kItdBufMask;
                const float delayed = itd_buf_[ch][r0] + (itd_buf_[ch][r1] - itd_buf_[ch][r0]) * d_frac;
                itd_write_[ch] = (w + 1) & kItdBufMask;

                // Head-shadow LPF on contralateral ear (exact bypass for centered speakers)
                float contra_sig = delayed;
                if (cp.shadow_alpha < 1.0f) {
                    shadow_state_[ch] = sanitizeSample(shadow_state_[ch] + cp.shadow_alpha * (delayed - shadow_state_[ch]));
                    contra_sig = shadow_state_[ch];
                }

                float ch_l = 0.0f;
                float ch_r = 0.0f;
                if (cp.delay_right) {
                    ch_l = shaped * cp.gain_l;
                    ch_r = contra_sig * cp.gain_r;
                } else {
                    ch_l = contra_sig * cp.gain_l;
                    ch_r = shaped * cp.gain_r;
                }
                wet_l += ch_l;
                wet_r += ch_r;
                er_in_l += ch_l * cp.er_send;
                er_in_r += ch_r * cp.er_send;
            }
        }

        // Handle any extra channels beyond kMaxChannels gracefully without OOB
        for (int ch = kMaxChannels; ch < in_channels; ++ch) {
            const float raw = sanitizeSample(frame_in[ch]);
            if ((ch % 2) == 0) {
                dry_l += raw * 0.15f;
                wet_l += raw * 0.15f;
            } else {
                dry_r += raw * 0.15f;
                wet_r += raw * 0.15f;
            }
        }

        // Subtle early reflections for externalization
        if (mix > 0.0001f || is_fading) {
            const float er1_l = er_buf_l_[(er_write_ + kErBufSize - er_tap1_) & kErBufMask];
            const float er1_r = er_buf_r_[(er_write_ + kErBufSize - er_tap1_) & kErBufMask];
            const float er2_l = er_buf_l_[(er_write_ + kErBufSize - er_tap2_) & kErBufMask];
            const float er2_r = er_buf_r_[(er_write_ + kErBufSize - er_tap2_) & kErBufMask];

            er_lpf_l_ = sanitizeSample(er_lpf_l_ + er_lpf_alpha_ * (er_in_l - er_lpf_l_));
            er_lpf_r_ = sanitizeSample(er_lpf_r_ + er_lpf_alpha_ * (er_in_r - er_lpf_r_));
            er_buf_l_[er_write_] = er_lpf_l_;
            er_buf_r_[er_write_] = er_lpf_r_;
            er_write_ = (er_write_ + 1) & kErBufMask;

            wet_l += er1_l * 0.55f + er2_r * 0.35f;
            wet_r += er1_r * 0.55f + er2_l * 0.35f;
        }

        const float makeup = makeup_gain_.load(std::memory_order_acquire);
        dry_l *= fold_norm_ * makeup;
        dry_r *= fold_norm_ * makeup;
        wet_l *= wet_norm_ * makeup;
        wet_r *= wet_norm_ * makeup;

        out_stereo[2 * i] = softLimit(dry_l + (wet_l - dry_l) * mix);
        out_stereo[2 * i + 1] = softLimit(dry_r + (wet_r - dry_r) * mix);
    }
}

}  // namespace monoflac
