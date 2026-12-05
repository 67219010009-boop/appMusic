#include "ui/main_window.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <random>

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QShortcut>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

#include "core/lrc_parser.hpp"
#include "core/metadata.hpp"

namespace monoflac {

namespace {
QFrame* makeVDivider(QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName(QStringLiteral("vSep"));
    f->setFrameShape(QFrame::VLine);
    return f;
}
}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("MonoFLAC"));
    resize(980, 640);
    setAcceptDrops(true);

    playing_playlist_ = store_.activePlaylistName();

    // Restore saved volume, EQ & output device
    AppSettings settings = store_.loadSettings();
    pre_mute_vol_ = settings.volume > 0.0 ? settings.volume : 0.5;
    output_label_ = settings.output_label.empty() ? "Auto" : settings.output_label;
    engine_.setVolume(settings.volume);
    engine_.setOutputDevice(settings.output_device);
    engine_.equalizer().setPreamp(settings.eq_preamp);
    engine_.equalizer().setBands(settings.eq_bands);
    engine_.equalizer().setEnabled(settings.eq_enabled);

    buildUi();
    setupShortcuts();

    btn_dac_->setText(QStringLiteral("OUT: ") + QString::fromStdString(output_label_) + QStringLiteral(" ▾"));
    {
        QSignalBlocker block_vol(vol_slider_);
        vol_slider_->setValue(static_cast<int>(std::llround(settings.volume * 100.0)));
    }
    eq_panel_->setState(settings.eq_enabled, settings.eq_preamp, settings.eq_bands, settings.eq_preset);

    refreshPlaylistTabs();
    loadActivePlaylistTable();

    // Audio engine callbacks marshaled safely to Qt UI thread with generation guard
    engine_.setOnEos([this]() {
        const uint64_t gen = engine_.playbackGeneration();
        QMetaObject::invokeMethod(this, [this, gen]() {
            if (gen != engine_.playbackGeneration()) return;
            if (play_mode_ == 2 && current_track_index_ >= 0) {
                playTrackAtIndex(current_track_index_, playing_playlist_);
            } else {
                playNext(true);
            }
        }, Qt::QueuedConnection);
    });

    engine_.setOnStateChanged([this](PlaybackState st) {
        const uint64_t gen = engine_.playbackGeneration();
        QMetaObject::invokeMethod(this, [this, st, gen]() {
            if (gen != engine_.playbackGeneration()) return;
            if (st == PlaybackState::Playing) {
                btn_play_pause_->setText(QStringLiteral("||"));
                if (!clock_timer_->isActive()) clock_timer_->start();
                if (mpris_) mpris_->updatePlaybackStatus(QStringLiteral("Playing"));
            } else if (st == PlaybackState::Paused) {
                btn_play_pause_->setText(QStringLiteral("▶"));
                clock_timer_->stop();
                if (mpris_) mpris_->updatePlaybackStatus(QStringLiteral("Paused"));
            } else {
                btn_play_pause_->setText(QStringLiteral("▶"));
                clock_timer_->stop();
                if (mpris_) mpris_->updatePlaybackStatus(QStringLiteral("Stopped"));
            }
        }, Qt::QueuedConnection);
    });

    engine_.setOnError([this](const std::string& msg) {
        QMetaObject::invokeMethod(this, [this, msg]() {
            lbl_now_playing_->setText(QStringLiteral("Audio error: ") + QString::fromStdString(msg));
        }, Qt::QueuedConnection);
    });

    engine_.setOnOutputFallback([this](const std::string&) {
        const uint64_t gen = engine_.playbackGeneration();
        QMetaObject::invokeMethod(this, [this, gen]() {
            if (gen != engine_.playbackGeneration()) return;
            output_label_ = "Auto";
            btn_dac_->setText(QStringLiteral("OUT: Auto ▾"));
            saveAllSettings();
        }, Qt::QueuedConnection);
    });

    // Global hardware media keys via MPRIS2
    mpris_ = new MprisService(this);
    connect(mpris_, &MprisService::playRequested, this, [this]() {
        if (!engine_.isPlaying()) togglePlayPause();
    });
    connect(mpris_, &MprisService::pauseRequested, this, [this]() {
        if (engine_.isPlaying()) togglePlayPause();
    });
    connect(mpris_, &MprisService::playPauseRequested, this, &MainWindow::togglePlayPause);
    connect(mpris_, &MprisService::stopRequested, this, &MainWindow::stopPlayback);
    connect(mpris_, &MprisService::nextRequested, this, [this]() { playNext(false); });
    connect(mpris_, &MprisService::previousRequested, this, &MainWindow::playPrevious);
    connect(mpris_, &MprisService::seekRequested, this, &MainWindow::seekRelative);
    connect(mpris_, &MprisService::raiseRequested, this, [this]() {
        showNormal();
        raise();
        activateWindow();
    });
    connect(mpris_, &MprisService::quitRequested, this, &QWidget::close);
    mpris_->start();

    clock_timer_ = new QTimer(this);
    clock_timer_->setInterval(100);
    connect(clock_timer_, &QTimer::timeout, this, &MainWindow::onClockTick);
}

MainWindow::~MainWindow() {
    engine_.stop();
}

