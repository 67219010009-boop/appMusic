#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/equalizer.hpp"
#include "core/spatial_dsp.hpp"

namespace monoflac {

struct AudioDeviceInfo {
    std::string device;       // "default", "pipewire:NODE=...", or "hw:X,Y"
    std::string name;         // Menu display name
    std::string short_label;  // Compact button label e.g. "DAC (JM6PRO_2)"
    std::string alsa_hw_key;  // Optional matching "hw:X,Y" for PipeWire sinks
    bool is_dac = false;
    bool is_default = false;
    bool is_pipewire = false;
};

std::vector<AudioDeviceInfo> parsePactlSinksOutput(const std::string& output);
std::vector<AudioDeviceInfo> getAvailableAudioDevices();
double volumeToLinearGain(double volume);

enum class AudioErrorKind {
    FileDecode,
    OutputDevice
};

enum class PlaybackState {
    Stopped,
    Playing,
    Paused
};

class AudioEngine {
public:
    AudioEngine();
    ~AudioEngine();

    AudioEngine(const AudioEngine&) = delete;
    AudioEngine& operator=(const AudioEngine&) = delete;

    bool load(const std::string& file_path, bool auto_play = true, double start_sec = 0.0);
    void play();
    void pause();
    void stop();
    void seek(double position_sec);

    void setVolume(double volume);  // 0.0 to 1.0
    double volume() const { return volume_.load(); }

    void setOutputDevice(const std::string& device);
    std::string outputDevice() const;

    PlaybackState state() const { return state_.load(); }
    bool isPlaying() const { return state_.load() == PlaybackState::Playing; }
    bool isPaused() const { return state_.load() == PlaybackState::Paused; }
    uint64_t playbackGeneration() const { return playback_gen_.load(); }

    double position() const { return position_sec_.load(); }
    double duration() const { return duration_sec_.load(); }

    // 10-Band EQ delegation
    EqualizerDSP& equalizer() { return eq_; }
    const EqualizerDSP& equalizer() const { return eq_; }

    // Binaural Virtual Surround / Spatial Soundstage DSP
    SpatialDSP& spatial() { return spatial_; }
    const SpatialDSP& spatial() const { return spatial_; }

    // Callbacks (invoked from audio thread; caller should marshal to UI thread if needed)
    void setOnEos(std::function<void()> cb);
    void setOnStateChanged(std::function<void(PlaybackState)> cb);
    void setOnError(std::function<void(const std::string&)> cb);
    void setOnTypedError(std::function<void(AudioErrorKind, const std::string&)> cb);
    void setOnOutputFallback(std::function<void(const std::string&)> cb);

private:
    void stopThread();
    void playbackLoop(uint64_t gen, std::string file_path, double start_sec, std::string device);
    void notifyState(PlaybackState st);
    void notifyError(AudioErrorKind kind, const std::string& msg);
    void notifyOutputFallback(const std::string& dev);

    EqualizerDSP eq_;
    SpatialDSP spatial_;

    std::atomic<uint64_t> playback_gen_{0};
    std::atomic<PlaybackState> state_{PlaybackState::Stopped};
    std::atomic<double> volume_{1.0};
    std::atomic<double> position_sec_{0.0};
    std::atomic<double> duration_sec_{0.0};

    std::atomic<bool> stop_requested_{false};
    std::atomic<bool> pause_requested_{false};
    std::atomic<bool> seek_requested_{false};
    std::atomic<double> seek_target_sec_{0.0};
    bool worker_active_ = false;

    mutable std::mutex device_mutex_;
    std::string output_device_ = "default";
    std::string current_file_;

    std::mutex pause_mutex_;
    std::condition_variable pause_cv_;

    std::mutex cb_mutex_;
    std::function<void()> on_eos_;
    std::function<void(PlaybackState)> on_state_changed_;
    std::function<void(const std::string&)> on_error_;
    std::function<void(AudioErrorKind, const std::string&)> on_typed_error_;
    std::function<void(const std::string&)> on_output_fallback_;

    std::thread worker_;
};

}  // namespace monoflac
