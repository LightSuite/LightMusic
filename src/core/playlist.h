#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "track.h"

enum class RepeatMode { Off = 0, All = 1, One = 2 };

// Playback queue with shuffle order and repeat modes.
class PlayQueue {
public:
    void clear();
    void set_items(std::vector<Track> items, int current = 0);
    void append(const Track& track);
    void insert_next(const Track& track);
    void remove_at(size_t index);

    const std::vector<Track>& items() const;
    bool empty() const;
    size_t size() const;

    int current_index() const; // index into items(), -1 when none
    bool has_current() const;
    const Track* current() const;

    // Moves to the next track according to shuffle/repeat.
    // track_finished=true is a natural end (Repeat One stays on the same track);
    // false is a manual Next (always advances).
    // Returns false when playback should stop (end of queue without Repeat All).
    bool advance(bool track_finished);

    // Manual Previous. Returns false when there is no previous track.
    bool previous();

    void set_shuffle(bool on);
    bool shuffle() const;
    void set_repeat(RepeatMode mode);
    RepeatMode repeat() const;

    // Current playback order as indices into items().
    const std::vector<int>& order() const;

private:
    std::vector<Track> items_;
    std::vector<int> order_;
    int current_ = -1;
    int order_pos_ = -1;
    bool shuffle_ = false;
    RepeatMode repeat_ = RepeatMode::Off;

    void rebuild_order();
    void sync_order_pos();
};