void MainWindow::buildUi() {
    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // 1. Elevated Top Transport Deck
    auto* top_bar = new QWidget(central);
    top_bar->setObjectName(QStringLiteral("topBar"));
    auto* top_layout = new QHBoxLayout(top_bar);
    top_layout->setContentsMargins(10, 7, 10, 7);
    top_layout->setSpacing(5);

    btn_prev_ = new QPushButton(QStringLiteral("|<"), top_bar);
    btn_prev_->setFocusPolicy(Qt::NoFocus);
    btn_prev_->setToolTip(QStringLiteral("Previous track (or restart if > 5s)"));
    connect(btn_prev_, &QPushButton::clicked, this, &MainWindow::playPrevious);
    top_layout->addWidget(btn_prev_);

    btn_play_pause_ = new QPushButton(QStringLiteral("▶"), top_bar);
    btn_play_pause_->setObjectName(QStringLiteral("playPauseBtn"));
    btn_play_pause_->setFocusPolicy(Qt::NoFocus);
    btn_play_pause_->setToolTip(QStringLiteral("Play / Pause (Space)"));
    connect(btn_play_pause_, &QPushButton::clicked, this, &MainWindow::togglePlayPause);
    top_layout->addWidget(btn_play_pause_);

    btn_stop_ = new QPushButton(QStringLiteral("■"), top_bar);
    btn_stop_->setFocusPolicy(Qt::NoFocus);
    btn_stop_->setToolTip(QStringLiteral("Stop"));
    connect(btn_stop_, &QPushButton::clicked, this, &MainWindow::stopPlayback);
    top_layout->addWidget(btn_stop_);

    btn_next_ = new QPushButton(QStringLiteral(">|"), top_bar);
    btn_next_->setFocusPolicy(Qt::NoFocus);
    btn_next_->setToolTip(QStringLiteral("Next track"));
    connect(btn_next_, &QPushButton::clicked, this, [this]() { playNext(false); });
    top_layout->addWidget(btn_next_);

    top_layout->addWidget(makeVDivider(top_bar));

    // Click-to-seek + Drag-to-seek bar
    lbl_elapsed_ = new QLabel(QStringLiteral("00:00"), top_bar);
    lbl_elapsed_->setObjectName(QStringLiteral("timeLabel"));
    lbl_elapsed_->setContentsMargins(4, 0, 2, 0);
    top_layout->addWidget(lbl_elapsed_);

    seek_slider_ = new ClickSeekSlider(Qt::Horizontal, top_bar);
    seek_slider_->setRange(0, 1000);
    seek_slider_->setValue(0);
    connect(seek_slider_, &ClickSeekSlider::dragStarted, this, [this]() {
        is_seeking_ = true;
    });
    connect(seek_slider_, &ClickSeekSlider::dragMoved, this, [this](int val) {
        double dur = effectiveDuration();
        if (dur > 0.0) {
            lbl_elapsed_->setText(QString::fromStdString(formatSeconds((val / 1000.0) * dur)));
        }
    });
    connect(seek_slider_, &ClickSeekSlider::seekCommitted, this, [this](int val) {
        seekToFraction(val / 1000.0);
        is_seeking_ = false;
    });
    top_layout->addWidget(seek_slider_, 1);

    lbl_total_ = new QLabel(QStringLiteral("00:00"), top_bar);
    lbl_total_->setObjectName(QStringLiteral("timeLabel"));
    lbl_total_->setContentsMargins(2, 0, 4, 0);
    top_layout->addWidget(lbl_total_);

    top_layout->addWidget(makeVDivider(top_bar));

    // Compact Volume Controls (click-to-jump + +/- buttons)
    auto* lbl_vol = new QLabel(QStringLiteral("VOL"), top_bar);
    lbl_vol->setObjectName(QStringLiteral("timeLabel"));
    top_layout->addWidget(lbl_vol);

    btn_vol_down_ = new QPushButton(QStringLiteral("-"), top_bar);
    btn_vol_down_->setFocusPolicy(Qt::NoFocus);
    btn_vol_down_->setFixedWidth(24);
    connect(btn_vol_down_, &QPushButton::clicked, this, [this]() { adjustVolume(-0.05); });
    top_layout->addWidget(btn_vol_down_);

    vol_slider_ = new ClickSeekSlider(Qt::Horizontal, top_bar);
    vol_slider_->setRange(0, 100);
    vol_slider_->setValue(100);
    vol_slider_->setFixedWidth(84);
    connect(vol_slider_, &QSlider::valueChanged, this, [this](int val) {
        engine_.setVolume(val / 100.0);
    });
    connect(vol_slider_, &ClickSeekSlider::seekCommitted, this, [this](int) {
        saveAllSettings();
    });
    top_layout->addWidget(vol_slider_);

    btn_vol_up_ = new QPushButton(QStringLiteral("+"), top_bar);
    btn_vol_up_->setFocusPolicy(Qt::NoFocus);
    btn_vol_up_->setFixedWidth(24);
    connect(btn_vol_up_, &QPushButton::clicked, this, [this]() { adjustVolume(0.05); });
    top_layout->addWidget(btn_vol_up_);

    top_layout->addWidget(makeVDivider(top_bar));

    btn_eq_toggle_ = new QPushButton(QStringLiteral("EQ"), top_bar);
    btn_eq_toggle_->setFocusPolicy(Qt::NoFocus);
    btn_eq_toggle_->setToolTip(QStringLiteral("Show / Hide 10-Band Equalizer"));
    connect(btn_eq_toggle_, &QPushButton::clicked, this, [this]() {
        bool vis = !eq_panel_->isVisible();
        eq_panel_->setVisible(vis);
        btn_eq_toggle_->setProperty("active", vis);
        btn_eq_toggle_->style()->unpolish(btn_eq_toggle_);
        btn_eq_toggle_->style()->polish(btn_eq_toggle_);
    });
    top_layout->addWidget(btn_eq_toggle_);

    btn_lrc_toggle_ = new QPushButton(QStringLiteral("LRC"), top_bar);
    btn_lrc_toggle_->setFocusPolicy(Qt::NoFocus);
    btn_lrc_toggle_->setToolTip(QStringLiteral("Show / Hide Lyrics"));
    connect(btn_lrc_toggle_, &QPushButton::clicked, this, [this]() {
        bool vis = !lyrics_view_->isVisible();
        lyrics_view_->setVisible(vis);
        btn_lrc_toggle_->setProperty("active", vis);
        btn_lrc_toggle_->style()->unpolish(btn_lrc_toggle_);
        btn_lrc_toggle_->style()->polish(btn_lrc_toggle_);
    });
    top_layout->addWidget(btn_lrc_toggle_);

    root->addWidget(top_bar);

    // 2. Playlist Tab Strip & Actions
    auto* tab_row = new QWidget(central);
    tab_row->setObjectName(QStringLiteral("tabBarRow"));
    auto* tab_layout = new QHBoxLayout(tab_row);
    tab_layout->setContentsMargins(8, 5, 10, 0);
    tab_layout->setSpacing(4);

    tab_bar_ = new QTabBar(tab_row);
    tab_bar_->setFocusPolicy(Qt::NoFocus);
    tab_bar_->setExpanding(false);
    tab_bar_->setDrawBase(false);
    connect(tab_bar_, &QTabBar::currentChanged, this, [this](int idx) {
        if (syncing_tabs_ || idx < 0) return;
        if (table_) table_->cancelHover();
        if (hover_card_) hover_card_->hideCard();
        std::string name = tab_bar_->tabText(idx).toStdString();
        store_.setActivePlaylist(name);
        loadActivePlaylistTable();
        store_.save();
    });
    tab_layout->addWidget(tab_bar_);

    auto* btn_add_pl = new QPushButton(QStringLiteral("+"), tab_row);
    btn_add_pl->setFocusPolicy(Qt::NoFocus);
    btn_add_pl->setToolTip(QStringLiteral("New playlist"));
    btn_add_pl->setFixedWidth(24);
    connect(btn_add_pl, &QPushButton::clicked, this, [this]() {
        bool ok = false;
        QString name = QInputDialog::getText(this, QStringLiteral("New Playlist"),
                                             QStringLiteral("Playlist name:"), QLineEdit::Normal,
                                             QString(), &ok);
        std::string clean = name.trimmed().toStdString();
        if (ok && !clean.empty() && store_.createPlaylist(clean)) {
            store_.setActivePlaylist(clean);
            refreshPlaylistTabs();
            loadActivePlaylistTable();
            store_.save();
        }
    });
    tab_layout->addWidget(btn_add_pl);

    auto* btn_del_pl = new QPushButton(QStringLiteral("-"), tab_row);
    btn_del_pl->setFocusPolicy(Qt::NoFocus);
    btn_del_pl->setToolTip(QStringLiteral("Delete current playlist"));
    btn_del_pl->setFixedWidth(24);
    connect(btn_del_pl, &QPushButton::clicked, this, [this]() {
        if (store_.playlistNames().size() <= 1) return;
        std::string cur = store_.activePlaylistName();
        bool was_playing = (cur == playing_playlist_);
        if (was_playing) {
            stopPlayback();
            current_track_index_ = -1;
        }
        store_.removePlaylist(cur);
        if (was_playing) {
            playing_playlist_ = store_.activePlaylistName();
        }
        refreshPlaylistTabs();
        loadActivePlaylistTable();
        store_.save();
    });
    tab_layout->addWidget(btn_del_pl);

    tab_layout->addStretch(1);

    // Move Track Up / Down buttons (complements drag-and-drop reordering)
    btn_move_up_ = new QPushButton(QStringLiteral("▲"), tab_row);
    btn_move_up_->setFocusPolicy(Qt::NoFocus);
    btn_move_up_->setToolTip(QStringLiteral("Move selected track up (Alt+Up)"));
    btn_move_up_->setFixedWidth(26);
    connect(btn_move_up_, &QPushButton::clicked, this, [this]() {
        int row = table_->currentRow();
        if (row > 0) moveTrackInActivePlaylist(row, row - 1);
    });
    tab_layout->addWidget(btn_move_up_);

    btn_move_down_ = new QPushButton(QStringLiteral("▼"), tab_row);
    btn_move_down_->setFocusPolicy(Qt::NoFocus);
    btn_move_down_->setToolTip(QStringLiteral("Move selected track down (Alt+Down)"));
    btn_move_down_->setFixedWidth(26);
    connect(btn_move_down_, &QPushButton::clicked, this, [this]() {
        int row = table_->currentRow();
        if (row >= 0 && row + 1 < table_->rowCount()) moveTrackInActivePlaylist(row, row + 1);
    });
    tab_layout->addWidget(btn_move_down_);

    auto* btn_add_files = new QPushButton(QStringLiteral("+ Files"), tab_row);
    btn_add_files->setFocusPolicy(Qt::NoFocus);
    connect(btn_add_files, &QPushButton::clicked, this, [this]() {
        QStringList files = QFileDialog::getOpenFileNames(
            this, QStringLiteral("Add Audio Files"), QString(),
            QStringLiteral("Audio Files (*.flac *.wav *.ogg *.oga *.mp3 *.m4a *.opus *.alac);;All Files (*)"));
        if (!files.isEmpty()) {
            std::vector<std::string> paths;
            for (const auto& f : files) paths.push_back(f.toStdString());
            addPathsAndOptionallyPlay(paths, false);
        }
    });
    tab_layout->addWidget(btn_add_files);

    auto* btn_add_folder = new QPushButton(QStringLiteral("+ Folder"), tab_row);
    btn_add_folder->setFocusPolicy(Qt::NoFocus);
    connect(btn_add_folder, &QPushButton::clicked, this, [this]() {
        QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Add Audio Folder"));
        if (!dir.isEmpty()) {
            addPathsAndOptionallyPlay({dir.toStdString()}, false);
        }
    });
    tab_layout->addWidget(btn_add_folder);

    btn_play_mode_ = new QPushButton(QStringLiteral("Rpt: All"), tab_row);
    btn_play_mode_->setFocusPolicy(Qt::NoFocus);
    connect(btn_play_mode_, &QPushButton::clicked, this, [this]() {
        play_mode_ = (play_mode_ + 1) % 3;
        updatePlayModeUi();
    });
    tab_layout->addWidget(btn_play_mode_);

    btn_shuffle_ = new QPushButton(QStringLiteral("Shuf"), tab_row);
    btn_shuffle_->setFocusPolicy(Qt::NoFocus);
    connect(btn_shuffle_, &QPushButton::clicked, this, [this]() {
        shuffle_mode_ = !shuffle_mode_;
        updateShuffleUi();
    });
    tab_layout->addWidget(btn_shuffle_);

    updatePlayModeUi();
    updateShuffleUi();
    root->addWidget(tab_row);

    // 3. Center Splitter: 4-Column Reorderable Playlist Table + Collapsible LyricsView
    splitter_ = new QSplitter(Qt::Horizontal, central);

    table_ = new PlaylistTableWidget(splitter_);
    table_->setHorizontalHeaderLabels({
        QStringLiteral("#"),
        QStringLiteral("Title"),
        QStringLiteral("Artist"),
        QStringLiteral("Time")
    });
    table_->verticalHeader()->setVisible(false);
    table_->verticalHeader()->setDefaultSectionSize(26);
    table_->setAlternatingRowColors(true);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setShowGrid(false);
    table_->horizontalHeader()->setStretchLastSection(false);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    table_->setColumnWidth(0, 40);
    table_->setColumnWidth(2, 210);
    table_->setColumnWidth(3, 66);

    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        table_->cancelHover();
        if (hover_card_) hover_card_->hideCard();
        playTrackAtIndex(row, store_.activePlaylistName());
    });
    connect(table_, &PlaylistTableWidget::rowMoved, this, &MainWindow::moveTrackInActivePlaylist);
    connect(table_, &PlaylistTableWidget::filesDroppedAt, this, [this](const QStringList& paths, int insert_row) {
        std::vector<std::string> vec;
        for (const auto& p : paths) vec.push_back(p.toStdString());
        insertPathsAtRow(vec, insert_row, false);
    });

    hover_card_ = new TrackHoverCard(this);
    connect(table_, &PlaylistTableWidget::rowHovered, this, [this](int row, const QPoint& viewport_pos) {
        if (!isActiveWindow() || !isVisible()) {
            table_->cancelHover();
            hover_card_->hideCard();
            return;
        }
        auto& list = store_.tracksMut();
        if (row < 0 || row >= static_cast<int>(list.size())) {
            hover_card_->hideCard();
            return;
        }
        TrackInfo& track = list[row];
        if (track.codec.empty() || track.file_size <= 0) {
            std::error_code ec;
            if (std::filesystem::is_regular_file(track.path, ec)) {
                TrackInfo probed = extractTrackInfo(track.path);
                if (track.codec.empty()) track.codec = probed.codec;
                if (track.year.empty()) track.year = probed.year;
                if (track.file_size <= 0) track.file_size = probed.file_size;
                if (track.bitrate <= 0) track.bitrate = probed.bitrate;
                if (track.sample_rate <= 0) track.sample_rate = probed.sample_rate;
                if (track.bit_depth <= 0) track.bit_depth = probed.bit_depth;
                if (probed.channels > 0) track.channels = probed.channels;
                if (track.duration <= 0.0) track.duration = probed.duration;
                if (track.album.empty() || track.album == "Unknown Album") track.album = probed.album;
            }
        }
        QPoint anchor_in_window = table_->viewport()->mapTo(this, viewport_pos);
        hover_card_->showForTrack(track, anchor_in_window);
    });
    connect(table_, &PlaylistTableWidget::rowHoverCleared, this, [this]() {
        if (hover_card_) hover_card_->hideCard();
    });

    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        table_->cancelHover();
        if (hover_card_) hover_card_->hideCard();
        QMenu menu(this);
        int clicked_row = table_->indexAt(pos).row();
        if (clicked_row >= 0) {
            table_->selectRow(clicked_row);
            QAction* act_paste_before = menu.addAction(QStringLiteral("Paste Files Before Here"));
            connect(act_paste_before, &QAction::triggered, this, [this, clicked_row]() {
                pasteFromClipboard(clicked_row);
            });
        }
        QAction* act_paste_end = menu.addAction(QStringLiteral("Paste Files to Playlist (Ctrl+V)"));
        connect(act_paste_end, &QAction::triggered, this, [this]() {
            pasteFromClipboard(-1);
        });
        if (clicked_row >= 0) {
            menu.addSeparator();
            QAction* act_up = menu.addAction(QStringLiteral("Move Up (Alt+Up)"));
            act_up->setEnabled(clicked_row > 0);
            connect(act_up, &QAction::triggered, this, [this, clicked_row]() {
                moveTrackInActivePlaylist(clicked_row, clicked_row - 1);
            });
            QAction* act_down = menu.addAction(QStringLiteral("Move Down (Alt+Down)"));
            act_down->setEnabled(clicked_row + 1 < table_->rowCount());
            connect(act_down, &QAction::triggered, this, [this, clicked_row]() {
                moveTrackInActivePlaylist(clicked_row, clicked_row + 1);
            });
            menu.addSeparator();
            QAction* act_del = menu.addAction(QStringLiteral("Remove Track (Del)"));
            connect(act_del, &QAction::triggered, this, [this]() {
                removeSelectedTrack();
            });
        }
        menu.exec(table_->viewport()->mapToGlobal(pos));
    });

    splitter_->addWidget(table_);

    lyrics_view_ = new LyricsView(splitter_);
    lyrics_view_->setVisible(false);
    connect(lyrics_view_, &LyricsView::lineClicked, this, [this](double ts) {
        if (engine_.state() == PlaybackState::Stopped) return;
        double dur = effectiveDuration();
        double target = std::max(0.0, ts);
        if (dur > 0.0) target = std::min(dur, target);
        engine_.seek(target);
        lbl_elapsed_->setText(QString::fromStdString(formatSeconds(target)));
        if (dur > 0.0) {
            seek_slider_->setValue(static_cast<int>(std::llround((target / dur) * 1000.0)));
        }
        lyrics_view_->setActiveTime(target);
    });
    splitter_->addWidget(lyrics_view_);
    splitter_->setSizes({680, 300});

    root->addWidget(splitter_, 1);

    // 4. Collapsible 10-Band EQ Drawer (hidden by default)
    eq_panel_ = new EqPanel(central);
    eq_panel_->setVisible(false);
    connect(eq_panel_, &EqPanel::enabledChanged, this, [this](bool en) {
        engine_.equalizer().setEnabled(en);
        saveAllSettings();
    });
    connect(eq_panel_, &EqPanel::preampChanged, this, [this](double db) {
        engine_.equalizer().setPreamp(db);
        saveAllSettings();
    });
    connect(eq_panel_, &EqPanel::bandChanged, this, [this](int idx, double db) {
        engine_.equalizer().setBandGain(idx, db);
        saveAllSettings();
    });
    connect(eq_panel_, &EqPanel::bandsChanged, this, [this](const std::array<double, kEqBandCount>& gains) {
        engine_.equalizer().setBands(gains);
        saveAllSettings();
    });
    connect(eq_panel_, &EqPanel::resetRequested, this, [this]() {
        engine_.equalizer().reset();
        saveAllSettings();
    });
    root->addWidget(eq_panel_);

    // 5. Elevated Bottom Status Bar (clean: Title — Artist | N tracks | spec | OUT)
    auto* status_row = new QWidget(central);
    status_row->setObjectName(QStringLiteral("statusBarRow"));
    auto* status_layout = new QHBoxLayout(status_row);
    status_layout->setContentsMargins(10, 6, 10, 6);
    status_layout->setSpacing(12);

    lbl_now_playing_ = new QLabel(QStringLiteral("Ready"), status_row);
    lbl_now_playing_->setObjectName(QStringLiteral("trackLabel"));
    status_layout->addWidget(lbl_now_playing_, 1);

    lbl_track_count_ = new QLabel(QStringLiteral("0 tracks"), status_row);
    lbl_track_count_->setObjectName(QStringLiteral("metaLabel"));
    status_layout->addWidget(lbl_track_count_);

    lbl_audio_spec_ = new QLabel(QString(), status_row);
    lbl_audio_spec_->setObjectName(QStringLiteral("metaLabel"));
    status_layout->addWidget(lbl_audio_spec_);

    btn_dac_ = new QPushButton(QStringLiteral("OUT: Auto ▾"), status_row);
    btn_dac_->setObjectName(QStringLiteral("dacBtn"));
    btn_dac_->setFocusPolicy(Qt::NoFocus);
    connect(btn_dac_, &QPushButton::clicked, this, &MainWindow::openDacMenu);
    status_layout->addWidget(btn_dac_);

    root->addWidget(status_row);
    setCentralWidget(central);
}

