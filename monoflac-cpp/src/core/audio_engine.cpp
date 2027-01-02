#include "core/audio_engine.hpp"

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <propsys.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <ksmedia.h>
#ifndef AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM
#define AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM 0x80000000
#endif
#ifndef AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY
#define AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY 0x08000000
#endif
#else
#include <alsa/asoundlib.h>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/opt.h>
#include <libswresample/swresample.h>
}

namespace monoflac {

namespace {

std::string toLowerStr(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

#ifndef _WIN32
bool openAlsaPcm(
    snd_pcm_t** handle,
    const std::string& device,
    unsigned int& sample_rate,
    unsigned int channels,
    snd_pcm_format_t& chosen_format) {
    int err = snd_pcm_open(handle, device.c_str(), SND_PCM_STREAM_PLAYBACK, 0);
    if (err < 0) {
        *handle = nullptr;
        return false;
    }

    const snd_pcm_format_t formats[] = {
        SND_PCM_FORMAT_FLOAT_LE,
        SND_PCM_FORMAT_S32_LE,
        SND_PCM_FORMAT_S16_LE,
    };

    snd_pcm_hw_params_t* hw = nullptr;
    snd_pcm_hw_params_alloca(&hw);

    bool configured = false;
    for (snd_pcm_format_t fmt : formats) {
        if (snd_pcm_hw_params_any(*handle, hw) < 0) continue;
        if (snd_pcm_hw_params_set_access(*handle, hw, SND_PCM_ACCESS_RW_INTERLEAVED) < 0) continue;
        if (snd_pcm_hw_params_set_format(*handle, hw, fmt) < 0) continue;
        if (snd_pcm_hw_params_set_channels(*handle, hw, channels) < 0) continue;

        unsigned int rate = sample_rate;
        if (snd_pcm_hw_params_set_rate_near(*handle, hw, &rate, nullptr) < 0) continue;

        unsigned int buffer_time = 120000;
        unsigned int period_time = 20000;
        snd_pcm_hw_params_set_buffer_time_near(*handle, hw, &buffer_time, nullptr);
        snd_pcm_hw_params_set_period_time_near(*handle, hw, &period_time, nullptr);

        if (snd_pcm_hw_params(*handle, hw) == 0) {
            sample_rate = rate;
            chosen_format = fmt;
            configured = true;
            break;
        }
    }

    if (!configured) {
        snd_pcm_close(*handle);
        *handle = nullptr;
        return false;
    }

    snd_pcm_prepare(*handle);
    return true;
}

bool writeAlsaFramesChunked(
    snd_pcm_t* pcm,
    const float* interleaved_f32,
    size_t num_frames,
    int channels,
    snd_pcm_format_t format,
    std::vector<int32_t>& s32_buf,
    std::vector<int16_t>& s16_buf,
    const std::atomic<bool>& interrupt1,
    const std::atomic<bool>& interrupt2,
    const std::atomic<bool>& interrupt3) {
    const size_t total_samples = num_frames * static_cast<size_t>(channels);
    const void* data_ptr = nullptr;
    size_t frame_bytes = 0;

    if (format == SND_PCM_FORMAT_FLOAT_LE) {
        data_ptr = interleaved_f32;
        frame_bytes = static_cast<size_t>(channels) * sizeof(float);
    } else if (format == SND_PCM_FORMAT_S32_LE) {
        s32_buf.resize(total_samples);
        for (size_t i = 0; i < total_samples; ++i) {
            long long scaled = std::llround(static_cast<double>(interleaved_f32[i]) * 2147483648.0);
            s32_buf[i] = static_cast<int32_t>(
                std::clamp(scaled, static_cast<long long>(INT32_MIN), static_cast<long long>(INT32_MAX)));
        }
        data_ptr = s32_buf.data();
        frame_bytes = static_cast<size_t>(channels) * sizeof(int32_t);
    } else {
        s16_buf.resize(total_samples);
        for (size_t i = 0; i < total_samples; ++i) {
            long long scaled = std::llround(static_cast<double>(interleaved_f32[i]) * 32768.0);
            s16_buf[i] = static_cast<int16_t>(
                std::clamp(scaled, static_cast<long long>(INT16_MIN), static_cast<long long>(INT16_MAX)));
        }
        data_ptr = s16_buf.data();
        frame_bytes = static_cast<size_t>(channels) * sizeof(int16_t);
    }

    const auto* byte_ptr = static_cast<const uint8_t*>(data_ptr);
    size_t remaining = num_frames;
    constexpr size_t kMaxSubChunk = 1024;  // ~23ms at 44.1kHz -> instant seek/pause response

    while (remaining > 0) {
        if (interrupt1.load() || interrupt2.load() || interrupt3.load()) {
            return true;
        }
        size_t chunk = std::min(remaining, kMaxSubChunk);
        snd_pcm_sframes_t written = snd_pcm_writei(pcm, byte_ptr, chunk);
        if (written < 0) {
            int rec = snd_pcm_recover(pcm, static_cast<int>(written), 1);
            if (rec < 0) {
                return false;
            }
            continue;
        }
        remaining -= static_cast<size_t>(written);
        byte_ptr += static_cast<size_t>(written) * frame_bytes;
    }
    return true;
}
#else  // _WIN32 (Native Windows WASAPI Core Audio Backend)

std::string wideToUtf8(const wchar_t* wstr) {
    if (!wstr || wstr[0] == L'\0') return "";
    int len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return "";
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), len);
    return out;
}

DWORD channelMaskForCount(int channels) {
    switch (channels) {
        case 1: return SPEAKER_FRONT_CENTER;
        case 2: return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        case 4: return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT;
        case 6: return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER |
                       SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT;
        case 8: return SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT | SPEAKER_FRONT_CENTER |
                       SPEAKER_LOW_FREQUENCY | SPEAKER_BACK_LEFT | SPEAKER_BACK_RIGHT |
                       SPEAKER_SIDE_LEFT | SPEAKER_SIDE_RIGHT;
        default: return 0;
    }
}

WAVEFORMATEXTENSIBLE makeFloatWaveFormat(unsigned int sample_rate, int channels) {
    WAVEFORMATEXTENSIBLE wfx{};
    wfx.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    wfx.Format.nChannels = static_cast<WORD>(channels);
    wfx.Format.nSamplesPerSec = sample_rate;
    wfx.Format.wBitsPerSample = 32;
    wfx.Format.nBlockAlign = static_cast<WORD>(channels * 4);
    wfx.Format.nAvgBytesPerSec = sample_rate * static_cast<DWORD>(wfx.Format.nBlockAlign);
    wfx.Format.cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);
    wfx.Samples.wValidBitsPerSample = 32;
    wfx.dwChannelMask = channelMaskForCount(channels);
    wfx.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    return wfx;
}

