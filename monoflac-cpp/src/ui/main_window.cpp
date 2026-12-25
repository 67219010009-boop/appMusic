#include "ui/main_window.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <random>

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QItemSelection>
#include <QItemSelectionModel>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QShortcut>
#include <QSizePolicy>
#include <QStandardPaths>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>

#include "core/fs_utf8.hpp"
#include "core/lrc_parser.hpp"
#include "core/metadata.hpp"
#include "ui/icons.hpp"
#include "ui/theme.hpp"

namespace monoflac {

namespace {

QFrame* makeVDivider(QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName(QStringLiteral("vSep"));
    f->setFrameShape(QFrame::NoFrame);
    f->setFixedWidth(1);
    return f;
}

#ifdef MONOFLAC_ENABLE_MPRIS
QString writeMprisCoverArtUrl(const std::string& audio_path) {
    if (audio_path.empty()) return {};
    namespace fs = std::filesystem;
    std::error_code ec;
    auto fsize = fs::is_regular_file(utf8Path(audio_path), ec) ? fs::file_size(utf8Path(audio_path), ec) : 0;
    if (ec) fsize = 0;

    QByteArray key_input = QByteArray::fromStdString(audio_path) + ':' + QByteArray::number(static_cast<qulonglong>(fsize));
    QString hash = QString::fromLatin1(
        QCryptographicHash::hash(key_input, QCryptographicHash::Sha256).toHex().left(20));

    QString cache_root = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (cache_root.isEmpty()) cache_root = QDir::tempPath();
    QDir cache_dir(cache_root + QStringLiteral("/monoflac/mpris_art"));
    if (!cache_dir.exists() && !cache_dir.mkpath(QStringLiteral("."))) {
        return {};
    }

    static const char* kExts[] = {".jpg", ".png", ".webp", ".gif"};
    for (const char* ext : kExts) {
        QString candidate = cache_dir.filePath(hash + QLatin1String(ext));
        if (QFile::exists(candidate)) {
            return QUrl::fromLocalFile(candidate).toString();
        }
    }

    auto bytes = extractCoverArtBytes(audio_path);
    if (bytes.empty()) return {};

    QString ext = QStringLiteral(".jpg");
    if (bytes.size() >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 && bytes[2] == 0x4E && bytes[3] == 0x47) {
        ext = QStringLiteral(".png");
    } else if (bytes.size() >= 12 && bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == 'F' &&
               bytes[8] == 'W' && bytes[9] == 'E' && bytes[10] == 'B' && bytes[11] == 'P') {
        ext = QStringLiteral(".webp");
    } else if (bytes.size() >= 4 && bytes[0] == 'G' && bytes[1] == 'I' && bytes[2] == 'F') {
        ext = QStringLiteral(".gif");
    }

    QString final_path = cache_dir.filePath(hash + ext);
    QString tmp_path = final_path + QStringLiteral(".tmp");
    QFile out(tmp_path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    qint64 written = out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
    out.close();
    if (written != static_cast<qint64>(bytes.size())) {
        QFile::remove(tmp_path);
        return {};
    }
    QFile::remove(final_path);
    if (!QFile::rename(tmp_path, final_path)) {
        QFile::remove(tmp_path);
        return {};
    }
    return QUrl::fromLocalFile(final_path).toString();
}
#endif

QFrame* makeHDivider(QWidget* parent) {
    auto* f = new QFrame(parent);
    f->setObjectName(QStringLiteral("hSep"));
    f->setFrameShape(QFrame::NoFrame);
    f->setFixedHeight(1);
    return f;
}

void repolish(QWidget* w) {
    if (!w || !w->style()) return;
    w->style()->unpolish(w);
    w->style()->polish(w);
    w->update();
}

void configureBarButton(QPushButton* btn, const char* variant = nullptr) {
    btn->setFocusPolicy(Qt::NoFocus);
    btn->setCursor(Qt::PointingHandCursor);
    if (variant) {
        btn->setProperty("variant", QString::fromLatin1(variant));
    }
}

QString playModeToMprisLoop(int mode) {
    if (mode == 0) return QStringLiteral("None");
    if (mode == 2) return QStringLiteral("Track");
    return QStringLiteral("Playlist");
}

int mprisLoopToPlayMode(const QString& status) {
    if (status == QStringLiteral("None")) return 0;
    if (status == QStringLiteral("Track")) return 2;
    return 1;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("MonoFLAC"));
    resize(1020, 660);
    setMinimumSize(780, 480);
    setAcceptDrops(true);

    playing_playlist_ = store_.activePlaylistName();

    // Restore saved volume, EQ, output device & lyrics subtitle prefs
    AppSettings settings = store_.loadSettings();
    pre_mute_vol_ = settings.volume > 0.0 ? settings.volume : 0.5;
    output_label_ = settings.output_label.empty() ? "Auto" : settings.output_label;
    output_is_dac_ = (settings.output_device != "default" && !settings.output_device.empty()) ||
                     (output_label_.find("DAC") != std::string::npos);
    lyrics_show_romaji_ = settings.lyrics_show_romaji;
    lyrics_show_th_ = settings.lyrics_show_th;
    lyrics_show_en_ = settings.lyrics_show_en;

    engine_.setVolume(settings.volume);
    engine_.setOutputDevice(settings.output_device);
    engine_.equalizer().setPreamp(settings.eq_preamp);
    engine_.equalizer().setBands(settings.eq_bands);
    engine_.equalizer().setEnabled(settings.eq_enabled);

    buildUi();
    setupShortcuts();

    updateDacButtonUi(output_is_dac_);
    const int initial_vol = static_cast<int>(std::llround(settings.volume * 100.0));
    {
        QSignalBlocker block_vol(vol_slider_);
        vol_slider_->setValue(initial_vol);
    }
    updateVolumeUi(initial_vol);
    updatePlayPauseUi(PlaybackState::Stopped);
    eq_panel_->setState(settings.eq_enabled, settings.eq_preamp, settings.eq_bands, settings.eq_preset);
    if (lyrics_view_) {
        lyrics_view_->setSubtitlePrefs(lyrics_show_romaji_, lyrics_show_th_, lyrics_show_en_);
    }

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
            updatePlayPauseUi(st);
            if (st == PlaybackState::Playing) {
                if (!clock_timer_->isActive()) clock_timer_->start();
                if (lyrics_view_) lyrics_view_->setPlaybackClock(engine_.position(), true);
                if (mpris_) mpris_->updatePlaybackStatus(QStringLiteral("Playing"));
            } else if (st == PlaybackState::Paused) {
                clock_timer_->stop();
                if (lyrics_view_) lyrics_view_->setPlaybackClock(engine_.position(), false);
                if (mpris_) mpris_->updatePlaybackStatus(QStringLiteral("Paused"));
            } else {
                clock_timer_->stop();
                if (lyrics_view_) lyrics_view_->setPlaybackClock(0.0, false);
                if (mpris_) mpris_->updatePlaybackStatus(QStringLiteral("Stopped"));
            }
        }, Qt::QueuedConnection);
    });

    engine_.setOnError([this](const std::string& msg) {
        QMetaObject::invokeMethod(this, [this, msg]() {
            setNowPlayingText(QStringLiteral("Audio error: ") + QString::fromStdString(msg), true);
        }, Qt::QueuedConnection);
    });

    engine_.setOnOutputFallback([this](const std::string&) {
        const uint64_t gen = engine_.playbackGeneration();
        QMetaObject::invokeMethod(this, [this, gen]() {
            if (gen != engine_.playbackGeneration()) return;
            output_label_ = "Auto";
            output_is_dac_ = false;
            updateDacButtonUi(false);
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
    mpris_->setPositionProvider([this]() { return engine_.position(); });
    connect(mpris_, &MprisService::seekRequested, this, &MainWindow::seekRelative);
    connect(mpris_, &MprisService::setPositionRequested, this, [this](double pos_sec) {
        double dur = effectiveDuration();
        if (engine_.state() == PlaybackState::Stopped || dur <= 0.0) return;
        seekToFraction(std::clamp(pos_sec / dur, 0.0, 1.0));
    });
    connect(mpris_, &MprisService::raiseRequested, this, [this]() {
        showNormal();
        raise();
        activateWindow();
    });
    connect(mpris_, &MprisService::volumeChangeRequested, this, [this](double vol) {
        int pct = std::clamp(static_cast<int>(std::llround(vol * 100.0)), 0, 100);
        if (pct > 0) pre_mute_vol_ = pct / 100.0;
        if (pct != vol_slider_->value()) {
            vol_slider_->setValue(pct);
        }
        saveAllSettings();
    });
    connect(mpris_, &MprisService::loopStatusChangeRequested, this, [this](const QString& status) {
        int next_mode = mprisLoopToPlayMode(status);
        if (next_mode != play_mode_) {
            play_mode_ = next_mode;
            updatePlayModeUi();
        }
        mpris_->updateLoopStatus(playModeToMprisLoop(play_mode_));
    });
    connect(mpris_, &MprisService::shuffleChangeRequested, this, [this](bool enabled) {
        if (enabled != shuffle_mode_) {
            shuffle_mode_ = enabled;
            updateShuffleUi();
        }
        mpris_->updateShuffle(shuffle_mode_);
    });
    connect(mpris_, &MprisService::quitRequested, this, &QWidget::close);
    mpris_->start();
    mpris_->updateVolume(vol_slider_->value() / 100.0);
    mpris_->updateLoopStatus(playModeToMprisLoop(play_mode_));
    mpris_->updateShuffle(shuffle_mode_);

    clock_timer_ = new QTimer(this);
    clock_timer_->setInterval(100);
    connect(clock_timer_, &QTimer::timeout, this, &MainWindow::onClockTick);

    copy_feedback_timer_ = new QTimer(this);
    copy_feedback_timer_->setSingleShot(true);
    copy_feedback_timer_->setInterval(2200);
    connect(copy_feedback_timer_, &QTimer::timeout, this, &MainWindow::updateTrackCountLabel);
}

MainWindow::~MainWindow() {
    engine_.stop();
}

void MainWindow::buildUi() {
    auto* central = new QWidget(this);
    auto* root = new QVBoxLayout(central);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // -------------------------------------------------------------------------
    // 1. Sleek Top Transport Deck (4 organized clusters)
    // -------------------------------------------------------------------------
    auto* top_bar = new QWidget(central);
    top_bar->setObjectName(QStringLiteral("topBar"));
    auto* top_layout = new QHBoxLayout(top_bar);
    top_layout->setContentsMargins(14, 10, 14, 10);
    top_layout->setSpacing(8);

    // Cluster 1: Transport Controls
    auto* transport_layout = new QHBoxLayout();
    transport_layout->setContentsMargins(0, 0, 0, 0);
    transport_layout->setSpacing(4);

    btn_prev_ = new QPushButton(top_bar);
    configureBarButton(btn_prev_, "icon");
    btn_prev_->setFixedSize(32, 32);
    btn_prev_->setIcon(icons::icon(IconId::Prev, theme::textPrimary(), 16));
    btn_prev_->setIconSize(QSize(16, 16));
    btn_prev_->setToolTip(QStringLiteral("Previous track (or restart if > 5s)"));
    connect(btn_prev_, &QPushButton::clicked, this, &MainWindow::playPrevious);
    transport_layout->addWidget(btn_prev_);

    btn_play_pause_ = new QPushButton(top_bar);
    btn_play_pause_->setObjectName(QStringLiteral("playPauseBtn"));
    configureBarButton(btn_play_pause_);
    btn_play_pause_->setFixedSize(36, 36);
    btn_play_pause_->setIcon(icons::icon(IconId::Play, theme::textPrimary(), 16));
    btn_play_pause_->setIconSize(QSize(16, 16));
    btn_play_pause_->setToolTip(QStringLiteral("Play / Pause (Space)"));
    connect(btn_play_pause_, &QPushButton::clicked, this, &MainWindow::togglePlayPause);
    transport_layout->addWidget(btn_play_pause_);

    btn_stop_ = new QPushButton(top_bar);
    configureBarButton(btn_stop_, "icon");
    btn_stop_->setFixedSize(32, 32);
    btn_stop_->setIcon(icons::icon(IconId::Stop, theme::textSecondary(), 14));
    btn_stop_->setIconSize(QSize(14, 14));
    btn_stop_->setToolTip(QStringLiteral("Stop playback"));
    connect(btn_stop_, &QPushButton::clicked, this, &MainWindow::stopPlayback);
    transport_layout->addWidget(btn_stop_);

    btn_next_ = new QPushButton(top_bar);
    configureBarButton(btn_next_, "icon");
    btn_next_->setFixedSize(32, 32);
    btn_next_->setIcon(icons::icon(IconId::Next, theme::textPrimary(), 16));
    btn_next_->setIconSize(QSize(16, 16));
    btn_next_->setToolTip(QStringLiteral("Next track"));
    connect(btn_next_, &QPushButton::clicked, this, [this]() { playNext(false); });
    transport_layout->addWidget(btn_next_);

    top_layout->addLayout(transport_layout);
    top_layout->addWidget(makeVDivider(top_bar));

    // Cluster 2: Seek Scrubber & Tabular Timestamps
    lbl_elapsed_ = new QLabel(QStringLiteral("00:00"), top_bar);
    lbl_elapsed_->setObjectName(QStringLiteral("timeLabel"));
    lbl_elapsed_->setMinimumWidth(42);
    lbl_elapsed_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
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
    lbl_total_->setMinimumWidth(42);
    lbl_total_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    top_layout->addWidget(lbl_total_);

    top_layout->addWidget(makeVDivider(top_bar));

    // Cluster 3: Volume (Mute Icon + Slider + Numeric %)
    btn_mute_ = new QPushButton(top_bar);
    configureBarButton(btn_mute_, "icon");
    btn_mute_->setFixedSize(30, 30);
    btn_mute_->setIconSize(QSize(16, 16));
    btn_mute_->setToolTip(QStringLiteral("Mute / Unmute"));
    connect(btn_mute_, &QPushButton::clicked, this, &MainWindow::toggleMute);
    top_layout->addWidget(btn_mute_);

    vol_slider_ = new ClickSeekSlider(Qt::Horizontal, top_bar);
    vol_slider_->setRange(0, 100);
    vol_slider_->setValue(100);
    vol_slider_->setFixedWidth(94);
    vol_slider_->setToolTip(QStringLiteral("Volume"));
    connect(vol_slider_, &QSlider::valueChanged, this, [this](int val) {
        engine_.setVolume(val / 100.0);
        updateVolumeUi(val);
        if (mpris_) mpris_->updateVolume(val / 100.0);
    });
    connect(vol_slider_, &ClickSeekSlider::seekCommitted, this, [this](int) {
        saveAllSettings();
    });
    top_layout->addWidget(vol_slider_);

    lbl_vol_pct_ = new QLabel(QStringLiteral("100%"), top_bar);
    lbl_vol_pct_->setObjectName(QStringLiteral("timeLabel"));
    lbl_vol_pct_->setFixedWidth(34);
    lbl_vol_pct_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    top_layout->addWidget(lbl_vol_pct_);

    top_layout->addWidget(makeVDivider(top_bar));

    // Cluster 4: View Toggles & About/Shortcuts
    btn_eq_toggle_ = new QPushButton(QStringLiteral("EQ"), top_bar);
    configureBarButton(btn_eq_toggle_);
    btn_eq_toggle_->setIconSize(QSize(15, 15));
    btn_eq_toggle_->setToolTip(QStringLiteral("Show / Hide 10-Band Equalizer"));
    connect(btn_eq_toggle_, &QPushButton::clicked, this, [this]() {
        bool vis = !eq_panel_->isVisible();
        eq_panel_->setVisible(vis);
        updateEqToggleUi(vis);
    });
    top_layout->addWidget(btn_eq_toggle_);

    btn_lrc_toggle_ = new QPushButton(QStringLiteral("Lyrics"), top_bar);
    configureBarButton(btn_lrc_toggle_);
    btn_lrc_toggle_->setIconSize(QSize(15, 15));
    btn_lrc_toggle_->setToolTip(QStringLiteral("Show / Hide Synced Lyrics"));
    connect(btn_lrc_toggle_, &QPushButton::clicked, this, [this]() {
        bool vis = !lyrics_view_->isVisible();
        if (!vis && lyrics_view_->isExpanded()) {
            lyrics_view_->setExpanded(false);
            if (tab_bar_row_) tab_bar_row_->setVisible(true);
            if (table_) table_->setVisible(true);
            if (!saved_splitter_sizes_.empty()) {
                QList<int> sizes;
                for (int s : saved_splitter_sizes_) sizes.append(s);
                splitter_->setSizes(sizes);
            } else {
                splitter_->setSizes({700, 340});
            }
        }
        lyrics_view_->setVisible(vis);
        updateLyricsToggleUi(vis);
    });
    top_layout->addWidget(btn_lrc_toggle_);

    btn_about_ = new QPushButton(top_bar);
    configureBarButton(btn_about_, "icon");
    btn_about_->setFixedSize(30, 30);
    btn_about_->setIcon(icons::icon(IconId::Info, theme::textSecondary(), 16));
    btn_about_->setIconSize(QSize(16, 16));
    btn_about_->setToolTip(QStringLiteral("About & Keyboard Shortcuts (F1)"));
    connect(btn_about_, &QPushButton::clicked, this, &MainWindow::showAboutDialog);
    top_layout->addWidget(btn_about_);

    updateEqToggleUi(false);
    updateLyricsToggleUi(false);

    root->addWidget(top_bar);

    // -------------------------------------------------------------------------
    // 2. Playlist Tab Strip & Track Toolbar
    // -------------------------------------------------------------------------
    tab_bar_row_ = new QWidget(central);
    tab_bar_row_->setObjectName(QStringLiteral("tabBarRow"));
    auto* tab_row = tab_bar_row_;
    auto* tab_layout = new QHBoxLayout(tab_row);
    tab_layout->setContentsMargins(10, 6, 12, 0);
    tab_layout->setSpacing(6);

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
    tab_layout->addWidget(tab_bar_, 0, Qt::AlignBottom);

    auto* pl_btns = new QHBoxLayout();
    pl_btns->setContentsMargins(2, 0, 0, 4);
    pl_btns->setSpacing(2);

    btn_add_pl_ = new QPushButton(tab_row);
    configureBarButton(btn_add_pl_, "icon");
    btn_add_pl_->setFixedSize(28, 28);
    btn_add_pl_->setIcon(icons::icon(IconId::Plus, theme::textSecondary(), 14));
    btn_add_pl_->setIconSize(QSize(14, 14));
    btn_add_pl_->setToolTip(QStringLiteral("New Playlist"));
    connect(btn_add_pl_, &QPushButton::clicked, this, &MainWindow::openNewPlaylistDialog);
    pl_btns->addWidget(btn_add_pl_);

    btn_del_pl_ = new QPushButton(tab_row);
    configureBarButton(btn_del_pl_, "icon");
    btn_del_pl_->setFixedSize(28, 28);
    btn_del_pl_->setIcon(icons::icon(IconId::Trash, theme::textSecondary(), 14));
    btn_del_pl_->setIconSize(QSize(14, 14));
    btn_del_pl_->setToolTip(QStringLiteral("Delete Current Playlist"));
    connect(btn_del_pl_, &QPushButton::clicked, this, &MainWindow::confirmDeletePlaylist);
    pl_btns->addWidget(btn_del_pl_);

    tab_layout->addLayout(pl_btns);
    tab_layout->addStretch(1);

    auto* actions_layout = new QHBoxLayout();
    actions_layout->setContentsMargins(0, 0, 0, 4);
    actions_layout->setSpacing(4);

    btn_move_up_ = new QPushButton(tab_row);
    configureBarButton(btn_move_up_, "icon");
    btn_move_up_->setFixedSize(28, 28);
    btn_move_up_->setIcon(icons::icon(IconId::ArrowUp, theme::textSecondary(), 14));
    btn_move_up_->setIconSize(QSize(14, 14));
    btn_move_up_->setToolTip(QStringLiteral("Move selected track up (Alt+Up)"));
    connect(btn_move_up_, &QPushButton::clicked, this, [this]() {
        int row = table_->currentRow();
        if (row > 0) moveTrackInActivePlaylist(row, row - 1);
    });
    actions_layout->addWidget(btn_move_up_);

    btn_move_down_ = new QPushButton(tab_row);
    configureBarButton(btn_move_down_, "icon");
    btn_move_down_->setFixedSize(28, 28);
    btn_move_down_->setIcon(icons::icon(IconId::ArrowDown, theme::textSecondary(), 14));
    btn_move_down_->setIconSize(QSize(14, 14));
    btn_move_down_->setToolTip(QStringLiteral("Move selected track down (Alt+Down)"));
    connect(btn_move_down_, &QPushButton::clicked, this, [this]() {
        int row = table_->currentRow();
        if (row >= 0 && row + 1 < table_->rowCount()) moveTrackInActivePlaylist(row, row + 1);
    });
    actions_layout->addWidget(btn_move_down_);

    btn_drag_select_ = new QPushButton(QStringLiteral("Select"), tab_row);
    configureBarButton(btn_drag_select_);
    btn_drag_select_->setIconSize(QSize(14, 14));
    connect(btn_drag_select_, &QPushButton::clicked, this, &MainWindow::toggleDragSelectMode);
    actions_layout->addWidget(btn_drag_select_);

    actions_layout->addWidget(makeVDivider(tab_row));

    auto* btn_add_files = new QPushButton(QStringLiteral("Files"), tab_row);
    configureBarButton(btn_add_files, "ghost");
    btn_add_files->setIcon(icons::icon(IconId::FilePlus, theme::textSecondary(), 14));
    btn_add_files->setIconSize(QSize(14, 14));
    btn_add_files->setToolTip(QStringLiteral("Add Audio Files"));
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
    actions_layout->addWidget(btn_add_files);

    auto* btn_add_folder = new QPushButton(QStringLiteral("Folder"), tab_row);
    configureBarButton(btn_add_folder, "ghost");
    btn_add_folder->setIcon(icons::icon(IconId::FolderPlus, theme::textSecondary(), 14));
    btn_add_folder->setIconSize(QSize(14, 14));
    btn_add_folder->setToolTip(QStringLiteral("Add Audio Folder"));
    connect(btn_add_folder, &QPushButton::clicked, this, [this]() {
        QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Add Audio Folder"));
        if (!dir.isEmpty()) {
            addPathsAndOptionallyPlay({dir.toStdString()}, false);
        }
    });
    actions_layout->addWidget(btn_add_folder);

    actions_layout->addWidget(makeVDivider(tab_row));

    btn_play_mode_ = new QPushButton(QStringLiteral("All"), tab_row);
    configureBarButton(btn_play_mode_);
    btn_play_mode_->setIconSize(QSize(14, 14));
    connect(btn_play_mode_, &QPushButton::clicked, this, [this]() {
        play_mode_ = (play_mode_ + 1) % 3;
        updatePlayModeUi();
        if (mpris_) mpris_->updateLoopStatus(playModeToMprisLoop(play_mode_));
    });
    actions_layout->addWidget(btn_play_mode_);

    btn_shuffle_ = new QPushButton(QStringLiteral("Shuffle"), tab_row);
    configureBarButton(btn_shuffle_);
    btn_shuffle_->setIconSize(QSize(14, 14));
    btn_shuffle_->setToolTip(QStringLiteral("Toggle Shuffle Playback"));
    connect(btn_shuffle_, &QPushButton::clicked, this, [this]() {
        shuffle_mode_ = !shuffle_mode_;
        updateShuffleUi();
        if (mpris_) mpris_->updateShuffle(shuffle_mode_);
    });
    actions_layout->addWidget(btn_shuffle_);

    tab_layout->addLayout(actions_layout);

    updatePlayModeUi();
    updateShuffleUi();
    updateDragSelectUi();
    root->addWidget(tab_row);

    // -------------------------------------------------------------------------
    // 3. Center Splitter: Reorderable Playlist Table + Collapsible LyricsView
    // -------------------------------------------------------------------------
    splitter_ = new QSplitter(Qt::Horizontal, central);

    table_ = new PlaylistTableWidget(splitter_);
    table_->setHorizontalHeaderLabels({
        QStringLiteral("#"),
        QStringLiteral("Title"),
        QStringLiteral("Artist"),
        QStringLiteral("Time")
    });
    table_->verticalHeader()->setVisible(false);
    table_->verticalHeader()->setDefaultSectionSize(34);
    table_->setIconSize(QSize(14, 14));
    table_->setAlternatingRowColors(true);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setShowGrid(false);
    table_->horizontalHeader()->setStretchLastSection(false);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    table_->setColumnWidth(0, 44);
    table_->setColumnWidth(2, 220);
    table_->setColumnWidth(3, 72);

    connect(table_, &QTableWidget::currentCellChanged, this, [this](int, int, int, int) {
        updateTrackActionStates();
    });
    connect(table_, &QTableWidget::itemSelectionChanged, this, [this]() {
        updateTrackActionStates();
        if (!copy_feedback_timer_ || !copy_feedback_timer_->isActive()) {
            updateTrackCountLabel();
        }
    });
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int) {
        table_->cancelHover();
        if (hover_card_) hover_card_->hideCard();
        playTrackAtIndex(row, store_.activePlaylistName());
    });
    connect(table_, &PlaylistTableWidget::rowMoved, this, &MainWindow::moveTrackInActivePlaylist);
    connect(table_, &PlaylistTableWidget::rowsMoved, this, &MainWindow::moveTracksInActivePlaylist);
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
            if (std::filesystem::is_regular_file(utf8Path(track.path), ec)) {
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
            const bool already_sel = table_->selectionModel() &&
                                     table_->selectionModel()->isRowSelected(clicked_row, QModelIndex());
            if (!already_sel) {
                table_->selectRow(clicked_row);
                table_->setCurrentCell(clicked_row, 0, QItemSelectionModel::NoUpdate);
            }
        }
        const auto selected_rows = table_->selectedRowIndices();
        const int sel_count = static_cast<int>(selected_rows.size());

        if (sel_count > 0) {
            QString copy_label = (sel_count == 1)
                ? QStringLiteral("Copy Track (Ctrl+C)")
                : QStringLiteral("Copy %1 Tracks (Ctrl+C)").arg(sel_count);
            QAction* act_copy = menu.addAction(
                icons::icon(IconId::Clipboard, theme::textSecondary(), 14),
                copy_label);
            connect(act_copy, &QAction::triggered, this, &MainWindow::copySelectedTracksToClipboard);
        }
        if (table_->rowCount() > 0) {
            QAction* act_sel_all = menu.addAction(
                icons::icon(IconId::Check, theme::textSecondary(), 14),
                QStringLiteral("Select All (Ctrl+A)"));
            connect(act_sel_all, &QAction::triggered, this, &MainWindow::selectAllTracks);
        }
        if (sel_count > 0 || table_->rowCount() > 0) {
            menu.addSeparator();
        }
        if (clicked_row >= 0) {
            QAction* act_paste_before = menu.addAction(
                icons::icon(IconId::Clipboard, theme::textSecondary(), 14),
                QStringLiteral("Paste Files Before Here"));
            connect(act_paste_before, &QAction::triggered, this, [this, clicked_row]() {
                pasteFromClipboard(clicked_row);
            });
        }
        QAction* act_paste_end = menu.addAction(
            icons::icon(IconId::Clipboard, theme::textSecondary(), 14),
            QStringLiteral("Paste Files to Playlist (Ctrl+V)"));
        connect(act_paste_end, &QAction::triggered, this, [this]() {
            pasteFromClipboard(-1);
        });
        if (clicked_row >= 0 || sel_count > 0) {
            menu.addSeparator();
            const bool single_move = (sel_count == 1);
            const int move_row = single_move ? selected_rows.front() : clicked_row;
            QAction* act_up = menu.addAction(
                icons::icon(IconId::ArrowUp, theme::textSecondary(), 14),
                QStringLiteral("Move Up (Alt+Up)"));
            act_up->setEnabled(single_move && move_row > 0);
            connect(act_up, &QAction::triggered, this, [this, move_row]() {
                moveTrackInActivePlaylist(move_row, move_row - 1);
            });
            QAction* act_down = menu.addAction(
                icons::icon(IconId::ArrowDown, theme::textSecondary(), 14),
                QStringLiteral("Move Down (Alt+Down)"));
            act_down->setEnabled(single_move && move_row >= 0 && move_row + 1 < table_->rowCount());
            connect(act_down, &QAction::triggered, this, [this, move_row]() {
                moveTrackInActivePlaylist(move_row, move_row + 1);
            });
            menu.addSeparator();
            QString del_label = (sel_count > 1)
                ? QStringLiteral("Remove %1 Tracks (Del)").arg(sel_count)
                : QStringLiteral("Remove Track (Del)");
            QAction* act_del = menu.addAction(
                icons::icon(IconId::Trash, theme::danger(), 14),
                del_label);
            connect(act_del, &QAction::triggered, this, &MainWindow::removeSelectedTrack);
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
        lyrics_view_->setPlaybackClock(target, engine_.isPlaying());
    });
    connect(lyrics_view_, &LyricsView::subtitlePrefsChanged, this, [this](bool ro, bool th, bool en) {
        lyrics_show_romaji_ = ro;
        lyrics_show_th_ = th;
        lyrics_show_en_ = en;
        saveAllSettings();
    });
    connect(lyrics_view_, &LyricsView::expandToggled, this, [this](bool expanded) {
        if (table_) table_->cancelHover();
        if (hover_card_) hover_card_->hideCard();
        if (expanded) {
            saved_splitter_sizes_.clear();
            for (int s : splitter_->sizes()) saved_splitter_sizes_.push_back(s);
            if (tab_bar_row_) tab_bar_row_->setVisible(false);
            if (table_) table_->setVisible(false);
            lyrics_view_->setVisible(true);
            updateLyricsToggleUi(true);
        } else {
            if (tab_bar_row_) tab_bar_row_->setVisible(true);
            if (table_) table_->setVisible(true);
            if (!saved_splitter_sizes_.empty()) {
                QList<int> sizes;
                for (int s : saved_splitter_sizes_) sizes.append(s);
                splitter_->setSizes(sizes);
            } else {
                splitter_->setSizes({700, 340});
            }
        }
    });
    splitter_->addWidget(lyrics_view_);
    splitter_->setSizes({700, 320});

    root->addWidget(splitter_, 1);

    // -------------------------------------------------------------------------
    // 4. Collapsible 10-Band EQ Drawer (hidden by default)
    // -------------------------------------------------------------------------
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

    // -------------------------------------------------------------------------
    // 5. Elevated Bottom Status Bar
    // -------------------------------------------------------------------------
    auto* status_row = new QWidget(central);
    status_row->setObjectName(QStringLiteral("statusBarRow"));
    auto* status_layout = new QHBoxLayout(status_row);
    status_layout->setContentsMargins(14, 7, 14, 7);
    status_layout->setSpacing(10);

    lbl_now_playing_icon_ = new QLabel(status_row);
    lbl_now_playing_icon_->setFixedSize(16, 16);
    lbl_now_playing_icon_->setAlignment(Qt::AlignCenter);
    lbl_now_playing_icon_->setPixmap(
        icons::pixmap(IconId::MusicNote, 14, theme::textMuted(), std::max<qreal>(2.0, devicePixelRatioF())));
    status_layout->addWidget(lbl_now_playing_icon_);

    lbl_now_playing_ = new QLabel(QStringLiteral("Ready"), status_row);
    lbl_now_playing_->setObjectName(QStringLiteral("trackLabel"));
    lbl_now_playing_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    lbl_now_playing_->installEventFilter(this);
    status_layout->addWidget(lbl_now_playing_, 1);

    lbl_track_count_ = new QLabel(QStringLiteral("0 tracks"), status_row);
    lbl_track_count_->setObjectName(QStringLiteral("metaLabel"));
    status_layout->addWidget(lbl_track_count_);

    lbl_audio_spec_ = new QLabel(QString(), status_row);
    lbl_audio_spec_->setObjectName(QStringLiteral("specBadge"));
    lbl_audio_spec_->setVisible(false);
    status_layout->addWidget(lbl_audio_spec_);

    btn_dac_ = new QPushButton(QStringLiteral("Auto"), status_row);
    btn_dac_->setObjectName(QStringLiteral("dacBtn"));
    configureBarButton(btn_dac_);
    btn_dac_->setIconSize(QSize(14, 14));
    connect(btn_dac_, &QPushButton::clicked, this, &MainWindow::openDacMenu);
    status_layout->addWidget(btn_dac_);

    root->addWidget(status_row);
    setCentralWidget(central);
}

