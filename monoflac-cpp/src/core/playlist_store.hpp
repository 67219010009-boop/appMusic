#pragma once

#include <array>
#include <map>
#include <string>
#include <vector>

#include "core/equalizer.hpp"
#include "core/metadata.hpp"

namespace monoflac {

struct AppSettings {
    double volume = 1.0;
    bool eq_enabled = false;
    double eq_preamp = 0.0;
    std::array<double, kEqBandCount> eq_bands = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::string eq_preset = "Flat";
};

class PlaylistStore {
public:
    explicit PlaylistStore(const std::string& config_dir = "");

    std::vector<std::string> playlistNames() const;
    std::string activePlaylistName() const { return active_name_; }
    void setActivePlaylist(const std::string& name);

    bool createPlaylist(const std::string& name);
    bool removePlaylist(const std::string& name);

    const std::vector<TrackInfo>& tracks(const std::string& name = "") const;
    std::vector<TrackInfo>& tracksMut(const std::string& name = "");

    int addPaths(const std::string& playlist_name, const std::vector<std::string>& paths);
    bool removeTrack(const std::string& playlist_name, int index);
    bool moveTrack(const std::string& playlist_name, int src, int dst);
    static int remapIndexAfterMove(int active_idx, int src, int dst);

    void load();
    void save() const;

    AppSettings loadSettings() const;
    void saveSettings(const AppSettings& s) const;

    std::string configDir() const { return config_dir_; }

private:
    static std::string resolveConfigDir(const std::string& override_dir);

    std::string config_dir_;
    std::string playlists_path_;
    std::string settings_path_;
    std::vector<std::string> order_;
    std::map<std::string, std::vector<TrackInfo>> playlists_;
    std::string active_name_ = "Default";
};

}  // namespace monoflac