struct WasapiOut {
    bool com_inited = false;
    IMMDevice* device = nullptr;
    IAudioClient* client = nullptr;
    IAudioRenderClient* render = nullptr;
    UINT32 buffer_frames = 0;
    bool started = false;

    bool isOpen() const { return client != nullptr && render != nullptr; }

    bool open(const std::string& dev_spec, unsigned int desired_rate, int desired_channels,
              unsigned int& out_rate, int& out_channels) {
        close();
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            com_inited = true;
        } else if (hr != RPC_E_CHANGED_MODE) {
            return false;
        }

        IMMDeviceEnumerator* enumerator = nullptr;
        hr = CoCreateInstance(
            CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
            IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator));
        if (FAILED(hr) || !enumerator) {
            close();
            return false;
        }

        if (dev_spec.rfind("wasapi:", 0) == 0 && dev_spec.size() > 7) {
            std::wstring wid = utf8ToWide(dev_spec.substr(7));
            hr = enumerator->GetDevice(wid.c_str(), &device);
        } else {
            hr = enumerator->GetDefaultAudioEndpoint(eRender, eConsole, &device);
        }
        enumerator->Release();
        if (FAILED(hr) || !device) {
            close();
            return false;
        }

        hr = device->Activate(IID_IAudioClient, CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client));
        if (FAILED(hr) || !client) {
            close();
            return false;
        }

        constexpr REFERENCE_TIME kBufferDuration = 1200000;  // 120 ms in 100-ns units
        constexpr DWORD kAutoConvertFlags =
            AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;

        WAVEFORMATEXTENSIBLE wfx = makeFloatWaveFormat(desired_rate, desired_channels);
        hr = client->Initialize(
            AUDCLNT_SHAREMODE_SHARED,
            kAutoConvertFlags,
            kBufferDuration,
            0,
            reinterpret_cast<const WAVEFORMATEX*>(&wfx),
            nullptr);

        if (SUCCEEDED(hr)) {
            out_rate = desired_rate;
            out_channels = desired_channels;
        } else {
            // Fallback to endpoint mix format rate/channels (FFmpeg SwrContext resamples cleanly)
            WAVEFORMATEX* mix = nullptr;
            if (FAILED(client->GetMixFormat(&mix)) || !mix) {
                close();
                return false;
            }
            unsigned int mix_rate = mix->nSamplesPerSec > 0 ? mix->nSamplesPerSec : 48000;
            int mix_ch = mix->nChannels > 0 ? static_cast<int>(mix->nChannels) : 2;
            CoTaskMemFree(mix);

            WAVEFORMATEXTENSIBLE mix_wfx = makeFloatWaveFormat(mix_rate, mix_ch);
            hr = client->Initialize(
                AUDCLNT_SHAREMODE_SHARED,
                kAutoConvertFlags,
                kBufferDuration,
                0,
                reinterpret_cast<const WAVEFORMATEX*>(&mix_wfx),
                nullptr);
            if (FAILED(hr)) {
                close();
                return false;
            }
            out_rate = mix_rate;
            out_channels = mix_ch;
        }

        if (FAILED(client->GetBufferSize(&buffer_frames)) || buffer_frames == 0) {
            close();
            return false;
        }

        hr = client->GetService(IID_IAudioRenderClient, reinterpret_cast<void**>(&render));
        if (FAILED(hr) || !render) {
            close();
            return false;
        }

        if (FAILED(client->Start())) {
            close();
            return false;
        }
        started = true;
        return true;
    }

    bool writeFramesChunked(
        const float* interleaved_f32,
        size_t num_frames,
        int channels,
        const std::atomic<bool>& interrupt1,
        const std::atomic<bool>& interrupt2,
        const std::atomic<bool>& interrupt3) {
        if (!isOpen()) return false;
        const size_t frame_bytes = static_cast<size_t>(channels) * sizeof(float);
        size_t offset = 0;

        while (offset < num_frames) {
            if (interrupt1.load() || interrupt2.load() || interrupt3.load()) {
                return true;
            }
            UINT32 padding = 0;
            HRESULT hr = client->GetCurrentPadding(&padding);
            if (FAILED(hr)) return false;

            UINT32 avail = (buffer_frames > padding) ? (buffer_frames - padding) : 0;
            if (avail == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
                continue;
            }

            UINT32 chunk = static_cast<UINT32>(std::min<size_t>(num_frames - offset, avail));
            BYTE* dst = nullptr;
            hr = render->GetBuffer(chunk, &dst);
            if (FAILED(hr) || !dst) return false;

            std::memcpy(dst, interleaved_f32 + offset * static_cast<size_t>(channels),
                        static_cast<size_t>(chunk) * frame_bytes);
            hr = render->ReleaseBuffer(chunk, 0);
            if (FAILED(hr)) return false;

            offset += chunk;
        }
        return true;
    }

    void dropAndPrepare() {
        if (!client) return;
        const bool was_started = started;
        if (was_started) {
            client->Stop();
        }
        client->Reset();
        if (was_started) {
            started = SUCCEEDED(client->Start());
        }
    }

    void pause() {
        if (!client) return;
        client->Stop();
        client->Reset();
        started = false;
    }

    void resume() {
        if (!client || started) return;
        if (SUCCEEDED(client->Start())) {
            started = true;
        }
    }

    void drain() {
        if (!client || !started) return;
        for (int i = 0; i < 30; ++i) {
            UINT32 padding = 0;
            if (FAILED(client->GetCurrentPadding(&padding)) || padding == 0) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }

    UINT32 currentPadding() const {
        if (!client || !started) return 0;
        UINT32 padding = 0;
        if (FAILED(client->GetCurrentPadding(&padding))) return 0;
        return padding;
    }

    void close(bool should_drain = false) {
        if (client) {
            if (should_drain) drain();
            client->Stop();
            started = false;
        }
        if (render) {
            render->Release();
            render = nullptr;
        }
        if (client) {
            client->Release();
            client = nullptr;
        }
        if (device) {
            device->Release();
            device = nullptr;
        }
        buffer_frames = 0;
        if (com_inited) {
            CoUninitialize();
            com_inited = false;
        }
    }
};
#endif  // _WIN32

