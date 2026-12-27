#include "playlist.h"

#include <algorithm>
#include <random>

namespace {

// Fixed seed so shuffle order is deterministic and testable.
constexpr uint32_t kShuffleSeed = 0x4C4D5553u; // "LMUS"

} // namespace

void PlayQueue::clear()
{
    snapshot_.reset();
    owned_.clear();
    entries_.clear();
    order_.clear();
    current_ = -1;
    order_pos_ = -1;
    ++revision_;
}

void PlayQueue::set_items(std::vector<Track> items, int current)
{
    snapshot_.reset();
    owned_ = std::move(items);
    entries_.clear();
    entries_.resize(owned_.size());
    for (size_t i = 0; i < owned_.size(); ++i) {
        entries_[i].snapshot_index = -1;
        entries_[i].owned_index = static_cast<int32_t>(i);
    }
    if (entries_.empty()) {
        current_ = -1;
    } else {
        const int last = static_cast<int>(entries_.size()) - 1;
        if (current < 0) {
            current = 0;
        }
        if (current > last) {
            current = last;
        }
        current_ = current;
    }
    rebuild_order();
    ++revision_;
}

void PlayQueue::set_snapshot_items(std::shared_ptr<const std::vector<Track>> snapshot,
                                   const std::vector<uint32_t>& indices, int current)
{
    snapshot_ = std::move(snapshot);
    owned_.clear();
    entries_.clear();
    int mapped_current = -1;
    if (snapshot_) {
        entries_.reserve(indices.size());
        for (size_t i = 0; i < indices.size(); ++i) {
            if (indices[i] >= snapshot_->size()) {
                continue;
            }
            if (static_cast<int>(i) == current) {
                mapped_current = static_cast<int>(entries_.size());
            }
            Entry entry;
            entry.snapshot_index = static_cast<int32_t>(indices[i]);
            entry.owned_index = -1;
            entries_.push_back(entry);
        }
    }
    if (entries_.empty()) {
        current_ = -1;
    } else {
        const int last = static_cast<int>(entries_.size()) - 1;
        if (mapped_current < 0) {
            // Current was negative or beyond the queue: clamp like set_items().
            mapped_current = current < 0 ? 0 : current;
        }
        if (mapped_current > last) {
            mapped_current = last;
        }
        current_ = mapped_current;
    }
    rebuild_order();
    ++revision_;
}

void PlayQueue::rebuild_order()
{
    order_.clear();
    order_pos_ = -1;
    const int count = static_cast<int>(entries_.size());
    if (count <= 0) {
        current_ = -1;
        return;
    }

    if (!shuffle_) {
        order_.reserve(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i) {
            order_.push_back(i);
        }
    } else {
        std::mt19937 rng(kShuffleSeed);
        std::vector<int> rest;
        rest.reserve(static_cast<size_t>(count));
        const bool has_current = current_ >= 0 && current_ < count;
        for (int i = 0; i < count; ++i) {
            if (!has_current || i != current_) {
                rest.push_back(i);
            }
        }
        std::shuffle(rest.begin(), rest.end(), rng);
        order_.reserve(static_cast<size_t>(count));
        if (has_current) {
            order_.push_back(current_);
        }
        order_.insert(order_.end(), rest.begin(), rest.end());
    }
    sync_order_pos();
}

void PlayQueue::sync_order_pos()
{
    order_pos_ = -1;
    if (current_ < 0) {
        return;
    }
    for (size_t i = 0; i < order_.size(); ++i) {
        if (order_[i] == current_) {
            order_pos_ = static_cast<int>(i);
            return;
        }
    }
}

void PlayQueue::append(const Track& track)
{
    owned_.push_back(track);
    Entry entry;
    entry.snapshot_index = -1;
    entry.owned_index = static_cast<int32_t>(owned_.size()) - 1;
    const int index = static_cast<int>(entries_.size());
    entries_.push_back(entry);
    order_.push_back(index);
    if (current_ >= 0) {
        sync_order_pos();
    } else {
        order_pos_ = -1;
    }
    ++revision_;
}