void MainWindow::setupShortcuts() {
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
    bind(QKeySequence(Qt::CTRL | Qt::Key_B), [this]() { toggleDragSelectMode(); });
    bind(QKeySequence::SelectAll, [this]() { selectAllTracks(); });
    bind(QKeySequence::Copy, [this]() { copySelectedTracksToClipboard(); });
    bind(QKeySequence::Paste, [this]() { pasteFromClipboard(-1); });
    bind(QKeySequence(Qt::Key_F1), [this]() { showAboutDialog(); });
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

    if (btn_del_pl_) {
        const bool can_delete = names.size() > 1;
        btn_del_pl_->setEnabled(can_delete);
        btn_del_pl_->setToolTip(
            can_delete ? QStringLiteral("Delete Current Playlist")
                       : QStringLiteral("Cannot delete the only playlist"));
    }
}

void MainWindow::loadActivePlaylistTable() {
    if (table_) table_->cancelHover();
    if (hover_card_) hover_card_->hideCard();
    const auto& list = store_.tracks();
    table_->setRowCount(static_cast<int>(list.size()));
    bool is_playing_pl = (store_.activePlaylistName() == playing_playlist_);

    const QColor c_primary = theme::textPrimary();
    const QColor c_secondary = theme::textSecondary();
    const QColor c_muted = theme::textMuted();
    const QColor c_accent = theme::accent();
    const QColor c_accent_hover = theme::accentHover();

    const qreal icon_dpr = std::max<qreal>(2.0, devicePixelRatioF());
    for (int i = 0; i < static_cast<int>(list.size()); ++i) {
        const auto& t = list[i];
        bool is_active = is_playing_pl && (i == current_track_index_);

        table_->removeCellWidget(i, 0);
        auto* num_item = new QTableWidgetItem(
            is_active ? QString() : QString::asprintf("%02d", i + 1));
        num_item->setTextAlignment(Qt::AlignCenter);
        num_item->setData(kTrackPathRole, QString::fromStdString(t.path));
        if (!is_active) {
            num_item->setForeground(c_muted);
        }

        auto* title_item = new QTableWidgetItem(QString::fromStdString(t.title));
        title_item->setForeground(is_active ? c_accent : c_primary);
        if (is_active) {
            QFont f = title_item->font();
            f.setBold(true);
            title_item->setFont(f);
        }

        auto* artist_item = new QTableWidgetItem(QString::fromStdString(t.artist));
        artist_item->setForeground(is_active ? c_primary : c_secondary);

        auto* time_item = new QTableWidgetItem(
            t.duration > 0.0 ? QString::fromStdString(formatSeconds(t.duration)) : QStringLiteral("--:--"));
        time_item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
        time_item->setForeground(is_active ? c_accent_hover : c_muted);

        table_->setItem(i, 0, num_item);
        table_->setItem(i, 1, title_item);
        table_->setItem(i, 2, artist_item);
        table_->setItem(i, 3, time_item);

        if (is_active) {
            auto* indicator = new QLabel(table_);
            indicator->setAlignment(Qt::AlignCenter);
            indicator->setAttribute(Qt::WA_TransparentForMouseEvents, true);
            indicator->setPixmap(icons::pixmap(IconId::NowPlaying, 14, c_accent, icon_dpr));
            table_->setCellWidget(i, 0, indicator);
        }
    }

    if (is_playing_pl && current_track_index_ >= 0 && current_track_index_ < table_->rowCount()) {
        table_->selectRow(current_track_index_);
    }
    updateTrackCountLabel();
    updateTrackActionStates();
}