bool performFfmpegSeek(
    AVFormatContext* fmt_ctx,
    AVCodecContext* codec_ctx,
    SwrContext* swr_ctx,
    AVStream* stream,
    int audio_idx,
    double target_sec) {
    const double tb = av_q2d(stream->time_base);
    int ret = -1;

    if (tb > 0.0) {
        const int64_t stream_start =
            (stream->start_time != AV_NOPTS_VALUE) ? stream->start_time : 0;
        const int64_t ts = stream_start + static_cast<int64_t>(target_sec / tb);
        ret = avformat_seek_file(fmt_ctx, audio_idx, INT64_MIN, ts, ts, 0);
        if (ret < 0) {
            ret = av_seek_frame(fmt_ctx, audio_idx, ts, AVSEEK_FLAG_BACKWARD);
        }
    }

    if (ret < 0) {
        const int64_t global_ts = static_cast<int64_t>(target_sec * AV_TIME_BASE);
        ret = avformat_seek_file(fmt_ctx, -1, INT64_MIN, global_ts, global_ts, 0);
        if (ret < 0) {
            ret = av_seek_frame(fmt_ctx, -1, global_ts, AVSEEK_FLAG_BACKWARD);
        }
    }

    avcodec_flush_buffers(codec_ctx);
    if (swr_ctx) {
        swr_init(swr_ctx);
    }
    return ret >= 0;
}

bool looksLikeUsbDac(const std::string& text) {
    std::string low = toLowerStr(text);
    for (const char* kw : {
             "dac", "usb-audio", "usb audio", "alsa_output.usb-", "hifi",
             "dragonfly", "topping", "fiio", "schiit", "ifi", "chord",
             "jm6", "moondrop", "ibasso", "hiby", "shanling", "cx31993", "cs43131"}) {
        if (low.find(kw) != std::string::npos) return true;
    }
    return false;
}

std::string makeShortDeviceLabel(const std::string& desc, bool is_dac) {
    std::string clean = desc;
    for (const char* suffix : {" Analog Stereo", " Digital Stereo (HDMI)", " Controller", " Pro"}) {
        auto pos = clean.find(suffix);
        if (pos != std::string::npos && pos > 2) {
            clean = clean.substr(0, pos);
        }
    }
    // UTF-8 safe truncation to max 22 bytes without splitting multi-byte codepoints
    if (clean.size() > 22) {
        size_t cut = 22;
        while (cut > 0 && (static_cast<unsigned char>(clean[cut]) & 0xC0) == 0x80) {
            --cut;
        }
        clean = clean.substr(0, cut);
    }
    if (is_dac) return "DAC (" + clean + ")";
    return clean;
}

#ifndef _WIN32
std::string runPactlListSinks() {
    FILE* pipe = popen("LC_ALL=C pactl list sinks 2>/dev/null", "r");
    if (!pipe) return "";
    std::string out;
    char buf[4096];
    while (size_t n = std::fread(buf, 1, sizeof(buf), pipe)) {
        out.append(buf, n);
    }
    pclose(pipe);
    return out;
}
#endif

}  // namespace

std::vector<AudioDeviceInfo> parsePactlSinksOutput(const std::string& output) {
    std::vector<AudioDeviceInfo> sinks;
    std::istringstream iss(output);
    std::string line;

    bool in_sink = false;
    std::string sink_name;
    std::string sink_desc;
    std::string alsa_card;
    std::string alsa_dev;

    auto flushSink = [&]() {
        if (!in_sink || sink_name.empty()) return;
        std::string desc = sink_desc.empty() ? sink_name : sink_desc;
        bool is_dac = looksLikeUsbDac(sink_name + " " + desc);
        std::string hw_key;
        if (!alsa_card.empty()) {
            hw_key = "hw:" + alsa_card + "," + (alsa_dev.empty() ? "0" : alsa_dev);
        }
        AudioDeviceInfo info;
        info.device = "pipewire:NODE=" + sink_name;
        info.name = (is_dac ? "[DAC] " : "[PipeWire] ") + desc;
        info.short_label = makeShortDeviceLabel(desc, is_dac);
        info.alsa_hw_key = hw_key;
        info.is_dac = is_dac;
        info.is_default = false;
        info.is_pipewire = true;
        sinks.push_back(std::move(info));
    };

    auto stripQuotes = [](std::string v) {
        while (!v.empty() && (v.front() == ' ' || v.front() == '\t' || v.front() == '"')) v.erase(v.begin());
        while (!v.empty() && (v.back() == ' ' || v.back() == '\t' || v.back() == '"' || v.back() == '\r')) v.pop_back();
        return v;
    };

    while (std::getline(iss, line)) {
        if (line.rfind("Sink #", 0) == 0) {
            flushSink();
            in_sink = true;
            sink_name.clear();
            sink_desc.clear();
            alsa_card.clear();
            alsa_dev.clear();
            continue;
        }
        if (!in_sink) continue;

        auto trimmed = line;
        while (!trimmed.empty() && (trimmed.front() == ' ' || trimmed.front() == '\t')) trimmed.erase(trimmed.begin());
        while (!trimmed.empty() && (trimmed.back() == '\r' || trimmed.back() == '\n')) trimmed.pop_back();

        if (trimmed.rfind("Name:", 0) == 0) {
            sink_name = stripQuotes(trimmed.substr(5));
        } else if (trimmed.rfind("Description:", 0) == 0) {
            sink_desc = stripQuotes(trimmed.substr(12));
        } else if (trimmed.rfind("alsa.card =", 0) == 0) {
            alsa_card = stripQuotes(trimmed.substr(11));
        } else if (trimmed.rfind("alsa.device =", 0) == 0) {
            alsa_dev = stripQuotes(trimmed.substr(13));
        }
    }
    flushSink();
    return sinks;
}

std::vector<AudioDeviceInfo> getAvailableAudioDevices() {
    std::vector<AudioDeviceInfo> devices;
#ifdef _WIN32
    devices.push_back({"default", "System Default (Auto)", "Auto", "", false, true, false});

    bool com_inited = false;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (SUCCEEDED(hr)) {
        com_inited = true;
    } else if (hr != RPC_E_CHANGED_MODE) {
        return devices;
    }

    IMMDeviceEnumerator* enumerator = nullptr;
    hr = CoCreateInstance(
        CLSID_MMDeviceEnumerator, nullptr, CLSCTX_ALL,
        IID_IMMDeviceEnumerator, reinterpret_cast<void**>(&enumerator));
    if (SUCCEEDED(hr) && enumerator) {
        IMMDeviceCollection* collection = nullptr;
        if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) && collection) {
            UINT count = 0;
            collection->GetCount(&count);
            std::vector<AudioDeviceInfo> dacs;
            std::vector<AudioDeviceInfo> others;
            for (UINT i = 0; i < count; ++i) {
                IMMDevice* dev = nullptr;
                if (FAILED(collection->Item(i, &dev)) || !dev) continue;

                LPWSTR wid = nullptr;
                std::string id_utf8;
                if (SUCCEEDED(dev->GetId(&wid)) && wid) {
                    id_utf8 = wideToUtf8(wid);
                    CoTaskMemFree(wid);
                }

                std::string friendly;
                IPropertyStore* props = nullptr;
                if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, &props)) && props) {
                    PROPVARIANT var;
                    PropVariantInit(&var);
                    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &var)) &&
                        var.vt == VT_LPWSTR && var.pwszVal) {
                        friendly = wideToUtf8(var.pwszVal);
                    }
                    PropVariantClear(&var);
                    props->Release();
                }
                dev->Release();

                if (id_utf8.empty()) continue;
                if (friendly.empty()) friendly = id_utf8;

                bool is_dac = looksLikeUsbDac(friendly);
                AudioDeviceInfo info;
                info.device = "wasapi:" + id_utf8;
                info.name = (is_dac ? "[DAC] " : "[WASAPI] ") + friendly;
                info.short_label = makeShortDeviceLabel(friendly, is_dac);
                info.is_dac = is_dac;
                info.is_default = false;
                info.is_pipewire = false;
                if (is_dac) dacs.push_back(std::move(info));
                else others.push_back(std::move(info));
            }
            for (auto& d : dacs) devices.push_back(std::move(d));
            for (auto& o : others) devices.push_back(std::move(o));
            collection->Release();
        }
        enumerator->Release();
    }

    if (com_inited) {
        CoUninitialize();
    }
    return devices;