void PlayQueue::insert_next(const Track& track)
{
    if (current_ < 0 || current_ >= static_cast<int>(entries_.size())) {
        // No current track: the new item goes to the end and stays unplayed.
        owned_.push_back(track);
        Entry entry;
        entry.snapshot_index = -1;
        entry.owned_index = static_cast<int32_t>(owned_.size()) - 1;
        const int index = static_cast<int>(entries_.size());
        entries_.push_back(entry);
        order_.push_back(index);
        order_pos_ = -1;
        ++revision_;
        return;
    }

    const int insert_pos = current_ + 1;
    owned_.push_back(track);
    Entry entry;
    entry.snapshot_index = -1;
    entry.owned_index = static_cast<int32_t>(owned_.size()) - 1;
    entries_.insert(entries_.begin() + insert_pos, entry);
    for (int& order_entry : order_) {
        if (order_entry >= insert_pos) {
            ++order_entry;
        }
    }
    const int after_current = order_pos_ + 1;
    const size_t order_insert = after_current < 0 ? order_.size() : std::min(static_cast<size_t>(after_current), order_.size());
    order_.insert(order_.begin() + static_cast<std::ptrdiff_t>(order_insert), insert_pos);
    // current_ and order_pos_ keep pointing at the same playing track.
    ++revision_;
}

void PlayQueue::remove_at(size_t index)
{
    if (index >= entries_.size()) {
        return;
    }
    const int removed = static_cast<int>(index);
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(index));

    int removed_pos = -1;
    for (size_t i = 0; i < order_.size(); ++i) {
        if (order_[i] == removed) {
            removed_pos = static_cast<int>(i);
            break;
        }
    }
    if (removed_pos >= 0) {
        order_.erase(order_.begin() + removed_pos);
    }
    for (int& entry : order_) {
        if (entry > removed) {
            --entry;
        }
    }

    if (entries_.empty()) {
        order_.clear();
        owned_.clear();
        snapshot_.reset();
        current_ = -1;
        order_pos_ = -1;
        ++revision_;
        return;
    }

    if (current_ == removed) {
        if (order_.empty()) {
            current_ = -1;
            order_pos_ = -1;
        } else if (removed_pos >= 0 && removed_pos < static_cast<int>(order_.size())) {
            // Continue with the next playable track in playback order.
            order_pos_ = removed_pos;
            current_ = order_[order_pos_];
        } else {
            order_pos_ = static_cast<int>(order_.size()) - 1;
            current_ = order_[order_pos_];
        }
    } else {
        if (current_ > removed) {
            --current_;
        }
        sync_order_pos();
    }
    compact_owned();
    ++revision_;
}

void PlayQueue::move_item(size_t from, size_t to)
{
    const size_t n = entries_.size();
    if (from >= n || to >= n || from == to)
        return;
    Entry moved = entries_[from];
    entries_.erase(entries_.begin() + static_cast<std::ptrdiff_t>(from));
    entries_.insert(entries_.begin() + static_cast<std::ptrdiff_t>(to), moved);
    if (current_ == static_cast<int>(from)) {
        current_ = static_cast<int>(to);
    } else if (from < to && current_ > static_cast<int>(from) &&
               current_ <= static_cast<int>(to)) {
        --current_;
    } else if (from > to && current_ >= static_cast<int>(to) &&
               current_ < static_cast<int>(from)) {
        ++current_;
    }
    rebuild_order();
    ++revision_;
}

bool PlayQueue::reorder(const std::vector<int>& new_index_order)
{
    const size_t n = entries_.size();
    if (new_index_order.size() != n)
        return false;
    std::vector<uint8_t> seen(n, 0);
    for (int index : new_index_order) {
        if (index < 0 || static_cast<size_t>(index) >= n || seen[static_cast<size_t>(index)])
            return false;
        seen[static_cast<size_t>(index)] = 1;
    }
    const int old_current = current_;
    int new_current = -1;
    std::vector<Entry> reordered;
    reordered.reserve(n);
    for (size_t pos = 0; pos < n; ++pos) {
        const int old_index = new_index_order[pos];
        if (old_index == old_current)
            new_current = static_cast<int>(pos);
        reordered.push_back(entries_[static_cast<size_t>(old_index)]);
    }
    entries_ = std::move(reordered);
    current_ = old_current >= 0 ? new_current : -1;
    rebuild_order();
    ++revision_;
    return true;
}

void PlayQueue::set_current(int index)
{
    if (entries_.empty()) {
        current_ = -1;
        order_.clear();
        order_pos_ = -1;
        ++revision_;
        return;
    }
    const int last = static_cast<int>(entries_.size()) - 1;
    current_ = std::clamp(index, 0, last);
    rebuild_order();
    ++revision_;
}

