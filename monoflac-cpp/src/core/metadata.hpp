#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace monoflac {

struct TrackInfo {
    std::string path;
    std::string title;
    std::string artist;
    std::string album;
    std::string embedded_lyrics;
    double duration = 0.0;
    int sample_rate = 0;
    int bit_depth = 0;
    int channels = 2;
    int64_t file_size = 0;
    int64_t bitrate = 0;  // bits per second

    // Clean technical spec without [HI-RES] badge, e.g. "24-bit / 96.0 kHz • 2854 kbps"
    std::string formatSpec() const;
};

bool isSupportedAudioFile(const std::string& path);
TrackInfo extractTrackInfo(const std::string& file_path);
std::vector<std::string> scanPathsRecursively(const std::vector<std::string>& paths);
std::string formatSeconds(double seconds);

}  // namespace monoflac