#else
    devices.push_back({"default", "System Default (Auto)", "Auto", "", false, true, true});

    // 1. Live PipeWire sinks (supports targeting USB DACs & internal outputs with zero EBUSY)
    auto pw_sinks = parsePactlSinksOutput(runPactlListSinks());
    std::map<std::string, std::string> hw_to_pw;
    // Put DACs first for convenience
    for (const auto& s : pw_sinks) {
        if (!s.alsa_hw_key.empty()) hw_to_pw[s.alsa_hw_key] = s.device;
        if (s.is_dac) devices.push_back(s);
    }
    for (const auto& s : pw_sinks) {
        if (!s.is_dac) devices.push_back(s);
    }

    // 2. Direct ALSA hardware cards (only add cards not already exposed via PipeWire, or as Direct ALSA fallback)
    std::map<int, std::string> card_names;
    {
        std::ifstream f("/proc/asound/cards");
        std::string line;
        static const std::regex kCardRe(R"(\s*(\d+)\s+\[([^\]]+)\]:\s+(.*))");
        while (std::getline(f, line)) {
            std::smatch m;
            if (std::regex_match(line, m, kCardRe)) {
                card_names[std::stoi(m[1].str())] = m[3].str();
            }
        }
    }

    {
        std::ifstream f("/proc/asound/pcm");
        std::string line;
        while (std::getline(f, line)) {
            if (line.find("playback") == std::string::npos) continue;
            auto colon1 = line.find(':');
            if (colon1 == std::string::npos) continue;
            std::string card_dev = line.substr(0, colon1);
            auto colon2 = line.find(':', colon1 + 1);
            std::string dev_name = (colon2 != std::string::npos)
                ? line.substr(colon1 + 1, colon2 - colon1 - 1)
                : line.substr(colon1 + 1);

            auto dash = card_dev.find('-');
            if (dash == std::string::npos) continue;
            try {
                int c = std::stoi(card_dev.substr(0, dash));
                int d = std::stoi(card_dev.substr(dash + 1));
                std::string hw_id = "hw:" + std::to_string(c) + "," + std::to_string(d);
                if (hw_to_pw.count(hw_id)) {
                    // Already represented by a live PipeWire sink without EBUSY conflict
                    continue;
                }
                std::string card_desc = card_names.count(c) ? card_names[c] : ("Card " + std::to_string(c));
                bool is_dac = looksLikeUsbDac(card_desc + " " + dev_name);
                std::string prefix = is_dac ? "[DAC Direct] " : "[ALSA] ";
                devices.push_back({
                    hw_id,
                    prefix + dev_name + " (" + card_desc + ")",
                    (is_dac ? "DAC (" : "ALSA (") + hw_id + ")",
                    hw_id,
                    is_dac,
                    false,
                    false
                });
            } catch (...) {
            }
        }
    }

    return devices;
#endif
}

double volumeToLinearGain(double volume) {
    if (!(volume > 0.0)) return 0.0;
    if (volume >= 0.9999) return 1.0;
    return volume * volume * volume;
}

AudioEngine::AudioEngine() = default;

AudioEngine::~AudioEngine() {
    stop();
}

void AudioEngine::setOnEos(std::function<void()> cb) {
    std::lock_guard<std::mutex> lock(cb_mutex_);
    on_eos_ = std::move(cb);
}

void AudioEngine::setOnStateChanged(std::function<void(PlaybackState)> cb) {
    std::lock_guard<std::mutex> lock(cb_mutex_);
    on_state_changed_ = std::move(cb);
}

void AudioEngine::setOnError(std::function<void(const std::string&)> cb) {
    std::lock_guard<std::mutex> lock(cb_mutex_);
    on_error_ = std::move(cb);
}

void AudioEngine::setOnTypedError(std::function<void(AudioErrorKind, const std::string&)> cb) {
    std::lock_guard<std::mutex> lock(cb_mutex_);
    on_typed_error_ = std::move(cb);
}

void AudioEngine::setOnOutputFallback(std::function<void(const std::string&)> cb) {
    std::lock_guard<std::mutex> lock(cb_mutex_);
    on_output_fallback_ = std::move(cb);
}

void AudioEngine::notifyState(PlaybackState st) {
    state_.store(st);
    std::function<void(PlaybackState)> cb;
    {
        std::lock_guard<std::mutex> lock(cb_mutex_);
        cb = on_state_changed_;
    }
    if (cb) cb(st);
}

void AudioEngine::notifyError(AudioErrorKind kind, const std::string& msg) {
    std::function<void(const std::string&)> cb;
    std::function<void(AudioErrorKind, const std::string&)> typed_cb;
    {
        std::lock_guard<std::mutex> lock(cb_mutex_);
        cb = on_error_;
        typed_cb = on_typed_error_;
    }
    if (cb) cb(msg);
    if (typed_cb) typed_cb(kind, msg);
}

void AudioEngine::notifyOutputFallback(const std::string& dev) {
    std::function<void(const std::string&)> cb;
    {
        std::lock_guard<std::mutex> lock(cb_mutex_);
        cb = on_output_fallback_;
    }
    if (cb) cb(dev);
}

void AudioEngine::stopThread() {
    playback_gen_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(pause_mutex_);
        stop_requested_.store(true);
        pause_requested_.store(false);
    }
    pause_cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    {
        std::lock_guard<std::mutex> lock(pause_mutex_);
        stop_requested_.store(false);
        worker_active_ = false;
    }
}