void MainWindow::updateTrackCountLabel() {
    if (!lbl_track_count_) return;
    const size_t total = store_.tracks().size();
    const size_t sel = table_ ? table_->selectedRowIndices().size() : 0;
    if (sel > 1) {
        lbl_track_count_->setText(
            QStringLiteral("%1 selected / %2 %3")
                .arg(sel)
                .arg(total)
                .arg(total == 1 ? QStringLiteral("track") : QStringLiteral("tracks")));
    } else {
        lbl_track_count_->setText(
            QStringLiteral("%1 %2").arg(total).arg(total == 1 ? QStringLiteral("track") : QStringLiteral("tracks")));
    }
}

void MainWindow::updateTrackActionStates() {
    if (!table_ || !btn_move_up_ || !btn_move_down_) return;
    const auto selected = table_->selectedRowIndices();
    const int count = table_->rowCount();
    const bool single_selected = (selected.size() == 1);
    const int row = single_selected ? selected.front() : table_->currentRow();
    const bool has_single = single_selected && (row >= 0 && row < count);
    btn_move_up_->setEnabled(has_single && row > 0);
    btn_move_down_->setEnabled(has_single && row + 1 < count);
}

void MainWindow::updatePlayPauseUi(PlaybackState st) {
    if (!btn_play_pause_) return;
    const bool playing = (st == PlaybackState::Playing);
    btn_play_pause_->setProperty("playing", playing);
    repolish(btn_play_pause_);
    btn_play_pause_->setIcon(icons::icon(
        playing ? IconId::Pause : IconId::Play,
        playing ? theme::onAccent() : theme::textPrimary(),
        16));

    if (lbl_now_playing_icon_ && !now_playing_is_error_) {
        lbl_now_playing_icon_->setPixmap(icons::pixmap(
            IconId::MusicNote,
            14,
            playing ? theme::accent() : theme::textMuted(),
            std::max<qreal>(2.0, devicePixelRatioF())));
    }
}

