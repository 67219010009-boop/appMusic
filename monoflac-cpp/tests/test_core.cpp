#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include "core/audio_engine.hpp"
#include "core/equalizer.hpp"
#include "core/fs_utf8.hpp"
#include "core/lrc_parser.hpp"
#include "core/metadata.hpp"
#include "core/playlist_store.hpp"
#include "core/qr_code.hpp"
#include "core/remote_server.hpp"
#include "core/shuffle_queue.hpp"
#include "core/spatial_dsp.hpp"

#include <QByteArray>
#include <QCoreApplication>
#include <QEventLoop>
#include <QTcpSocket>
#include <QUrl>

using namespace monoflac;

namespace {

std::string writeTestWavFile(const std::string& path, int duration_sec, int sample_rate = 44100) {
    const uint16_t channels = 2;
    const uint16_t bits = 16;
    const uint32_t num_frames = static_cast<uint32_t>(duration_sec * sample_rate);
    const uint32_t data_bytes = num_frames * channels * (bits / 8);
    const uint32_t chunk_size = 36 + data_bytes;
    const uint32_t byte_rate = sample_rate * channels * (bits / 8);
    const uint16_t block_align = channels * (bits / 8);

    std::ofstream f(utf8Path(path), std::ios::binary);
    auto w16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    auto w32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };

    f.write("RIFF", 4);
    w32(chunk_size);
    f.write("WAVE", 4);
    f.write("fmt ", 4);
    w32(16);
    w16(1);  // PCM
    w16(channels);
    w32(static_cast<uint32_t>(sample_rate));
    w32(byte_rate);
    w16(block_align);
    w16(bits);
    f.write("data", 4);
    w32(data_bytes);

    std::vector<int16_t> block(4096 * channels, 0);
    uint32_t written = 0;
    while (written < num_frames) {
        uint32_t chunk = std::min<uint32_t>(4096, num_frames - written);
        for (uint32_t i = 0; i < chunk; ++i) {
            double t = static_cast<double>(written + i) / sample_rate;
            int16_t s = static_cast<int16_t>(std::sin(2.0 * 3.14159265 * 440.0 * t) * 8000.0);
            block[2 * i] = s;
            block[2 * i + 1] = s;
        }
        f.write(reinterpret_cast<const char*>(block.data()), chunk * channels * 2);
        written += chunk;
    }
    return path;
}

void testEqualizerBypassAndResponse() {
    EqualizerDSP dsp;
    constexpr int sr = 44100;
    constexpr size_t n = 4096;
    std::vector<float> buf(n * 2);
    for (size_t i = 0; i < n; ++i) {
        float s = 0.1f * std::sin(2.0f * 3.14159265f * 1000.0f * static_cast<float>(i) / sr);
        buf[2 * i] = s;
        buf[2 * i + 1] = s;
    }
    auto orig = buf;

    assert(dsp.isBypass());
    dsp.processInterleaved(buf.data(), n, sr, 2);
    assert(buf == orig);

    dsp.setEnabled(true);
    dsp.setBandGain(5, 12.0);
    assert(!dsp.isBypass());
    dsp.processInterleaved(buf.data(), n, sr, 2);

    double in_sq = 0.0, out_sq = 0.0;
    for (size_t i = n; i < n * 2; ++i) {
        in_sq += orig[i] * orig[i];
        out_sq += buf[i] * buf[i];
    }
    double gain_db = 20.0 * std::log10(std::sqrt(out_sq / in_sq));
    assert(gain_db > 9.0 && gain_db < 13.5);

    dsp.setPreamp(12.0);
    std::vector<float> loud(1024, 0.95f);
    dsp.processInterleaved(loud.data(), 512, sr, 2);
    for (float v : loud) {
        assert(v <= 1.0f && v >= -1.0f);
    }

    std::vector<float> mono96(512, 0.1f);
    dsp.processInterleaved(mono96.data(), 512, 96000, 1);
    std::vector<float> stereo192(1024, 0.1f);
    dsp.processInterleaved(stereo192.data(), 512, 192000, 2);

    assert(!getEqPresets().empty());
    for (const auto& p : getEqPresets()) {
        for (double g : p.gains) {
            assert(g >= kEqMinDb && g <= kEqMaxDb);
        }
    }
    std::cout << "[PASS] testEqualizerBypassAndResponse\n";
}

void testLrcParserAndEmbeddedFallback() {
    std::string lrc =
        "[00:05.00]v1: <00:05.00>Hello <00:05.50>World\n"
        "[00:10.50][00:20.00]Chorus line\n";
    auto lines = parseLrcContent(lrc);
    assert(lines.size() == 3);
    assert(lines[0].text == "Hello World");
    assert(std::abs(lines[0].time_sec - 5.0) < 1e-3);
    assert(lines[1].text == "Chorus line");
    assert(std::abs(lines[2].time_sec - 20.0) < 1e-3);

    assert(findActiveLyricIndex(lines, 1.0) == -1);
    assert(findActiveLyricIndex(lines, 6.0) == 0);
    assert(findActiveLyricIndex(lines, 15.0) == 1);
    assert(findActiveLyricIndex(lines, 25.0) == 2);

    // Unsynced embedded lyrics fallback
    auto unsynced = loadLyricsForAudioFile("/nonexistent/song.flac", "Line A\nLine B\n");
    assert(unsynced.size() == 2);
    assert(unsynced[0].text == "Line A");
    assert(findActiveLyricIndex(unsynced, 5.0) == -1);
    std::cout << "[PASS] testLrcParserAndEmbeddedFallback\n";
}

void testAppleMusicEnhancedLrcAndSubtitles() {
    // 1. Classic ELRC word timing
    auto classic = parseLrcContent("[00:05.00]v1: <00:05.00>Hello <00:05.50>World\n");
    assert(classic.size() == 1);
    assert(classic[0].voice == "v1");
    assert(classic[0].text == "Hello World");
    assert(hasWordTiming(classic));
    assert(classic[0].words.size() == 2);
    assert(classic[0].words[0].text == "Hello ");
    assert(std::abs(classic[0].words[0].start_sec - 5.0) < 1e-3);
    assert(std::abs(classic[0].words[0].end_sec - 5.5) < 1e-3);
    assert(classic[0].words[1].text == "World");
    assert(classic[0].words[1].end_sec > classic[0].words[1].start_sec);

    // 2. Mornye paired-tag syllable ELRC + plain sidecars (with +-15ms tolerance) + duet voice v2
    std::string mornye =
        "[ti:言って。]\n"
        "[x-romanized:23834:ano ne, watashi]\n"
        "[x-translated:23849:You know, I]\n"
        "[x-translated-th:23860:นี่นะ ฉัน]\n"
        "[00:23.849]v1:<00:23.849>あのね、<00:24.497><00:26.395>私<00:27.265>\n"
        "[00:28.000]v2:<00:28.000>君<00:28.500>\n";
    auto lines = parseLrcContent(mornye);
    assert(lines.size() == 2);
    assert(lines[0].voice == "v1");
    assert(lines[0].text == "あのね、私");
    assert(lines[0].words.size() == 2);
    assert(lines[0].words[0].text == "あのね、");
    assert(std::abs(lines[0].words[0].start_sec - 23.849) < 1e-3);
    assert(std::abs(lines[0].words[0].end_sec - 24.497) < 1e-3);
    assert(lines[0].words[1].text == "私");
    assert(std::abs(lines[0].words[1].start_sec - 26.395) < 1e-3);
    assert(std::abs(lines[0].words[1].end_sec - 27.265) < 1e-3);
    assert(lines[0].romaji == "ano ne, watashi");
    assert(lines[0].translation_en == "You know, I");
    assert(lines[0].translation_th == "นี่นะ ฉัน");
    assert(lines[1].voice == "v2");

    // 3. Base64 sidecars + x-romaji-words JSON array
    QByteArray b64_ro = QByteArray("anata wa").toBase64();
    QByteArray b64_en = QByteArray("You are").toBase64();
    QByteArray b64_th = QByteArray("เธอคือ").toBase64();
    QByteArray b64_rw = QByteArray(
        "[{\"text\":\"ana\",\"startTimeMs\":8999,\"endTimeMs\":9400},"
        "{\"text\":\"ta\",\"startTimeMs\":9400,\"endTimeMs\":9900}]").toBase64();
    std::string b64_lrc =
        "[x-romaji:8999:" + b64_ro.toStdString() + "]\n"
        "[x-translation:8999:" + b64_en.toStdString() + "]\n"
        "[x-translation-th:8999:" + b64_th.toStdString() + "]\n"
        "[x-romaji-words:8999:" + b64_rw.toStdString() + "]\n"
        "[00:08.999]貴方は\n";
    auto blines = parseLrcContent(b64_lrc);
    assert(blines.size() == 1);
    assert(blines[0].romaji == "anata wa");
    assert(blines[0].translation_en == "You are");
    assert(blines[0].translation_th == "เธอคือ");
    assert(blines[0].romaji_words.size() == 2);
    assert(blines[0].romaji_words[0].text == "ana");
    assert(std::abs(blines[0].romaji_words[1].end_sec - 9.9) < 1e-3);

    // 4. AppSettings round-trip for lyrics subtitle toggles
    namespace fs = std::filesystem;
    fs::path tmp_dir = fs::temp_directory_path() / "monoflac_lyrics_settings_test";
    fs::remove_all(tmp_dir);
    PlaylistStore store(pathToUtf8(tmp_dir));
    AppSettings s;
    s.lyrics_show_romaji = false;
    s.lyrics_show_th = true;
    s.lyrics_show_en = true;
    store.saveSettings(s);
    AppSettings loaded = store.loadSettings();
    assert(loaded.lyrics_show_romaji == false);
    assert(loaded.lyrics_show_th == true);
    assert(loaded.lyrics_show_en == true);
    fs::remove_all(tmp_dir);

    std::cout << "[PASS] testAppleMusicEnhancedLrcAndSubtitles\n";
}

