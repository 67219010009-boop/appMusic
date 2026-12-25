#include "core/lrc_parser.hpp"
#include "core/fs_utf8.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace monoflac {

namespace {

std::string trim(const std::string& s) {
    const auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    const auto end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string trimLeft(const std::string& s) {
    const auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    return s.substr(start);
}

std::string trimRight(const std::string& s) {
    const auto end = s.find_last_not_of(" \t\r\n");
    if (end == std::string::npos) return "";
    return s.substr(0, end + 1);
}

std::string stripUtf8Bom(const std::string& s) {
    if (s.size() >= 3 &&
        static_cast<unsigned char>(s[0]) == 0xEF &&
        static_cast<unsigned char>(s[1]) == 0xBB &&
        static_cast<unsigned char>(s[2]) == 0xBF) {
        return s.substr(3);
    }
    return s;
}

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

bool isAsciiDigit(char ch) {
    return ch >= '0' && ch <= '9';
}

// Parses a timestamp body inside [...] or <...>: "mm:ss", "mm:ss.xx", "mm:ss.xxx", "m:ss:xx".
bool parseTimestampBody(const std::string& s, size_t start, size_t end, double& out_sec) {
    size_t i = start;
    size_t min_start = i;
    while (i < end && isAsciiDigit(s[i])) ++i;
    size_t min_len = i - min_start;
    if (min_len < 1 || min_len > 3 || i >= end || s[i] != ':') return false;
    ++i;  // skip ':'

    size_t sec_start = i;
    while (i < end && isAsciiDigit(s[i])) ++i;
    if (i - sec_start != 2) return false;

    int mins = 0;
    for (size_t k = min_start; k < min_start + min_len; ++k) {
        mins = mins * 10 + (s[k] - '0');
    }
    int secs = (s[sec_start] - '0') * 10 + (s[sec_start + 1] - '0');

    double frac = 0.0;
    if (i < end) {
        if (s[i] != '.' && s[i] != ':') return false;
        ++i;
        size_t frac_start = i;
        while (i < end && isAsciiDigit(s[i])) ++i;
        size_t frac_len = i - frac_start;
        if (frac_len < 1 || frac_len > 3 || i != end) return false;
        int fval = 0;
        for (size_t k = frac_start; k < i; ++k) {
            fval = fval * 10 + (s[k] - '0');
        }
        if (frac_len == 1) frac = fval / 10.0;
        else if (frac_len == 2) frac = fval / 100.0;
        else frac = fval / 1000.0;
    }

    out_sec = static_cast<double>(mins * 60 + secs) + frac;
    return true;
}

// Strips leading voice tags like "v1:", "v2:", "M:", "F:" and returns normalized lowercase voice id.
std::string extractVoiceTag(const std::string& raw, std::string& out_voice) {
    out_voice.clear();
    size_t pos = 0;
    while (pos < raw.size() && (raw[pos] == ' ' || raw[pos] == '\t')) ++pos;
    if (pos >= raw.size()) return "";

    size_t i = pos;
    const char c0 = static_cast<char>(std::tolower(static_cast<unsigned char>(raw[i])));
    if (c0 == 'v' && i + 1 < raw.size() && isAsciiDigit(raw[i + 1])) {
        ++i;
        while (i < raw.size() && isAsciiDigit(raw[i])) ++i;
        if (i < raw.size() && raw[i] == ':') {
            out_voice = toLowerAscii(raw.substr(pos, i - pos));
            ++i;
            while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) ++i;
            return raw.substr(i);
        }
    } else if ((c0 == 'm' || c0 == 'f') && i + 1 < raw.size() && raw[i + 1] == ':') {
        out_voice = std::string(1, c0);
        i += 2;
        while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t')) ++i;
        return raw.substr(i);
    }

    return raw;
}

struct InlineToken {
    bool is_ts = false;
    double ts_sec = 0.0;
    std::string text;
};

std::vector<InlineToken> tokenizeInlineTimestamps(const std::string& raw) {
    std::vector<InlineToken> tokens;
    std::string pending;
    size_t i = 0;
    while (i < raw.size()) {
        if (raw[i] == '<') {
            size_t close = raw.find('>', i + 1);
            if (close != std::string::npos) {
                double ts = 0.0;
                if (parseTimestampBody(raw, i + 1, close, ts)) {
                    if (!pending.empty()) {
                        tokens.push_back(InlineToken{false, 0.0, std::move(pending)});
                        pending.clear();
                    }
                    tokens.push_back(InlineToken{true, ts, ""});
                    i = close + 1;
                    continue;
                }
            }
        }
        pending.push_back(raw[i]);
        ++i;
    }
    if (!pending.empty()) {
        tokens.push_back(InlineToken{false, 0.0, std::move(pending)});
    }
    return tokens;
}

std::string stripInlineTags(const std::string& raw) {
    auto tokens = tokenizeInlineTimestamps(raw);
    std::string out;
    for (const auto& tok : tokens) {
        if (!tok.is_ts) out += tok.text;
    }
    return trim(out);
}

std::string decodeBase64Utf8(const std::string& b64) {
    QByteArray decoded = QByteArray::fromBase64(QByteArray::fromRawData(b64.data(), static_cast<int>(b64.size())));
    return decoded.toStdString();
}

std::vector<LyricWord> decodeRomajiWordsJson(const std::string& b64) {
    std::vector<LyricWord> words;
    QByteArray decoded = QByteArray::fromBase64(QByteArray::fromRawData(b64.data(), static_cast<int>(b64.size())));
    if (decoded.isEmpty()) return words;

    QJsonParseError err;
    QJsonDocument doc = QJsonDocument::fromJson(decoded, &err);
    if (err.error != QJsonParseError::NoError || !doc.isArray()) return words;

    QJsonArray arr = doc.array();
    words.reserve(static_cast<size_t>(arr.size()));
    for (const auto& val : arr) {
        if (!val.isObject()) continue;
        QJsonObject obj = val.toObject();
        QString text = obj.value(QStringLiteral("text")).toString();
        if (text.isEmpty()) continue;
        double start_ms = obj.value(QStringLiteral("startTimeMs")).toDouble(-1.0);
        double end_ms = obj.value(QStringLiteral("endTimeMs")).toDouble(-1.0);
        if (start_ms < 0.0) continue;
        LyricWord w;
        w.start_sec = start_ms / 1000.0;
        w.end_sec = (end_ms > start_ms) ? (end_ms / 1000.0) : 0.0;
        w.text = text.toStdString();
        words.push_back(std::move(w));
    }

    if (!words.empty()) {
        words.front().text = trimLeft(words.front().text);
        words.back().text = trimRight(words.back().text);
    }
    return words;
}

struct SidecarBucket {
    std::vector<std::string> plain_romaji;
    std::vector<std::string> b64_romaji;
    std::vector<std::string> plain_translation_th;
    std::vector<std::string> b64_translation_th;
    std::vector<std::string> plain_translation_en;
    std::vector<std::string> b64_translation_en;
    std::vector<std::vector<LyricWord>> romaji_words;
};

// Matches [x-<tag>:<ms>:<payload>] without regex overhead.
bool parseSidecarTag(const std::string& line, std::string& out_tag, int64_t& out_ms, std::string& out_payload) {
    if (line.size() < 6 || line[0] != '[' || line[1] != 'x' || line[2] != '-') return false;
    if (line.back() != ']') return false;

    size_t c1 = line.find(':', 3);
    if (c1 == std::string::npos) return false;
    size_t c2 = line.find(':', c1 + 1);
    if (c2 == std::string::npos) return false;

    std::string tag = toLowerAscii(line.substr(1, c1 - 1));
    if (tag != "x-romanized" && tag != "x-translated" && tag != "x-translated-th" &&
        tag != "x-romaji" && tag != "x-translation" && tag != "x-translation-th" &&
        tag != "x-romaji-words") {
        return false;
    }

    if (c2 <= c1 + 1) return false;
    int64_t ms = 0;
    for (size_t i = c1 + 1; i < c2; ++i) {
        if (!isAsciiDigit(line[i])) return false;
        ms = ms * 10 + (line[i] - '0');
    }

    out_tag = std::move(tag);
    out_ms = ms;
    out_payload = line.substr(c2 + 1, line.size() - c2 - 2);
    return true;
}

void buildWordsFromTokens(
    const std::vector<InlineToken>& tokens,
    double line_start_sec,
    std::vector<LyricWord>& out_words,
    std::string& out_text,
    double& out_end_sec) {
    out_words.clear();
    out_text.clear();
    out_end_sec = 0.0;

    double current_start = line_start_sec;
    bool has_start = true;
    size_t i = 0;
    while (i < tokens.size()) {
        if (tokens[i].is_ts) {
            current_start = tokens[i].ts_sec;
            has_start = true;
            ++i;
            continue;
        }

        const std::string& seg = tokens[i].text;
        double start_sec = has_start ? current_start : line_start_sec;
        double end_sec = 0.0;
        size_t advance = 1;

        if (i + 1 < tokens.size() && tokens[i + 1].is_ts) {
            end_sec = tokens[i + 1].ts_sec;
            // Mornye/Apple paired style: <start>word<end><next_start>next_word<next_end>
            if (i + 2 < tokens.size() && tokens[i + 2].is_ts) {
                current_start = tokens[i + 2].ts_sec;
                has_start = true;
                advance = 3;
            } else {
                // Classic ELRC style: <t1>word1 <t2>word2
                current_start = tokens[i + 1].ts_sec;
                has_start = true;
                advance = 2;
            }
        } else {
            has_start = false;
        }

        out_words.push_back(LyricWord{start_sec, end_sec, seg});
        i += advance;
    }

    // Trim outer whitespace while keeping internal spaces between words
    while (!out_words.empty()) {
        out_words.front().text = trimLeft(out_words.front().text);
        if (out_words.front().text.empty()) {
            out_words.erase(out_words.begin());
        } else {
            break;
        }
    }
    while (!out_words.empty()) {
        out_words.back().text = trimRight(out_words.back().text);
        if (out_words.back().text.empty()) {
            out_words.pop_back();
        } else {
            break;
        }
    }

    for (size_t k = 0; k < out_words.size(); ++k) {
        out_text += out_words[k].text;
        if (out_words[k].end_sec <= out_words[k].start_sec && k + 1 < out_words.size()) {
            if (out_words[k + 1].start_sec > out_words[k].start_sec) {
                out_words[k].end_sec = out_words[k + 1].start_sec;
            }
        }
        if (out_words[k].end_sec > out_end_sec) {
            out_end_sec = out_words[k].end_sec;
        }
    }

    out_text = trim(out_text);
}

void attachSidecars(std::vector<LyricLine>& lines, const std::map<int64_t, SidecarBucket>& sidecars) {
    if (lines.empty() || sidecars.empty()) return;

    for (const auto& [ms, bucket] : sidecars) {
        int64_t best_diff = 51;  // match strictly within +-50 ms
        for (size_t i = 0; i < lines.size(); ++i) {
            int64_t line_ms = static_cast<int64_t>(std::llround(lines[i].time_sec * 1000.0));
            int64_t diff = std::llabs(line_ms - ms);
            if (diff < best_diff) {
                best_diff = diff;
            }
        }
        if (best_diff > 50) continue;

        std::vector<size_t> matching_indices;
        for (size_t i = 0; i < lines.size(); ++i) {
            int64_t line_ms = static_cast<int64_t>(std::llround(lines[i].time_sec * 1000.0));
            if (std::llabs(line_ms - ms) == best_diff) {
                matching_indices.push_back(i);
            }
        }
        if (matching_indices.empty()) continue;

        auto attachStringField = [&](const std::vector<std::string>& vals, auto getter) {
            if (vals.empty()) return;
            if (vals.size() == 1) {
                for (size_t idx : matching_indices) {
                    std::string& field = getter(lines[idx]);
                    if (field.empty()) {
                        field = vals[0];
                    }
                }
            } else {
                const size_t count = std::min(vals.size(), matching_indices.size());
                for (size_t k = 0; k < count; ++k) {
                    std::string& field = getter(lines[matching_indices[k]]);
                    if (field.empty()) {
                        field = vals[k];
                    }
                }
            }
        };

        attachStringField(bucket.plain_romaji, [](LyricLine& l) -> std::string& { return l.romaji; });
        attachStringField(bucket.b64_romaji, [](LyricLine& l) -> std::string& { return l.romaji; });
        attachStringField(bucket.plain_translation_th, [](LyricLine& l) -> std::string& { return l.translation_th; });
        attachStringField(bucket.b64_translation_th, [](LyricLine& l) -> std::string& { return l.translation_th; });
        attachStringField(bucket.plain_translation_en, [](LyricLine& l) -> std::string& { return l.translation_en; });
        attachStringField(bucket.b64_translation_en, [](LyricLine& l) -> std::string& { return l.translation_en; });

        if (!bucket.romaji_words.empty()) {
            auto applyWords = [](LyricLine& target, const std::vector<LyricWord>& words) {
                if (target.romaji_words.empty()) {
                    target.romaji_words = words;
                    if (target.romaji.empty()) {
                        std::string joined;
                        for (const auto& w : target.romaji_words) joined += w.text;
                        target.romaji = trim(joined);
                    }
                }
            };
            if (bucket.romaji_words.size() == 1) {
                for (size_t idx : matching_indices) {
                    applyWords(lines[idx], bucket.romaji_words[0]);
                }
            } else {
                const size_t count = std::min(bucket.romaji_words.size(), matching_indices.size());
                for (size_t k = 0; k < count; ++k) {
                    applyWords(lines[matching_indices[k]], bucket.romaji_words[k]);
                }
            }
        }
    }
}

void finalizeTimings(std::vector<LyricLine>& lines) {
    const size_t n = lines.size();
    for (size_t i = 0; i < n; ++i) {
        LyricLine& line = lines[i];
        if (line.time_sec < 0.0) continue;

        if (line.end_sec <= line.time_sec) {
            if (i + 1 < n && lines[i + 1].time_sec > line.time_sec) {
                line.end_sec = std::min(lines[i + 1].time_sec, line.time_sec + 8.0);
            } else {
                line.end_sec = line.time_sec + 5.0;
            }
        }

        for (size_t k = 0; k < line.words.size(); ++k) {
            auto& w = line.words[k];
            if (w.end_sec <= w.start_sec) {
                if (k + 1 < line.words.size() && line.words[k + 1].start_sec > w.start_sec) {
                    w.end_sec = line.words[k + 1].start_sec;
                } else {
                    w.end_sec = std::max(w.start_sec + 0.25, line.end_sec);
                }
            }
            if (w.end_sec > line.end_sec) {
                line.end_sec = w.end_sec;
            }
        }

        for (size_t k = 0; k < line.romaji_words.size(); ++k) {
            auto& w = line.romaji_words[k];
            if (w.end_sec <= w.start_sec) {
                if (k + 1 < line.romaji_words.size() && line.romaji_words[k + 1].start_sec > w.start_sec) {
                    w.end_sec = line.romaji_words[k + 1].start_sec;
                } else {
                    w.end_sec = std::max(w.start_sec + 0.25, line.end_sec);
                }
            }
        }
    }
}

}  // namespace

