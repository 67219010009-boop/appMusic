#include "core/playlist_store.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

namespace monoflac {

std::string PlaylistStore::resolveConfigDir(const std::string& override_dir) {
    namespace fs = std::filesystem;
    if (!override_dir.empty()) {
        std::error_code ec;
        fs::create_directories(override_dir, ec);
        return override_dir;
    }
    const char* home = std::getenv("HOME");
    std::vector<std::string> candidates;
    if (home && home[0] != '\0') {
        candidates.push_back(std::string(home) + "/.config/monoflac");
    }
    candidates.push_back("/tmp/monoflac");

    for (const auto& dir : candidates) {
        std::error_code ec;
        fs::create_directories(dir, ec);
        if (!ec) return dir;
    }
    return "/tmp";
}

PlaylistStore::PlaylistStore(const std::string& config_dir)
    : config_dir_(resolveConfigDir(config_dir)),
      playlists_path_(config_dir_ + "/playlists_cpp.json"),
      settings_path_(config_dir_ + "/settings_cpp.json") {
    load();
}

std::vector<std::string> PlaylistStore::playlistNames() const {
    return order_;
}

void PlaylistStore::setActivePlaylist(const std::string& name) {
    if (playlists_.count(name)) {
        active_name_ = name;
    }
}

bool PlaylistStore::createPlaylist(const std::string& name) {
    if (name.empty() || playlists_.count(name)) return false;
    order_.push_back(name);
    playlists_[name] = {};
    return true;
}

bool PlaylistStore::removePlaylist(const std::string& name) {
    if (!playlists_.count(name)) return false;
    playlists_.erase(name);
    order_.erase(std::remove(order_.begin(), order_.end(), name), order_.end());
    if (order_.empty()) {
        order_.push_back("Default");
        playlists_["Default"] = {};
        active_name_ = "Default";
    } else if (active_name_ == name) {
        active_name_ = order_.front();
    }
    return true;
}

const std::vector<TrackInfo>& PlaylistStore::tracks(const std::string& name) const {
    static const std::vector<TrackInfo> kEmpty;
    const std::string& key = name.empty() ? active_name_ : name;
    auto it = playlists_.find(key);
    return it != playlists_.end() ? it->second : kEmpty;
}

std::vector<TrackInfo>& PlaylistStore::tracksMut(const std::string& name) {
    const std::string& key = name.empty() ? active_name_ : name;
    if (!playlists_.count(key)) {
        createPlaylist(key);
    }
    return playlists_[key];
}

int PlaylistStore::addPaths(const std::string& playlist_name, const std::vector<std::string>& paths) {
    return insertPathsAt(playlist_name, static_cast<int>(tracks(playlist_name).size()), paths);
}

int PlaylistStore::insertPathsAt(
    const std::string& playlist_name, int insert_row, const std::vector<std::string>& paths) {
    auto files = scanPathsRecursively(paths);
    if (files.empty()) return 0;
    std::vector<TrackInfo> extracted;
    extracted.reserve(files.size());
    for (const auto& f : files) {
        extracted.push_back(extractTrackInfo(f));
    }
    return insertTracksAt(playlist_name, insert_row, extracted);
}

int PlaylistStore::insertTracksAt(
    const std::string& playlist_name, int insert_row, const std::vector<TrackInfo>& new_tracks) {
    if (new_tracks.empty()) return 0;
    auto& list = tracksMut(playlist_name);
    int pos = std::clamp(insert_row, 0, static_cast<int>(list.size()));
    list.insert(list.begin() + pos, new_tracks.begin(), new_tracks.end());
    return static_cast<int>(new_tracks.size());
}

bool PlaylistStore::removeTrack(const std::string& playlist_name, int index) {
    auto it = playlists_.find(playlist_name);
    if (it == playlists_.end()) return false;
    auto& list = it->second;
    if (index < 0 || index >= static_cast<int>(list.size())) return false;
    list.erase(list.begin() + index);
    return true;
}

bool PlaylistStore::moveTrack(const std::string& playlist_name, int src, int dst) {
    auto it = playlists_.find(playlist_name);
    if (it == playlists_.end()) return false;
    auto& list = it->second;
    int n = static_cast<int>(list.size());
    if (src < 0 || src >= n || dst < 0 || dst >= n) return false;
    if (src == dst) return true;
    TrackInfo item = std::move(list[src]);
    list.erase(list.begin() + src);
    list.insert(list.begin() + dst, std::move(item));
    return true;
}

int PlaylistStore::remapIndexAfterMove(int active_idx, int src, int dst) {
    if (active_idx < 0 || src == dst) return active_idx;
    if (active_idx == src) return dst;
    if (src < dst && active_idx > src && active_idx <= dst) return active_idx - 1;
    if (src > dst && active_idx >= dst && active_idx < src) return active_idx + 1;
    return active_idx;
}

int PlaylistStore::remapIndexAfterInsert(int active_idx, int insert_row, int count) {
    if (active_idx < 0 || count <= 0) return active_idx;
    if (insert_row <= active_idx) return active_idx + count;
    return active_idx;
}

int PlaylistStore::computeDropInsertRow(
    int hover_row, int hover_y, int row_top, int row_height, int row_count) {
    if (row_count <= 0) return 0;
    if (hover_row < 0 || hover_row >= row_count) {
        return (hover_y <= 0) ? 0 : row_count;
    }
    int mid_y = row_top + (row_height / 2);
    return (hover_y < mid_y) ? hover_row : (hover_row + 1);
}

int PlaylistStore::computeInternalMoveTarget(int from_row, int insert_row, int row_count) {
    if (row_count <= 0 || from_row < 0 || from_row >= row_count) return from_row;
    int clamped = std::clamp(insert_row, 0, row_count);
    // Dropping in the gap immediately before or immediately after the same row is a no-op
    if (clamped == from_row || clamped == from_row + 1) return from_row;
    if (clamped < from_row) return clamped;
    return std::min(row_count - 1, clamped - 1);
}

void PlaylistStore::load() {
    order_.clear();
    playlists_.clear();

    QFile file(QString::fromStdString(playlists_path_));
    if (file.open(QIODevice::ReadOnly)) {
        auto doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isObject()) {
            QJsonObject root = doc.object();
            QJsonArray orderArr = root.value("order").toArray();
            QJsonObject plObj = root.value("playlists").toObject();

            auto loadList = [&](const QString& qname) {
                std::string name = qname.toStdString();
                if (playlists_.count(name)) return;
                order_.push_back(name);
                std::vector<TrackInfo> list;
                QJsonArray arr = plObj.value(qname).toArray();
                for (const auto& v : arr) {
                    QJsonObject o = v.toObject();
                    TrackInfo t;
                    t.path = o.value("path").toString().toStdString();
                    t.title = o.value("title").toString().toStdString();
                    t.artist = o.value("artist").toString().toStdString();
                    t.album = o.value("album").toString().toStdString();
                    t.year = o.value("year").toString().toStdString();
                    t.codec = o.value("codec").toString().toStdString();
                    t.duration = o.value("duration").toDouble(0.0);
                    t.sample_rate = o.value("sample_rate").toInt(0);
                    t.bit_depth = o.value("bit_depth").toInt(0);
                    t.channels = o.value("channels").toInt(2);
                    t.file_size = static_cast<int64_t>(o.value("file_size").toDouble(0.0));
                    t.bitrate = static_cast<int64_t>(o.value("bitrate").toDouble(0.0));
                    if (!t.path.empty()) list.push_back(std::move(t));
                }
                playlists_[name] = std::move(list);
            };

            for (const auto& v : orderArr) {
                if (plObj.contains(v.toString())) loadList(v.toString());
            }
            for (const auto& k : plObj.keys()) {
                loadList(k);
            }
            std::string act = root.value("active").toString("Default").toStdString();
            if (playlists_.count(act)) active_name_ = act;
        }
    }