void MainWindow::updateVolumeUi(int vol_pct) {
    if (lbl_vol_pct_) {
        lbl_vol_pct_->setText(QStringLiteral("%1%").arg(vol_pct));
    }
    if (!btn_mute_) return;
    if (vol_pct <= 0) {
        btn_mute_->setIcon(icons::icon(IconId::VolumeMute, theme::textMuted(), 16));
        btn_mute_->setToolTip(QStringLiteral("Unmute (0%)"));
    } else if (vol_pct <= 50) {
        btn_mute_->setIcon(icons::icon(IconId::VolumeLow, theme::textSecondary(), 16));
        btn_mute_->setToolTip(QStringLiteral("Mute (%1%)").arg(vol_pct));
    } else {
        btn_mute_->setIcon(icons::icon(IconId::VolumeHigh, theme::textPrimary(), 16));
        btn_mute_->setToolTip(QStringLiteral("Mute (%1%)").arg(vol_pct));
    }
}

void MainWindow::updateEqToggleUi(bool visible) {
    if (!btn_eq_toggle_) return;
    btn_eq_toggle_->setProperty("active", visible);
    repolish(btn_eq_toggle_);
    btn_eq_toggle_->setIcon(icons::icon(
        IconId::Equalizer,
        visible ? theme::accent() : theme::textSecondary(),
        15));
}