const Track* PlayQueue::entry_track(const Entry& entry) const
{
    if (entry.snapshot_index >= 0) {
        if (!snapshot_ || static_cast<size_t>(entry.snapshot_index) >= snapshot_->size()) {
            return nullptr;
        }
        return &(*snapshot_)[static_cast<size_t>(entry.snapshot_index)];
    }
    if (entry.owned_index >= 0 && static_cast<size_t>(entry.owned_index) < owned_.size()) {
        return &owned_[static_cast<size_t>(entry.owned_index)];
    }
    return nullptr;
}

void PlayQueue::compact_owned()
{
    size_t live_owned = 0;
    for (const Entry& entry : entries_) {
        if (entry.snapshot_index < 0) {
            ++live_owned;
        }
    }
    if (owned_.size() <= live_owned + 64 || owned_.size() <= live_owned * 2) {
        return;
    }
    std::vector<Track> compacted;
    compacted.reserve(live_owned);
    for (Entry& entry : entries_) {
        if (entry.snapshot_index >= 0) {
            continue;
        }
        const int old_index = entry.owned_index;
        if (old_index < 0 || static_cast<size_t>(old_index) >= owned_.size()) {
            continue;
        }
        entry.owned_index = static_cast<int32_t>(compacted.size());
        compacted.push_back(std::move(owned_[static_cast<size_t>(old_index)]));
    }
    owned_ = std::move(compacted);
}

const Track* PlayQueue::track_at(size_t index) const
{
    if (index >= entries_.size()) {
        return nullptr;
    }
    return entry_track(entries_[index]);
}

std::vector<Track> PlayQueue::materialize() const
{
    std::vector<Track> out;
    out.reserve(entries_.size());
    for (const Entry& entry : entries_) {
        if (const Track* track = entry_track(entry)) {
            out.push_back(*track);
        }
    }
    return out;
}

bool PlayQueue::empty() const
{
    return entries_.empty();
}

size_t PlayQueue::size() const
{
    return entries_.size();
}

int PlayQueue::current_index() const
{
    return current_;
}

bool PlayQueue::has_current() const
{
    return current_ >= 0 && current_ < static_cast<int>(entries_.size());
}

const Track* PlayQueue::current() const
{
    if (!has_current()) {
        return nullptr;
    }
    return entry_track(entries_[static_cast<size_t>(current_)]);
}

bool PlayQueue::advance(bool track_finished)
{
    if (entries_.empty() || current_ < 0 || order_.empty() || order_pos_ < 0) {
        return false;
    }
    if (track_finished && repeat_ == RepeatMode::One) {
        return true;
    }
    if (order_pos_ + 1 < static_cast<int>(order_.size())) {
        ++order_pos_;
        current_ = order_[static_cast<size_t>(order_pos_)];
        ++revision_;
        return true;
    }
    if (repeat_ == RepeatMode::All) {
        order_pos_ = 0;
        current_ = order_[0];
        ++revision_;
        return true;
    }
    return false;
}

bool PlayQueue::has_next() const
{
    if (entries_.empty() || current_ < 0 || order_.empty() || order_pos_ < 0)
        return false;
    return order_pos_ + 1 < static_cast<int>(order_.size()) || repeat_ == RepeatMode::All;
}

bool PlayQueue::previous()
{
    if (entries_.empty() || current_ < 0 || order_.empty() || order_pos_ < 0) {
        return false;
    }
    if (order_pos_ > 0) {
        --order_pos_;
        current_ = order_[static_cast<size_t>(order_pos_)];
        ++revision_;
        return true;
    }
    if (repeat_ == RepeatMode::All) {
        order_pos_ = static_cast<int>(order_.size()) - 1;
        current_ = order_[static_cast<size_t>(order_pos_)];
        ++revision_;
        return true;
    }
    return false;
}

void PlayQueue::set_shuffle(bool on)
{
    shuffle_ = on;
    rebuild_order();
    ++revision_;
}

bool PlayQueue::shuffle() const
{
    return shuffle_;
}

void PlayQueue::set_repeat(RepeatMode mode)
{
    repeat_ = mode;
}

RepeatMode PlayQueue::repeat() const
{
    return repeat_;
}

const std::vector<int>& PlayQueue::order() const
{
    return order_;
}
