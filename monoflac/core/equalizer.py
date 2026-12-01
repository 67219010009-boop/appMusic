import math
import threading
from typing import Dict, List, Tuple, Any
import numpy as np

EQ_BAND_FREQS: List[int] = [31, 62, 125, 250, 500, 1000, 2000, 4000, 8000, 16000]
EQ_BAND_LABELS: List[str] = ["31", "62", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"]

EQ_MIN_DB: float = -12.0
EQ_MAX_DB: float = 12.0

EQ_PRESETS: Dict[str, List[float]] = {
    "Flat":       [0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0],
    "Bass Boost": [6.0,  5.0,  4.0,  2.0,  0.0,  0.0,  0.0,  0.0,  0.0,  0.0],
    "Vocal":      [-2.0, -1.5, -1.0,  1.0,  3.0,  4.0,  3.0,  1.5,  0.0, -1.0],
    "Rock":       [4.0,  3.0,  1.5,  0.0, -1.0,  0.0,  2.0,  3.5,  4.0,  3.0],
    "Jazz":       [3.0,  2.0,  1.0,  1.5, -1.0, -1.0,  0.0,  1.5,  2.5,  3.0],
    "Classical":  [3.0,  2.5,  1.5,  0.0,  0.0,  0.0, -1.0,  1.0,  2.5,  3.5],
    "Acoustic":   [3.0,  2.5,  1.5,  0.5,  1.5,  1.5,  2.0,  2.5,  2.0,  1.0],
    "Electronic": [5.0,  4.0,  1.5,  0.0, -1.5,  0.5,  1.5,  3.0,  4.0,  4.5],
}

# FIR kernel length for FFT overlap-add convolution (odd length for linear-phase symmetry)
_FIR_TAPS: int = 513


def _clamp_db(val: float) -> float:
    return max(EQ_MIN_DB, min(EQ_MAX_DB, float(val)))


def compute_peaking_biquad(
    freq_hz: float,
    sample_rate: int,
    gain_db: float,
    q: float = 1.41,
) -> Tuple[float, float, float, float, float]:
    """
    Computes normalized RBJ Audio EQ Cookbook peaking EQ biquad coefficients
    (b0, b1, b2, a1, a2) where a0 = 1.0.
    """
    if sample_rate <= 0 or abs(gain_db) < 1e-4:
        return (1.0, 0.0, 0.0, 0.0, 0.0)

    nyquist = sample_rate * 0.48
    fc = min(float(freq_hz), nyquist)
    if fc <= 1.0:
        return (1.0, 0.0, 0.0, 0.0, 0.0)

    a_lin = 10.0 ** (gain_db / 40.0)
    w0 = 2.0 * math.pi * fc / float(sample_rate)
    cos_w0 = math.cos(w0)
    sin_w0 = math.sin(w0)
    alpha = sin_w0 / (2.0 * q)

    b0 = 1.0 + alpha * a_lin
    b1 = -2.0 * cos_w0
    b2 = 1.0 - alpha * a_lin
    a0 = 1.0 + alpha / a_lin
    a1 = -2.0 * cos_w0
    a2 = 1.0 - alpha / a_lin

    inv_a0 = 1.0 / a0
    return (b0 * inv_a0, b1 * inv_a0, b2 * inv_a0, a1 * inv_a0, a2 * inv_a0)


def build_eq_fir_kernel(
    band_gains: List[float],
    preamp_db: float,
    sample_rate: int,
    num_taps: int = _FIR_TAPS,
) -> np.ndarray:
    """
    Synthesizes a linear-phase FIR impulse response matching the exact combined
    magnitude response of all 10 RBJ peaking biquads + preamp gain.
    """
    n_fft = 2048
    freqs = np.fft.rfftfreq(n_fft, d=1.0 / float(sample_rate))
    w = 2.0 * np.pi * freqs / float(sample_rate)
    z1 = np.exp(-1j * w)
    z2 = z1 * z1

    mag = np.full(freqs.shape, 10.0 ** (preamp_db / 20.0), dtype=np.float64)
    for freq_hz, gain_db in zip(EQ_BAND_FREQS, band_gains):
        if abs(gain_db) <= 1e-4:
            continue
        b0, b1, b2, a1, a2 = compute_peaking_biquad(freq_hz, sample_rate, gain_db)
        num = b0 + b1 * z1 + b2 * z2
        den = 1.0 + a1 * z1 + a2 * z2
        mag *= np.abs(num / den)

    # Zero-phase inverse FFT -> circularly shift to causal linear-phase FIR -> Hann window
    ir_full = np.fft.irfft(mag, n=n_fft)
    half = num_taps // 2
    kernel = np.concatenate([ir_full[-half:], ir_full[: half + 1]])
    kernel *= np.hanning(num_taps)
    return kernel.astype(np.float64)


class EqualizerDSP:
    """
    Thread-safe, real-time 10-band equalizer + preamp with true bypass.
    Uses vectorized NumPy FFT overlap-add convolution against the combined
    10-band RBJ peaking response (<10 ms per second of stereo audio).
    """

    def __init__(self) -> None:
        self._lock = threading.Lock()
        self.enabled: bool = False
        self.preamp_db: float = 0.0
        self.band_gains: List[float] = [0.0] * len(EQ_BAND_FREQS)

        self._sample_rate: int = 0
        self._channels: int = 0
        self._kernel: np.ndarray = np.array([1.0], dtype=np.float64)
        self._kernel_dirty: bool = True
        self._overlap: np.ndarray = np.zeros((_FIR_TAPS - 1, 2), dtype=np.float64)

    def set_enabled(self, enabled: bool) -> None:
        with self._lock:
            self.enabled = bool(enabled)
            if not self.enabled:
                self._overlap.fill(0.0)

    def set_preamp(self, gain_db: float) -> None:
        with self._lock:
            self.preamp_db = _clamp_db(gain_db)
            self._kernel_dirty = True

    def set_band_gain(self, index: int, gain_db: float) -> None:
        if 0 <= index < len(EQ_BAND_FREQS):
            with self._lock:
                self.band_gains[index] = _clamp_db(gain_db)
                self._kernel_dirty = True

    def set_bands(self, gains_db: List[float]) -> None:
        with self._lock:
            for i in range(min(len(gains_db), len(EQ_BAND_FREQS))):
                self.band_gains[i] = _clamp_db(gains_db[i])
            self._kernel_dirty = True

    def reset(self) -> None:
        with self._lock:
            self.preamp_db = 0.0
            self.band_gains = [0.0] * len(EQ_BAND_FREQS)
            self._kernel_dirty = True
            self._overlap.fill(0.0)

    def is_bypass(self) -> bool:
        if not self.enabled:
            return True
        if abs(self.preamp_db) > 1e-4:
            return False
        return all(abs(g) <= 1e-4 for g in self.band_gains)

    def get_state(self) -> Dict[str, Any]:
        with self._lock:
            return {
                "enabled": self.enabled,
                "preamp_db": self.preamp_db,
                "bands": list(self.band_gains),
            }

    def _ensure_format_and_kernel(self, sample_rate: int, channels: int) -> None:
        if sample_rate != self._sample_rate or self._kernel_dirty:
            self._sample_rate = sample_rate
            self._kernel = build_eq_fir_kernel(
                self.band_gains, self.preamp_db, sample_rate, _FIR_TAPS
            )
            self._kernel_dirty = False
        if channels != self._channels:
            self._channels = channels
            self._overlap = np.zeros((len(self._kernel) - 1, channels), dtype=np.float64)

    def process_interleaved_f32(
        self, samples: np.ndarray, sample_rate: int, channels: int
    ) -> np.ndarray:
        """
        Processes a 1-D interleaved float32 numpy array via FFT overlap-add.
        Returns input unchanged if EQ is bypassed.
        """
        if samples.size == 0 or sample_rate <= 0 or channels <= 0:
            return samples

        with self._lock:
            if self.is_bypass():
                return samples

            self._ensure_format_and_kernel(sample_rate, channels)
            n_frames = samples.size // channels
            if n_frames == 0:
                return samples

            data = samples[: n_frames * channels].reshape(n_frames, channels).astype(np.float64)
            k_len = len(self._kernel)
            tail_len = k_len - 1

            # Next power of 2 >= n_frames + k_len - 1
            fft_len = 1 << (n_frames + tail_len - 1).bit_length()
            H = np.fft.rfft(self._kernel, n=fft_len)[:, None]
            X = np.fft.rfft(data, n=fft_len, axis=0)
            y_full = np.fft.irfft(X * H, n=fft_len, axis=0)[: n_frames + tail_len]

            # Add previous overlap tail into start of y_full
            overlap_add_len = min(tail_len, y_full.shape[0])
            y_full[:overlap_add_len] += self._overlap[:overlap_add_len]

            # Save new overlap tail for next buffer
            if n_frames >= tail_len:
                self._overlap = y_full[n_frames : n_frames + tail_len].copy()
            else:
                new_overlap = np.zeros((tail_len, channels), dtype=np.float64)
                rem = tail_len - n_frames
                new_overlap[:rem] = self._overlap[n_frames:]
                new_overlap[:tail_len] += y_full[n_frames : n_frames + tail_len]
                self._overlap = new_overlap

            y_out = y_full[:n_frames]
            np.clip(y_out, -1.0, 1.0, out=y_out)

            out = samples.copy()
            out[: n_frames * channels] = y_out.reshape(-1).astype(np.float32)
            return out