void testMultiSelectMoveRemoveAndClipboardRoundTrip() {
    namespace fs = std::filesystem;
    fs::path tmp_dir = fs::temp_directory_path() / "monoflac_multiselect_test";
    fs::remove_all(tmp_dir);

    PlaylistStore store(pathToUtf8(tmp_dir));
    std::vector<TrackInfo> initial;
    for (const char* name : {"A", "B", "C", "D", "E"}) {
        TrackInfo t;
        t.path = std::string("/music/") + name + ".flac";
        t.title = name;
        initial.push_back(std::move(t));
    }
    store.insertTracksAt("Default", 0, initial);

    // Move non-contiguous {0 (A), 2 (C)} to end (insert_row = 5) -> B, D, E, A, C
    std::vector<int> moved_rows = {0, 2};
    std::vector<int> new_rows;
    assert(store.moveTracks("Default", moved_rows, 5, &new_rows));
    assert((new_rows == std::vector<int>{3, 4}));
    assert(store.tracks("Default")[0].title == "B");
    assert(store.tracks("Default")[1].title == "D");
    assert(store.tracks("Default")[2].title == "E");
    assert(store.tracks("Default")[3].title == "A");
    assert(store.tracks("Default")[4].title == "C");
    assert(PlaylistStore::remapIndexAfterMultiMove(0, moved_rows, 5) == 3);
    assert(PlaylistStore::remapIndexAfterMultiMove(1, moved_rows, 5) == 0);
    assert(PlaylistStore::remapIndexAfterMultiMove(2, moved_rows, 5) == 4);
    assert(PlaylistStore::remapIndexAfterMultiMove(3, moved_rows, 5) == 1);
    assert(PlaylistStore::remapIndexAfterMultiMove(4, moved_rows, 5) == 2);

    // Move {3 (A), 4 (C)} to top (insert_row = 0) -> A, C, B, D, E
    std::vector<int> moved_rows2 = {3, 4};
    assert(store.moveTracks("Default", moved_rows2, 0, &new_rows));
    assert((new_rows == std::vector<int>{0, 1}));
    assert(store.tracks("Default")[0].title == "A");
    assert(store.tracks("Default")[1].title == "C");
    assert(store.tracks("Default")[2].title == "B");
    assert(PlaylistStore::remapIndexAfterMultiMove(4, moved_rows2, 0) == 1);
    assert(PlaylistStore::remapIndexAfterMultiMove(0, moved_rows2, 0) == 2);

    // Moving contiguous {0, 1} to insert_row=1 or 2 is a no-op
    assert(!store.moveTracks("Default", {0, 1}, 2, &new_rows));
    assert(!store.moveTracks("Default", {0, 1}, 0, &new_rows));

    // Move {0 (A), 3 (D)} to middle (insert_row = 3) -> C, B, A, D, E
    assert(store.moveTracks("Default", {0, 3}, 3, &new_rows));
    assert((new_rows == std::vector<int>{2, 3}));
    assert(store.tracks("Default")[0].title == "C");
    assert(store.tracks("Default")[1].title == "B");
    assert(store.tracks("Default")[2].title == "A");
    assert(store.tracks("Default")[3].title == "D");
    assert(store.tracks("Default")[4].title == "E");
    assert(PlaylistStore::remapIndexAfterMultiMove(4, {0, 3}, 3) == 4);
    assert(PlaylistStore::remapIndexAfterMultiMove(1, {0, 3}, 3) == 0);
    assert(PlaylistStore::remapIndexAfterMultiMove(3, {0, 3}, 3) == 3);

    // Remove multiple rows {0 (C), 2 (A)} -> B, D, E
    assert(store.removeTracks("Default", {0, 2}) == 2);
    assert(store.tracks("Default").size() == 3);
    assert(store.tracks("Default")[0].title == "B");
    assert(store.tracks("Default")[1].title == "D");
    assert(store.tracks("Default")[2].title == "E");
    assert(PlaylistStore::remapIndexAfterMultiRemove(0, {0, 2}) == -1);
    assert(PlaylistStore::remapIndexAfterMultiRemove(2, {0, 2}) == -1);
    assert(PlaylistStore::remapIndexAfterMultiRemove(1, {0, 2}) == 0);
    assert(PlaylistStore::remapIndexAfterMultiRemove(3, {0, 2}) == 1);
    assert(PlaylistStore::remapIndexAfterMultiRemove(4, {0, 2}) == 2);

    // Clipboard round-trip with Unicode Thai/Japanese filenames (Audacious / Nautilus format)
    std::vector<std::string> orig_paths = {
        "/home/user/Music/1.03. 言って。.flac",
        "/home/user/Music/เพลงไทย ทดสอบ.flac",
    };
    std::vector<std::string> urls;
    std::string gnome = "copy";
    std::string plain;
    for (const auto& p : orig_paths) {
        QUrl u = QUrl::fromLocalFile(QString::fromStdString(p));
        std::string enc = u.toEncoded().toStdString();
        urls.push_back(enc);
        gnome += "\n" + enc;
        if (!plain.empty()) plain += "\n";
        plain += p;
    }
    auto parsed = parseClipboardPaths(urls, gnome, plain);
    assert(parsed == orig_paths);

    fs::remove_all(tmp_dir);
    std::cout << "[PASS] testMultiSelectMoveRemoveAndClipboardRoundTrip\n";
}

void testMetadataFormatSpec() {
    TrackInfo t;
    t.path = "/tmp/song.flac";
    t.bit_depth = 24;
    t.sample_rate = 96000;
    t.bitrate = 2854000;
    t.file_size = 50331648;  // 48.0 MiB
    t.channels = 2;
    t.codec = "FLAC";
    t.year = "2024";
    std::string spec = t.formatSpec();
    assert(spec.find("HI-RES") == std::string::npos);
    assert(spec.find("24-bit / 96.0 kHz") != std::string::npos);
    assert(spec.find("2854 kbps") != std::string::npos);
    assert(formatSeconds(125.0) == "02:05");

    assert(formatFileSize(0) == "—");
    assert(formatFileSize(512) == "512 B");
    assert(formatFileSize(2048) == "2.0 KB");
    assert(formatFileSize(50331648) == "48.0 MB");
    assert(formatFileSize(1610612736) == "1.50 GB");

    assert(formatChannelLayout(1) == "Mono");
    assert(formatChannelLayout(2) == "Stereo");
    assert(formatChannelLayout(3) == "2.1");
    assert(formatChannelLayout(4) == "Quad");
    assert(formatChannelLayout(5) == "5.0");
    assert(formatChannelLayout(6) == "5.1");
    assert(formatChannelLayout(7) == "6.1");
    assert(formatChannelLayout(8) == "7.1");
    assert(formatChannelLayout(10) == "7.1.2");
    assert(formatChannelLayout(12) == "7.1.4");
    assert(formatChannelLayout(14) == "14 ch");

    // 1ch non-Atmos stays identical
    TrackInfo mono = t;
    mono.channels = 1;
    assert(mono.formatSpec() == spec);

    // >2ch non-Atmos displays surround layout cleanly
    TrackInfo surr = t;
    surr.channels = 6;
    surr.is_atmos = false;
    std::string surr_spec = surr.formatSpec();
    assert(surr_spec.find("5.1") != std::string::npos);
    assert(surr_spec.find("Dolby Atmos") == std::string::npos);

    // Dolby Atmos formats cleanly with no duplicate ATMOS text
    TrackInfo atmos;
    atmos.path = "/tmp/song.eac3";
    atmos.sample_rate = 48000;
    atmos.bitrate = 768000;
    atmos.channels = 6;
    atmos.codec = "E-AC3";
    atmos.is_atmos = true;
    std::string atmos_spec = atmos.formatSpec();
    assert(atmos_spec == "Dolby Atmos (48.0 kHz • 768 kbps • 5.1)");

    // Atmos with empty numeric metadata uses codec label cleanly without duplicate ATMOS
    TrackInfo atmos_min;
    atmos_min.path = "/tmp/song.thd";
    atmos_min.channels = 0;
    atmos_min.codec = "TrueHD";
    atmos_min.is_atmos = true;
    assert(atmos_min.formatSpec() == "Dolby Atmos (TrueHD)");

    // Single-source-of-truth supportedAudioExtensions() & Qt file dialog filter
    const auto& exts = supportedAudioExtensions();
    auto hasExt = [&](const char* e) {
        return std::find(exts.begin(), exts.end(), e) != exts.end();
    };
    for (const char* req : {".flac", ".wav", ".mp3", ".mp4", ".aac", ".ac3", ".ec3", ".eac3", ".mka", ".thd", ".mlp"}) {
        assert(hasExt(req));
    }
    const std::string filter = supportedAudioFileDialogFilter();
    assert(filter.find("Audio Files (") == 0);
    assert(filter.find("*.flac") != std::string::npos);
    assert(filter.find("*.eac3") != std::string::npos);
    assert(filter.find("*.thd") != std::string::npos);
    assert(filter.find(";;All Files (*)") != std::string::npos);
    assert(isSupportedAudioFile("/music/movie_mix.EAC3"));
    assert(isSupportedAudioFile("/music/album.thd"));
    assert(isSupportedAudioFile("/music/track.mka"));
    assert(!isSupportedAudioFile("/music/notes.txt"));

    std::cout << "[PASS] testMetadataFormatSpec\n";
}