void MainWindow::setupShortcuts() {
    // Window-wide shortcuts so Space / Left / Right / Alt+Up / Alt+Down work even when table has focus
    auto bind = [this](const QKeySequence& seq, auto fn) {
        auto* sc = new QShortcut(seq, this);
        sc->setContext(Qt::WindowShortcut);
        connect(sc, &QShortcut::activated, this, fn);
    };

    bind(QKeySequence(Qt::Key_Space), [this]() { togglePlayPause(); });
    bind(QKeySequence(Qt::Key_Left), [this]() { seekRelative(-5.0); });
    bind(QKeySequence(Qt::Key_Right), [this]() { seekRelative(5.0); });
    bind(QKeySequence(Qt::ALT | Qt::Key_Up), [this]() {
        int row = table_->currentRow();
        if (row > 0) moveTrackInActivePlaylist(row, row - 1);
    });
    bind(QKeySequence(Qt::ALT | Qt::Key_Down), [this]() {
        int row = table_->currentRow();
        if (row >= 0 && row + 1 < table_->rowCount()) moveTrackInActivePlaylist(row, row + 1);
    });
    bind(QKeySequence(Qt::Key_Delete), [this]() { removeSelectedTrack(); });
    bind(QKeySequence::Paste, [this]() { pasteFromClipboard(-1); });
}

