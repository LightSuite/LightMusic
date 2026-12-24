#include "playlist.h"

#include <algorithm>
#include <random>

namespace {

// Fixed seed so shuffle order is deterministic and testable.
constexpr uint32_t kShuffleSeed = 0x4C4D5553u; // "LMUS"

} // namespace

void PlayQueue::clear()
{
    items_.clear();
    order_.clear();
    current_ = -1;
    order_pos_ = -1;
}

void PlayQueue::set_items(std::vector<Track> items, int current)
{
    items_ = std::move(items);
    if (items_.empty()) {
        current_ = -1;
    } else {
        const int last = static_cast<int>(items_.size()) - 1;
        if (current < 0) {
            current = 0;
        }
        if (current > last) {
            current = last;
        }
        current_ = current;
    }
    rebuild_order();
}

void PlayQueue::rebuild_order()
{
    order_.clear();
    order_pos_ = -1;
    const int count = static_cast<int>(items_.size());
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
    const int index = static_cast<int>(items_.size());
    items_.push_back(track);
    order_.push_back(index);
    if (current_ >= 0) {
        sync_order_pos();
    } else {
        order_pos_ = -1;
    }
}

void PlayQueue::insert_next(const Track& track)
{
    if (current_ < 0 || current_ >= static_cast<int>(items_.size())) {
        // No current track: the new item goes to the end and stays unplayed.
        const int index = static_cast<int>(items_.size());
        items_.push_back(track);
        order_.push_back(index);
        order_pos_ = -1;
        return;
    }

    const int insert_pos = current_ + 1;
    items_.insert(items_.begin() + insert_pos, track);
    for (int& entry : order_) {
        if (entry >= insert_pos) {
            ++entry;
        }
    }
    const int after_current = order_pos_ + 1;
    const size_t order_insert = after_current < 0 ? order_.size() : std::min(static_cast<size_t>(after_current), order_.size());
    order_.insert(order_.begin() + static_cast<std::ptrdiff_t>(order_insert), insert_pos);
    // current_ and order_pos_ keep pointing at the same playing track.
}

void PlayQueue::remove_at(size_t index)
{
    if (index >= items_.size()) {
        return;
    }
    const int removed = static_cast<int>(index);
    items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(index));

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

    if (items_.empty()) {
        order_.clear();
        current_ = -1;
        order_pos_ = -1;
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
}

const std::vector<Track>& PlayQueue::items() const
{
    return items_;
}

bool PlayQueue::empty() const
{
    return items_.empty();
}

size_t PlayQueue::size() const
{
    return items_.size();
}

int PlayQueue::current_index() const
{
    return current_;
}

bool PlayQueue::has_current() const
{
    return current_ >= 0 && current_ < static_cast<int>(items_.size());
}

const Track* PlayQueue::current() const
{
    if (!has_current()) {
        return nullptr;
    }
    return &items_[static_cast<size_t>(current_)];
}

bool PlayQueue::advance(bool track_finished)
{
    if (items_.empty() || current_ < 0 || order_.empty() || order_pos_ < 0) {
        return false;
    }
    if (track_finished && repeat_ == RepeatMode::One) {
        return true;
    }
    if (order_pos_ + 1 < static_cast<int>(order_.size())) {
        ++order_pos_;
        current_ = order_[static_cast<size_t>(order_pos_)];
        return true;
    }
    if (repeat_ == RepeatMode::All) {
        order_pos_ = 0;
        current_ = order_[0];
        return true;
    }
    return false;
}

bool PlayQueue::previous()
{
    if (items_.empty() || current_ < 0 || order_.empty() || order_pos_ < 0) {
        return false;
    }
    if (order_pos_ > 0) {
        --order_pos_;
        current_ = order_[static_cast<size_t>(order_pos_)];
        return true;
    }
    if (repeat_ == RepeatMode::All) {
        order_pos_ = static_cast<int>(order_.size()) - 1;
        current_ = order_[static_cast<size_t>(order_pos_)];
        return true;
    }
    return false;
}

void PlayQueue::set_shuffle(bool on)
{
    shuffle_ = on;
    rebuild_order();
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