void MainWindow::updateLyricsToggleUi(bool visible) {
    if (!btn_lrc_toggle_) return;
    btn_lrc_toggle_->setProperty("active", visible);
    repolish(btn_lrc_toggle_);
    btn_lrc_toggle_->setIcon(icons::icon(
        IconId::Lyrics,
        visible ? theme::accent() : theme::textSecondary(),
        15));
}

void MainWindow::updatePlayModeUi() {
    const bool active = (play_mode_ != 0);
    if (play_mode_ == 0) {
        btn_play_mode_->setText(QStringLiteral("Off"));
        btn_play_mode_->setToolTip(QStringLiteral("Repeat: Off (click to cycle)"));
    } else if (play_mode_ == 1) {
        btn_play_mode_->setText(QStringLiteral("All"));
        btn_play_mode_->setToolTip(QStringLiteral("Repeat: Playlist (click to cycle)"));
    } else {
        btn_play_mode_->setText(QStringLiteral("1"));
        btn_play_mode_->setToolTip(QStringLiteral("Repeat: Single Track (click to cycle)"));
    }
    btn_play_mode_->setProperty("active", active);
    repolish(btn_play_mode_);
    btn_play_mode_->setIcon(icons::icon(
        play_mode_ == 2 ? IconId::RepeatOne : IconId::Repeat,
        active ? theme::accent() : theme::textSecondary(),
        14));
}