double MainWindow::effectiveDuration() const {
    double d = engine_.duration();
    return d > 0.0 ? d : known_track_duration_;
}

void MainWindow::refreshPlaylistTabs() {
    syncing_tabs_ = true;
    while (tab_bar_->count() > 0) tab_bar_->removeTab(0);
    auto names = store_.playlistNames();
    std::string active = store_.activePlaylistName();
    int active_idx = 0;
    for (int i = 0; i < static_cast<int>(names.size()); ++i) {
        tab_bar_->addTab(QString::fromStdString(names[i]));
        if (names[i] == active) active_idx = i;
    }
    tab_bar_->setCurrentIndex(active_idx);
    syncing_tabs_ = false;
}

void MainWindow::loadActivePlaylistTable() {
    if (table_) table_->cancelHover();
    if (hover_card_) hover_card_->hideCard();
    const auto& list = store_.tracks();
    table_->setRowCount(static_cast<int>(list.size()));
    bool is_playing_pl = (store_.activePlaylistName() == playing_playlist_);

    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        const auto& t = list[i];
        bool is_active = is_playing_pl && (i == current_track_index_);

        auto* num_item = new QTableWidgetItem(
            is_active ? QStringLiteral("▶") : QString::asprintf("%02d", i + 1));
        num_item->setTextAlignment(Qt::AlignCenter);
        num_item->setForeground(is_active ? QColor("#ffffff") : QColor("#7c869b"));

        auto* title_item = new QTableWidgetItem(QString::fromStdString(t.title));
        title_item->setForeground(QColor("#ffffff"));
        if (is_active) {
            QFont f = title_item->font();
            f.setBold(true);
            title_item->setFont(f);
        }

        auto* artist_item = new QTableWidgetItem(QString::fromStdString(t.artist));
        artist_item->setForeground(QColor("#aeb8ca"));

        auto* time_item = new QTableWidgetItem(
            t.duration > 0.0 ? QString::fromStdString(formatSeconds(t.duration)) : QStringLiteral("--:--"));
        time_item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        time_item->setForeground(QColor("#8a94a8"));

        table_->setItem(i, 0, num_item);
        table_->setItem(i, 1, title_item);
        table_->setItem(i, 2, artist_item);
        table_->setItem(i, 3, time_item);
    }

    if (is_playing_pl && current_track_index_ >= 0 && current_track_index_ < table_->rowCount()) {
        table_->selectRow(current_track_index_);
    }
    updateTrackCountLabel();
}

