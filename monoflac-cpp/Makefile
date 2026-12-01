CXX := g++
MOC := /usr/lib/qt6/moc

PKGS := Qt6Widgets Qt6DBus libavformat libavcodec libswresample libavutil alsa
CORE_PKGS := Qt6Core libavformat libavcodec libswresample libavutil alsa

CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -fPIC -Isrc $(shell pkg-config --cflags $(PKGS))
LDFLAGS := $(shell pkg-config --libs $(PKGS)) -lpthread

BUILD_DIR := build
TARGET := monoflac
TEST_TARGET := $(BUILD_DIR)/test_core

MOC_HEADERS := src/core/mpris.hpp src/ui/eq_panel.hpp src/ui/lyrics_view.hpp src/ui/widgets.hpp src/ui/main_window.hpp
MOC_SRCS := $(patsubst src/%.hpp,$(BUILD_DIR)/moc_%.cpp,$(MOC_HEADERS))

SRCS := \
	src/main.cpp \
	src/core/equalizer.cpp \
	src/core/lrc_parser.cpp \
	src/core/metadata.cpp \
	src/core/playlist_store.cpp \
	src/core/audio_engine.cpp \
	src/core/mpris.cpp \
	src/ui/eq_panel.cpp \
	src/ui/lyrics_view.cpp \
	src/ui/widgets.cpp \
	src/ui/main_window.cpp

OBJS := $(patsubst src/%.cpp,$(BUILD_DIR)/%.o,$(SRCS)) $(patsubst $(BUILD_DIR)/%.cpp,$(BUILD_DIR)/%.o,$(MOC_SRCS))

.PHONY: all clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(OBJS) -o $@ $(LDFLAGS)

$(BUILD_DIR)/moc_%.cpp: src/%.hpp
	@mkdir -p $(dir $@)
	$(MOC) $< -o $@

$(BUILD_DIR)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: $(BUILD_DIR)/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

test: $(TEST_TARGET)
	./$(TEST_TARGET)

$(TEST_TARGET): tests/test_core.cpp src/core/equalizer.cpp src/core/lrc_parser.cpp src/core/metadata.cpp src/core/playlist_store.cpp src/core/audio_engine.cpp
	@mkdir -p $(BUILD_DIR)
	$(CXX) -std=c++20 -O2 -Wall -Wextra -fPIC -Isrc $(shell pkg-config --cflags $(CORE_PKGS)) $^ -o $@ $(shell pkg-config --libs $(CORE_PKGS)) -lpthread

clean:
	rm -rf $(BUILD_DIR) $(TARGET)