bool hasWordTiming(const std::vector<LyricLine>& lines) {
    return std::any_of(lines.begin(), lines.end(),
        [](const LyricLine& l) { return !l.words.empty(); });
}

std::vector<LyricLine> parseLrcContent(const std::string& content) {
    std::vector<LyricLine> result;
    std::map<int64_t, SidecarBucket> sidecars;

    std::istringstream iss(stripUtf8Bom(content));
    std::string raw_line;
    while (std::getline(iss, raw_line)) {
        if (!raw_line.empty() && raw_line.back() == '\r') {
            raw_line.pop_back();
        }
        std::string trimmed_line = trim(raw_line);
        if (trimmed_line.empty()) continue;

        // 1. Check sidecar metadata tags first ([x-romanized:...], [x-translated-th:...], etc.)
        std::string sc_tag;
        int64_t sc_ms = 0;
        std::string sc_payload;
        if (parseSidecarTag(trimmed_line, sc_tag, sc_ms, sc_payload)) {
            SidecarBucket& bucket = sidecars[sc_ms];
            if (sc_tag == "x-romanized") {
                std::string val = trim(sc_payload);
                if (!val.empty()) bucket.plain_romaji.push_back(std::move(val));
            } else if (sc_tag == "x-translated") {
                std::string val = trim(sc_payload);
                if (!val.empty()) bucket.plain_translation_en.push_back(std::move(val));
            } else if (sc_tag == "x-translated-th") {
                std::string val = trim(sc_payload);
                if (!val.empty()) bucket.plain_translation_th.push_back(std::move(val));
            } else if (sc_tag == "x-romaji") {
                std::string val = trim(decodeBase64Utf8(sc_payload));
                if (!val.empty()) bucket.b64_romaji.push_back(std::move(val));
            } else if (sc_tag == "x-translation") {
                std::string val = trim(decodeBase64Utf8(sc_payload));
                if (!val.empty()) bucket.b64_translation_en.push_back(std::move(val));
            } else if (sc_tag == "x-translation-th") {
                std::string val = trim(decodeBase64Utf8(sc_payload));
                if (!val.empty()) bucket.b64_translation_th.push_back(std::move(val));
            } else if (sc_tag == "x-romaji-words") {
                auto words = decodeRomajiWordsJson(sc_payload);
                if (!words.empty()) {
                    bucket.romaji_words.push_back(std::move(words));
                }
            }
            continue;
        }

        // 2. Scan leading [mm:ss.xxx] timestamps
        std::vector<double> timestamps;
        size_t pos = 0;
        while (pos < raw_line.size() && raw_line[pos] == '[') {
            size_t close = raw_line.find(']', pos + 1);
            if (close == std::string::npos) break;
            double ts = 0.0;
            if (!parseTimestampBody(raw_line, pos + 1, close, ts)) break;
            timestamps.push_back(ts);
            pos = close + 1;
        }
        if (timestamps.empty()) continue;

        std::string voice;
        std::string body = extractVoiceTag(raw_line.substr(pos), voice);

        if (timestamps.size() == 1) {
            auto tokens = tokenizeInlineTimestamps(body);
            bool has_inline = std::any_of(tokens.begin(), tokens.end(),
                [](const InlineToken& t) { return t.is_ts; });

            LyricLine line;
            line.time_sec = timestamps[0];
            line.voice = std::move(voice);
            if (has_inline) {
                buildWordsFromTokens(tokens, line.time_sec, line.words, line.text, line.end_sec);
            } else {
                line.text = trim(body);
            }
            result.push_back(std::move(line));
        } else {
            const std::string clean_text = stripInlineTags(body);
            for (double ts : timestamps) {
                LyricLine line;
                line.time_sec = ts;
                line.voice = voice;
                line.text = clean_text;
                result.push_back(std::move(line));
            }
        }
    }

    std::stable_sort(result.begin(), result.end(),
        [](const LyricLine& a, const LyricLine& b) { return a.time_sec < b.time_sec; });

    attachSidecars(result, sidecars);
    finalizeTimings(result);
    return result;
}