void MainWindow::updateTrackCountLabel() {
    size_t n = store_.tracks().size();
    lbl_track_count_->setText(
        QStringLiteral("%1 %2").arg(n).arg(n == 1 ? QStringLiteral("track") : QStringLiteral("tracks")));
}

void MainWindow::updatePlayModeUi() {
    if (play_mode_ == 0) {
        btn_play_mode_->setText(QStringLiteral("Rpt: Off"));
    } else if (play_mode_ == 1) {
        btn_play_mode_->setText(QStringLiteral("Rpt: All"));
    } else {
        btn_play_mode_->setText(QStringLiteral("Rpt: 1"));
    }
    btn_play_mode_->setProperty("active", play_mode_ != 0);
    btn_play_mode_->style()->unpolish(btn_play_mode_);
    btn_play_mode_->style()->polish(btn_play_mode_);
}

void MainWindow::updateShuffleUi() {
    btn_shuffle_->setProperty("active", shuffle_mode_);
    btn_shuffle_->style()->unpolish(btn_shuffle_);
    btn_shuffle_->style()->polish(btn_shuffle_);
}

void MainWindow::saveAllSettings() {
    AppSettings s;
    s.volume = engine_.volume();
    EqState eq = engine_.equalizer().getState();
    s.eq_enabled = eq.enabled;
    s.eq_preamp = eq.preamp_db;
    s.eq_bands = eq.bands;
    s.eq_preset = eq_panel_->presetName();
    s.output_device = engine_.outputDevice();
    s.output_label = output_label_;
    store_.saveSettings(s);
}

