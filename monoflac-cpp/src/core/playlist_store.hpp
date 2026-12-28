#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "core/equalizer.hpp"
#include "core/metadata.hpp"

namespace monoflac {

struct AppSettings {
    double volume = 1.0;
    bool eq_enabled = false;
    bool spatial_enabled = false;
    double eq_preamp = 0.0;
    std::array<double, kEqBandCount> eq_bands = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::string eq_preset = "Flat";
    std::string output_device = "default";
    std::string output_label = "Auto";
    bool output_is_dac = false;
    int play_mode = 1;
    bool shuffle_mode = false;
    int window_width = 1020;
    int window_height = 660;
    bool eq_visible = false;
    bool lyrics_visible = false;
    int splitter_left = 700;
    int splitter_right = 320;
    bool lyrics_show_romaji = true;
    bool lyrics_show_th = true;
    bool lyrics_show_en = false;
    bool remote_enabled = false;
    int remote_port = 8765;
    std::string remote_token;
    std::string remote_tunnel_url;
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
    int insertPathsAt(const std::string& playlist_name, int insert_row, const std::vector<std::string>& paths);
    int insertTracksAt(const std::string& playlist_name, int insert_row, const std::vector<TrackInfo>& new_tracks);
    bool removeTrack(const std::string& playlist_name, int index);
    int removeTracks(const std::string& playlist_name, const std::vector<int>& rows);
    bool moveTrack(const std::string& playlist_name, int src, int dst);
    bool moveTracks(const std::string& playlist_name, const std::vector<int>& rows,
                    int insert_row, std::vector<int>* out_new_rows = nullptr);
    static int remapIndexAfterMove(int active_idx, int src, int dst);
    static int remapIndexAfterMultiMove(int active_idx, const std::vector<int>& moved_rows, int insert_row);
    static int remapIndexAfterMultiRemove(int active_idx, const std::vector<int>& removed_rows);
    static int remapIndexAfterInsert(int active_idx, int insert_row, int count);
    static int computeDropInsertRow(int hover_row, int hover_y, int row_top, int row_height, int row_count);
    static int computeInternalMoveTarget(int from_row, int insert_row, int row_count);

    void load();
    void save() const;

    AppSettings loadSettings() const;
    void saveSettings(const AppSettings& s) const;

    std::string configDir() const { return config_dir_; }
    uint64_t revision() const { return revision_; }
    std::string lastBackupPath() const { return last_backup_path_; }

private:
    static std::string resolveConfigDir(const std::string& override_dir);

    std::string config_dir_;
    std::string playlists_path_;
    std::string settings_path_;
    std::vector<std::string> order_;
    std::map<std::string, std::vector<TrackInfo>> playlists_;
    std::string active_name_ = "Default";
    uint64_t revision_ = 1;
    std::string last_backup_path_;
};

}  // namespace monoflac