std::vector<LyricLine> loadLyricsForAudioFile(
    const std::string& audio_path, const std::string& embedded_lyrics) {
    namespace fs = std::filesystem;
    if (!audio_path.empty()) {
        std::error_code ec;
        fs::path p = utf8Path(audio_path);
        fs::path lrc_path = p;
        lrc_path.replace_extension(".lrc");
        if (fs::is_regular_file(lrc_path, ec)) {
            std::ifstream f(lrc_path);
            if (f) {
                std::ostringstream oss;
                oss << f.rdbuf();
                auto parsed = parseLrcContent(oss.str());
                if (!parsed.empty()) return parsed;
            }
        }
    }

    if (!embedded_lyrics.empty()) {
        auto parsed = parseLrcContent(embedded_lyrics);
        if (!parsed.empty()) return parsed;

        // Unsynced embedded lyrics fallback
        std::vector<LyricLine> unsynced;
        std::istringstream iss(stripUtf8Bom(embedded_lyrics));
        std::string line;
        while (std::getline(iss, line)) {
            LyricLine l;
            l.time_sec = -1.0;
            l.text = trim(line);
            unsynced.push_back(std::move(l));
        }
        return unsynced;
    }

    return {};
}

int findActiveLyricIndex(const std::vector<LyricLine>& lines, double time_sec) {
    if (lines.empty()) return -1;
    // If unsynced (negative timestamps), don't highlight
    if (lines.front().time_sec < 0.0) return -1;

    int active = -1;
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
        if (lines[i].time_sec <= time_sec + 0.05) {
            active = i;
        } else {
            break;
        }
    }
    return active;
}

}  // namespace monoflac
