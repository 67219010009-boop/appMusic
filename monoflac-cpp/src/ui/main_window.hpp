#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <QLabel>
#include <QMainWindow>
#include <QPushButton>
#include <QResizeEvent>
#include <QSplitter>
#include <QTabBar>
#include <QTimer>

#include "core/audio_engine.hpp"
#include "core/mpris.hpp"
#include "core/playlist_store.hpp"
#include "core/remote_server.hpp"
#include "core/shuffle_queue.hpp"
#include "ui/eq_panel.hpp"
#include "ui/lyrics_view.hpp"
#include "ui/remote_dialog.hpp"
#include "ui/track_hover_card.hpp"
#include "ui/widgets.hpp"

namespace monoflac {

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    void addPathsAndOptionallyPlay(const std::vector<std::string>& paths, bool auto_play);

protected:
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    void buildUi();
    void setupShortcuts();
    void refreshPlaylistTabs();
    void loadActivePlaylistTable();
    void updateActiveTrackRowVisuals(int old_row, int new_row);
    void updateTrackCountLabel();
    void updateTrackActionStates();
    void updatePlayPauseUi(PlaybackState st);
    void updateVolumeUi(int vol_pct);
    void updateSpatialToggleUi(bool enabled);
    void toggleSpatial();
    void updateEqToggleUi(bool visible);
    void updateLyricsToggleUi(bool visible);
    void updateRemoteToggleUi(bool running);
    void openRemoteDialog();
    void setupRemoteServer(const AppSettings& settings);
    void applyPhoneMirrorSync(bool active, const std::string& playlist, int index, double position_sec, bool playing);
    void loadTrackVisualsAsync(const std::string& target_pl, int index, const TrackInfo& track, uint64_t gen, bool for_mirror);
    void updatePlayModeUi();
    void updateShuffleUi();
    void toggleDragSelectMode();
    void updateDragSelectUi();
    void updateDacButtonUi(bool is_dac);
    void setNowPlayingText(const QString& text, bool is_error = false);
    void refreshNowPlayingElide();
    void saveAllSettings();
    void scheduleSettingsSave();
    double effectiveDuration() const;

    void openNewPlaylistDialog();
    void confirmDeletePlaylist();
    void showAboutDialog();

    bool playTrackAtIndex(int index, const std::string& playlist_name = "", bool sync_shuffle_history = true, bool auto_play = true);
    void insertPathsAtRow(const std::vector<std::string>& paths, int insert_row, bool auto_play);
    void selectAllTracks();
    void copySelectedTracksToClipboard();
    void pasteFromClipboard(int insert_row = -1);
    void moveTrackInActivePlaylist(int from_row, int to_row);
    void moveTracksInActivePlaylist(const QList<int>& rows, int insert_row);
    void removeSelectedTrack();
    void togglePlayPause();
    void stopPlayback();
    void playNext(bool from_eos = false);
    void playPrevious();
    void seekToFraction(double fraction);
    void seekRelative(double delta_sec);
    void adjustVolume(double delta);
    void toggleMute();
    void openDacMenu();
    void onClockTick();

    struct AsyncState {
        std::atomic<bool> alive{true};
        std::atomic<uint64_t> latest_hover_probe_id{0};
        std::mutex invoke_mutex;
        MainWindow* target = nullptr;
    };

    AudioEngine engine_;
    PlaylistStore store_;
    ShuffleQueue shuffle_queue_;
    MprisService* mpris_ = nullptr;
    RemoteServer* remote_server_ = nullptr;
    RemoteDialog* remote_dialog_ = nullptr;
    std::shared_ptr<AsyncState> async_state_;

    std::string playing_playlist_ = "Default";
    std::string loaded_table_playlist_;
    std::string output_label_ = "Auto";
    bool output_is_dac_ = false;
    QString now_playing_full_text_ = QStringLiteral("Ready");
    bool now_playing_is_error_ = false;
    bool now_playing_icon_playing_ = false;
    int last_remote_port_ = 8765;
    int current_track_index_ = -1;
    int consecutive_error_skips_ = 0;
    int active_scans_ = 0;
    uint64_t hover_probe_id_ = 0;
    double known_track_duration_ = 0.0;
    bool phone_mirror_active_ = false;
    double phone_mirror_pos_ = 0.0;
    bool phone_mirror_playing_ = false;
    uint64_t phone_mirror_visual_gen_ = 0;
    int play_mode_ = 1;  // 0 = Off, 1 = Loop All, 2 = Repeat One
    bool shuffle_mode_ = false;
    bool is_seeking_ = false;
    double pre_mute_vol_ = 0.5;
    bool syncing_tabs_ = false;
    bool drag_select_mode_ = false;
    bool lyrics_show_romaji_ = true;
    bool lyrics_show_th_ = true;
    bool lyrics_show_en_ = false;
    std::vector<int> saved_splitter_sizes_;

    QTimer* clock_timer_ = nullptr;
    QTimer* copy_feedback_timer_ = nullptr;
    QTimer* settings_save_timer_ = nullptr;
    QTimer* mirror_timeout_ = nullptr;

    // Top bar
    QPushButton* btn_prev_ = nullptr;
    QPushButton* btn_play_pause_ = nullptr;
    QPushButton* btn_stop_ = nullptr;
    QPushButton* btn_next_ = nullptr;
    QLabel* lbl_elapsed_ = nullptr;
    ClickSeekSlider* seek_slider_ = nullptr;
    QLabel* lbl_total_ = nullptr;
    QPushButton* btn_mute_ = nullptr;
    ClickSeekSlider* vol_slider_ = nullptr;
    QLabel* lbl_vol_pct_ = nullptr;
    QPushButton* btn_spatial_toggle_ = nullptr;
    QPushButton* btn_eq_toggle_ = nullptr;
    QPushButton* btn_lrc_toggle_ = nullptr;
    QPushButton* btn_remote_ = nullptr;
    QPushButton* btn_about_ = nullptr;

    // Tab bar row
    QWidget* tab_bar_row_ = nullptr;
    QTabBar* tab_bar_ = nullptr;
    QPushButton* btn_add_pl_ = nullptr;
    QPushButton* btn_del_pl_ = nullptr;
    QPushButton* btn_move_up_ = nullptr;
    QPushButton* btn_move_down_ = nullptr;
    QPushButton* btn_drag_select_ = nullptr;
    QPushButton* btn_play_mode_ = nullptr;
    QPushButton* btn_shuffle_ = nullptr;

    // Center
    QSplitter* splitter_ = nullptr;
    PlaylistTableWidget* table_ = nullptr;
    LyricsView* lyrics_view_ = nullptr;
    TrackHoverCard* hover_card_ = nullptr;

    // EQ drawer
    EqPanel* eq_panel_ = nullptr;

    // Status bar
    QLabel* lbl_now_playing_icon_ = nullptr;
    QLabel* lbl_now_playing_ = nullptr;
    QLabel* lbl_track_count_ = nullptr;
    QLabel* lbl_audio_spec_ = nullptr;
    QPushButton* btn_dac_ = nullptr;
};

}  // namespace monoflac
