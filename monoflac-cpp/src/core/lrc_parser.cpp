#include "core/lrc_parser.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace monoflac {

namespace {
std::string trim(const std::string& s) {
    const auto start = s.find_first_not_of(" \t\r\n");
    if (start == std::string::npos) return "";
    const auto end = s.find_last_not_of(" \t\r\n");
    return s.substr(start, end - start + 1);
}

std::string cleanLyricText(const std::string& raw) {
    // Strip enhanced LRC inline syllable timestamps like <00:12.34>
    static const std::regex kInlineTs(R"(<\d{1,3}:\d{2}(?:[.:]\d{1,3})?>)");
    std::string cleaned = std::regex_replace(raw, kInlineTs, "");
    // Strip leading voice tags like "v1:" or "M:"
    static const std::regex kVoiceTag(R"(^(?:v\d+|[MFmf]):\s*)");
    cleaned = std::regex_replace(cleaned, kVoiceTag, "");
    return trim(cleaned);
}
}  // namespace

std::vector<LyricLine> parseLrcContent(const std::string& content) {
    std::vector<LyricLine> result;
    static const std::regex kTsRegex(R"(\[(\d{1,3}):(\d{2})(?:[.:](\d{1,3}))?\])");

    std::istringstream iss(content);
    std::string line;
    while (std::getline(iss, line)) {
        std::vector<double> timestamps;
        std::string::const_iterator search_start = line.cbegin();
        std::smatch match;
        size_t last_end = 0;

        while (std::regex_search(search_start, line.cend(), match, kTsRegex)) {
            const int mins = std::stoi(match[1].str());
            const int secs = std::stoi(match[2].str());
            double frac = 0.0;
            if (match[3].matched) {
                std::string f = match[3].str();
                if (f.size() == 1) frac = std::stod(f) / 10.0;
                else if (f.size() == 2) frac = std::stod(f) / 100.0;
                else frac = std::stod(f) / 1000.0;
            }
            timestamps.push_back(mins * 60.0 + secs + frac);
            last_end = static_cast<size_t>((search_start - line.cbegin()) + match.position() + match.length());
            search_start = line.cbegin() + static_cast<std::ptrdiff_t>(last_end);
        }

        if (!timestamps.empty()) {
            const std::string text = cleanLyricText(line.substr(last_end));
            for (double ts : timestamps) {
                result.push_back(LyricLine{ts, text});
            }
        }
    }

    std::stable_sort(result.begin(), result.end(),
        [](const LyricLine& a, const LyricLine& b) { return a.time_sec < b.time_sec; });
    return result;
}

std::vector<LyricLine> loadLyricsForAudioFile(
    const std::string& audio_path, const std::string& embedded_lyrics) {
    namespace fs = std::filesystem;
    if (!audio_path.empty()) {
        std::error_code ec;
        fs::path p(audio_path);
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
        std::istringstream iss(embedded_lyrics);
        std::string line;
        while (std::getline(iss, line)) {
            unsynced.push_back(LyricLine{-1.0, trim(line)});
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