bool AudioEngine::load(const std::string& file_path, bool auto_play, double start_sec) {
    stopThread();
    {
        std::lock_guard<std::mutex> lock(device_mutex_);
        current_file_ = file_path;
    }
    const uint64_t gen = playback_gen_.fetch_add(1) + 1;
    position_sec_.store(std::max(0.0, start_sec));
    duration_sec_.store(0.0);
    eq_.resetFilterState();
    spatial_.resetState();

    {
        std::lock_guard<std::mutex> lock(pause_mutex_);
        pause_requested_.store(!auto_play);
        seek_requested_.store(false);
        worker_active_ = true;
    }
    notifyState(auto_play ? PlaybackState::Playing : PlaybackState::Paused);

    std::string dev = outputDevice();
    worker_ = std::thread(&AudioEngine::playbackLoop, this, gen, file_path, std::max(0.0, start_sec), dev);
    return true;
}

void AudioEngine::play() {
    bool transitioned = false;
    {
        std::lock_guard<std::mutex> lock(pause_mutex_);
        if (worker_active_ && state_.load() == PlaybackState::Paused) {
            pause_requested_.store(false);
            transitioned = true;
        }
    }
    if (transitioned) {
        pause_cv_.notify_all();
        notifyState(PlaybackState::Playing);
    }
}

void AudioEngine::pause() {
    bool transitioned = false;
    {
        std::lock_guard<std::mutex> lock(pause_mutex_);
        if (worker_active_ && state_.load() == PlaybackState::Playing) {
            pause_requested_.store(true);
            transitioned = true;
        }
    }
    if (transitioned) {
        pause_cv_.notify_all();
        notifyState(PlaybackState::Paused);
    }
}

void AudioEngine::stop() {
    stopThread();
    eq_.resetFilterState();
    spatial_.resetState();
    position_sec_.store(0.0);
    notifyState(PlaybackState::Stopped);
}

void AudioEngine::seek(double position_sec) {
    double clamped = std::max(0.0, position_sec);
    double dur = duration_sec_.load();
    if (dur > 0.0) clamped = std::min(clamped, dur);
    {
        std::lock_guard<std::mutex> lock(pause_mutex_);
        if (!worker_active_) return;
        seek_target_sec_.store(clamped);
        seek_requested_.store(true);
        position_sec_.store(clamped);
    }
    pause_cv_.notify_all();
}

void AudioEngine::setVolume(double volume) {
    volume_.store(std::clamp(volume, 0.0, 1.0));
}

void AudioEngine::setOutputDevice(const std::string& device) {
    double cur_pos = position();
    bool was_playing = isPlaying();
    bool was_active = (state_.load() != PlaybackState::Stopped);
    if (was_active) {
        stopThread();
    }
    std::string file_copy;
    {
        std::lock_guard<std::mutex> lock(device_mutex_);
        output_device_ = device.empty() ? "default" : device;
        file_copy = current_file_;
    }
    if (!file_copy.empty() && was_active) {
        load(file_copy, was_playing, cur_pos);
    }
}

std::string AudioEngine::outputDevice() const {
    std::lock_guard<std::mutex> lock(device_mutex_);
    return output_device_;
}

