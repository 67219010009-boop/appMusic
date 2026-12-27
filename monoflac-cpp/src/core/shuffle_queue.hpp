#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <random>
#include <utility>
#include <vector>

namespace monoflac {

class ShuffleQueue {
public:
    ShuffleQueue() : rng_(std::random_device{}()) {}

    void setSeed(uint32_t seed) {
        rng_.seed(seed);
    }

    void reset(int track_count, int current_index = -1) {
        bag_.clear();
        history_.clear();
        history_pos_ = -1;
        track_count_ = std::max(0, track_count);
        if (track_count_ <= 0) {
            return;
        }

        refillBag(track_count_);
        if (current_index >= 0 && current_index < track_count_) {
            history_.push_back(current_index);
            history_pos_ = 0;
            removeFromBag(current_index);
        }
    }

    void setCurrent(int index, int track_count) {
        if (track_count <= 0) {
            invalidate();
            return;
        }
        if (track_count != track_count_) {
            reset(track_count, (index >= 0 && index < track_count) ? index : -1);
            return;
        }
        if (index < 0 || index >= track_count) {
            return;
        }
        if (index == currentIndex()) {
            return;
        }

        pushHistory(index);
        removeFromBag(index);
    }

    int next(int track_count, const std::vector<int>& exclude_indices = {}) {
        if (track_count <= 0) {
            invalidate();
            return -1;
        }
        if (track_count != track_count_) {
            int prev_cur = currentIndex();
            if (prev_cur < 0 || prev_cur >= track_count) {
                prev_cur = -1;
            }
            reset(track_count, prev_cur);
        }

        std::vector<uint8_t> excluded(static_cast<size_t>(track_count), 0);
        int excluded_valid_count = 0;
        for (int ex : exclude_indices) {
            if (ex >= 0 && ex < track_count && !excluded[static_cast<size_t>(ex)]) {
                excluded[static_cast<size_t>(ex)] = 1;
                ++excluded_valid_count;
            }
        }
        const int playable_count = track_count - excluded_valid_count;
        if (playable_count <= 0) {
            return -1;
        }

        // Advance through forward history if user previously stepped back with previous().
        if (history_pos_ + 1 < static_cast<int>(history_.size())) {
            for (int p = history_pos_ + 1; p < static_cast<int>(history_.size()); ++p) {
                const int candidate = history_[static_cast<size_t>(p)];
                if (candidate >= 0 && candidate < track_count &&
                    !excluded[static_cast<size_t>(candidate)]) {
                    history_pos_ = p;
                    return candidate;
                }
            }
        }

        // Pick first non-excluded unvisited track from current cycle.
        for (size_t i = 0; i < bag_.size(); ++i) {
            const int candidate = bag_[i];
            if (candidate >= 0 && candidate < track_count &&
                !excluded[static_cast<size_t>(candidate)]) {
                bag_.erase(bag_.begin() + static_cast<std::ptrdiff_t>(i));
                pushHistory(candidate);
                return candidate;
            }
        }

        // Current cycle has no playable tracks left; start a fresh Fisher-Yates cycle.
        const int avoid = currentIndex();
        refillBag(track_count);

        size_t first_playable = bag_.size();
        for (size_t i = 0; i < bag_.size(); ++i) {
            if (!excluded[static_cast<size_t>(bag_[i])]) {
                first_playable = i;
                break;
            }
        }
        if (first_playable >= bag_.size()) {
            return -1;
        }

        // Avoid repeating the immediately preceding track first when another playable track exists.
        if (avoid >= 0 && bag_[first_playable] == avoid && playable_count > 1) {
            std::vector<size_t> alternatives;
            alternatives.reserve(static_cast<size_t>(playable_count - 1));
            for (size_t i = first_playable + 1; i < bag_.size(); ++i) {
                if (!excluded[static_cast<size_t>(bag_[i])]) {
                    alternatives.push_back(i);
                }
            }
            if (!alternatives.empty()) {
                std::uniform_int_distribution<size_t> dist(0, alternatives.size() - 1);
                std::swap(bag_[first_playable], bag_[alternatives[dist(rng_)]]);
            }
        }

        const int picked = bag_[first_playable];
        bag_.erase(bag_.begin() + static_cast<std::ptrdiff_t>(first_playable));
        pushHistory(picked);
        return picked;
    }

    int previous() {
        if (history_pos_ <= 0 || history_.empty()) {
            return -1;
        }
        --history_pos_;
        return history_[static_cast<size_t>(history_pos_)];
    }

    void invalidate() {
        track_count_ = 0;
        bag_.clear();
        history_.clear();
        history_pos_ = -1;
    }

    int currentIndex() const {
        if (history_pos_ >= 0 && history_pos_ < static_cast<int>(history_.size())) {
            return history_[static_cast<size_t>(history_pos_)];
        }
        return -1;
    }

    bool cycleDone() const {
        return track_count_ > 0 && bag_.empty() &&
               history_pos_ + 1 >= static_cast<int>(history_.size());
    }

private:
    static constexpr size_t kMaxHistory = 4096;

    void refillBag(int track_count) {
        bag_.resize(static_cast<size_t>(track_count));
        for (int i = 0; i < track_count; ++i) {
            bag_[static_cast<size_t>(i)] = i;
        }
        for (int i = track_count - 1; i > 0; --i) {
            std::uniform_int_distribution<int> dist(0, i);
            const int j = dist(rng_);
            std::swap(bag_[static_cast<size_t>(i)], bag_[static_cast<size_t>(j)]);
        }
    }

    void removeFromBag(int index) {
        auto it = std::find(bag_.begin(), bag_.end(), index);
        if (it != bag_.end()) {
            bag_.erase(it);
        }
    }

    void pushHistory(int index) {
        if (history_pos_ + 1 < static_cast<int>(history_.size())) {
            history_.resize(static_cast<size_t>(history_pos_ + 1));
        }
        history_.push_back(index);
        if (history_.size() > kMaxHistory) {
            const size_t excess = history_.size() - kMaxHistory;
            history_.erase(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(excess));
        }
        history_pos_ = static_cast<int>(history_.size()) - 1;
    }

    std::mt19937 rng_;
    int track_count_ = 0;
    std::vector<int> bag_;
    std::vector<int> history_;
    int history_pos_ = -1;
};

}  // namespace monoflac
