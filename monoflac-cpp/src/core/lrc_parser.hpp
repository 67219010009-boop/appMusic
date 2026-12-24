#pragma once

#include <string>
#include <vector>

namespace monoflac {

struct LyricWord {
    double start_sec = 0.0;
    double end_sec = 0.0;
    std::string text;
};

struct LyricLine {
    double time_sec = 0.0;
    double end_sec = 0.0;
    std::string text;
    std::string voice;           // "v1", "v2", etc. (v2 aligns right for duets)
    std::string romaji;          // reading / romanization
    std::string translation_th;  // Thai translation
    std::string translation_en;  // English / default translation
    std::vector<LyricWord> words;         // syllable/word spans for primary text
    std::vector<LyricWord> romaji_words;  // optional word spans for romaji
};

bool hasWordTiming(const std::vector<LyricLine>& lines);
std::vector<LyricLine> parseLrcContent(const std::string& content);
std::vector<LyricLine> loadLyricsForAudioFile(
    const std::string& audio_path, const std::string& embedded_lyrics = "");
int findActiveLyricIndex(const std::vector<LyricLine>& lines, double time_sec);

}  // namespace monoflac
