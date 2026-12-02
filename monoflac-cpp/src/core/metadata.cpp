#include "core/metadata.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>
#include <sstream>
#include <unordered_set>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
}

namespace monoflac {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string getTagCaseInsensitive(AVDictionary* dict, const std::vector<const char*>& keys, int flags = 0) {
    if (!dict) return "";
    for (const char* key : keys) {
        AVDictionaryEntry* entry = av_dict_get(dict, key, nullptr, flags);
        if (entry && entry->value && entry->value[0] != '\0') {
            return std::string(entry->value);
        }
    }
    return "";
}

}  // namespace

bool isSupportedAudioFile(const std::string& path) {
    static const std::set<std::string> kExts = {
        ".flac", ".wav", ".wave", ".ogg", ".oga", ".mp3", ".m4a", ".opus", ".alac", ".ape", ".wv"
    };
    namespace fs = std::filesystem;
    std::string ext = toLower(fs::path(path).extension().string());
    return kExts.count(ext) > 0;
}

std::string TrackInfo::formatSpec() const {
    std::string res;
    char buf[128];
    if (bit_depth > 0 && sample_rate > 0) {
        std::snprintf(buf, sizeof(buf), "%d-bit / %.1f kHz", bit_depth, sample_rate / 1000.0);
        res = buf;
    } else if (bit_depth > 0) {
        std::snprintf(buf, sizeof(buf), "%d-bit", bit_depth);
        res = buf;
    } else if (sample_rate > 0) {
        std::snprintf(buf, sizeof(buf), "%.1f kHz", sample_rate / 1000.0);
        res = buf;
    }

    if (bitrate > 0) {
        int kbps = static_cast<int>(std::llround(bitrate / 1000.0));
        std::snprintf(buf, sizeof(buf), "%d kbps", kbps);
        if (!res.empty()) res += " • ";
        res += buf;
    }

    if (res.empty()) {
        std::string ext = std::filesystem::path(path).extension().string();
        if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
        std::transform(ext.begin(), ext.end(), ext.begin(),
            [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        return ext.empty() ? "AUDIO" : ext;
    }
    return res;
}

TrackInfo extractTrackInfo(const std::string& file_path) {
    namespace fs = std::filesystem;
    TrackInfo info;
    info.path = file_path;
    info.title = fs::path(file_path).stem().string();
    info.artist = "Unknown Artist";
    info.album = "Unknown Album";

    std::error_code ec;
    if (!fs::is_regular_file(file_path, ec)) {
        info.title = fs::path(file_path).filename().string();
        return info;
    }
    info.file_size = static_cast<int64_t>(fs::file_size(file_path, ec));

    AVFormatContext* fmt_ctx = nullptr;
    if (avformat_open_input(&fmt_ctx, file_path.c_str(), nullptr, nullptr) == 0) {
        if (avformat_find_stream_info(fmt_ctx, nullptr) >= 0) {
            if (fmt_ctx->duration > 0) {
                info.duration = static_cast<double>(fmt_ctx->duration) / AV_TIME_BASE;
            }
            if (fmt_ctx->bit_rate > 0) {
                info.bitrate = fmt_ctx->bit_rate;
            }

            AVStream* audio_stream = nullptr;
            for (unsigned int i = 0; i < fmt_ctx->nb_streams; ++i) {
                if (fmt_ctx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
                    audio_stream = fmt_ctx->streams[i];
                    break;
                }
            }

            if (audio_stream) {
                AVCodecParameters* cp = audio_stream->codecpar;
                info.sample_rate = cp->sample_rate;
                info.channels = cp->ch_layout.nb_channels > 0 ? cp->ch_layout.nb_channels : 2;
                if (cp->bits_per_raw_sample > 0) {
                    info.bit_depth = cp->bits_per_raw_sample;
                } else if (cp->bits_per_coded_sample > 0) {
                    info.bit_depth = cp->bits_per_coded_sample;
                } else {
                    info.bit_depth = av_get_bytes_per_sample(static_cast<AVSampleFormat>(cp->format)) * 8;
                }
                if (info.bitrate <= 0 && cp->bit_rate > 0) {
                    info.bitrate = cp->bit_rate;
                }
            }

            auto readMeta = [&](AVDictionary* d) {
                if (!d) return;
                std::string t = getTagCaseInsensitive(d, {"title", "TITLE"});
                if (!t.empty()) info.title = t;
                std::string a = getTagCaseInsensitive(d, {"artist", "ARTIST", "album_artist"});
                if (!a.empty()) info.artist = a;
                std::string alb = getTagCaseInsensitive(d, {"album", "ALBUM"});
                if (!alb.empty()) info.album = alb;
                if (info.embedded_lyrics.empty()) {
                    info.embedded_lyrics = getTagCaseInsensitive(
                        d, {"lyrics", "LYRICS", "unsyncedlyrics", "UNSYNCEDLYRICS", "syncedlyrics", "SYNCEDLYRICS", "USLT"},
                        AV_DICT_IGNORE_SUFFIX);
                }
            };
            readMeta(fmt_ctx->metadata);
            if (audio_stream) readMeta(audio_stream->metadata);
        }
        avformat_close_input(&fmt_ctx);
    }

    if (info.bitrate <= 0 && info.file_size > 0 && info.duration > 0.0) {
        info.bitrate = static_cast<int64_t>(std::llround((info.file_size * 8.0) / info.duration));
    }

    return info;
}

std::vector<std::string> scanPathsRecursively(const std::vector<std::string>& paths) {
    namespace fs = std::filesystem;
    std::vector<std::string> found;
    std::error_code ec;
    for (const auto& p : paths) {
        if (fs::is_regular_file(p, ec)) {
            if (isSupportedAudioFile(p)) {
                found.push_back(fs::absolute(p, ec).string());
            }
        } else if (fs::is_directory(p, ec)) {
            std::vector<std::string> dir_files;
            for (const auto& entry : fs::recursive_directory_iterator(p, fs::directory_options::skip_permission_denied, ec)) {
                if (entry.is_regular_file(ec)) {
                    std::string fp = fs::absolute(entry.path(), ec).string();
                    if (isSupportedAudioFile(fp)) {
                        dir_files.push_back(fp);
                    }
                }
            }
            std::sort(dir_files.begin(), dir_files.end());
            found.insert(found.end(), dir_files.begin(), dir_files.end());
        }
    }
    return found;
}

std::string formatSeconds(double seconds) {
    if (seconds < 0.0 || !std::isfinite(seconds)) seconds = 0.0;
    int total = static_cast<int>(std::llround(seconds));
    int mins = total / 60;
    int secs = total % 60;
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", mins, secs);
    return std::string(buf);
}

namespace {

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

std::string percentDecodeUtf8(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hexVal(s[i + 1]);
            int lo = hexVal(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

std::string trimWhitespaceAndQuotes(std::string s) {
    auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    if (s.size() >= 2 && ((s.front() == '\'' && s.back() == '\'') ||
                          (s.front() == '"' && s.back() == '"'))) {
        s = s.substr(1, s.size() - 2);
    }
    return s;
}

std::string normalizeClipboardLine(const std::string& raw) {
    std::string line = trimWhitespaceAndQuotes(raw);
    if (line.empty() || line[0] == '#') return "";
    if (line == "copy" || line == "cut") return "";
    if (line.rfind("file://", 0) == 0) {
        std::string rest = line.substr(7);
        if (rest.rfind("localhost/", 0) == 0) {
            rest = rest.substr(9);
        }
        if (rest.empty() || rest[0] != '/') return "";
        return percentDecodeUtf8(rest);
    }
    if (!line.empty() && line[0] == '/') {
        return line;
    }
    return "";
}

}  // namespace

std::vector<std::string> parseClipboardPaths(
    const std::vector<std::string>& url_strings,
    const std::string& gnome_copied_files,
    const std::string& plain_text) {
    std::vector<std::string> result;
    std::unordered_set<std::string> seen;

    auto pushUnique = [&](const std::string& raw) {
        std::string path = normalizeClipboardLine(raw);
        if (!path.empty() && seen.insert(path).second) {
            result.push_back(std::move(path));
        }
    };

    for (const auto& u : url_strings) {
        pushUnique(u);
    }

    auto parseLines = [&](const std::string& block) {
        std::istringstream iss(block);
        std::string line;
        while (std::getline(iss, line)) {
            pushUnique(line);
        }
    };

    if (!gnome_copied_files.empty()) {
        parseLines(gnome_copied_files);
    }
    if (!plain_text.empty()) {
        parseLines(plain_text);
    }

    return result;
}

}  // namespace monoflac