void MainWindow::addPathsAndOptionallyPlay(const std::vector<std::string>& paths, bool auto_play) {
    int end_row = static_cast<int>(store_.tracks(store_.activePlaylistName()).size());
    insertPathsAtRow(paths, end_row, auto_play);
}

void MainWindow::insertPathsAtRow(const std::vector<std::string>& paths, int insert_row, bool auto_play) {
    std::string active = store_.activePlaylistName();
    int total_before = static_cast<int>(store_.tracks(active).size());
    int clamped_row = std::clamp(insert_row, 0, total_before);
    int added = store_.insertPathsAt(active, clamped_row, paths);
    if (added > 0) {
        if (active == playing_playlist_) {
            current_track_index_ = PlaylistStore::remapIndexAfterInsert(current_track_index_, clamped_row, added);
        }
        loadActivePlaylistTable();
        if (clamped_row < table_->rowCount()) {
            table_->selectRow(clamped_row);
        }
        store_.save();
        if (auto_play || (!engine_.isPlaying() && current_track_index_ < 0)) {
            playTrackAtIndex(clamped_row, active);
        }
    }
}

void MainWindow::pasteFromClipboard(int insert_row) {
    const QClipboard* cb = QApplication::clipboard();
    if (!cb) return;
    const QMimeData* mime = cb->mimeData();
    if (!mime) return;

    std::vector<std::string> urls;
    if (mime->hasUrls()) {
        for (const QUrl& u : mime->urls()) {
            if (u.isLocalFile()) {
                urls.push_back(u.toEncoded().toStdString());
            }
        }
    }

    std::string gnome_files;
    if (mime->hasFormat(QStringLiteral("x-special/gnome-copied-files"))) {
        gnome_files = QString::fromUtf8(mime->data(QStringLiteral("x-special/gnome-copied-files"))).toStdString();
    }

    std::string plain_text;
    if (mime->hasText()) {
        plain_text = mime->text().toStdString();
    }

    auto paths = parseClipboardPaths(urls, gnome_files, plain_text);
    if (paths.empty()) return;

    int target_row = (insert_row >= 0)
        ? insert_row
        : static_cast<int>(store_.tracks(store_.activePlaylistName()).size());
    insertPathsAtRow(paths, target_row, false);
}

void MainWindow::moveTrackInActivePlaylist(int from_row, int to_row) {
    std::string active = store_.activePlaylistName();
    if (!store_.moveTrack(active, from_row, to_row)) return;

    if (active == playing_playlist_) {
        current_track_index_ = PlaylistStore::remapIndexAfterMove(current_track_index_, from_row, to_row);
    }

    loadActivePlaylistTable();
    table_->selectRow(to_row);
    store_.save();
}