void MainWindow::updateShuffleUi() {
    btn_shuffle_->setProperty("active", shuffle_mode_);
    repolish(btn_shuffle_);
    btn_shuffle_->setIcon(icons::icon(
        IconId::Shuffle,
        shuffle_mode_ ? theme::accent() : theme::textSecondary(),
        14));
}

void MainWindow::toggleDragSelectMode() {
    drag_select_mode_ = !drag_select_mode_;
    if (table_) {
        table_->setDragSelectEnabled(drag_select_mode_);
    }
    updateDragSelectUi();
}

void MainWindow::updateDragSelectUi() {
    if (!btn_drag_select_) return;
    btn_drag_select_->setProperty("active", drag_select_mode_);
    repolish(btn_drag_select_);
    btn_drag_select_->setIcon(icons::icon(
        IconId::BoxSelect,
        drag_select_mode_ ? theme::accent() : theme::textSecondary(),
        14));
    btn_drag_select_->setToolTip(
        drag_select_mode_
            ? QStringLiteral("Drag-Select Mode: ON (Ctrl+B)\nDrag across rows to select multiple tracks")
            : QStringLiteral("Drag-Select Mode: OFF (Ctrl+B)\nClick or press Ctrl+B to enable rubber-band drag selection"));
}

void MainWindow::updateDacButtonUi(bool is_dac) {
    if (!btn_dac_) return;
    const QString label = QString::fromStdString(output_label_);
    btn_dac_->setText(label);
    btn_dac_->setIcon(icons::icon(
        is_dac ? IconId::Headphones : IconId::Speaker,
        is_dac ? theme::accent() : theme::textSecondary(),
        14));
    btn_dac_->setToolTip(QStringLiteral("Audio Output: %1\nClick to switch output device").arg(label));
}

void MainWindow::setNowPlayingText(const QString& text, bool is_error) {
    now_playing_full_text_ = text;
    now_playing_is_error_ = is_error;
    if (lbl_now_playing_) {
        lbl_now_playing_->setProperty("error", is_error);
        repolish(lbl_now_playing_);
    }
    if (lbl_now_playing_icon_) {
        QColor icon_color = is_error
            ? theme::danger()
            : (engine_.isPlaying() ? theme::accent() : theme::textMuted());
        lbl_now_playing_icon_->setPixmap(
            icons::pixmap(IconId::MusicNote, 14, icon_color, std::max<qreal>(2.0, devicePixelRatioF())));
    }
    refreshNowPlayingElide();
}

void MainWindow::refreshNowPlayingElide() {
    if (!lbl_now_playing_) return;
    const int avail = std::max(80, lbl_now_playing_->width());
    QFontMetrics fm(lbl_now_playing_->font());
    const QString elided = fm.elidedText(now_playing_full_text_, Qt::ElideRight, avail);
    lbl_now_playing_->setText(elided);
    lbl_now_playing_->setToolTip(elided == now_playing_full_text_ ? QString() : now_playing_full_text_);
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
    s.lyrics_show_romaji = lyrics_show_romaji_;
    s.lyrics_show_th = lyrics_show_th_;
    s.lyrics_show_en = lyrics_show_en_;
    store_.saveSettings(s);
}

void MainWindow::openNewPlaylistDialog() {
    if (table_) table_->cancelHover();
    if (hover_card_) hover_card_->hideCard();

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("New Playlist"));
    dlg.setModal(true);
    dlg.setFixedWidth(370);

    auto* layout = new QVBoxLayout(&dlg);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(12);

    auto* header_row = new QHBoxLayout();
    header_row->setSpacing(10);
    auto* icon_lbl = new QLabel(&dlg);
    icon_lbl->setFixedSize(24, 24);
    icon_lbl->setAlignment(Qt::AlignCenter);
    icon_lbl->setPixmap(icons::pixmap(IconId::Plus, 20, theme::accent(), std::max<qreal>(2.0, devicePixelRatioF())));
    header_row->addWidget(icon_lbl, 0, Qt::AlignTop);

    auto* title_col = new QVBoxLayout();
    title_col->setSpacing(2);
    auto* title_lbl = new QLabel(QStringLiteral("New Playlist"), &dlg);
    title_lbl->setObjectName(QStringLiteral("dialogTitle"));
    auto* sub_lbl = new QLabel(QStringLiteral("Create a new playlist tab to organize your tracks."), &dlg);
    sub_lbl->setObjectName(QStringLiteral("dialogSubtitle"));
    sub_lbl->setWordWrap(true);
    title_col->addWidget(title_lbl);
    title_col->addWidget(sub_lbl);
    header_row->addLayout(title_col, 1);
    layout->addLayout(header_row);

    auto* input = new QLineEdit(&dlg);
    input->setPlaceholderText(QStringLiteral("e.g. Late Night Jazz"));
    input->setClearButtonEnabled(true);
    layout->addWidget(input);

    auto* err_lbl = new QLabel(&dlg);
    err_lbl->setObjectName(QStringLiteral("errorLabel"));
    err_lbl->setVisible(false);
    layout->addWidget(err_lbl);

    auto* btn_row = new QHBoxLayout();
    btn_row->setSpacing(8);
    btn_row->addStretch(1);

    auto* btn_cancel = new QPushButton(QStringLiteral("Cancel"), &dlg);
    btn_cancel->setProperty("variant", QStringLiteral("ghost"));
    btn_cancel->setCursor(Qt::PointingHandCursor);
    connect(btn_cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    btn_row->addWidget(btn_cancel);

    auto* btn_create = new QPushButton(QStringLiteral("Create"), &dlg);
    btn_create->setProperty("variant", QStringLiteral("primary"));
    btn_create->setCursor(Qt::PointingHandCursor);
    btn_create->setDefault(true);
    btn_create->setEnabled(false);
    btn_row->addWidget(btn_create);
    layout->addLayout(btn_row);

    const auto existing = store_.playlistNames();
    auto validate = [&]() -> bool {
        const std::string clean = input->text().trimmed().toStdString();
        if (clean.empty()) {
            err_lbl->setVisible(false);
            btn_create->setEnabled(false);
            return false;
        }
        if (std::find(existing.begin(), existing.end(), clean) != existing.end()) {
            err_lbl->setText(QStringLiteral("A playlist with this name already exists."));
            err_lbl->setVisible(true);
            btn_create->setEnabled(false);
            return false;
        }
        err_lbl->setVisible(false);
        btn_create->setEnabled(true);
        return true;
    };

    connect(input, &QLineEdit::textChanged, &dlg, [&](const QString&) { validate(); });
    connect(btn_create, &QPushButton::clicked, &dlg, [&]() {
        if (validate()) dlg.accept();
    });

    input->setFocus();
    if (dlg.exec() == QDialog::Accepted) {
        std::string clean = input->text().trimmed().toStdString();
        if (!clean.empty() && store_.createPlaylist(clean)) {
            store_.setActivePlaylist(clean);
            refreshPlaylistTabs();
            loadActivePlaylistTable();
            store_.save();
        }
    }
}

