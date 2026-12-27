#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "track.h"

enum class RepeatMode { Off = 0, All = 1, One = 2 };

// Playback queue with shuffle order and repeat modes. Items built from a
// library snapshot store indices into the shared immutable snapshot plus an
// owned fallback vector for ad-hoc tracks; Track objects are never duplicated
// for snapshot-backed queues.
class PlayQueue {
public:
    void clear();
    void set_items(std::vector<Track> items, int current = 0);
    // Queue backed by shared immutable snapshot entries (indices into snapshot).
    void set_snapshot_items(std::shared_ptr<const std::vector<Track>> snapshot,
                            const std::vector<uint32_t>& indices, int current = 0);
    void append(const Track& track);
    void insert_next(const Track& track);
    void remove_at(size_t index);
    // Moves one queue row to a new final position, keeping the current track.
    void move_item(size_t from, size_t to);
    // Reorders every queue row by a permutation of old row indices.
    bool reorder(const std::vector<int>& new_index_order);
    // Moves the current row within the existing queue and rebuilds the order.
    void set_current(int index);

    bool empty() const;
    size_t size() const;

    // Track at a queue row (nullptr out of range). Snapshot-backed entries stay
    // valid while the queue holds the shared snapshot, even if the library
    // replaces its own snapshot later.
    const Track* track_at(size_t index) const;
    // Copies all queue items in queue order (for infrequent persistence).
    std::vector<Track> materialize() const;

    int current_index() const; // index into queue rows, -1 when none
    bool has_current() const;
    const Track* current() const;

    // Moves to the next track according to shuffle/repeat.
    // track_finished=true is a natural end (Repeat One stays on the same track);
    // false is a manual Next (always advances).
    // Returns false when playback should stop (end of queue without Repeat All).
    bool advance(bool track_finished);
    // True when advance() would find a next row (another order entry or
    // Repeat All); false at the natural end with Repeat Off.
    bool has_next() const;

    // Manual Previous. Returns false when there is no previous track.
    bool previous();

    void set_shuffle(bool on);
    bool shuffle() const;
    void set_repeat(RepeatMode mode);
    RepeatMode repeat() const;

    // Current playback order as indices into queue rows.
    const std::vector<int>& order() const;
    // Increments whenever the queue contents, order or current row change.
    uint64_t revision() const { return revision_; }

private:
    struct Entry {
        int32_t snapshot_index = -1; // >= 0 indexes into snapshot_
        int32_t owned_index = -1;    // >= 0 indexes into owned_
    };

    std::shared_ptr<const std::vector<Track>> snapshot_;
    std::vector<Track> owned_;
    std::vector<Entry> entries_;
    std::vector<int> order_;
    int current_ = -1;
    int order_pos_ = -1;
    bool shuffle_ = false;
    RepeatMode repeat_ = RepeatMode::Off;
    uint64_t revision_ = 0;

    const Track* entry_track(const Entry& entry) const;
    void compact_owned();
    void rebuild_order();
    void sync_order_pos();
};
