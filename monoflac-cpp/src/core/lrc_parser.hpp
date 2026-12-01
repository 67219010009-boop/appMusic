#pragma once

#include <string>
#include <vector>

namespace monoflac {

struct LyricLine {
    double time_sec = 0.0;
    std::string text;
};

std::vector<LyricLine> parseLrcContent(const std::string& content);
std::vector<LyricLine> loadLyricsForAudioFile(
    const std::string& audio_path, const std::string& embedded_lyrics = "");
int findActiveLyricIndex(const std::vector<LyricLine>& lines, double time_sec);

}  // namespace monoflac