    if (order_.empty()) {
        order_.push_back("Default");
        playlists_["Default"] = {};
        active_name_ = "Default";
    } else if (!playlists_.count(active_name_)) {
        active_name_ = order_.front();
    }
}

void PlaylistStore::save() const {
    QJsonObject root;
    root["active"] = QString::fromStdString(active_name_);

    QJsonArray orderArr;
    QJsonObject plObj;
    for (const auto& name : order_) {
        QString qname = QString::fromStdString(name);
        orderArr.append(qname);
        QJsonArray arr;
        auto it = playlists_.find(name);
        if (it != playlists_.end()) {
            for (const auto& t : it->second) {
                QJsonObject o;
                o["path"] = QString::fromStdString(t.path);
                o["title"] = QString::fromStdString(t.title);
                o["artist"] = QString::fromStdString(t.artist);
                o["album"] = QString::fromStdString(t.album);
                o["year"] = QString::fromStdString(t.year);
                o["codec"] = QString::fromStdString(t.codec);
                o["duration"] = t.duration;
                o["sample_rate"] = t.sample_rate;
                o["bit_depth"] = t.bit_depth;
                o["channels"] = t.channels;
                o["file_size"] = static_cast<double>(t.file_size);
                o["bitrate"] = static_cast<double>(t.bitrate);
                arr.append(o);
            }
        }
        plObj[qname] = arr;
    }
    root["order"] = orderArr;
    root["playlists"] = plObj;

    QSaveFile file(QString::fromStdString(playlists_path_));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
        file.commit();
    }
}

AppSettings PlaylistStore::loadSettings() const {
    AppSettings s;
    QFile file(QString::fromStdString(settings_path_));
    if (file.open(QIODevice::ReadOnly)) {
        auto doc = QJsonDocument::fromJson(file.readAll());
        if (doc.isObject()) {
            QJsonObject o = doc.object();
            s.volume = std::clamp(o.value("volume").toDouble(1.0), 0.0, 1.0);
            s.eq_enabled = o.value("eq_enabled").toBool(false);
            s.eq_preamp = std::clamp(o.value("eq_preamp").toDouble(0.0), kEqMinDb, kEqMaxDb);
            s.eq_preset = o.value("eq_preset").toString("Flat").toStdString();
            s.output_device = o.value("output_device").toString("default").toStdString();
            s.output_label = o.value("output_label").toString("Auto").toStdString();
            if (s.output_device.empty()) s.output_device = "default";
            if (s.output_label.empty()) s.output_label = "Auto";
            QJsonArray bands = o.value("eq_bands").toArray();
            if (bands.size() == kEqBandCount) {
                for (int i = 0; i < kEqBandCount; ++i) {
                    s.eq_bands[i] = std::clamp(bands[i].toDouble(0.0), kEqMinDb, kEqMaxDb);
                }
            }
        }
    }
    return s;
}

void PlaylistStore::saveSettings(const AppSettings& s) const {
    QJsonObject o;
    o["volume"] = s.volume;
    o["eq_enabled"] = s.eq_enabled;
    o["eq_preamp"] = s.eq_preamp;
    o["eq_preset"] = QString::fromStdString(s.eq_preset);
    o["output_device"] = QString::fromStdString(s.output_device);
    o["output_label"] = QString::fromStdString(s.output_label);
    QJsonArray bands;
    for (double g : s.eq_bands) bands.append(g);
    o["eq_bands"] = bands;

    QSaveFile file(QString::fromStdString(settings_path_));
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
        file.commit();
    }
}

}  // namespace monoflac