void MainWindow::confirmDeletePlaylist() {
    if (store_.playlistNames().size() <= 1) return;
    if (table_) table_->cancelHover();
    if (hover_card_) hover_card_->hideCard();

    const std::string cur = store_.activePlaylistName();
    const size_t track_count = store_.tracks(cur).size();

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Delete Playlist"));
    dlg.setModal(true);
    dlg.setFixedWidth(390);

    auto* layout = new QVBoxLayout(&dlg);
    layout->setContentsMargins(20, 18, 20, 18);
    layout->setSpacing(14);

    auto* header_row = new QHBoxLayout();
    header_row->setSpacing(10);
    auto* icon_lbl = new QLabel(&dlg);
    icon_lbl->setFixedSize(24, 24);
    icon_lbl->setAlignment(Qt::AlignCenter);
    icon_lbl->setPixmap(icons::pixmap(IconId::Trash, 20, theme::danger(), std::max<qreal>(2.0, devicePixelRatioF())));
    header_row->addWidget(icon_lbl, 0, Qt::AlignTop);

    auto* text_col = new QVBoxLayout();
    text_col->setSpacing(4);
    auto* title_lbl = new QLabel(QStringLiteral("Delete Playlist?"), &dlg);
    title_lbl->setObjectName(QStringLiteral("dialogTitle"));
    auto* body_lbl = new QLabel(
        QStringLiteral("Remove \"%1\" (%2 %3)? Your audio files on disk will not be deleted.")
            .arg(QString::fromStdString(cur))
            .arg(track_count)
            .arg(track_count == 1 ? QStringLiteral("track") : QStringLiteral("tracks")),
        &dlg);
    body_lbl->setObjectName(QStringLiteral("dialogSubtitle"));
    body_lbl->setWordWrap(true);
    text_col->addWidget(title_lbl);
    text_col->addWidget(body_lbl);
    header_row->addLayout(text_col, 1);
    layout->addLayout(header_row);

    auto* btn_row = new QHBoxLayout();
    btn_row->setSpacing(8);
    btn_row->addStretch(1);

    // Safe default: Cancel receives initial focus and default-button status
    auto* btn_cancel = new QPushButton(QStringLiteral("Cancel"), &dlg);
    btn_cancel->setProperty("variant", QStringLiteral("ghost"));
    btn_cancel->setCursor(Qt::PointingHandCursor);
    btn_cancel->setDefault(true);
    btn_cancel->setAutoDefault(true);
    connect(btn_cancel, &QPushButton::clicked, &dlg, &QDialog::reject);
    btn_row->addWidget(btn_cancel);

    auto* btn_delete = new QPushButton(QStringLiteral("Delete"), &dlg);
    btn_delete->setProperty("variant", QStringLiteral("danger"));
    btn_delete->setCursor(Qt::PointingHandCursor);
    btn_delete->setAutoDefault(false);
    connect(btn_delete, &QPushButton::clicked, &dlg, &QDialog::accept);
    btn_row->addWidget(btn_delete);

    layout->addLayout(btn_row);
    btn_cancel->setFocus();

    if (dlg.exec() != QDialog::Accepted) return;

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
}

void MainWindow::showAboutDialog() {
    if (table_) table_->cancelHover();
    if (hover_card_) hover_card_->hideCard();

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("About MonoFLAC"));
    dlg.setModal(true);
    dlg.setFixedWidth(440);

    auto* layout = new QVBoxLayout(&dlg);
    layout->setContentsMargins(20, 20, 20, 18);
    layout->setSpacing(14);

    // Identity header
    auto* id_row = new QHBoxLayout();
    id_row->setSpacing(14);

    auto* logo_lbl = new QLabel(&dlg);
    logo_lbl->setFixedSize(48, 48);
    logo_lbl->setAlignment(Qt::AlignCenter);
    const qreal icon_dpr = std::max<qreal>(2.0, devicePixelRatioF());
    QPixmap logo_pm = QApplication::windowIcon().pixmap(QSize(48, 48), icon_dpr);
    if (!logo_pm.isNull()) {
        logo_lbl->setPixmap(logo_pm);
    } else {
        logo_lbl->setPixmap(icons::pixmap(IconId::MusicNote, 40, theme::accent(), icon_dpr));
    }
    id_row->addWidget(logo_lbl, 0, Qt::AlignTop);

    auto* meta_col = new QVBoxLayout();
    meta_col->setSpacing(3);
    auto* app_title = new QLabel(QStringLiteral("MonoFLAC"), &dlg);
    app_title->setObjectName(QStringLiteral("dialogTitle"));
    auto* app_sub = new QLabel(QStringLiteral("Minimalist Lossless Audio Player"), &dlg);
    app_sub->setObjectName(QStringLiteral("dialogSubtitle"));
    auto* app_tech = new QLabel(QStringLiteral("Qt6 C++  |  64-bit 10-Band EQ  |  Synced LRC"), &dlg);
    app_tech->setObjectName(QStringLiteral("metaLabel"));
    meta_col->addWidget(app_title);
    meta_col->addWidget(app_sub);
    meta_col->addWidget(app_tech);
    id_row->addLayout(meta_col, 1);
    layout->addLayout(id_row);

    layout->addWidget(makeHDivider(&dlg));

    auto* sc_hdr = new QLabel(QStringLiteral("KEYBOARD SHORTCUTS"), &dlg);
    sc_hdr->setObjectName(QStringLiteral("sectionHeader"));
    layout->addWidget(sc_hdr);

    auto* card = new QFrame(&dlg);
    card->setObjectName(QStringLiteral("dialogCard"));
    auto* grid = new QGridLayout(card);
    grid->setContentsMargins(14, 12, 14, 12);
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(8);

    const std::pair<const char*, const char*> shortcuts[] = {
        {"Space", "Play / Pause"},
        {"Left / Right", "Seek backward / forward 5s"},
        {"Alt + Up / Down", "Reorder selected track"},
        {"Enter", "Play selected track"},
        {"Ctrl + B", "Toggle drag-select mode"},
        {"Ctrl + A", "Select all tracks"},
        {"Ctrl + C", "Copy selected tracks to clipboard"},
        {"Ctrl + V", "Paste audio files into playlist"},
        {"Delete", "Remove selected track(s)"},
        {"F1", "Open About & Shortcuts"},
    };

    int row_idx = 0;
    for (const auto& [key, desc] : shortcuts) {
        auto* key_lbl = new QLabel(QString::fromLatin1(key), card);
        key_lbl->setObjectName(QStringLiteral("keycapBadge"));
        key_lbl->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);

        auto* desc_lbl = new QLabel(QString::fromLatin1(desc), card);
        desc_lbl->setObjectName(QStringLiteral("dialogSubtitle"));

        grid->addWidget(key_lbl, row_idx, 0, Qt::AlignLeft);
        grid->addWidget(desc_lbl, row_idx, 1, Qt::AlignLeft);
        ++row_idx;
    }
    grid->setColumnStretch(1, 1);
    layout->addWidget(card);

    auto* btn_row = new QHBoxLayout();
    btn_row->addStretch(1);
    auto* btn_close = new QPushButton(QStringLiteral("Close"), &dlg);
    btn_close->setProperty("variant", QStringLiteral("primary"));
    btn_close->setCursor(Qt::PointingHandCursor);
    btn_close->setDefault(true);
    connect(btn_close, &QPushButton::clicked, &dlg, &QDialog::accept);
    btn_row->addWidget(btn_close);
    layout->addLayout(btn_row);

    btn_close->setFocus();
    dlg.exec();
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

