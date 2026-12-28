#include "core/metadata.hpp"
#include "core/fs_utf8.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <unordered_set>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
}

#ifndef AV_PROFILE_EAC3_DDP_ATMOS
#define AV_PROFILE_EAC3_DDP_ATMOS 30
#endif
#ifndef AV_PROFILE_TRUEHD_ATMOS
#define AV_PROFILE_TRUEHD_ATMOS 30
#endif

namespace monoflac {

namespace {

std::string toLower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
        [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool containsTokenAtmosOrJoc(const std::string& text) {
    const std::string low = toLower(text);
    if (low.find("atmos") != std::string::npos) return true;
    static const std::regex kJocRe(R"(\bjoc\b)", std::regex::icase);
    return std::regex_search(low, kJocRe);
}

bool dictHasAtmosHint(AVDictionary* dict) {
    if (!dict) return false;
    AVDictionaryEntry* entry = nullptr;
    while ((entry = av_dict_get(dict, "", entry, AV_DICT_IGNORE_SUFFIX)) != nullptr) {
        if (!entry->key || !entry->value) continue;
        const std::string key = toLower(entry->key);
        // Skip free-text music metadata to avoid false positives like song title "Atmosphere"
        if (key == "title" || key == "artist" || key == "album" || key == "album_artist" ||
            key == "composer" || key == "genre" || key == "lyrics" ||
            key == "unsyncedlyrics" || key == "syncedlyrics" || key == "uslt") {
            continue;
        }
        if (containsTokenAtmosOrJoc(key) || containsTokenAtmosOrJoc(entry->value)) {
            return true;
        }
    }
    return false;
}

std::string formatCodecLabel(AVCodecID codec_id, const std::string& ext_lower) {
    switch (codec_id) {
        case AV_CODEC_ID_EAC3:   return "E-AC3";
        case AV_CODEC_ID_TRUEHD: return "TrueHD";
        case AV_CODEC_ID_AC3:    return "AC3";
        case AV_CODEC_ID_AAC:    return "AAC";
        case AV_CODEC_ID_MLP:    return "MLP";
        default: break;
    }
    if (codec_id != AV_CODEC_ID_NONE) {
        const char* cname = avcodec_get_name(codec_id);
        if (cname && cname[0] != '\0' && std::string(cname) != "none") {
            std::string cs = cname;
            if (cs.rfind("pcm_", 0) == 0) return "WAV";
            std::transform(cs.begin(), cs.end(), cs.begin(),
                [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            return cs;
        }
    }
    if (ext_lower == ".eac3" || ext_lower == ".ec3") return "E-AC3";
    if (ext_lower == ".thd") return "TrueHD";
    if (ext_lower == ".ac3") return "AC3";
    if (ext_lower == ".aac") return "AAC";
    if (ext_lower == ".mlp") return "MLP";
    std::string ext = ext_lower;
    if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
    std::transform(ext.begin(), ext.end(), ext.begin(),
        [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return ext;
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

const std::vector<std::string>& supportedAudioExtensions() {
    static const std::vector<std::string> kExts = {
        ".flac", ".wav", ".wave", ".ogg", ".oga", ".mp3", ".m4a", ".mp4",
        ".aac", ".opus", ".alac", ".ape", ".wv", ".ac3", ".ec3", ".eac3",
        ".mka", ".thd", ".mlp"
    };
    return kExts;
}

std::string supportedAudioFileDialogFilter() {
    std::string patterns;
    const auto& exts = supportedAudioExtensions();
    for (size_t i = 0; i < exts.size(); ++i) {
        if (i > 0) patterns += ' ';
        patterns += '*' + exts[i];
    }
    return "Audio Files (" + patterns + ");;All Files (*)";
}

bool isSupportedAudioFile(const std::string& path) {
    static const std::unordered_set<std::string> kExtSet = []() {
        const auto& exts = supportedAudioExtensions();
        return std::unordered_set<std::string>(exts.begin(), exts.end());
    }();
    std::string ext = toLower(pathToUtf8(utf8Path(path).extension()));
    return kExtSet.count(ext) > 0;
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

    // Preserve 1ch/2ch non-Atmos output identically to before
    if (!is_atmos && channels <= 2) {
        if (res.empty()) {
            std::string ext = pathToUtf8(utf8Path(path).extension());
            if (!ext.empty() && ext[0] == '.') ext = ext.substr(1);
            std::transform(ext.begin(), ext.end(), ext.begin(),
                [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            return ext.empty() ? "AUDIO" : ext;
        }
        return res;
    }

    if (channels > 2) {
        const std::string layout = formatChannelLayout(channels);
        if (!res.empty()) res += " • ";
        res += layout;
    }

    if (is_atmos) {
        if (res.empty()) {
            if (!codec.empty() && toLower(codec).find("atmos") == std::string::npos) {
                res = codec;
            } else {
                res = (channels > 0) ? formatChannelLayout(channels) : "Spatial";
            }
        }
        return "Dolby Atmos (" + res + ")";
    }

    return res;
}

TrackInfo extractTrackInfo(const std::string& file_path) {
    namespace fs = std::filesystem;
    const fs::path fp = utf8Path(file_path);
    TrackInfo info;
    info.path = file_path;
    info.title = pathToUtf8(fp.stem());
    info.artist = "Unknown Artist";
    info.album = "Unknown Album";

    std::error_code ec;
    if (!fs::is_regular_file(fp, ec)) {
        info.title = pathToUtf8(fp.filename());
        return info;
    }
    info.file_size = static_cast<int64_t>(fs::file_size(fp, ec));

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
                const std::string ext_lower = toLower(pathToUtf8(fp.extension()));
                info.codec = formatCodecLabel(cp->codec_id, ext_lower);
                if ((cp->codec_id == AV_CODEC_ID_EAC3 && cp->profile == AV_PROFILE_EAC3_DDP_ATMOS) ||
                    (cp->codec_id == AV_CODEC_ID_TRUEHD && cp->profile == AV_PROFILE_TRUEHD_ATMOS)) {
                    info.is_atmos = true;
                }
            }

            if (!info.is_atmos) {
                if (dictHasAtmosHint(fmt_ctx->metadata) ||
                    (audio_stream && dictHasAtmosHint(audio_stream->metadata))) {
                    info.is_atmos = true;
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
                if (info.year.empty()) {
                    std::string yr = getTagCaseInsensitive(d, {"date", "DATE", "year", "YEAR", "TYER", "TDRC"});
                    static const std::regex kYearRe(R"(\b((?:1[89]|20)\d{2})\b)");
                    std::smatch m;
                    if (std::regex_search(yr, m, kYearRe)) {
                        info.year = m[1].str();
                    }
                }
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

    if (info.codec.empty()) {
        info.codec = formatCodecLabel(AV_CODEC_ID_NONE, toLower(pathToUtf8(fp.extension())));
    }

    if (info.bitrate <= 0 && info.file_size > 0 && info.duration > 0.0) {
        info.bitrate = static_cast<int64_t>(std::llround((info.file_size * 8.0) / info.duration));
    }

    return info;
}

namespace {

constexpr size_t kMaxCoverArtBytes = 16 * 1024 * 1024;  // 16 MiB safety cap

uint32_t readBe32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24)
        | (static_cast<uint32_t>(p[1]) << 16)
        | (static_cast<uint32_t>(p[2]) << 8)
        | static_cast<uint32_t>(p[3]);
}

// Fast pure-C++ FLAC Type 6 PICTURE block extractor (fallback if FFmpeg skips header-only/unusual FLACs)
std::vector<uint8_t> extractFlacPictureBlock(const std::string& file_path) {
    std::ifstream f(utf8Path(file_path), std::ios::binary);
    if (!f) return {};

    char magic[4] = {};
    if (!f.read(magic, 4) || std::string(magic, 4) != "fLaC") return {};

    std::vector<uint8_t> fallback_pic;
    while (f) {
        uint8_t hdr[4] = {};
        if (!f.read(reinterpret_cast<char*>(hdr), 4)) break;
        const bool is_last = (hdr[0] & 0x80) != 0;
        const uint8_t block_type = hdr[0] & 0x7F;
        const uint32_t block_len = (static_cast<uint32_t>(hdr[1]) << 16)
            | (static_cast<uint32_t>(hdr[2]) << 8)
            | static_cast<uint32_t>(hdr[3]);

        if (block_type == 6 && block_len > 32 && block_len <= kMaxCoverArtBytes) {
            std::vector<uint8_t> buf(block_len);
            if (f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(block_len))) {
                size_t pos = 0;
                if (pos + 8 <= buf.size()) {
                    uint32_t pic_type = readBe32(buf.data() + pos);
                    pos += 4;
                    uint32_t mime_len = readBe32(buf.data() + pos);
                    pos += 4;
                    if (mime_len <= buf.size() - pos) {
                        std::string mime_str(reinterpret_cast<const char*>(buf.data() + pos), mime_len);
                        pos += mime_len;
                        // RFC 9639 §8.8: MIME "-->" indicates an external URI reference, not embedded image bytes
                        if (mime_str != "-->" && pos + 4 <= buf.size()) {
                            uint32_t desc_len = readBe32(buf.data() + pos);
                            pos += 4;
                            if (desc_len <= buf.size() - pos) {
                                pos += desc_len;
                                // Skip width(4), height(4), depth(4), colors(4)
                                if (pos + 20 <= buf.size()) {
                                    pos += 16;
                                    uint32_t data_len = readBe32(buf.data() + pos);
                                    pos += 4;
                                    if (data_len > 0 && data_len <= buf.size() - pos) {
                                        std::vector<uint8_t> img(buf.begin() + static_cast<std::ptrdiff_t>(pos),
                                                                 buf.begin() + static_cast<std::ptrdiff_t>(pos + data_len));
                                        if (pic_type == 3) return img;  // Prefer Front Cover
                                        if (fallback_pic.empty()) fallback_pic = std::move(img);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        } else {
            f.seekg(static_cast<std::streamoff>(block_len), std::ios::cur);
        }

        if (is_last) break;
    }
    return fallback_pic;
}

std::vector<uint8_t> findSiblingCoverArt(const std::string& audio_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dir = utf8Path(audio_path).parent_path();
    if (dir.empty()) dir = ".";
    if (!fs::is_directory(dir, ec)) return {};

    static const std::vector<std::string> kNames = {
        "cover", "folder", "front", "album", "artwork", "thumb"
    };
    static const std::set<std::string> kImgExts = {".jpg", ".jpeg", ".png", ".webp"};

    fs::path best_path;
    int best_rank = 999;

    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator();
         it.increment(ec)) {
        std::error_code entry_ec;
        if (!it->is_regular_file(entry_ec) || entry_ec) continue;
        std::string ext = toLower(pathToUtf8(it->path().extension()));
        if (!kImgExts.count(ext)) continue;
        std::string stem = toLower(pathToUtf8(it->path().stem()));
        for (int i = 0; i < static_cast<int>(kNames.size()); ++i) {
            if (stem == kNames[i] && i < best_rank) {
                best_rank = i;
                best_path = it->path();
                break;
            }
        }
    }

    if (best_path.empty()) return {};
    auto sz = fs::file_size(best_path, ec);
    if (ec || sz == 0 || sz > kMaxCoverArtBytes) return {};

    std::ifstream f(best_path, std::ios::binary);
    if (!f) return {};
    std::vector<uint8_t> data(static_cast<size_t>(sz));
    if (!f.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(sz))) {
        return {};
    }
    return data;
}

}  // namespace

std::vector<uint8_t> extractCoverArtBytes(const std::string& file_path) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (file_path.empty() || !fs::is_regular_file(utf8Path(file_path), ec)) {
        return {};
    }

    // 1. FFmpeg embedded cover art (FLAC, MP3 ID3v2 APIC, M4A, OGG, OPUS, etc.)
    // Prefer Front Cover when multiple attached_pic streams exist.
    AVFormatContext* fmt_ctx = nullptr;
    if (avformat_open_input(&fmt_ctx, file_path.c_str(), nullptr, nullptr) == 0) {
        std::vector<uint8_t> front_art;
        std::vector<uint8_t> fallback_art;
        for (unsigned int i = 0; i < fmt_ctx->nb_streams; ++i) {
            AVStream* st = fmt_ctx->streams[i];
            if ((st->disposition & AV_DISPOSITION_ATTACHED_PIC) &&
                st->attached_pic.data != nullptr &&
                st->attached_pic.size > 0 &&
                static_cast<size_t>(st->attached_pic.size) <= kMaxCoverArtBytes) {
                std::string comment = toLower(getTagCaseInsensitive(st->metadata, {"comment", "title"}));
                if (comment.find("front") != std::string::npos) {
                    front_art.assign(st->attached_pic.data, st->attached_pic.data + st->attached_pic.size);
                    break;
                }
                if (fallback_art.empty()) {
                    fallback_art.assign(st->attached_pic.data, st->attached_pic.data + st->attached_pic.size);
                }
            }
        }
        avformat_close_input(&fmt_ctx);
        if (!front_art.empty()) return front_art;
        if (!fallback_art.empty()) return fallback_art;
    }

    // 2. Direct FLAC Type 6 PICTURE block parser fallback
    auto flac_pic = extractFlacPictureBlock(file_path);
    if (!flac_pic.empty()) return flac_pic;

    // 3. Sibling folder artwork fallback (cover.jpg, folder.png, front.jpg, etc.)
    return findSiblingCoverArt(file_path);
}

std::vector<std::string> scanPathsRecursively(const std::vector<std::string>& paths) {
    namespace fs = std::filesystem;
    std::vector<std::string> found;
    std::error_code ec;
    for (const auto& p : paths) {
        ec.clear();
        fs::path fp = utf8Path(p);
        if (fs::is_regular_file(fp, ec) && !ec) {
            if (isSupportedAudioFile(p)) {
                std::error_code abs_ec;
                fs::path abs_p = fs::absolute(fp, abs_ec);
                found.push_back(pathToUtf8(abs_ec ? fp : abs_p));
            }
        } else {
            ec.clear();
            if (fs::is_directory(fp, ec) && !ec) {
                std::vector<std::string> dir_files;
                ec.clear();
                fs::recursive_directory_iterator it(fp, fs::directory_options::skip_permission_denied, ec);
                fs::recursive_directory_iterator end;
                while (!ec && it != end) {
                    std::error_code entry_ec;
                    if (it->is_regular_file(entry_ec) && !entry_ec) {
                        std::error_code abs_ec;
                        fs::path abs_p = fs::absolute(it->path(), abs_ec);
                        std::string abs_utf8 = pathToUtf8(abs_ec ? it->path() : abs_p);
                        if (isSupportedAudioFile(abs_utf8)) {
                            dir_files.push_back(std::move(abs_utf8));
                        }
                    }
                    it.increment(ec);
                    if (ec) {
                        ec.clear();
                        break;
                    }
                }
                std::sort(dir_files.begin(), dir_files.end());
                found.insert(found.end(), dir_files.begin(), dir_files.end());
            }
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

std::string formatFileSize(int64_t bytes) {
    if (bytes <= 0) return "—";
    char buf[64];
    if (bytes < 1024) {
        std::snprintf(buf, sizeof(buf), "%lld B", static_cast<long long>(bytes));
        return buf;
    }
    double kb = bytes / 1024.0;
    if (kb < 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.1f KB", kb);
        return buf;
    }
    double mb = kb / 1024.0;
    if (mb < 1024.0) {
        std::snprintf(buf, sizeof(buf), "%.1f MB", mb);
        return buf;
    }
    double gb = mb / 1024.0;
    std::snprintf(buf, sizeof(buf), "%.2f GB", gb);
    return buf;
}

std::string formatChannelLayout(int channels) {
    switch (channels) {
        case 1:  return "Mono";
        case 2:  return "Stereo";
        case 3:  return "2.1";
        case 4:  return "Quad";
        case 5:  return "5.0";
        case 6:  return "5.1";
        case 7:  return "6.1";
        case 8:  return "7.1";
        case 9:  return "7.1.1";
        case 10: return "7.1.2";
        case 11: return "7.1.3";
        case 12: return "7.1.4";
        default: return (channels <= 0) ? "—" : (std::to_string(channels) + " ch");
    }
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
        std::string decoded = percentDecodeUtf8(rest);
        // Strip leading '/' before Windows drive letter: "/C:/Music/..." -> "C:/Music/..."
        if (decoded.size() >= 3 && decoded[0] == '/' &&
            std::isalpha(static_cast<unsigned char>(decoded[1])) && decoded[2] == ':') {
            decoded.erase(0, 1);
        }
        return decoded;
    }
    if (!line.empty() && line[0] == '/') {
        return line;
    }
    // Windows drive paths ("C:\..." or "C:/...") and UNC paths ("\\server\...")
    if (line.size() >= 3 && std::isalpha(static_cast<unsigned char>(line[0])) &&
        line[1] == ':' && (line[2] == '\\' || line[2] == '/')) {
        return line;
    }
    if (line.size() >= 3 && line[0] == '\\' && line[1] == '\\') {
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