void testCoverArtExtractionAndSiblingFallback() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "monoflac_cover_test";
    fs::remove_all(dir);
    fs::create_directories(dir);

    // 1. Minimal valid 1x1 PNG bytes
    const std::vector<uint8_t> kTinyPng = {
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A,
        0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52,
        0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01,
        0x08, 0x02, 0x00, 0x00, 0x00, 0x90, 0x77, 0x53,
        0xDE, 0x00, 0x00, 0x00, 0x0C, 0x49, 0x44, 0x41,
        0x54, 0x08, 0xD7, 0x63, 0xF8, 0xCF, 0xC0, 0x00,
        0x00, 0x03, 0x01, 0x01, 0x00, 0x18, 0xDD, 0x8D,
        0xB0, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E,
        0x44, 0xAE, 0x42, 0x60, 0x82
    };

    // Build a minimal FLAC with STREAMINFO + Type 6 PICTURE block containing kTinyPng
    auto writeBe32 = [](std::vector<uint8_t>& out, uint32_t v) {
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(v & 0xFF));
    };

    std::vector<uint8_t> flac = {'f', 'L', 'a', 'C'};
    // STREAMINFO block header (type 0, not last, len 34)
    flac.insert(flac.end(), {0x00, 0x00, 0x00, 34});
    // 34 bytes of STREAMINFO: 44100 Hz, 2 ch, 16-bit, 44100 samples
    uint64_t packed = (static_cast<uint64_t>(44100) << 44)
        | (static_cast<uint64_t>(1) << 41)
        | (static_cast<uint64_t>(15) << 36)
        | 44100ULL;
    for (int i = 0; i < 10; ++i) flac.push_back(0);
    for (int i = 7; i >= 0; --i) flac.push_back(static_cast<uint8_t>((packed >> (i * 8)) & 0xFF));
    for (int i = 0; i < 16; ++i) flac.push_back(0);

    // PICTURE block payload (type 6)
    std::vector<uint8_t> pic;
    writeBe32(pic, 3);  // Cover (front)
    std::string mime = "image/png";
    writeBe32(pic, static_cast<uint32_t>(mime.size()));
    pic.insert(pic.end(), mime.begin(), mime.end());
    writeBe32(pic, 0);  // description len
    writeBe32(pic, 1);  // width
    writeBe32(pic, 1);  // height
    writeBe32(pic, 24); // depth
    writeBe32(pic, 0);  // colors
    writeBe32(pic, static_cast<uint32_t>(kTinyPng.size()));
    pic.insert(pic.end(), kTinyPng.begin(), kTinyPng.end());

    // PICTURE block header (is_last=1 | type 6 = 0x86)
    uint32_t plen = static_cast<uint32_t>(pic.size());
    flac.push_back(0x86);
    flac.push_back(static_cast<uint8_t>((plen >> 16) & 0xFF));
    flac.push_back(static_cast<uint8_t>((plen >> 8) & 0xFF));
    flac.push_back(static_cast<uint8_t>(plen & 0xFF));
    flac.insert(flac.end(), pic.begin(), pic.end());

    fs::path embedded_flac = dir / "embedded.flac";
    {
        std::ofstream out(embedded_flac, std::ios::binary);
        out.write(reinterpret_cast<const char*>(flac.data()), static_cast<std::streamsize>(flac.size()));
    }

    auto extracted = extractCoverArtBytes(pathToUtf8(embedded_flac));
    assert(extracted == kTinyPng);

    // 2. Sibling folder fallback (Folder.PNG) when audio file has no embedded art
    fs::path sub = dir / "album_folder";
    fs::create_directories(sub);
    fs::path wav_file = sub / "track.wav";
    writeTestWavFile(pathToUtf8(wav_file), 1, 44100);
    fs::path cover_file = sub / "Folder.PNG";
    {
        std::ofstream out(cover_file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(kTinyPng.data()), static_cast<std::streamsize>(kTinyPng.size()));
    }
    auto sibling_art = extractCoverArtBytes(pathToUtf8(wav_file));
    assert(sibling_art == kTinyPng);

    // 3. No art & nonexistent file return empty cleanly
    assert(extractCoverArtBytes(pathToUtf8(dir / "does_not_exist.flac")).empty());

    fs::remove_all(dir);
    std::cout << "[PASS] testCoverArtExtractionAndSiblingFallback\n";
}

void testPlaylistStoreReorderAndPersistence() {
    namespace fs = std::filesystem;
    fs::path tmp_dir_path = fs::temp_directory_path() / "monoflac_cpp_test";
    std::string tmp_dir = pathToUtf8(tmp_dir_path);
    fs::remove_all(tmp_dir_path);

    {
        PlaylistStore store(tmp_dir);
        assert(store.createPlaylist("Jazz"));
        store.setActivePlaylist("Jazz");
        TrackInfo t1, t2, t3;
        t1.path = "/tmp/a.flac"; t1.title = "Track A"; t1.artist = "Artist";
        t2.path = "/tmp/b.flac"; t2.title = "Track B"; t2.artist = "Artist";
        t3.path = "/tmp/c.flac"; t3.title = "Track C"; t3.artist = "Artist";
        store.tracksMut("Jazz") = {t1, t2, t3};

        // Move Track A (index 0) to index 2 -> [B, C, A]
        assert(store.moveTrack("Jazz", 0, 2));
        assert(store.tracks("Jazz")[0].title == "Track B");
        assert(store.tracks("Jazz")[1].title == "Track C");
        assert(store.tracks("Jazz")[2].title == "Track A");

        // Active index remapping helper
        assert(PlaylistStore::remapIndexAfterMove(0, 0, 2) == 2);
        assert(PlaylistStore::remapIndexAfterMove(1, 0, 2) == 0);
        assert(PlaylistStore::remapIndexAfterMove(2, 0, 2) == 1);
        assert(PlaylistStore::remapIndexAfterMove(0, 2, 0) == 1);
        assert(PlaylistStore::remapIndexAfterMove(2, 2, 0) == 0);
        assert(PlaylistStore::remapIndexAfterMove(-1, 0, 2) == -1);

        store.save();

        AppSettings s;
        s.volume = 0.75;
        s.eq_enabled = true;
        s.eq_preamp = 1.5;
        s.eq_bands[0] = 4.0;
        s.eq_preset = "Custom";
        s.output_device = "pipewire:NODE=alsa_output.usb-Synaptics_JM6PRO_2-00.analog-stereo";
        s.output_label = "DAC (JM6PRO_2)";
        store.saveSettings(s);
    }

    {
        PlaylistStore store2(tmp_dir);
        assert(store2.activePlaylistName() == "Jazz");
        assert(store2.tracks("Jazz").size() == 3);
        assert(store2.tracks("Jazz")[2].title == "Track A");

        // Positional insert before first track (index 0)
        TrackInfo t0;
        t0.path = "/tmp/first.flac"; t0.title = "Very First"; t0.artist = "Artist";
        int inserted = store2.insertTracksAt("Jazz", 0, {t0});
        assert(inserted == 1);
        assert(store2.tracks("Jazz")[0].title == "Very First");
        assert(store2.tracks("Jazz")[1].title == "Track B");
        assert(PlaylistStore::remapIndexAfterInsert(0, 0, 1) == 1);
        assert(PlaylistStore::remapIndexAfterInsert(2, 0, 2) == 4);
        assert(PlaylistStore::remapIndexAfterInsert(1, 2, 3) == 1);
        assert(PlaylistStore::remapIndexAfterInsert(-1, 0, 2) == -1);

        // Drop insertion math (above row 0 -> 0; dragging row 3 above row 0 -> 0; dragging row 0 below row 2 -> 2)
        assert(PlaylistStore::computeDropInsertRow(0, 4, 0, 26, 4) == 0);
        assert(PlaylistStore::computeDropInsertRow(0, 20, 0, 26, 4) == 1);
        assert(PlaylistStore::computeDropInsertRow(-1, 200, 0, 0, 4) == 4);
        assert(PlaylistStore::computeInternalMoveTarget(3, 0, 4) == 0);
        assert(PlaylistStore::computeInternalMoveTarget(0, 3, 4) == 2);
        assert(PlaylistStore::computeInternalMoveTarget(1, 1, 4) == 1);
        assert(PlaylistStore::computeInternalMoveTarget(1, 2, 4) == 1);

        AppSettings s2 = store2.loadSettings();
        assert(std::abs(s2.volume - 0.75) < 1e-3);
        assert(s2.eq_enabled);
        assert(std::abs(s2.eq_preamp - 1.5) < 1e-3);
        assert(std::abs(s2.eq_bands[0] - 4.0) < 1e-3);
        assert(s2.output_device == "pipewire:NODE=alsa_output.usb-Synaptics_JM6PRO_2-00.analog-stereo");
        assert(s2.output_label == "DAC (JM6PRO_2)");
    }

    fs::remove_all(tmp_dir_path);
    std::cout << "[PASS] testPlaylistStoreReorderAndPersistence\n";
}

void testClipboardPathParsing() {
    // 1. URI list with %20 and Thai UTF-8 (%E0%B9%80%E0%B8%9E%E0%B8%A5%E0%B8%87 = เพลง)
    auto p1 = parseClipboardPaths(
        {"file:///home/user/My%20Music/%E0%B9%80%E0%B8%9E%E0%B8%A5%E0%B8%87.flac"},
        "",
        "");
    assert(p1.size() == 1);
    assert(p1[0] == "/home/user/My Music/เพลง.flac");

    // 2. GNOME/Thunar x-special/gnome-copied-files format
    auto p2 = parseClipboardPaths(
        {},
        "copy\nfile:///tmp/a%201.flac\nfile:///tmp/b.wav\n",
        "");
    assert(p2.size() == 2);
    assert(p2[0] == "/tmp/a 1.flac");
    assert(p2[1] == "/tmp/b.wav");

    // 3. Plain text newline paths with quotes & duplicates
    auto p3 = parseClipboardPaths(
        {},
        "",
        "'/tmp/track1.flac'\n\"/tmp/track 2.flac\"\n/tmp/track1.flac\n");
    assert(p3.size() == 2);
    assert(p3[0] == "/tmp/track1.flac");
    assert(p3[1] == "/tmp/track 2.flac");

    // 4. Windows file:///C:/... URI with Japanese UTF-8, drive paths, and UNC paths
    auto p4 = parseClipboardPaths(
        {"file:///C:/Music/1.03.%20%E8%A8%80%E3%81%A3%E3%81%A6%E3%80%82.flac"},
        "",
        "C:\\Music\\track.flac\n\\\\server\\share\\song.flac\n");
    assert(p4.size() == 3);
    assert(p4[0] == "C:/Music/1.03. 言って。.flac");
    assert(p4[1] == "C:\\Music\\track.flac");
    assert(p4[2] == "\\\\server\\share\\song.flac");

    std::cout << "[PASS] testClipboardPathParsing\n";
}

void testPipeWireSinkParsing() {
    std::string sample =
        "Sink #59\n"
        "\tName: alsa_output.pci-0000_03_00.6.analog-stereo\n"
        "\tDescription: Ryzen HD Audio Controller Analog Stereo\n"
        "\tProperties:\n"
        "\t\talsa.card = \"2\"\n"
        "\t\talsa.device = \"0\"\n"
        "Sink #142\n"
        "\tName: alsa_output.usb-Synaptics_JM6PRO_2-00.analog-stereo\n"
        "\tDescription: JM6PRO_2 Analog Stereo\n"
        "\tProperties:\n"
        "\t\talsa.card = \"0\"\n"
        "\t\talsa.device = \"0\"\n";

    auto devs = parsePactlSinksOutput(sample);
    assert(devs.size() == 2);
    assert(devs[0].device == "pipewire:NODE=alsa_output.pci-0000_03_00.6.analog-stereo");
    assert(!devs[0].is_dac);
    assert(devs[0].alsa_hw_key == "hw:2,0");

    assert(devs[1].device == "pipewire:NODE=alsa_output.usb-Synaptics_JM6PRO_2-00.analog-stereo");
    assert(devs[1].is_dac);
    assert(devs[1].alsa_hw_key == "hw:0,0");
    assert(devs[1].short_label.find("JM6PRO_2") != std::string::npos);

    std::cout << "[PASS] testPipeWireSinkParsing\n";
}