void AudioEngine::playbackLoop(uint64_t gen, std::string file_path, double start_sec, std::string device) {
    AVFormatContext* fmt_ctx = nullptr;
    AVCodecContext* codec_ctx = nullptr;
    SwrContext* swr_ctx = nullptr;
    AVPacket* pkt = nullptr;
    AVFrame* frame = nullptr;
#ifdef _WIN32
    WasapiOut wasapi;
#else
    snd_pcm_t* pcm = nullptr;
#endif
    const bool use_null_sink = (device == "null");
    bool output_fatal_error = false;

    auto finishStopped = [&](bool fire_eos) {
        bool is_current = false;
        {
            std::lock_guard<std::mutex> lock(pause_mutex_);
            is_current = (gen == playback_gen_.load());
            if (is_current) {
                worker_active_ = false;
            }
        }
        if (is_current) {
            notifyState(PlaybackState::Stopped);
            if (fire_eos) {
                std::function<void()> eos_cb;
                {
                    std::lock_guard<std::mutex> lock(cb_mutex_);
                    eos_cb = on_eos_;
                }
                if (eos_cb) eos_cb();
            }
        }
    };

    auto cleanup = [&]() {
        const bool should_drain = !stop_requested_.load() && !output_fatal_error;
#ifdef _WIN32
        wasapi.close(should_drain);
#else
        if (pcm) {
            if (should_drain) {
                snd_pcm_drain(pcm);
            } else {
                snd_pcm_drop(pcm);
            }
            snd_pcm_close(pcm);
            pcm = nullptr;
        }
#endif
        if (swr_ctx) swr_free(&swr_ctx);
        if (frame) av_frame_free(&frame);
        if (pkt) av_packet_free(&pkt);
        if (codec_ctx) avcodec_free_context(&codec_ctx);
        if (fmt_ctx) avformat_close_input(&fmt_ctx);
    };

    if (avformat_open_input(&fmt_ctx, file_path.c_str(), nullptr, nullptr) < 0) {
        notifyError(AudioErrorKind::FileDecode, "Cannot open file: " + file_path);
        finishStopped(false);
        return;
    }

    if (avformat_find_stream_info(fmt_ctx, nullptr) < 0) {
        cleanup();
        notifyError(AudioErrorKind::FileDecode, "Cannot read audio stream info");
        finishStopped(false);
        return;
    }

    int audio_idx = av_find_best_stream(fmt_ctx, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
    if (audio_idx < 0) {
        cleanup();
        notifyError(AudioErrorKind::FileDecode, "No audio stream found");
        finishStopped(false);
        return;
    }

    AVStream* stream = fmt_ctx->streams[audio_idx];
    const AVCodec* codec = avcodec_find_decoder(stream->codecpar->codec_id);
    if (!codec) {
        cleanup();
        notifyError(AudioErrorKind::FileDecode, "Unsupported audio codec");
        finishStopped(false);
        return;
    }

    codec_ctx = avcodec_alloc_context3(codec);
    AVDictionary* codec_opts = nullptr;
    if (stream->codecpar->codec_id == AV_CODEC_ID_AC3 ||
        stream->codecpar->codec_id == AV_CODEC_ID_EAC3) {
        // Disable Dolby DRC attenuation so Atmos/E-AC3 plays at full dynamic loudness.
        av_dict_set(&codec_opts, "drc_scale", "0", 0);
    }
    const bool codec_ok =
        codec_ctx &&
        avcodec_parameters_to_context(codec_ctx, stream->codecpar) >= 0 &&
        avcodec_open2(codec_ctx, codec, codec_opts ? &codec_opts : nullptr) >= 0;
    av_dict_free(&codec_opts);
    if (!codec_ok) {
        cleanup();
        notifyError(AudioErrorKind::FileDecode, "Failed to initialize audio decoder");
        finishStopped(false);
        return;
    }

    double dur = 0.0;
    if (fmt_ctx->duration > 0) {
        dur = static_cast<double>(fmt_ctx->duration) / AV_TIME_BASE;
    } else if (stream->duration > 0) {
        dur = stream->duration * av_q2d(stream->time_base);
    }
    duration_sec_.store(dur);

    const int src_rate = codec_ctx->sample_rate > 0 ? codec_ctx->sample_rate : 44100;
    const int src_channels = codec_ctx->ch_layout.nb_channels > 0 ? codec_ctx->ch_layout.nb_channels : 2;
    const bool need_downmix = (src_channels > 2);
    const bool is_dolby_multich =
        need_downmix &&
        (stream->codecpar->codec_id == AV_CODEC_ID_EAC3 ||
         stream->codecpar->codec_id == AV_CODEC_ID_AC3 ||
         stream->codecpar->codec_id == AV_CODEC_ID_TRUEHD);
    spatial_.setMultichannelMakeupGain(is_dolby_multich ? 1.78f : 1.0f);  // +5.0 dB for Dolby -18 LUFS tracks
    const int target_out_channels = need_downmix ? 2 : src_channels;
    int out_channels = target_out_channels;
    unsigned int out_rate = static_cast<unsigned int>(src_rate);
#ifndef _WIN32
    snd_pcm_format_t alsa_fmt = SND_PCM_FORMAT_FLOAT_LE;
#endif

    if (!use_null_sink) {
#ifdef _WIN32
        bool opened = wasapi.open(device, out_rate, out_channels, out_rate, out_channels);
        if (!opened) {
            if (device != "default") {
                out_rate = static_cast<unsigned int>(src_rate);
                out_channels = target_out_channels;
                if (!wasapi.open("default", out_rate, out_channels, out_rate, out_channels)) {
                    cleanup();
                    notifyError(AudioErrorKind::OutputDevice, "Failed to open Windows WASAPI audio output");
                    finishStopped(false);
                    return;
                }
                device = "default";
                bool is_current = (gen == playback_gen_.load() && !stop_requested_.load());
                if (is_current) {
                    {
                        std::lock_guard<std::mutex> lock(device_mutex_);
                        output_device_ = "default";
                    }
                    notifyOutputFallback("default");
                }
            } else {
                cleanup();
                notifyError(AudioErrorKind::OutputDevice, "Failed to open Windows WASAPI audio output");
                finishStopped(false);
                return;
            }
        }
#else
        bool opened = openAlsaPcm(&pcm, device, out_rate, static_cast<unsigned int>(out_channels), alsa_fmt);

        // If raw hw:X,Y failed (e.g. -EBUSY under PipeWire or format mismatch),
        // try plughw:X,Y then the matching PipeWire sink node before giving up on the chosen device!
        if (!opened && device.rfind("hw:", 0) == 0) {
            out_rate = static_cast<unsigned int>(src_rate);
            opened = openAlsaPcm(&pcm, "plug" + device, out_rate, static_cast<unsigned int>(out_channels), alsa_fmt);
            if (!opened) {
                auto pw_sinks = parsePactlSinksOutput(runPactlListSinks());
                for (const auto& s : pw_sinks) {
                    if (s.alsa_hw_key == device) {
                        out_rate = static_cast<unsigned int>(src_rate);
                        if (openAlsaPcm(&pcm, s.device, out_rate, static_cast<unsigned int>(out_channels), alsa_fmt)) {
                            opened = true;
                            break;
                        }
                    }
                }
            }
        }

        if (!opened) {
            if (device != "default") {
                out_rate = static_cast<unsigned int>(src_rate);
                if (!openAlsaPcm(&pcm, "default", out_rate, static_cast<unsigned int>(out_channels), alsa_fmt)) {
                    cleanup();
                    notifyError(AudioErrorKind::OutputDevice, "Failed to open audio output");
                    finishStopped(false);
                    return;
                }
                device = "default";
                bool is_current = (gen == playback_gen_.load() && !stop_requested_.load());
                if (is_current) {
                    {
                        std::lock_guard<std::mutex> lock(device_mutex_);
                        output_device_ = "default";
                    }
                    notifyOutputFallback("default");
                }
            } else {
                cleanup();
                notifyError(AudioErrorKind::OutputDevice, "Failed to open PipeWire/ALSA audio output");
                finishStopped(false);
                return;
            }
        }
#endif
    }

    auto rebuildSwrContext = [&]() -> bool {
        if (swr_ctx) {
            swr_free(&swr_ctx);
        }
        AVChannelLayout in_layout{};
        if (codec_ctx->ch_layout.nb_channels > 0) {
            av_channel_layout_copy(&in_layout, &codec_ctx->ch_layout);
        } else {
            av_channel_layout_default(&in_layout, src_channels);
        }

        AVChannelLayout out_layout{};
        if (need_downmix || out_channels == in_layout.nb_channels) {
            // Preserve full discrete multichannel layout so SpatialDSP renders binaural / BS.775 fold-down
            av_channel_layout_copy(&out_layout, &in_layout);
        } else {
            av_channel_layout_default(&out_layout, out_channels);
        }

        bool ok = (swr_alloc_set_opts2(
                       &swr_ctx,
                       &out_layout, AV_SAMPLE_FMT_FLT, static_cast<int>(out_rate),
                       &in_layout, codec_ctx->sample_fmt, src_rate,
                       0, nullptr) >= 0 &&
                   swr_init(swr_ctx) >= 0);
        av_channel_layout_uninit(&in_layout);
        av_channel_layout_uninit(&out_layout);
        if (!ok && swr_ctx) {
            swr_free(&swr_ctx);
        }
        return ok;
    };

    if (!rebuildSwrContext()) {
        cleanup();
        notifyError(AudioErrorKind::FileDecode, "Failed to initialize audio converter");
        finishStopped(false);
        return;
    }

    double current_pos_sec = 0.0;
    double discard_until_sec = -1.0;
    double last_reported_pos = 0.0;

    if (start_sec > 0.0) {
        performFfmpegSeek(fmt_ctx, codec_ctx, swr_ctx, stream, audio_idx, start_sec);
        eq_.resetFilterState();
        spatial_.resetState();
        current_pos_sec = start_sec;
        discard_until_sec = start_sec;
        last_reported_pos = start_sec;
        position_sec_.store(start_sec);
    }

    pkt = av_packet_alloc();
    frame = av_frame_alloc();

    std::vector<float> pcm_buf;
    std::vector<float> multich_buf;
    pcm_buf.reserve(static_cast<size_t>(4096 * std::max(1, out_channels)));
    if (need_downmix) {
        multich_buf.reserve(static_cast<size_t>(4096 * src_channels));
    }
#ifndef _WIN32
    std::vector<int32_t> s32_buf;
    std::vector<int16_t> s16_buf;
#endif

    const double tb = av_q2d(stream->time_base);
    const int64_t stream_start = (stream->start_time != AV_NOPTS_VALUE) ? stream->start_time : 0;

    bool reached_eof = false;
    bool has_pending_pkt = false;

    auto reportPlaybackPosition = [&](double raw_pos_sec) {
        if (seek_requested_.load()) return;
        double delay_sec = 0.0;
        if (!use_null_sink && out_rate > 0) {
#ifdef _WIN32
            const UINT32 padding = wasapi.currentPadding();
            if (padding > 0) {
                delay_sec = static_cast<double>(padding) / static_cast<double>(out_rate);
            }
#else
            snd_pcm_sframes_t delay = 0;
            if (pcm && snd_pcm_delay(pcm, &delay) == 0 && delay > 0) {
                delay_sec = static_cast<double>(delay) / static_cast<double>(out_rate);
            }
#endif
        }
        double compensated = std::max(0.0, raw_pos_sec - delay_sec);
        if (compensated < last_reported_pos) {
            compensated = last_reported_pos;
        } else {
            last_reported_pos = compensated;
        }
        position_sec_.store(compensated);
    };

    auto handleOutputError = [&]() -> bool {
        if (stop_requested_.load()) {
            return false;
        }
        if (device != "default") {
            const unsigned int prev_rate = out_rate;
            const int prev_channels = out_channels;
            unsigned int new_rate = static_cast<unsigned int>(src_rate);
            int new_channels = target_out_channels;
#ifdef _WIN32
            wasapi.close(false);
            bool fallback_ok = wasapi.open("default", new_rate, new_channels, new_rate, new_channels);
#else
            if (pcm) {
                snd_pcm_drop(pcm);
                snd_pcm_close(pcm);
                pcm = nullptr;
            }
            bool fallback_ok = openAlsaPcm(
                &pcm, "default", new_rate, static_cast<unsigned int>(new_channels), alsa_fmt);
#endif
            if (fallback_ok) {
                out_rate = new_rate;
                out_channels = new_channels;
                if (out_rate != prev_rate || out_channels != prev_channels) {
                    if (!rebuildSwrContext()) {
                        output_fatal_error = true;
#ifdef _WIN32
                        wasapi.close(false);
#else
                        if (pcm) {
                            snd_pcm_drop(pcm);
                            snd_pcm_close(pcm);
                            pcm = nullptr;
                        }
#endif
                        notifyError(AudioErrorKind::OutputDevice, "Audio output disconnected or failed");
                        return false;
                    }
                }
                device = "default";
                const bool is_current = (gen == playback_gen_.load() && !stop_requested_.load());
                if (is_current) {
                    {
                        std::lock_guard<std::mutex> lock(device_mutex_);
                        output_device_ = "default";
                    }
                    notifyOutputFallback("default");
                }
                if (has_pending_pkt) {
                    av_packet_unref(pkt);
                    has_pending_pkt = false;
                }
                const double resume_pos = std::max(0.0, current_pos_sec);
                performFfmpegSeek(fmt_ctx, codec_ctx, swr_ctx, stream, audio_idx, resume_pos);
                eq_.resetFilterState();
                spatial_.resetState();
                current_pos_sec = resume_pos;
                discard_until_sec = resume_pos;
                last_reported_pos = resume_pos;
                reached_eof = false;
                if (!seek_requested_.load()) {
                    position_sec_.store(resume_pos);
                }
                return true;
            }
        }

        output_fatal_error = true;
#ifdef _WIN32
        wasapi.close(false);
#else
        if (pcm) {
            snd_pcm_drop(pcm);
            snd_pcm_close(pcm);
            pcm = nullptr;
        }
#endif
        notifyError(AudioErrorKind::OutputDevice, "Audio output disconnected or failed");
        return false;
    };

    enum class DrainStatus { Ok, Stopped, OutputError };

    auto drainDecodedFrames = [&]() -> DrainStatus {
        while (!stop_requested_.load() && !seek_requested_.load() && !pause_requested_.load()) {
            int dec_ret = avcodec_receive_frame(codec_ctx, frame);
            if (dec_ret == AVERROR(EAGAIN) || dec_ret == AVERROR_EOF) {
                return DrainStatus::Ok;
            }
            if (dec_ret < 0) {
                return DrainStatus::Ok;
            }

            double frame_pos = current_pos_sec;
            if (frame->best_effort_timestamp != AV_NOPTS_VALUE && tb > 0.0) {
                double ts_sec = (frame->best_effort_timestamp - stream_start) * tb;
                if (ts_sec >= 0.0) frame_pos = ts_sec;
            }

            double frame_dur = (src_rate > 0)
                ? (static_cast<double>(frame->nb_samples) / static_cast<double>(src_rate))
                : 0.0;

            if (discard_until_sec >= 0.0) {
                if (frame_pos + frame_dur < discard_until_sec - 0.04) {
                    current_pos_sec = frame_pos + frame_dur;
                    continue;
                }
                discard_until_sec = -1.0;
            }

            current_pos_sec = frame_pos;
            reportPlaybackPosition(current_pos_sec);

            int max_out_samples = av_rescale_rnd(
                swr_get_delay(swr_ctx, src_rate) + frame->nb_samples,
                static_cast<int64_t>(out_rate),
                src_rate,
                AV_ROUND_UP);
            if (max_out_samples <= 0) continue;

            int converted = 0;
            if (need_downmix && out_channels == 2) {
                multich_buf.resize(static_cast<size_t>(max_out_samples) * static_cast<size_t>(src_channels));
                uint8_t* out_planes[1] = {reinterpret_cast<uint8_t*>(multich_buf.data())};
                converted = swr_convert(
                    swr_ctx,
                    out_planes,
                    max_out_samples,
                    const_cast<const uint8_t**>(frame->extended_data),
                    frame->nb_samples);
            } else {
                pcm_buf.resize(static_cast<size_t>(max_out_samples) * static_cast<size_t>(out_channels));
                uint8_t* out_planes[1] = {reinterpret_cast<uint8_t*>(pcm_buf.data())};
                converted = swr_convert(
                    swr_ctx,
                    out_planes,
                    max_out_samples,
                    const_cast<const uint8_t**>(frame->extended_data),
                    frame->nb_samples);
            }

            if (converted > 0) {
                const size_t n_frames = static_cast<size_t>(converted);

                // 0. Spatial DSP / Binaural Virtual Surround (before EQ & volume).
                // For multichannel (>2ch), always render to stereo (binaural ON / BS.775 OFF).
                // For 2.0 stereo, run in-place only when enabled or crossfading out (bit-perfect when OFF).
                if (need_downmix && out_channels == 2) {
                    pcm_buf.resize(n_frames * 2);
                    spatial_.processToStereo(
                        multich_buf.data(), src_channels, pcm_buf.data(), converted, static_cast<int>(out_rate));
                } else if (src_channels == 2 && out_channels == 2 &&
                           spatial_.needsStereoProcessing()) {
                    spatial_.processToStereo(
                        pcm_buf.data(), 2, pcm_buf.data(), converted, static_cast<int>(out_rate));
                }

                // 1. Apply 10-band EQ only if enabled (true bit-perfect bypass when OFF!)
                eq_.processInterleaved(pcm_buf.data(), n_frames, static_cast<int>(out_rate), out_channels);

                // 2. Apply single-stage perceptual volume only if < 1.0 (unity gain = zero sample alteration!)
                const float gain = static_cast<float>(volumeToLinearGain(volume_.load()));
                if (gain < 0.9999f) {
                    const size_t n_samples = n_frames * static_cast<size_t>(out_channels);
                    for (size_t i = 0; i < n_samples; ++i) {
                        pcm_buf[i] *= gain;
                    }
                }

                // 3. Write clean PCM frames to ALSA / PipeWire (or paced null sink for tests)
                if (use_null_sink) {
                    auto ms = static_cast<int>(std::llround((1000.0 * n_frames) / out_rate));
                    if (ms > 0) {
                        std::unique_lock<std::mutex> lock(pause_mutex_);
                        pause_cv_.wait_for(lock, std::chrono::milliseconds(ms), [&]() {
                            return stop_requested_.load() || pause_requested_.load() || seek_requested_.load();
                        });
                    }
                } else {
#ifdef _WIN32
                    if (!wasapi.writeFramesChunked(
                            pcm_buf.data(), n_frames, out_channels,
                            stop_requested_, pause_requested_, seek_requested_)) {
                        return stop_requested_.load() ? DrainStatus::Stopped : DrainStatus::OutputError;
                    }
#else
                    if (!writeAlsaFramesChunked(
                            pcm, pcm_buf.data(), n_frames, out_channels, alsa_fmt, s32_buf, s16_buf,
                            stop_requested_, pause_requested_, seek_requested_)) {
                        return stop_requested_.load() ? DrainStatus::Stopped : DrainStatus::OutputError;
                    }
#endif
                }

                current_pos_sec += static_cast<double>(n_frames) / static_cast<double>(out_rate);
                reportPlaybackPosition(current_pos_sec);
            }
        }
        return stop_requested_.load() ? DrainStatus::Stopped : DrainStatus::Ok;
    };

    while (!stop_requested_.load()) {
        // Handle pending seek FIRST (works cleanly whether playing OR paused!)
        bool do_seek = false;
        double seek_target = 0.0;
        {
            std::lock_guard<std::mutex> lock(pause_mutex_);
            if (seek_requested_.exchange(false)) {
                do_seek = true;
                seek_target = seek_target_sec_.load();
            }
        }
        if (do_seek) {
            if (has_pending_pkt) {
                av_packet_unref(pkt);
                has_pending_pkt = false;
            }
            performFfmpegSeek(fmt_ctx, codec_ctx, swr_ctx, stream, audio_idx, seek_target);
#ifdef _WIN32
            wasapi.dropAndPrepare();
#else
            if (pcm) {
                snd_pcm_drop(pcm);
                snd_pcm_prepare(pcm);
            }
#endif
            eq_.resetFilterState();
            spatial_.resetState();
            current_pos_sec = seek_target;
            discard_until_sec = seek_target;
            last_reported_pos = seek_target;
            reached_eof = false;
            position_sec_.store(seek_target);
        }

        // Handle pause cleanly under pause_mutex_ (zero lost wakeups)
        if (pause_requested_.load()) {
#ifdef _WIN32
            wasapi.pause();
#else
            if (pcm) snd_pcm_drop(pcm);
#endif
            {
                std::unique_lock<std::mutex> lock(pause_mutex_);
                pause_cv_.wait(lock, [&]() {
                    return stop_requested_.load() || !pause_requested_.load() || seek_requested_.load();
                });
            }
            if (stop_requested_.load()) break;
            if (seek_requested_.load()) continue;
#ifdef _WIN32
            wasapi.resume();
#else
            if (pcm) snd_pcm_prepare(pcm);
#endif
        }

        // Always drain any buffered frames in decoder first (prevents EAGAIN drop loop after pause)
        {
            DrainStatus ds = drainDecodedFrames();
            if (ds == DrainStatus::OutputError) {
                if (handleOutputError()) continue;
                break;
            }
            if (ds == DrainStatus::Stopped) break;
        }
        if (stop_requested_.load() || seek_requested_.load() || pause_requested_.load()) continue;

        if (!has_pending_pkt) {
            int read_ret = av_read_frame(fmt_ctx, pkt);
            if (read_ret < 0) {
                if (read_ret == AVERROR_EOF) {
                    avcodec_send_packet(codec_ctx, nullptr);
                    reached_eof = true;
                    DrainStatus ds = drainDecodedFrames();
                    if (ds == DrainStatus::OutputError) {
                        if (handleOutputError()) continue;
                        break;
                    }
                    if (ds == DrainStatus::Stopped) break;
                    if (!seek_requested_.load() && !pause_requested_.load()) {
                        break;
                    }
                    continue;
                } else {
                    break;
                }
            }
            if (pkt->stream_index != audio_idx) {
                av_packet_unref(pkt);
                continue;
            }
            has_pending_pkt = true;
        }

        int send_ret = avcodec_send_packet(codec_ctx, pkt);
        if (send_ret == AVERROR(EAGAIN)) {
            // Decoder buffer full: drain frames first, keep pkt for next iteration
            DrainStatus ds = drainDecodedFrames();
            if (ds == DrainStatus::OutputError) {
                if (handleOutputError()) continue;
                break;
            }
            if (ds == DrainStatus::Stopped) break;
            continue;
        } else {
            av_packet_unref(pkt);
            has_pending_pkt = false;
            if (send_ret < 0) continue;
        }

        {
            DrainStatus ds = drainDecodedFrames();
            if (ds == DrainStatus::OutputError) {
                if (handleOutputError()) continue;
                break;
            }
            if (ds == DrainStatus::Stopped) break;
        }
    }

    if (has_pending_pkt) {
        av_packet_unref(pkt);
    }

    bool natural_eos = reached_eof && !stop_requested_.load() && !output_fatal_error;
    cleanup();
    finishStopped(natural_eos);
}

}  // namespace monoflac
