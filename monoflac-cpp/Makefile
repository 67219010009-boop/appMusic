CXX := g++
MOC ?= $(shell \
	for p in \
		"$$(pkg-config --variable=libexecdir Qt6Core 2>/dev/null)/moc" \
		/usr/lib/qt6/moc \
		/usr/lib/qt6/libexec/moc \
		/usr/lib64/qt6/libexec/moc \
		/usr/libexec/qt6/moc \
		"$$(command -v moc-qt6 2>/dev/null)" \
		"$$(command -v moc 2>/dev/null)"; do \
		if [ -n "$$p" ] && [ -x "$$p" ]; then echo "$$p"; break; fi; \
	done)

PKGS := Qt6Widgets Qt6DBus Qt6Network libavformat libavcodec libswresample libavutil alsa
CORE_PKGS := Qt6Core Qt6Network libavformat libavcodec libswresample libavutil alsa

CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -fPIC -DMONOFLAC_ENABLE_MPRIS -Isrc $(shell pkg-config --cflags $(PKGS))
LDFLAGS := $(shell pkg-config --libs $(PKGS)) -lpthread

BUILD_DIR := build
TARGET := monoflac
TEST_TARGET := $(BUILD_DIR)/test_core

MOC_HEADERS := src/core/mpris.hpp src/core/remote_server.hpp src/ui/eq_panel.hpp src/ui/lyrics_view.hpp src/ui/remote_dialog.hpp src/ui/track_hover_card.hpp src/ui/widgets.hpp src/ui/main_window.hpp
MOC_SRCS := $(patsubst src/%.hpp,$(BUILD_DIR)/moc_%.cpp,$(MOC_HEADERS))

SRCS := \
	src/main.cpp \
	src/core/equalizer.cpp \
	src/core/spatial_dsp.cpp \
	src/core/lrc_parser.cpp \
	src/core/metadata.cpp \
	src/core/playlist_store.cpp \
	src/core/audio_engine.cpp \
	src/core/mpris.cpp \
	src/core/remote_server.cpp \
	src/ui/eq_panel.cpp \
	src/ui/lyrics_view.cpp \
	src/ui/remote_dialog.cpp \
	src/ui/track_hover_card.cpp \
	src/ui/widgets.cpp \
	src/ui/main_window.cpp

OBJS := $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SRCS)) $(patsubst $(BUILD_DIR)/%.cpp,$(BUILD_DIR)/%.o,$(MOC_SRCS))

.PHONY: all clean test install uninstall

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(OBJS) -o $@ $(LDFLAGS)

$(BUILD_DIR)/moc_%.cpp: src/%.hpp
	@mkdir -p $(dir $@)
	$(MOC) -DMONOFLAC_ENABLE_MPRIS $< -o $@

$(BUILD_DIR)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: $(BUILD_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

test: $(TEST_TARGET)
	./$(TEST_TARGET)

$(TEST_TARGET): tests/test_core.cpp src/core/equalizer.cpp src/core/spatial_dsp.cpp src/core/lrc_parser.cpp src/core/metadata.cpp src/core/playlist_store.cpp src/core/audio_engine.cpp src/core/remote_server.cpp $(BUILD_DIR)/moc_core/remote_server.cpp
	@mkdir -p $(BUILD_DIR)
	$(CXX) -std=c++20 -O2 -Wall -Wextra -fPIC -Isrc $(shell pkg-config --cflags $(CORE_PKGS)) $^ -o $@ $(shell pkg-config --libs $(CORE_PKGS)) -lpthread

install: $(TARGET)
	install -Dm755 $(TARGET) "$(HOME)/.local/bin/monoflac"
	install -Dm644 ../monoflac.svg "$(HOME)/.local/share/icons/hicolor/scalable/apps/monoflac.svg"
	@if [ -f ../monoflac.png ]; then install -Dm644 ../monoflac.png "$(HOME)/.local/share/icons/hicolor/128x128/apps/monoflac.png"; fi
	@mkdir -p "$(HOME)/.local/share/applications"
	@printf '%s\n' \
		'[Desktop Entry]' \
		'Version=1.0' \
		'Type=Application' \
		'Name=MonoFLAC' \
		'GenericName=Lossless Audio Player' \
		'Comment=Minimalist Lossless Audio Player with 10-Band EQ and Synced Lyrics' \
		"Exec=$(HOME)/.local/bin/monoflac %F" \
		'Icon=monoflac' \
		'Categories=AudioVideo;Audio;Player;' \
		'Keywords=music;audio;flac;player;eq;lossless;' \
		'MimeType=audio/flac;audio/x-flac;audio/wav;audio/x-wav;audio/ogg;audio/mpeg;audio/mp4;audio/aac;audio/opus;audio/ac3;audio/eac3;audio/x-matroska;' \
		'Terminal=false' \
		'StartupNotify=true' \
		'StartupWMClass=monoflac' \
		> "$(HOME)/.local/share/applications/monoflac.desktop"
	@chmod 644 "$(HOME)/.local/share/applications/monoflac.desktop"
	@update-desktop-database "$(HOME)/.local/share/applications" 2>/dev/null || true
	@gtk-update-icon-cache -f -t "$(HOME)/.local/share/icons/hicolor" 2>/dev/null || true

uninstall:
	rm -f "$(HOME)/.local/bin/monoflac" \
		"$(HOME)/.local/share/applications/monoflac.desktop" \
		"$(HOME)/.local/share/icons/hicolor/scalable/apps/monoflac.svg" \
		"$(HOME)/.local/share/icons/hicolor/128x128/apps/monoflac.png"
	@update-desktop-database "$(HOME)/.local/share/applications" 2>/dev/null || true

clean:
	rm -rf $(BUILD_DIR) $(TARGET)