void MainWindow::removeSelectedTrack() {
    int row = table_->currentRow();
    if (row < 0) return;
    std::string active = store_.activePlaylistName();
    if (active == playing_playlist_) {
        if (row < current_track_index_) {
            --current_track_index_;
        } else if (row == current_track_index_) {
            stopPlayback();
            current_track_index_ = -1;
        }
    }
    store_.removeTrack(active, row);
    loadActivePlaylistTable();
    if (row < table_->rowCount()) {
        table_->selectRow(row);
    } else if (table_->rowCount() > 0) {
        table_->selectRow(table_->rowCount() - 1);
    }
    store_.save();
}

bool MainWindow::playTrackAtIndex(int index, const std::string& playlist_name) {
    std::string target_pl = playlist_name.empty() ? store_.activePlaylistName() : playlist_name;
    auto& list = store_.tracksMut(target_pl);
    if (index < 0 || index >= static_cast<int>(list.size())) return false;

    TrackInfo& track = list[index];
    std::error_code ec;
    if (!std::filesystem::is_regular_file(track.path, ec)) {
        lbl_now_playing_->setText(
            QStringLiteral("Missing file: ") + QString::fromStdString(std::filesystem::path(track.path).filename().string()));
        return false;
    }

    playing_playlist_ = target_pl;
    current_track_index_ = index;
    known_track_duration_ = track.duration;

    if (!engine_.load(track.path, true, 0.0)) {
        lbl_now_playing_->setText(QStringLiteral("Error loading track"));
        return false;
    }

    lbl_now_playing_->setText(
        QString::fromStdString(track.title + " — " + track.artist));
    lbl_audio_spec_->setText(QString::fromStdString(track.formatSpec()));
    lbl_elapsed_->setText(QStringLiteral("00:00"));
    lbl_total_->setText(QString::fromStdString(formatSeconds(track.duration)));
    seek_slider_->setValue(0);

    // Load .lrc or embedded lyrics (re-probe embedded tags if loaded from JSON cache)
    auto lyrics = loadLyricsForAudioFile(track.path, track.embedded_lyrics);
    if (lyrics.empty() && track.embedded_lyrics.empty()) {
        TrackInfo probed = extractTrackInfo(track.path);
        if (!probed.embedded_lyrics.empty()) {
            track.embedded_lyrics = probed.embedded_lyrics;
            lyrics = loadLyricsForAudioFile(track.path, track.embedded_lyrics);
        }
    }
    lyrics_view_->setLyrics(lyrics);

    if (store_.activePlaylistName() == playing_playlist_) {
        loadActivePlaylistTable();
    }

    if (mpris_) {
        mpris_->updateMetadata(
            QString::fromStdString(track.title),
            QString::fromStdString(track.artist),
            QString::fromStdString(track.album),
            track.duration,
            index);
        mpris_->updatePlaybackStatus(QStringLiteral("Playing"));
    }
    return true;
}

void MainWindow::togglePlayPause() {
    if (engine_.isPlaying()) {
        engine_.pause();
    } else if (engine_.isPaused()) {
        engine_.play();
    } else {
        const auto& list = store_.tracks(playing_playlist_);
        if (list.empty()) {
            playing_playlist_ = store_.activePlaylistName();
        }
        const auto& active_list = store_.tracks(playing_playlist_);
        if (!active_list.empty()) {
            int idx = current_track_index_;
            if (idx < 0 || idx >= static_cast<int>(active_list.size())) {
                idx = std::max(0, table_->currentRow());
                if (idx >= static_cast<int>(active_list.size())) idx = 0;
            }
            playTrackAtIndex(idx, playing_playlist_);
        }
    }
}

void MainWindow::stopPlayback() {
    engine_.stop();
    lbl_elapsed_->setText(QStringLiteral("00:00"));
    seek_slider_->setValue(0);
    lyrics_view_->setActiveTime(0.0);
}

void MainWindow::playNext(bool from_eos) {
    const auto& list = store_.tracks(playing_playlist_);
    if (list.empty()) return;

    int total = static_cast<int>(list.size());
    if (from_eos && play_mode_ == 2) {
        playTrackAtIndex(current_track_index_, playing_playlist_);
        return;
    }

    int attempts = 0;
    while (attempts < total) {
        int next_idx = 0;
        if (shuffle_mode_ && total > 1) {
            static thread_local std::mt19937 rng{std::random_device{}()};
            std::uniform_int_distribution<int> dist(0, total - 2);
            int r = dist(rng);
            next_idx = (r >= current_track_index_) ? r + 1 : r;
        } else {
            next_idx = current_track_index_ + 1;
            if (next_idx >= total) {
                if (play_mode_ == 1 || (!from_eos && play_mode_ == 2)) {
                    next_idx = 0;
                } else {
                    stopPlayback();
                    return;
                }
            }
        }
        if (playTrackAtIndex(next_idx, playing_playlist_)) {
            return;
        }
        current_track_index_ = next_idx;
        ++attempts;
    }
    stopPlayback();
}

void MainWindow::playPrevious() {
    const auto& list = store_.tracks(playing_playlist_);
    if (list.empty()) return;

    if (engine_.position() > 5.0) {
        engine_.seek(0.0);
        lbl_elapsed_->setText(QStringLiteral("00:00"));
        seek_slider_->setValue(0);
        lyrics_view_->setActiveTime(0.0);
    } else {
        int prev_idx = current_track_index_ - 1;
        if (prev_idx < 0) prev_idx = static_cast<int>(list.size()) - 1;
        playTrackAtIndex(prev_idx, playing_playlist_);
    }
}