void MainWindow::selectAllTracks() {
    if (!table_ || !table_->isVisible() || table_->rowCount() <= 0) return;
    table_->setFocus();
    table_->selectAll();
    updateTrackCountLabel();
    updateTrackActionStates();
}

void MainWindow::copySelectedTracksToClipboard() {
    if (!table_) return;
    std::vector<int> rows = table_->selectedRowIndices();
    if (rows.empty() && table_->currentRow() >= 0) {
        rows.push_back(table_->currentRow());
    }
    if (rows.empty()) return;

    const auto& list = store_.tracks();
    QList<QUrl> urls;
    QStringList gnome_lines;
    gnome_lines.append(QStringLiteral("copy"));
    QStringList plain_paths;

    for (int r : rows) {
        if (r < 0 || r >= static_cast<int>(list.size())) continue;
        const QString path = QString::fromStdString(list[static_cast<size_t>(r)].path);
        if (path.isEmpty()) continue;
        QUrl u = QUrl::fromLocalFile(path);
        urls.append(u);
        gnome_lines.append(QString::fromUtf8(u.toEncoded()));
        plain_paths.append(path);
    }
    if (urls.isEmpty()) return;

    auto* mime = new QMimeData();
    mime->setUrls(urls);
    mime->setData(QStringLiteral("x-special/gnome-copied-files"), gnome_lines.join(QLatin1Char('\n')).toUtf8());
    mime->setText(plain_paths.join(QLatin1Char('\n')));
    QApplication::clipboard()->setMimeData(mime);

    if (lbl_track_count_) {
        const int n = static_cast<int>(urls.size());
        lbl_track_count_->setText(
            QStringLiteral("Copied %1 %2").arg(n).arg(n == 1 ? QStringLiteral("track") : QStringLiteral("tracks")));
        if (copy_feedback_timer_) copy_feedback_timer_->start();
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

void MainWindow::moveTracksInActivePlaylist(const QList<int>& rows, int insert_row) {
    std::string active = store_.activePlaylistName();
    std::vector<int> vec;
    vec.reserve(static_cast<size_t>(rows.size()));
    for (int r : rows) vec.push_back(r);

    std::vector<int> new_rows;
    if (!store_.moveTracks(active, vec, insert_row, &new_rows)) return;

    if (active == playing_playlist_) {
        current_track_index_ = PlaylistStore::remapIndexAfterMultiMove(current_track_index_, vec, insert_row);
    }

    loadActivePlaylistTable();
    if (!new_rows.empty() && table_->selectionModel()) {
        const int lo = new_rows.front();
        const int hi = new_rows.back();
        QItemSelection sel(table_->model()->index(lo, 0), table_->model()->index(hi, table_->columnCount() - 1));
        table_->selectionModel()->select(sel, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        table_->setCurrentCell(lo, 0, QItemSelectionModel::NoUpdate);
    }
    store_.save();
    updateTrackCountLabel();
    updateTrackActionStates();
}

void MainWindow::removeSelectedTrack() {
    std::vector<int> rows = table_->selectedRowIndices();
    if (rows.empty() && table_->currentRow() >= 0) {
        rows.push_back(table_->currentRow());
    }
    if (rows.empty()) return;

    std::string active = store_.activePlaylistName();
    const int first_row = rows.front();

    if (active == playing_playlist_ && current_track_index_ >= 0) {
        const int next_active = PlaylistStore::remapIndexAfterMultiRemove(current_track_index_, rows);
        if (next_active < 0) {
            stopPlayback();
            current_track_index_ = -1;
        } else {
            current_track_index_ = next_active;
        }
    }

    if (store_.removeTracks(active, rows) <= 0) return;

    loadActivePlaylistTable();
    if (table_->rowCount() > 0) {
        const int next_sel = std::min(first_row, table_->rowCount() - 1);
        table_->selectRow(next_sel);
        table_->setCurrentCell(next_sel, 0, QItemSelectionModel::NoUpdate);
    }
    store_.save();
    updateTrackCountLabel();
    updateTrackActionStates();
}

bool MainWindow::playTrackAtIndex(int index, const std::string& playlist_name) {
    std::string target_pl = playlist_name.empty() ? store_.activePlaylistName() : playlist_name;
    auto& list = store_.tracksMut(target_pl);
    if (index < 0 || index >= static_cast<int>(list.size())) return false;

    TrackInfo& track = list[index];
    std::error_code ec;
    if (!std::filesystem::is_regular_file(utf8Path(track.path), ec)) {
        setNowPlayingText(
            QStringLiteral("Missing file: ") + QString::fromStdString(pathToUtf8(utf8Path(track.path).filename())),
            true);
        return false;
    }

    playing_playlist_ = target_pl;
    current_track_index_ = index;
    known_track_duration_ = track.duration;

    if (!engine_.load(track.path, true, 0.0)) {
        setNowPlayingText(QStringLiteral("Error loading track"), true);
        return false;
    }

    QString spec = QString::fromStdString(track.formatSpec());
    lbl_audio_spec_->setText(spec);
    lbl_audio_spec_->setVisible(!spec.isEmpty());
    setNowPlayingText(QString::fromStdString(track.title + " — " + track.artist), false);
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
    auto cover_bytes = extractCoverArtBytes(track.path);
    lyrics_view_->setTrackVisuals(
        QString::fromStdString(track.title),
        QString::fromStdString(track.artist),
        QString::fromStdString(track.album),
        cover_bytes);
    lyrics_view_->setLyrics(lyrics);
    lyrics_view_->setPlaybackClock(0.0, true);

    if (store_.activePlaylistName() == playing_playlist_) {
        loadActivePlaylistTable();
    }

    if (mpris_) {
#ifdef MONOFLAC_ENABLE_MPRIS
        QString art_url = writeMprisCoverArtUrl(track.path);
#else
        QString art_url;
#endif
        mpris_->updateMetadata(
            QString::fromStdString(track.title),
            QString::fromStdString(track.artist),
            QString::fromStdString(track.album),
            track.duration,
            index,
            art_url);
        mpris_->updatePlaybackStatus(QStringLiteral("Playing"));
        mpris_->emitSeeked(0.0);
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
    lyrics_view_->setPlaybackClock(0.0, false);
    updatePlayPauseUi(PlaybackState::Stopped);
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
        lyrics_view_->setPlaybackClock(0.0, engine_.isPlaying());
        if (mpris_) mpris_->emitSeeked(0.0);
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
    lyrics_view_->setPlaybackClock(target, engine_.isPlaying());
    if (mpris_) mpris_->emitSeeked(target);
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
    lyrics_view_->setPlaybackClock(target, engine_.isPlaying());
    if (mpris_) mpris_->emitSeeked(target);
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
        const bool is_current = (d.device == current_dev);
        QIcon act_icon = is_current
            ? icons::icon(IconId::Check, theme::accent(), 14)
            : (d.is_dac ? icons::icon(IconId::Headphones, theme::textPrimary(), 14)
                        : icons::icon(IconId::Speaker, theme::textSecondary(), 14));
        QAction* act = menu.addAction(act_icon, QString::fromStdString(d.name));
        connect(act, &QAction::triggered, this, [this, d]() {
            output_label_ = d.short_label.empty() ? "Auto" : d.short_label;
            output_is_dac_ = d.is_dac;
            updateDacButtonUi(d.is_dac);
            engine_.setOutputDevice(d.device);
            saveAllSettings();
        });
        if (d.is_default && !has_dac) {
            menu.addSeparator();
            QAction* no_dac = menu.addAction(
                icons::icon(IconId::Info, theme::textDisabled(), 14),
                QStringLiteral("No external DAC detected"));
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
    lyrics_view_->setPlaybackClock(pos, true);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == lbl_now_playing_ && event->type() == QEvent::Resize) {
        refreshNowPlayingElide();
    }
    return QMainWindow::eventFilter(watched, event);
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

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    refreshNowPlayingElide();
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