void testAudioEngineRealSeekWhilePlayingAndPaused() {
    namespace fs = std::filesystem;
    fs::path wav_fs_path = fs::temp_directory_path() / "monoflac_seek_test.wav";
    std::string wav_path = pathToUtf8(wav_fs_path);
    writeTestWavFile(wav_path, 5, 44100);

    AudioEngine engine;
    engine.setOutputDevice("null");  // Silent pacing sink for deterministic testing
    assert(engine.load(wav_path, true, 0.0));

    // Wait for playback to start and duration to populate
    for (int i = 0; i < 40 && engine.duration() <= 0.0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    assert(engine.isPlaying());
    assert(engine.duration() > 4.5 && engine.duration() < 5.5);

    // Seek forward to 3.0s while playing -> position must jump to >= 2.8s and stay there!
    engine.seek(3.0);
    std::this_thread::sleep_for(std::chrono::milliseconds(180));
    double pos_after_fwd = engine.position();
    assert(pos_after_fwd >= 2.8 && pos_after_fwd <= 3.8);

    // Seek backward to 1.0s while playing -> position must jump back to ~1.0s!
    engine.seek(1.0);
    std::this_thread::sleep_for(std::chrono::milliseconds(180));
    double pos_after_bwd = engine.position();
    assert(pos_after_bwd >= 0.8 && pos_after_bwd <= 1.8);

    // Pause, seek to 3.5s, then resume -> must resume near 3.5s, NOT old position!
    engine.pause();
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    assert(engine.isPaused());
    engine.seek(3.5);
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    engine.play();
    std::this_thread::sleep_for(std::chrono::milliseconds(180));
    double pos_after_resume = engine.position();
    assert(pos_after_resume >= 3.3 && pos_after_resume <= 4.3);

    // Rapid pause/resume cycles must NOT drop packets to spurious EOS or deadlock
    bool spurious_eos = false;
    engine.setOnEos([&]() { spurious_eos = true; });
    for (int i = 0; i < 6; ++i) {
        engine.pause();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        assert(engine.isPaused());
        engine.play();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        assert(engine.isPlaying());
    }
    assert(!spurious_eos);

    // Reloading while playing must increment generation and not fire stale EOS
    uint64_t g1 = engine.playbackGeneration();
    assert(engine.load(wav_path, false, 1.0));
    assert(engine.playbackGeneration() > g1);
    assert(engine.isPaused());  // Initialized synchronously before worker starts
    engine.play();
    assert(engine.isPlaying());

    engine.stop();
    assert(engine.state() == PlaybackState::Stopped);
    fs::remove(wav_fs_path);
    std::cout << "[PASS] testAudioEngineRealSeekWhilePlayingAndPaused\n";
}

void testVolumePerceptualCurve() {
    assert(volumeToLinearGain(-0.5) == 0.0);
    assert(volumeToLinearGain(0.0) == 0.0);
    assert(volumeToLinearGain(std::numeric_limits<double>::quiet_NaN()) == 0.0);
    assert(volumeToLinearGain(0.9999) == 1.0);
    assert(volumeToLinearGain(1.0) == 1.0);
    assert(volumeToLinearGain(1.5) == 1.0);

    // Cubic perceptual taper: 50% -> 0.125 (~-18.06 dB)
    assert(std::abs(volumeToLinearGain(0.5) - 0.125) < 1e-9);
    assert(std::abs(volumeToLinearGain(0.25) - 0.015625) < 1e-9);

    double prev = 0.0;
    for (int pct = 1; pct <= 100; ++pct) {
        double g = volumeToLinearGain(pct / 100.0);
        assert(g > prev);
        prev = g;
    }
    std::cout << "[PASS] testVolumePerceptualCurve\n";
}

void testEqualizerSetBandsResetAndClickFreeCrossfade() {
    EqualizerDSP dsp;
    constexpr int sr = 44100;
    constexpr size_t block = 2048;

    auto makeSineBlock = [&](size_t start_frame, size_t count) {
        std::vector<float> buf(count * 2);
        for (size_t i = 0; i < count; ++i) {
            float s = 0.25f * std::sin(2.0f * 3.14159265f * 220.0f * static_cast<float>(start_frame + i) / sr);
            buf[2 * i] = s;
            buf[2 * i + 1] = s;
        }
        return buf;
    };

    // 1. Initial flat bypass when enabled with all-zero gains must remain bit-perfect
    dsp.setEnabled(true);
    auto flat_init = makeSineBlock(0, block);
    auto flat_init_orig = flat_init;
    dsp.processInterleaved(flat_init.data(), block, sr, 2);
    assert(flat_init == flat_init_orig);

    // 2. Active preset -> Preset switch must crossfade smoothly (no boundary step click)
    std::array<double, kEqBandCount> bass_boost = {9.0, 7.0, 5.0, 2.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    std::array<double, kEqBandCount> bass_cut = {-9.0, -7.0, -5.0, -2.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
    dsp.setBands(bass_boost);
    auto chunk1 = makeSineBlock(0, block);
    dsp.processInterleaved(chunk1.data(), block, sr, 2);
    const float last_before_switch = chunk1[(block - 1) * 2];

    dsp.setBands(bass_cut);
    auto chunk2 = makeSineBlock(block, block);
    dsp.processInterleaved(chunk2.data(), block, sr, 2);
    const float first_after_switch = chunk2[0];
    assert(std::abs(first_after_switch - last_before_switch) < 0.05f);

    // 3. Active preset -> Flat switch must crossfade smoothly, then leave post-fade tail & next block bit-perfect
    std::array<double, kEqBandCount> flat_bands{};
    const float last_before_flat = chunk2[(block - 1) * 2];
    dsp.setBands(flat_bands);
    auto chunk3 = makeSineBlock(block * 2, block);
    auto chunk3_orig = chunk3;
    dsp.processInterleaved(chunk3.data(), block, sr, 2);
    const float first_into_flat = chunk3[0];
    assert(std::abs(first_into_flat - last_before_flat) < 0.05f);
    // After ~10ms (~441 frames at 44.1kHz), remaining frames in chunk3 must be untouched bit-perfect
    for (size_t f = 500; f < block; ++f) {
        assert(chunk3[2 * f] == chunk3_orig[2 * f]);
        assert(chunk3[2 * f + 1] == chunk3_orig[2 * f + 1]);
    }
    auto chunk4 = makeSineBlock(block * 3, block);
    auto chunk4_orig = chunk4;
    dsp.processInterleaved(chunk4.data(), block, sr, 2);
    assert(chunk4 == chunk4_orig);

    // 4. Re-enabling a zeroed band after setBands() must start from clean filter state (silence -> silence)
    dsp.setBands(bass_boost);
    std::vector<float> silence(512 * 2, 0.0f);
    dsp.processInterleaved(silence.data(), 512, sr, 2);
    for (float s : silence) {
        assert(std::abs(s) < 1e-6f);
    }

    std::cout << "[PASS] testEqualizerSetBandsResetAndClickFreeCrossfade\n";
}

void testLrcBomStrippingAndDuetSidecars() {
    // 1. UTF-8 BOM at start of synced LRC must not break first timestamp
    const std::string bom = "\xEF\xBB\xBF";
    const std::string bom_lrc =
        bom + "[00:01.25]First BOM line\n"
              "[00:05.00]Second line\n";
    auto lines = parseLrcContent(bom_lrc);
    assert(lines.size() == 2);
    assert(std::abs(lines[0].time_sec - 1.25) < 1e-3);
    assert(lines[0].text == "First BOM line");
    assert(lines[1].text == "Second line");

    // 2. UTF-8 BOM on unsynced embedded lyrics fallback
    auto unsynced = loadLyricsForAudioFile("/nonexistent/bom_song.flac", bom + "Unsynced A\nUnsynced B\n");
    assert(unsynced.size() == 2);
    assert(unsynced[0].text == "Unsynced A");
    assert(unsynced[1].text == "Unsynced B");

    // 3. Duet lines sharing identical timestamp receive shared + paired sidecars
    const std::string duet_lrc =
        "[x-translated:10000:Shared English]\n"
        "[x-romanized:10000:romaji voice one]\n"
        "[x-romanized:10000:romaji voice two]\n"
        "[x-translated-th:10012:แปลหนึ่ง]\n"
        "[x-translated-th:10012:แปลสอง]\n"
        "[00:10.00]v1: 歌一\n"
        "[00:10.00]v2: 歌二\n";
    auto duet = parseLrcContent(duet_lrc);
    assert(duet.size() == 2);
    assert(duet[0].voice == "v1");
    assert(duet[1].voice == "v2");
    assert(duet[0].translation_en == "Shared English");
    assert(duet[1].translation_en == "Shared English");
    assert(duet[0].romaji == "romaji voice one");
    assert(duet[1].romaji == "romaji voice two");
    assert(duet[0].translation_th == "แปลหนึ่ง");
    assert(duet[1].translation_th == "แปลสอง");

    std::cout << "[PASS] testLrcBomStrippingAndDuetSidecars\n";
}

void testShuffleQueueFullCycleHistoryAndExclusions() {
    ShuffleQueue sq;
    sq.setSeed(42);
    sq.reset(5, 0);
    assert(sq.currentIndex() == 0);

    // Cycle 1: remaining 4 tracks appear once each, no repeats
    std::vector<int> cycle1 = {0};
    for (int i = 0; i < 4; ++i) {
        int idx = sq.next(5);
        assert(idx >= 0 && idx < 5);
        cycle1.push_back(idx);
    }
    std::set<int> set1(cycle1.begin(), cycle1.end());
    assert(set1.size() == 5);
    const int last_of_cycle1 = cycle1.back();

    // Cycle 2 rollover: first track must not repeat immediately preceding track
    std::vector<int> cycle2;
    for (int i = 0; i < 5; ++i) {
        int idx = sq.next(5);
        assert(idx >= 0 && idx < 5);
        cycle2.push_back(idx);
    }
    assert(cycle2.front() != last_of_cycle1);
    std::set<int> set2(cycle2.begin(), cycle2.end());
    assert(set2.size() == 5);

    // History navigation: previous() walks back cleanly, next() replays forward history
    const int cur_before_back = sq.currentIndex();
    assert(cur_before_back == cycle2[4]);
    assert(sq.previous() == cycle2[3]);
    assert(sq.previous() == cycle2[2]);
    assert(sq.next(5) == cycle2[3]);
    assert(sq.next(5) == cycle2[4]);

    // Walking all the way to the beginning of history returns -1 at start
    for (int i = 0; i < 9; ++i) {
        assert(sq.previous() >= 0);
    }
    assert(sq.currentIndex() == 0);
    assert(sq.previous() == -1);

    // Manual pick via setCurrent() truncates forward history and records pick
    sq.setCurrent(3, 5);
    assert(sq.currentIndex() == 3);
    assert(sq.previous() == 0);
    assert(sq.next(5) == 3);

    // Exclusions: skip excluded tracks without losing unvisited ones; all excluded -> -1
    sq.setSeed(123);
    sq.reset(4, 0);
    int p1 = sq.next(4, {1, 2});
    assert(p1 == 3);
    int p2 = sq.next(4, {0, 1, 2, 3});
    assert(p2 == -1);
    // Once unexcluded, remaining unvisited tracks {1, 2} are still served
    int p3 = sq.next(4);
    int p4 = sq.next(4);
    assert((p3 == 1 && p4 == 2) || (p3 == 2 && p4 == 1));

    sq.invalidate();
    assert(sq.currentIndex() == -1);
    assert(sq.previous() == -1);

    std::cout << "[PASS] testShuffleQueueFullCycleHistoryAndExclusions\n";
}

void testAppSettingsExtendedPersistenceAndClamping() {
    namespace fs = std::filesystem;
    fs::path tmp_dir_path = fs::temp_directory_path() / "monoflac_settings_ext_test";
    fs::remove_all(tmp_dir_path);
    std::string tmp_dir = pathToUtf8(tmp_dir_path);

    {
        PlaylistStore store(tmp_dir);
        AppSettings s;
        s.output_is_dac = true;
        s.play_mode = 2;
        s.shuffle_mode = true;
        s.window_width = 1280;
        s.window_height = 800;
        s.eq_visible = true;
        s.lyrics_visible = true;
        s.splitter_left = 820;
        s.splitter_right = 420;
        store.saveSettings(s);

        AppSettings loaded = store.loadSettings();
        assert(loaded.output_is_dac == true);
        assert(loaded.play_mode == 2);
        assert(loaded.shuffle_mode == true);
        assert(loaded.window_width == 1280);
        assert(loaded.window_height == 800);
        assert(loaded.eq_visible == true);
        assert(loaded.lyrics_visible == true);
        assert(loaded.splitter_left == 820);
        assert(loaded.splitter_right == 420);

        // Clamping out-of-range values
        AppSettings bad;
        bad.play_mode = 99;
        bad.window_width = 120;
        bad.window_height = 80;
        bad.splitter_left = 10;
        bad.splitter_right = -50;
        store.saveSettings(bad);

        AppSettings clamped = store.loadSettings();
        assert(clamped.play_mode == 2);
        assert(clamped.window_width == 780);
        assert(clamped.window_height == 480);
        assert(clamped.splitter_left == 200);
        assert(clamped.splitter_right == 200);
    }

    fs::remove_all(tmp_dir_path);
    std::cout << "[PASS] testAppSettingsExtendedPersistenceAndClamping\n";
}

void testAudioEngineTypedErrorsAndBackwardCompat() {
    namespace fs = std::filesystem;
    fs::path corrupt_path = fs::temp_directory_path() / "monoflac_corrupt_test.flac";
    {
        std::ofstream f(corrupt_path, std::ios::binary);
        f << "NOT_A_VALID_FLAC_STREAM_0123456789";
    }

    AudioEngine engine;
    engine.setOutputDevice("null");

    std::mutex mu;
    std::string legacy_msg;
    std::string typed_msg;
    AudioErrorKind typed_kind = AudioErrorKind::OutputDevice;
    std::atomic<int> legacy_count{0};
    std::atomic<int> typed_count{0};
    std::atomic<bool> eos_fired{false};

    engine.setOnEos([&]() { eos_fired.store(true); });
    engine.setOnError([&](const std::string& msg) {
        std::lock_guard<std::mutex> lock(mu);
        legacy_msg = msg;
        legacy_count.fetch_add(1);
    });
    engine.setOnTypedError([&](AudioErrorKind kind, const std::string& msg) {
        std::lock_guard<std::mutex> lock(mu);
        typed_kind = kind;
        typed_msg = msg;
        typed_count.fetch_add(1);
    });

    // 1. Missing file -> FileDecode error on both legacy and typed callbacks
    assert(engine.load("/nonexistent/monoflac_missing_track.flac", true, 0.0));
    for (int i = 0; i < 60 && typed_count.load() < 1; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    assert(legacy_count.load() == 1);
    assert(typed_count.load() == 1);
    {
        std::lock_guard<std::mutex> lock(mu);
        assert(typed_kind == AudioErrorKind::FileDecode);
        assert(!legacy_msg.empty());
        assert(legacy_msg == typed_msg);
    }
    assert(!eos_fired.load());

    // 2. Corrupt file -> FileDecode error again
    assert(engine.load(pathToUtf8(corrupt_path), true, 0.0));
    for (int i = 0; i < 60 && typed_count.load() < 2; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    assert(legacy_count.load() == 2);
    assert(typed_count.load() == 2);
    {
        std::lock_guard<std::mutex> lock(mu);
        assert(typed_kind == AudioErrorKind::FileDecode);
    }
    assert(!eos_fired.load());

    engine.stop();
    fs::remove(corrupt_path);
    std::cout << "[PASS] testAudioEngineTypedErrorsAndBackwardCompat\n";
}

void testQrCodeEncoding() {
    auto checkFinder = [](const QrMatrix& m, int ox, int oy) {
        for (int dy = 0; dy < 7; ++dy) {
            for (int dx = 0; dx < 7; ++dx) {
                int dist = std::max(std::abs(dx - 3), std::abs(dy - 3));
                bool expected_dark = (dist != 2);
                assert(m.get(ox + dx, oy + dy) == expected_dark);
            }
        }
    };

    const QrMatrix q1 = encodeQrCode("HELLO");
    assert(q1.size == 21);
    checkFinder(q1, 0, 0);
    checkFinder(q1, q1.size - 7, 0);
    checkFinder(q1, 0, q1.size - 7);

    const std::string uri = RemoteServer::buildPairingUri(
        "http://192.168.1.50:8765",
        "http://100.101.102.103:8765",
        "https://monoflac-demo.trycloudflare.com",
        "AbCdEf012345");
    const QrMatrix q2 = encodeQrCode(uri);
    assert(q2.size >= 37 && q2.size <= 65);
    assert(static_cast<int>(q2.modules.size()) == q2.size * q2.size);
    checkFinder(q2, 0, 0);
    checkFinder(q2, q2.size - 7, 0);
    checkFinder(q2, 0, q2.size - 7);
    std::cout << "[PASS] testQrCodeEncoding\n";
}

QByteArray sendRawHttp(quint16 port, const QByteArray& raw_request) {
    QTcpSocket client;
    client.connectToHost(QStringLiteral("127.0.0.1"), port);
    bool connected = false;
    for (int i = 0; i < 40; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        if (client.state() == QAbstractSocket::ConnectedState) {
            connected = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(connected);
    client.write(raw_request);
    client.flush();

    QByteArray response;
    for (int i = 0; i < 120; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        response.append(client.readAll());
        if (client.state() == QAbstractSocket::UnconnectedState) {
            response.append(client.readAll());
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return response;
}

void testRemoteServerHelpersAndHttpApi() {
    assert(RemoteServer::isTailscaleIpv4("100.64.0.1"));
    assert(RemoteServer::isTailscaleIpv4("100.127.255.254"));
    assert(!RemoteServer::isTailscaleIpv4("100.63.255.255"));
    assert(!RemoteServer::isTailscaleIpv4("100.128.0.1"));
    assert(!RemoteServer::isTailscaleIpv4("192.168.1.10"));

    assert(RemoteServer::extractCloudflareTunnelUrl(
               "INF +  https://swift-fox-123.trycloudflare.com  |") ==
           "https://swift-fox-123.trycloudflare.com");
    assert(RemoteServer::extractCloudflareTunnelUrl("no url here").empty());

    const std::string uri = RemoteServer::buildPairingUri(
        "http://192.168.1.2:8765/", "http://100.64.1.2:8765", "https://demo.trycloudflare.com", "Tok12345");
    assert(uri.find("monoflac://pair?") == 0);
    assert(uri.find("token=Tok12345") != std::string::npos);

    int argc = 0;
    char* argv[] = {nullptr};
    QCoreApplication* app = QCoreApplication::instance();
    std::unique_ptr<QCoreApplication> owned_app;
    if (!app) {
        owned_app = std::make_unique<QCoreApplication>(argc, argv);
        app = owned_app.get();
    }

    namespace fs = std::filesystem;
    fs::path tmp_dir = fs::temp_directory_path() / "monoflac_remote_test";
    fs::remove_all(tmp_dir);
    fs::create_directories(tmp_dir);
    const std::string wav_path = pathToUtf8(tmp_dir / "tone.wav");
    writeTestWavFile(wav_path, 1, 44100);
    {
        std::ofstream lrc(utf8Path(pathToUtf8(tmp_dir / "tone.lrc")));
        lrc << "[00:00.10]Async lyric line\n";
    }
    std::ifstream wf(utf8Path(wav_path), std::ios::binary);
    std::string wav_bytes((std::istreambuf_iterator<char>(wf)), std::istreambuf_iterator<char>());
    assert(wav_bytes.size() > 100);

    PlaylistStore store(pathToUtf8(tmp_dir));
    TrackInfo t;
    t.path = wav_path;
    t.title = "Remote Tone";
    t.artist = "Test Artist";
    t.duration = 1.0;
    t.codec = "WAV";
    store.insertTracksAt("Default", 0, {t});

    const std::string special_pl = "Late Night Jazz & 100% + Mix";
    store.createPlaylist(special_pl);
    TrackInfo t_special = t;
    t_special.title = "Special Track";
    store.insertTracksAt(special_pl, 0, {t_special});

    RemoteServer server(&store);
    server.setToken("SecretTok123");
    double volume_cb = 1.0;
    bool play_track_called = false;
    bool play_track_auto_play = true;
    bool spatial_cb = false;
    bool sync_active_cb = false;
    std::string sync_pl_cb;
    int sync_idx_cb = -1;
    double sync_pos_cb = 0.0;
    bool sync_playing_cb = false;
    RemoteCallbacks cbs;
    cbs.get_snapshot = [&]() {
        RemotePlaybackSnapshot s;
        s.state = "playing";
        s.playlist = "Default";
        s.track_index = 0;
        s.volume = volume_cb;
        s.spatial_enabled = spatial_cb;
        s.track = t;
        s.track.is_atmos = true;
        return s;
    };
    cbs.play_track = [&](const std::string&, int, double, bool auto_play) {
        play_track_called = true;
        play_track_auto_play = auto_play;
    };
    cbs.set_volume = [&](double v) { volume_cb = v; };
    cbs.set_spatial = [&](bool en) { spatial_cb = en; };
    cbs.sync_phone_playback = [&](bool active, const std::string& pl, int idx, double pos, bool playing) {
        sync_active_cb = active;
        sync_pl_cb = pl;
        sync_idx_cb = idx;
        sync_pos_cb = pos;
        sync_playing_cb = playing;
    };
    server.setCallbacks(std::move(cbs));
    assert(server.start(0));
    const quint16 port = server.port();
    assert(port > 0);

    // 1. /api/ping works without auth
    QByteArray ping = sendRawHttp(port, "GET /api/ping HTTP/1.1\r\nHost: localhost\r\n\r\n");
    assert(ping.startsWith("HTTP/1.1 200 OK"));
    assert(ping.contains("\"ok\":true"));

    // 2. /api/state requires Bearer token
    QByteArray unauth = sendRawHttp(port, "GET /api/state HTTP/1.1\r\nHost: localhost\r\n\r\n");
    assert(unauth.startsWith("HTTP/1.1 401 Unauthorized"));

    QByteArray state = sendRawHttp(
        port, "GET /api/state HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer SecretTok123\r\n\r\n");
    assert(state.startsWith("HTTP/1.1 200 OK"));
    assert(state.contains("Remote Tone"));
    assert(state.contains("\"spatial_enabled\":false"));
    assert(state.contains("\"is_atmos\":true"));

    // 2b. POST /api/control/spatial toggles spatial callback & reflects in JSON
    const QByteArray spatial_body = "{\"enabled\":true}";
    QByteArray spatial_resp = sendRawHttp(
        port,
        "POST /api/control/spatial HTTP/1.1\r\nHost: localhost\r\n"
        "Authorization: Bearer SecretTok123\r\nContent-Type: application/json\r\n"
        "Content-Length: " + QByteArray::number(spatial_body.size()) + "\r\n\r\n" + spatial_body);
    assert(spatial_resp.startsWith("HTTP/1.1 200 OK"));
    assert(spatial_cb);
    assert(spatial_resp.contains("\"spatial_enabled\":true"));

    // 3. /api/stream Range: bytes=0-63 -> 206 Partial Content matching exact WAV header bytes
    QByteArray partial = sendRawHttp(
        port,
        "GET /api/stream?playlist=Default&index=0&quality=lossless HTTP/1.1\r\n"
        "Host: localhost\r\nAuthorization: Bearer SecretTok123\r\nRange: bytes=0-63\r\n\r\n");
    assert(partial.startsWith("HTTP/1.1 206 Partial Content"));
    const int body_off = partial.indexOf("\r\n\r\n");
    assert(body_off > 0);
    const QByteArray pbody = partial.mid(body_off + 4);
    assert(pbody.size() == 64);
    assert(pbody == QByteArray(wav_bytes.data(), 64));

    // 4. POST /api/control/volume updates callback
    const QByteArray vol_body = "{\"volume\":0.42}";
    QByteArray vol_resp = sendRawHttp(
        port,
        "POST /api/control/volume HTTP/1.1\r\nHost: localhost\r\n"
        "Authorization: Bearer SecretTok123\r\nContent-Type: application/json\r\n"
        "Content-Length: " + QByteArray::number(vol_body.size()) + "\r\n\r\n" + vol_body);
    assert(vol_resp.startsWith("HTTP/1.1 200 OK"));
    assert(std::abs(volume_cb - 0.42) < 1e-3);

    // 5. POST /api/control/sync_phone mirrors phone playback position to desktop
    const QByteArray sync_body = "{\"active\":true,\"playlist\":\"Default\",\"index\":0,\"position\":12.5,\"playing\":true}";
    QByteArray sync_resp = sendRawHttp(
        port,
        "POST /api/control/sync_phone HTTP/1.1\r\nHost: localhost\r\n"
        "Authorization: Bearer SecretTok123\r\nContent-Type: application/json\r\n"
        "Content-Length: " + QByteArray::number(sync_body.size()) + "\r\n\r\n" + sync_body);
    assert(sync_resp.startsWith("HTTP/1.1 200 OK"));
    assert(sync_active_cb);
    assert(sync_pl_cb == "Default");
    assert(sync_idx_cb == 0);
    assert(std::abs(sync_pos_cb - 12.5) < 1e-3);
    assert(sync_playing_cb);

    // 6. Special playlist name with spaces, &, %, + (both %20 and legacy + spaces)
    QByteArray sp_pct = sendRawHttp(
        port,
        "GET /api/playlists/tracks?playlist=Late%20Night%20Jazz%20%26%20100%25%20%2B%20Mix HTTP/1.1\r\n"
        "Host: localhost\r\nAuthorization: Bearer SecretTok123\r\n\r\n");
    assert(sp_pct.startsWith("HTTP/1.1 200 OK"));
    assert(sp_pct.contains("Special Track"));

    QByteArray sp_plus = sendRawHttp(
        port,
        "GET /api/playlists/tracks?playlist=Late+Night+Jazz+%26+100%25+%2B+Mix HTTP/1.1\r\n"
        "Host: localhost\r\nAuthorization: Bearer SecretTok123\r\n\r\n");
    assert(sp_plus.startsWith("HTTP/1.1 200 OK"));
    assert(sp_plus.contains("Special Track"));

    // 7. Async /api/lyrics on special playlist name returns sibling .lrc content
    QByteArray lrc_resp = sendRawHttp(
        port,
        "GET /api/lyrics?playlist=Late%20Night%20Jazz%20%26%20100%25%20%2B%20Mix&index=0 HTTP/1.1\r\n"
        "Host: localhost\r\nAuthorization: Bearer SecretTok123\r\n\r\n");
    assert(lrc_resp.startsWith("HTTP/1.1 200 OK"));
    assert(lrc_resp.contains("Async lyric line"));

    // 8. POST /api/control/play forwards auto_play:false
    const QByteArray play_body = "{\"playlist\":\"Default\",\"index\":0,\"position\":1.0,\"auto_play\":false}";
    QByteArray play_resp = sendRawHttp(
        port,
        "POST /api/control/play HTTP/1.1\r\nHost: localhost\r\n"
        "Authorization: Bearer SecretTok123\r\nContent-Type: application/json\r\n"
        "Content-Length: " + QByteArray::number(play_body.size()) + "\r\n\r\n" + play_body);
    assert(play_resp.startsWith("HTTP/1.1 200 OK"));
    assert(play_track_called);
    assert(!play_track_auto_play);

    // 9. Auth rate limiting: 10 bad tokens -> 401, 11th bad token -> 429, valid token still -> 200 OK (Tunnel owner safe)
    for (int i = 0; i < 10; ++i) {
        QByteArray bad = sendRawHttp(
            port, "GET /api/state HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer WRONG\r\n\r\n");
        assert(bad.startsWith("HTTP/1.1 401 Unauthorized"));
    }
    QByteArray bad_limited = sendRawHttp(
        port, "GET /api/state HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer WRONG\r\n\r\n");
    assert(bad_limited.startsWith("HTTP/1.1 429 Too Many Requests"));

    QByteArray valid_after_limit = sendRawHttp(
        port, "GET /api/state HTTP/1.1\r\nHost: localhost\r\nAuthorization: Bearer SecretTok123\r\n\r\n");
    assert(valid_after_limit.startsWith("HTTP/1.1 200 OK"));
    assert(valid_after_limit.contains("\"playlist_revision\":"));

    server.stop();
    fs::remove_all(tmp_dir);
    std::cout << "[PASS] testRemoteServerHelpersAndHttpApi\n";
}

void testShuffleCycleDoneAndCorruptPlaylistBackup() {
    // 1. ShuffleQueue::cycleDone() tracks end of cycle accurately for Repeat Off
    ShuffleQueue sq;
    sq.setSeed(7);
    sq.reset(3, 0);
    assert(!sq.cycleDone());
    assert(sq.next(3) >= 0);
    assert(!sq.cycleDone());
    assert(sq.next(3) >= 0);
    assert(sq.cycleDone());
    assert(sq.previous() >= 0);
    assert(!sq.cycleDone());
    assert(sq.next(3) >= 0);
    assert(sq.cycleDone());

    // 2. Corrupt playlists_cpp.json creates a .broken-* backup preserving original bytes
    namespace fs = std::filesystem;
    fs::path tmp_dir = fs::temp_directory_path() / "monoflac_corrupt_playlist_test";
    fs::remove_all(tmp_dir);
    fs::create_directories(tmp_dir);
    const fs::path pl_file = tmp_dir / "playlists_cpp.json";
    const std::string broken_content = "{ this is definitely broken JSON !!!";
    {
        std::ofstream f(pl_file, std::ios::binary);
        f << broken_content;
    }

    PlaylistStore store(pathToUtf8(tmp_dir));
    assert(!store.lastBackupPath().empty());
    assert(store.lastBackupPath().find(".broken-") != std::string::npos);
    {
        std::ifstream bf(utf8Path(store.lastBackupPath()), std::ios::binary);
        std::string backed_up((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>());
        assert(backed_up == broken_content);
    }

    // 3. Revision increments on mutations
    const uint64_t r0 = store.revision();
    TrackInfo t;
    t.path = "/tmp/a.flac";
    t.title = "A";
    store.insertTracksAt("Default", 0, {t});
    assert(store.revision() > r0);
    const uint64_t r1 = store.revision();
    store.insertTracksAt("Default", 1, {t});
    assert(store.revision() > r1);
    const uint64_t r2 = store.revision();
    store.moveTrack("Default", 0, 1);
    assert(store.revision() > r2);
    const uint64_t r3 = store.revision();
    store.removeTrack("Default", 0);
    assert(store.revision() > r3);

    fs::remove_all(tmp_dir);
    std::cout << "[PASS] testShuffleCycleDoneAndCorruptPlaylistBackup\n";
}

std::string writeMultiChannelTestWavFile(
    const std::string& path, int duration_sec, int sample_rate, uint16_t channels) {
    const uint16_t bits = 16;
    const uint32_t num_frames = static_cast<uint32_t>(duration_sec * sample_rate);
    const uint32_t data_bytes = num_frames * channels * (bits / 8);
    const uint32_t chunk_size = 36 + data_bytes;
    const uint32_t byte_rate = sample_rate * channels * (bits / 8);
    const uint16_t block_align = channels * (bits / 8);

    std::ofstream f(utf8Path(path), std::ios::binary);
    auto w16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    auto w32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };

    f.write("RIFF", 4);
    w32(chunk_size);
    f.write("WAVE", 4);
    f.write("fmt ", 4);
    w32(16);
    w16(1);  // PCM
    w16(channels);
    w32(static_cast<uint32_t>(sample_rate));
    w32(byte_rate);
    w16(block_align);
    w16(bits);
    f.write("data", 4);
    w32(data_bytes);

    std::vector<int16_t> block(1024 * channels, 0);
    uint32_t written = 0;
    while (written < num_frames) {
        uint32_t chunk = std::min<uint32_t>(1024, num_frames - written);
        for (uint32_t i = 0; i < chunk; ++i) {
            double t = static_cast<double>(written + i) / sample_rate;
            int16_t fl = static_cast<int16_t>(std::sin(2.0 * 3.14159265 * 440.0 * t) * 7000.0);
            int16_t fr = static_cast<int16_t>(std::sin(2.0 * 3.14159265 * 660.0 * t) * 5000.0);
            int16_t lfe = static_cast<int16_t>(std::sin(2.0 * 3.14159265 * 60.0 * t) * 4000.0);
            for (uint16_t c = 0; c < channels; ++c) {
                int16_t v = 0;
                if (c == 0) v = fl;
                else if (c == 1) v = fr;
                else if (c == 3 && channels >= 6) v = lfe;
                else v = static_cast<int16_t>(fl / 4);
                block[i * channels + c] = v;
            }
        }
        f.write(reinterpret_cast<const char*>(block.data()), chunk * channels * 2);
        written += chunk;
    }
    return path;
}

void testSpatialDspBypassCrossfeedAndSurround() {
    constexpr int sr = 48000;
    constexpr int n = 2048;

    // 1. 2.0 stereo bit-perfect bypass (OFF) and 1ch exact L=R copy
    {
        SpatialDSP dsp;
        assert(dsp.isBypass(2, 2));
        assert(dsp.isBypass(1, 2));
        assert(!dsp.isBypass(6, 2));

        std::vector<float> stereo(n * 2);
        for (int i = 0; i < n; ++i) {
            stereo[2 * i] = 0.4f * std::sin(2.0f * 3.14159265f * 440.0f * i / sr);
            stereo[2 * i + 1] = 0.25f * std::sin(2.0f * 3.14159265f * 880.0f * i / sr);
        }
        // Verify true bit-perfect bypass including peaks > 0.95f and sub-denormal values
        stereo[0] = 1.0f;
        stereo[1] = 1e-25f;
        auto orig = stereo;
        dsp.processToStereo(stereo.data(), 2, stereo.data(), n, sr);
        assert(stereo == orig);
        std::vector<float> out_copy(n * 2, 0.0f);
        dsp.processToStereo(stereo.data(), 2, out_copy.data(), n, sr);
        assert(out_copy == orig);

        std::vector<float> mono(n);
        std::vector<float> out_lr(n * 2);
        for (int i = 0; i < n; ++i) mono[i] = 0.3f * std::sin(2.0f * 3.14159265f * 500.0f * i / sr);
        mono[0] = 1.0f;
        mono[1] = 1e-25f;
        dsp.processToStereo(mono.data(), 1, out_lr.data(), n, sr);
        for (int i = 0; i < n; ++i) {
            assert(out_lr[2 * i] == mono[i]);
            assert(out_lr[2 * i + 1] == mono[i]);
        }
    }

    // 2. 2.0 stereo crossfeed/soundstage (ON) alters hard-panned L signal into gentle R bleed
    {
        SpatialDSP dsp;
        dsp.setEnabled(true);
        assert(!dsp.isBypass(2, 2));
        std::vector<float> stereo(n * 2, 0.0f);
        for (int i = 0; i < n; ++i) {
            stereo[2 * i] = 0.5f * std::sin(2.0f * 3.14159265f * 300.0f * i / sr);
        }
        dsp.processToStereo(stereo.data(), 2, stereo.data(), n, sr);
        double energy_l = 0.0, energy_r = 0.0;
        for (int i = 512; i < n; ++i) {
            energy_l += stereo[2 * i] * stereo[2 * i];
            energy_r += stereo[2 * i + 1] * stereo[2 * i + 1];
        }
        assert(energy_l > energy_r * 4.0);
        assert(energy_r > 1.0);  // Genuine crossfeed bleed present
    }

    // 3. 5.1 binaural ITD & ILD localization + BS.775 fold-down (OFF)
    auto measureRmsLR = [](const std::vector<float>& st, int start, int end) {
        double sl = 0.0, sr_e = 0.0;
        for (int i = start; i < end; ++i) {
            sl += st[2 * i] * st[2 * i];
            sr_e += st[2 * i + 1] * st[2 * i + 1];
        }
        return std::pair<double, double>{std::sqrt(sl), std::sqrt(sr_e)};
    };
    auto findFirstPeakSample = [](const std::vector<float>& st, int ch) {
        int best = -1;
        float best_val = 0.0f;
        for (size_t i = 0; i < st.size() / 2; ++i) {
            float v = std::fabs(st[2 * i + ch]);
            if (v > best_val) {
                best_val = v;
                best = static_cast<int>(i);
            }
        }
        return best;
    };

    {
        SpatialDSP dsp;
        // 5.1 impulse on FL (ch 0) with Spatial ON -> Left arrives earlier & louder than Right
        dsp.setEnabled(true);
        std::vector<float> in51(n * 6, 0.0f);
        in51[10 * 6 + 0] = 0.9f;
        std::vector<float> out51(n * 2, 0.0f);
        dsp.processToStereo(in51.data(), 6, out51.data(), n, sr);
        int peak_l = findFirstPeakSample(out51, 0);
        int peak_r = findFirstPeakSample(out51, 1);
        auto [rms_l, rms_r] = measureRmsLR(out51, 0, 256);
        assert(peak_l >= 0 && peak_r > peak_l);  // ITD: ipsilateral arrives first
        assert(rms_l > rms_r * 1.4);             // ILD: ipsilateral louder

        // 5.1 OFF (BS.775 fold-down): FL produces zero right bleed; FC produces equal L/R
        dsp.resetState();
        dsp.setEnabled(false);
        std::fill(in51.begin(), in51.end(), 0.0f);
        in51[10 * 6 + 0] = 0.8f;
        dsp.processToStereo(in51.data(), 6, out51.data(), n, sr);
        auto [fl_l, fl_r] = measureRmsLR(out51, 0, n);
        assert(fl_l > 0.4f && fl_r < 1e-6);

        dsp.resetState();
        std::fill(in51.begin(), in51.end(), 0.0f);
        for (int i = 0; i < n; ++i) in51[i * 6 + 2] = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * i / sr);
        dsp.processToStereo(in51.data(), 6, out51.data(), n, sr);
        for (int i = 0; i < n; ++i) {
            assert(std::fabs(out51[2 * i] - out51[2 * i + 1]) < 1e-6f);
        }

        // LFE low-pass: 50 Hz passes much stronger than 2 kHz, balanced L==R
        dsp.resetState();
        dsp.setEnabled(true);
        std::fill(in51.begin(), in51.end(), 0.0f);
        for (int i = 0; i < n; ++i) in51[i * 6 + 3] = 0.6f * std::sin(2.0f * 3.14159265f * 50.0f * i / sr);
        dsp.processToStereo(in51.data(), 6, out51.data(), n, sr);
        auto [lfe_lo_l, lfe_lo_r] = measureRmsLR(out51, 512, n);
        assert(std::fabs(lfe_lo_l - lfe_lo_r) < 1e-5);

        dsp.resetState();
        std::fill(in51.begin(), in51.end(), 0.0f);
        for (int i = 0; i < n; ++i) in51[i * 6 + 3] = 0.6f * std::sin(2.0f * 3.14159265f * 2000.0f * i / sr);
        dsp.processToStereo(in51.data(), 6, out51.data(), n, sr);
        auto [lfe_hi_l, lfe_hi_r] = measureRmsLR(out51, 512, n);
        assert(lfe_lo_l > lfe_hi_l * 6.0);
    }

    // 4. 7.1 (SR side right) & 12ch (Atmos 7.1.4) + 14ch safe fallback
    {
        SpatialDSP dsp;
        dsp.setEnabled(true);
        std::vector<float> in71(n * 8, 0.0f);
        in71[20 * 8 + 7] = 0.9f;  // SR
        std::vector<float> out(n * 2, 0.0f);
        dsp.processToStereo(in71.data(), 8, out.data(), n, sr);
        assert(findFirstPeakSample(out, 1) < findFirstPeakSample(out, 0));

        dsp.resetState();
        std::vector<float> in12(n * 12, 0.0f);
        in12[20 * 12 + 8] = 0.8f;  // TFL (height top front left)
        dsp.processToStereo(in12.data(), 12, out.data(), n, sr);
        auto [tfl_l, tfl_r] = measureRmsLR(out, 0, 512);
        assert(tfl_l > tfl_r * 1.3);

        // 6.1 Back Center (BC, ch 4, 180 deg) must be centered (L == R) with kInvSqrt2 center gain (not +3 dB)
        dsp.resetState();
        std::vector<float> in61(n * 7, 0.0f);
        for (int i = 0; i < n; ++i) in61[i * 7 + 4] = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * i / sr);
        dsp.processToStereo(in61.data(), 7, out.data(), n, sr);
        for (int i = 0; i < n; ++i) {
            assert(std::fabs(out[2 * i] - out[2 * i + 1]) < 1e-5f);
        }
        // Rear BC (kInvSqrt2 * 0.90) should be quieter than FL/FR ipsi gain; compare RMS against FC (ch 2)
        auto [bc_l, bc_r] = measureRmsLR(out, 512, n);
        dsp.resetState();
        std::fill(in61.begin(), in61.end(), 0.0f);
        for (int i = 0; i < n; ++i) in61[i * 7 + 2] = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * i / sr);
        dsp.processToStereo(in61.data(), 7, out.data(), n, sr);
        auto [fc_l, fc_r] = measureRmsLR(out, 512, n);
        assert(bc_l > 0.1 && bc_l < fc_l);

        // >12ch (14ch) must not crash or produce NaN
        dsp.resetState();
        std::vector<float> in14(256 * 14, 0.1f);
        std::vector<float> out14(256 * 2, 0.0f);
        dsp.processToStereo(in14.data(), 14, out14.data(), 256, sr);
        for (float v : out14) assert(std::isfinite(v));
    }

    // 5. Click-free toggle crossfade (OFF->ON and ON->OFF) + NaN/Inf/soft-clip limiter
    {
        SpatialDSP dsp;
        std::vector<float> b1(n * 2), b2(n * 2), b3(n * 2);
        for (int i = 0; i < n; ++i) {
            float s = 0.35f * std::sin(2.0f * 3.14159265f * 220.0f * i / sr);
            b1[2 * i] = s; b1[2 * i + 1] = -s;
            float s2 = 0.35f * std::sin(2.0f * 3.14159265f * 220.0f * (n + i) / sr);
            b2[2 * i] = s2; b2[2 * i + 1] = -s2;
            float s3 = 0.35f * std::sin(2.0f * 3.14159265f * 220.0f * (2 * n + i) / sr);
            b3[2 * i] = s3; b3[2 * i + 1] = -s3;
        }
        dsp.processToStereo(b1.data(), 2, b1.data(), n, sr);
        const float last_off = b1[(n - 1) * 2];
        dsp.setEnabled(true);
        dsp.processToStereo(b2.data(), 2, b2.data(), n, sr);
        assert(std::fabs(b2[0] - last_off) < 0.05f);

        const float last_on = b2[(n - 1) * 2];
        assert(dsp.needsStereoProcessing());
        dsp.setEnabled(false);
        assert(dsp.isTransitioning());
        assert(dsp.needsStereoProcessing());
        dsp.processToStereo(b3.data(), 2, b3.data(), n, sr);
        assert(std::fabs(b3[0] - last_on) < 0.05f);
        assert(!dsp.isTransitioning());
        assert(!dsp.needsStereoProcessing());

        // NaN / Inf / denormal / soft-clip (>0.95f)
        dsp.setEnabled(true);
        std::vector<float> bad = {
            std::numeric_limits<float>::quiet_NaN(),
            std::numeric_limits<float>::infinity(),
            -std::numeric_limits<float>::infinity(),
            1e-30f,
            3.5f,
            -4.0f
        };
        std::vector<float> bad_out(bad.size(), 0.0f);
        dsp.processToStereo(bad.data(), 2, bad_out.data(), 3, sr);
        for (float v : bad_out) {
            assert(std::isfinite(v));
            assert(v >= -1.0f && v <= 1.0f);
        }
    }

    // 6. Multichannel Dolby makeup gain (+5 dB) leaves 2.0 stereo bypass bit-perfect,
    // boosts moderate 5.1 output by ~1.78x, keeps hot peaks <= 1.0f, and matches Wet/Dry RMS.
    {
        SpatialDSP dsp;
        dsp.setMultichannelMakeupGain(1.78f);
        assert(std::fabs(dsp.multichannelMakeupGain() - 1.78f) < 1e-4f);

        // 2.0 stereo bypass must remain bit-perfect even with makeup gain set
        std::vector<float> stereo(n * 2);
        for (int i = 0; i < n; ++i) {
            stereo[2 * i] = 0.5f * std::sin(2.0f * 3.14159265f * 440.0f * i / sr);
            stereo[2 * i + 1] = -0.35f * std::sin(2.0f * 3.14159265f * 660.0f * i / sr);
        }
        stereo[0] = 1.0f;
        stereo[1] = 1e-25f;
        auto orig = stereo;
        dsp.processToStereo(stereo.data(), 2, stereo.data(), n, sr);
        assert(stereo == orig);

        // Moderate 5.1 signal (uncorrelated FL/FR): compare makeup 1.0x vs 1.78x (dry BS.775)
        std::vector<float> in51(n * 6, 0.0f);
        for (int i = 0; i < n; ++i) {
            in51[i * 6 + 0] = 0.2f * std::sin(2.0f * 3.14159265f * 440.0f * i / sr);
            in51[i * 6 + 1] = 0.2f * std::sin(2.0f * 3.14159265f * 733.0f * i / sr);
        }
        std::vector<float> out_base(n * 2, 0.0f), out_boost(n * 2, 0.0f), out_wet(n * 2, 0.0f);
        SpatialDSP dsp_base;
        dsp_base.setMultichannelMakeupGain(1.0f);
        dsp_base.processToStereo(in51.data(), 6, out_base.data(), n, sr);
        auto [base_l, base_r] = measureRmsLR(out_base, 256, n);

        SpatialDSP dsp_boost;
        dsp_boost.setMultichannelMakeupGain(1.78f);
        dsp_boost.processToStereo(in51.data(), 6, out_boost.data(), n, sr);
        auto [boost_l, boost_r] = measureRmsLR(out_boost, 256, n);
        assert(std::fabs((boost_l / base_l) - 1.78) < 0.03);
        assert(std::fabs((boost_r / base_r) - 1.78) < 0.03);

        // Wet vs Dry RMS parity at 1.78x makeup gain
        SpatialDSP dsp_wet;
        dsp_wet.setMultichannelMakeupGain(1.78f);
        dsp_wet.setEnabled(true);
        dsp_wet.processToStereo(in51.data(), 6, out_wet.data(), n, sr);
        auto [wet_l, wet_r] = measureRmsLR(out_wet, 512, n);
        auto [dry_l, dry_r] = measureRmsLR(out_boost, 512, n);
        const double wet_dry_ratio = (wet_l + wet_r) / (dry_l + dry_r);
        assert(wet_dry_ratio > 0.75 && wet_dry_ratio < 1.35);

        // Hot 5.1 peaks stay safely soft-limited within [-1.0f, 1.0f]
        std::fill(in51.begin(), in51.end(), 0.9f);
        dsp_boost.processToStereo(in51.data(), 6, out_boost.data(), n, sr);
        for (float v : out_boost) {
            assert(std::isfinite(v) && v >= -1.0f && v <= 1.0f);
        }
    }

    std::cout << "[PASS] testSpatialDspBypassCrossfeedAndSurround\n";
}

void testAudioEngineMultichannelPlaybackAndPersistence() {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / "monoflac_multich_test";
    fs::remove_all(dir);
    fs::create_directories(dir);

    // 1. Persistence of spatial_enabled and is_atmos
    {
        PlaylistStore store(pathToUtf8(dir));
        AppSettings s;
        s.spatial_enabled = true;
        store.saveSettings(s);
        assert(store.loadSettings().spatial_enabled == true);

        TrackInfo t;
        t.path = "/tmp/atmos.eac3";
        t.title = "Atmos Track";
        t.channels = 6;
        t.is_atmos = true;
        store.insertTracksAt("Default", 0, {t});
        store.save();
    }
    {
        PlaylistStore store2(pathToUtf8(dir));
        assert(store2.tracks("Default").size() == 1);
        assert(store2.tracks("Default")[0].is_atmos == true);
        assert(store2.tracks("Default")[0].channels == 6);
        assert(store2.loadSettings().spatial_enabled == true);
    }

    // 2. Real 6ch WAV playback, spatial toggle, and seek on null sink
    const std::string wav6 = pathToUtf8(dir / "surround_51.wav");
    writeMultiChannelTestWavFile(wav6, 3, 48000, 6);

    AudioEngine engine;
    engine.setOutputDevice("null");
    engine.spatial().setEnabled(false);
    assert(engine.load(wav6, true, 0.0));
    for (int i = 0; i < 40 && engine.duration() <= 0.0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    assert(engine.isPlaying());
    assert(engine.duration() > 2.5 && engine.duration() < 3.5);

    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    engine.spatial().setEnabled(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    engine.seek(1.5);
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    assert(engine.position() >= 1.3 && engine.position() <= 2.3);
    engine.spatial().setEnabled(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    engine.stop();
    assert(engine.state() == PlaybackState::Stopped);

    fs::remove_all(dir);
    std::cout << "[PASS] testAudioEngineMultichannelPlaybackAndPersistence\n";
}

void testScanPathsRecursivelyHandlesBrokenSymlink() {
    namespace fs = std::filesystem;
    fs::path tmp_dir = fs::temp_directory_path() / "monoflac_scan_symlink_test";
    fs::remove_all(tmp_dir);
    fs::create_directories(tmp_dir);
    const std::string wav_path = pathToUtf8(tmp_dir / "valid.wav");
    writeTestWavFile(wav_path, 1, 44100);
    std::error_code ec;
    fs::create_symlink(tmp_dir / "does_not_exist_target", tmp_dir / "broken_link.flac", ec);

    auto files = scanPathsRecursively({pathToUtf8(tmp_dir)});
    assert(files.size() == 1);
    assert(files[0].find("valid.wav") != std::string::npos);

    fs::remove_all(tmp_dir);
    std::cout << "[PASS] testScanPathsRecursivelyHandlesBrokenSymlink\n";
}

}  // namespace

int main() {
    testEqualizerBypassAndResponse();
    testLrcParserAndEmbeddedFallback();
    testAppleMusicEnhancedLrcAndSubtitles();
    testMetadataFormatSpec();
    testCoverArtExtractionAndSiblingFallback();
    testPlaylistStoreReorderAndPersistence();
    testMultiSelectMoveRemoveAndClipboardRoundTrip();
    testClipboardPathParsing();
    testPipeWireSinkParsing();
    testAudioEngineRealSeekWhilePlayingAndPaused();
    testVolumePerceptualCurve();
    testEqualizerSetBandsResetAndClickFreeCrossfade();
    testLrcBomStrippingAndDuetSidecars();
    testShuffleQueueFullCycleHistoryAndExclusions();
    testAppSettingsExtendedPersistenceAndClamping();
    testAudioEngineTypedErrorsAndBackwardCompat();
    testQrCodeEncoding();
    testRemoteServerHelpersAndHttpApi();
    testScanPathsRecursivelyHandlesBrokenSymlink();
    testShuffleCycleDoneAndCorruptPlaylistBackup();
    testSpatialDspBypassCrossfeedAndSurround();
    testAudioEngineMultichannelPlaybackAndPersistence();
    std::cout << "ALL C++ CORE TESTS PASSED!\n";
    return 0;
}