void MainWindow::seekToFraction(double fraction) {
    if (engine_.state() == PlaybackState::Stopped) {
        seek_slider_->setValue(0);
        return;
    }
    double dur = effectiveDuration();
    if (dur <= 0.0) return;
    double target = std::clamp(fraction, 0.0, 1.0) * dur;
    engine_.seek(target);
    lbl_elapsed_->setText(QString::fromStdString(formatSeconds(target)));
    seek_slider_->setValue(static_cast<int>(std::llround(std::clamp(fraction, 0.0, 1.0) * 1000.0)));
    lyrics_view_->setActiveTime(target);
}

void MainWindow::seekRelative(double delta_sec) {
    if (engine_.state() == PlaybackState::Stopped) return;
    double dur = effectiveDuration();
    double target = std::max(0.0, engine_.position() + delta_sec);
    if (dur > 0.0) target = std::min(dur, target);
    engine_.seek(target);
    lbl_elapsed_->setText(QString::fromStdString(formatSeconds(target)));
    if (dur > 0.0) {
        seek_slider_->setValue(static_cast<int>(std::llround((target / dur) * 1000.0)));
    }
    lyrics_view_->setActiveTime(target);
}

void MainWindow::adjustVolume(double delta) {
    int next = std::clamp(vol_slider_->value() + static_cast<int>(std::llround(delta * 100.0)), 0, 100);
    vol_slider_->setValue(next);
    saveAllSettings();
}

void MainWindow::toggleMute() {
    if (vol_slider_->value() > 0) {
        pre_mute_vol_ = vol_slider_->value() / 100.0;
        vol_slider_->setValue(0);
    } else {
        vol_slider_->setValue(static_cast<int>(std::llround((pre_mute_vol_ > 0.0 ? pre_mute_vol_ : 0.5) * 100.0)));
    }
    saveAllSettings();
}

void MainWindow::openDacMenu() {
    auto devices = getAvailableAudioDevices();
    std::string current_dev = engine_.outputDevice();
    QMenu menu(this);
    bool has_dac = false;
    for (const auto& d : devices) {
        if (d.is_dac) has_dac = true;
    }

    for (const auto& d : devices) {
        QString label = QString::fromStdString(d.name);
        if (d.device == current_dev) {
            label = QStringLiteral("✓  ") + label;
        }
        QAction* act = menu.addAction(label);
        connect(act, &QAction::triggered, this, [this, d]() {
            output_label_ = d.short_label.empty() ? "Auto" : d.short_label;
            btn_dac_->setText(QStringLiteral("OUT: ") + QString::fromStdString(output_label_) + QStringLiteral(" ▾"));
            engine_.setOutputDevice(d.device);
            saveAllSettings();
        });
        if (d.is_default && !has_dac) {
            menu.addSeparator();
            QAction* no_dac = menu.addAction(QStringLiteral("DAC: ไม่มี (ไม่พบ DAC ภายนอก)"));
            no_dac->setEnabled(false);
            if (devices.size() > 1) menu.addSeparator();
        }
    }
    menu.exec(btn_dac_->mapToGlobal(QPoint(0, -menu.sizeHint().height())));
}

void MainWindow::onClockTick() {
    if (!engine_.isPlaying() || is_seeking_ || seek_slider_->isDragging()) return;
    double pos = engine_.position();
    double dur = effectiveDuration();
    lbl_elapsed_->setText(QString::fromStdString(formatSeconds(pos)));
    if (dur > 0.0) {
        if (known_track_duration_ <= 0.0 && engine_.duration() > 0.0) {
            known_track_duration_ = engine_.duration();
            auto& list = store_.tracksMut(playing_playlist_);
            if (current_track_index_ >= 0 && current_track_index_ < static_cast<int>(list.size())) {
                list[current_track_index_].duration = known_track_duration_;
                if (store_.activePlaylistName() == playing_playlist_ &&
                    current_track_index_ < table_->rowCount()) {
                    if (auto* item = table_->item(current_track_index_, 3)) {
                        item->setText(QString::fromStdString(formatSeconds(known_track_duration_)));
                    }
                }
            }
        }
        lbl_total_->setText(QString::fromStdString(formatSeconds(dur)));
        seek_slider_->setValue(static_cast<int>(std::llround(std::clamp(pos / dur, 0.0, 1.0) * 1000.0)));
    }
    lyrics_view_->setActiveTime(pos);
}

void MainWindow::keyPressEvent(QKeyEvent* event) {
    switch (event->key()) {
        case Qt::Key_MediaPlay:
            if (!engine_.isPlaying()) togglePlayPause();
            return;
        case Qt::Key_MediaPause:
            if (engine_.isPlaying()) togglePlayPause();
            return;
        case Qt::Key_MediaTogglePlayPause:
            togglePlayPause();
            return;
        case Qt::Key_MediaStop:
            stopPlayback();
            return;
        case Qt::Key_MediaNext:
            playNext(false);
            return;
        case Qt::Key_MediaPrevious:
            playPrevious();
            return;
        case Qt::Key_VolumeMute:
            toggleMute();
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter:
            if (table_->hasFocus() && table_->currentRow() >= 0) {
                playTrackAtIndex(table_->currentRow(), store_.activePlaylistName());
                return;
            }
            break;
        default:
            break;
    }
    QMainWindow::keyPressEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls()) {
        event->acceptProposedAction();
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    std::vector<std::string> paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) {
            paths.push_back(url.toLocalFile().toStdString());
        }
    }
    if (!paths.empty()) {
        addPathsAndOptionallyPlay(paths, false);
    }
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::ActivationChange && !isActiveWindow()) {
        if (table_) table_->cancelHover();
        if (hover_card_) hover_card_->hideCard();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (table_) table_->cancelHover();
    if (hover_card_) hover_card_->hideCard();
    engine_.stop();
    if (mpris_) mpris_->stop();
    store_.save();
    saveAllSettings();
    QMainWindow::closeEvent(event);
}

}  // namespace monoflac
