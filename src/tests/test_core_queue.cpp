#include "test_core_common.h"

namespace {

Track make_queue_track(int i)
{
    Track t;
    wchar_t buf[32];
    std::swprintf(buf, 32, L"T%d", i);
    t.title = buf;
    std::swprintf(buf, 32, L"C:\\q\\%d.mp3", i);
    t.path = buf;
    t.format_ext = L"mp3";
    return t;
}

std::vector<Track> make_queue_items(int count)
{
    std::vector<Track> items;
    for (int i = 0; i < count; ++i) {
        items.push_back(make_queue_track(i));
    }
    return items;
}

bool is_permutation(const std::vector<int>& order, int count)
{
    if (static_cast<int>(order.size()) != count) {
        return false;
    }
    std::vector<int> sorted = order;
    std::sort(sorted.begin(), sorted.end());
    for (int i = 0; i < count; ++i) {
        if (sorted[static_cast<size_t>(i)] != i) {
            return false;
        }
    }
    return true;
}
} // namespace

namespace core_tests {

void test_queue_basic()
{
    PlayQueue q;
    CHECK(q.empty());
    CHECK_EQ(q.size(), static_cast<size_t>(0));
    CHECK_EQ(q.current_index(), -1);
    CHECK(!q.has_current());
    CHECK(q.current() == nullptr);
    CHECK(!q.advance(true));
    CHECK(!q.advance(false));
    CHECK(!q.has_next());
    CHECK(!q.previous());
    CHECK(!q.shuffle());
    CHECK(q.repeat() == RepeatMode::Off);
    CHECK(q.order().empty());

    const std::vector<Track> items = make_queue_items(5);
    q.set_items(items, 0);
    CHECK_EQ(q.size(), static_cast<size_t>(5));
    CHECK(q.has_current());
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.current() != nullptr && q.current()->title == L"T0");
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3, 4}));

    for (int expected = 1; expected <= 4; ++expected) {
        CHECK(q.has_next());
        CHECK(q.advance(false));
        CHECK_EQ(q.current_index(), expected);
    }
    CHECK_EQ(q.current_index(), 4);
    CHECK(!q.has_next());
    CHECK(!q.advance(false));
    CHECK_EQ(q.current_index(), 4);
    CHECK(!q.advance(true));
    CHECK_EQ(q.current_index(), 4);

    q.set_repeat(RepeatMode::All);
    CHECK(q.repeat() == RepeatMode::All);
    CHECK(q.has_next());
    CHECK(q.advance(true));
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 4);
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 3);

    q.set_repeat(RepeatMode::One);
    CHECK(q.repeat() == RepeatMode::One);
    CHECK(q.advance(true));
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 4);
    CHECK(!q.advance(false));
    CHECK_EQ(q.current_index(), 4);
    CHECK(q.advance(true));
    CHECK_EQ(q.current_index(), 4);

    q.set_repeat(RepeatMode::Off);
    CHECK(!q.advance(true));
    CHECK_EQ(q.current_index(), 4);
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 3);
    q.previous();
    q.previous();
    q.previous();
    CHECK_EQ(q.current_index(), 0);
    CHECK(!q.previous());
    CHECK_EQ(q.current_index(), 0);

    q.set_items(items, 99);
    CHECK_EQ(q.current_index(), 4);
    CHECK(q.current()->title == L"T4");
    q.set_items(items, -5);
    CHECK_EQ(q.current_index(), 0);

    q.set_items({}, 3);
    CHECK(q.empty());
    CHECK_EQ(q.current_index(), -1);
    CHECK(!q.has_current());
    CHECK(!q.advance(true));
    CHECK(!q.previous());
    CHECK(q.order().empty());
}

void test_queue_shuffle()
{
    const std::vector<Track> items = make_queue_items(5);
    PlayQueue s;
    PlayQueue s2;
    s.set_shuffle(true);
    s2.set_shuffle(true);
    s.set_items(items, 2);
    s2.set_items(items, 2);
    CHECK(s.shuffle());
    CHECK_EQ(s.current_index(), 2);
    CHECK(is_permutation(s.order(), 5));
    CHECK_EQ(s.order()[0], 2);
    CHECK(s.order() == s2.order());

    std::vector<int> visited;
    visited.push_back(s.current_index());
    for (int k = 0; k < 4; ++k) {
        CHECK(s.advance(false));
        visited.push_back(s.current_index());
    }
    std::sort(visited.begin(), visited.end());
    CHECK(visited == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK(!s.advance(false)); // end without Repeat All
    s.set_repeat(RepeatMode::All);
    CHECK(s.advance(true));
    CHECK_EQ(s.current_index(), 2);
    CHECK_EQ(s.order()[0], 2);

    // Disabling shuffle restores identity order and keeps the current track.
    PlayQueue d;
    d.set_shuffle(true);
    d.set_items(items, 1);
    CHECK_EQ(d.current_index(), 1);
    const int before_disable = d.current_index();
    d.set_shuffle(false);
    CHECK(!d.shuffle());
    CHECK(d.order() == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK_EQ(d.current_index(), before_disable);
    CHECK(d.advance(false));
    CHECK_EQ(d.current_index(), before_disable + 1);

    // Enabling shuffle moves the current track to the front.
    d.set_shuffle(true);
    CHECK(is_permutation(d.order(), 5));
    CHECK_EQ(d.order()[0], before_disable + 1);
    CHECK_EQ(d.current_index(), before_disable + 1);
    CHECK(d.advance(false));
    CHECK_EQ(d.current_index(), d.order()[1]);

    // Previous wraps only with Repeat All, using the shuffle order.
    CHECK(d.previous());
    CHECK_EQ(d.current_index(), before_disable + 1);
    PlayQueue one;
    one.set_shuffle(true);
    one.set_repeat(RepeatMode::One);
    one.set_items(items, 0);
    one.set_repeat(RepeatMode::Off);
    CHECK(!one.previous());
    CHECK_EQ(one.current_index(), 0);
    one.set_repeat(RepeatMode::All);
    CHECK(one.previous());
    CHECK_EQ(one.current_index(), one.order().back());
    CHECK(one.advance(false));
    CHECK_EQ(one.current_index(), one.order()[0]);
}

void test_queue_mutations()
{
    const std::vector<Track> items = make_queue_items(5);

    // Append in identity order.
    PlayQueue q;
    q.set_items(make_queue_items(2), 0);
    const Track t2 = make_queue_track(2);
    q.append(t2);
    CHECK_EQ(q.size(), static_cast<size_t>(3));
    CHECK(q.order() == std::vector<int>({0, 1, 2}));
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 1);
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T2");

    // Append while shuffled places the new track at the end of the play order.
    PlayQueue s;
    s.set_shuffle(true);
    s.set_items(items, 2);
    const Track t5 = make_queue_track(5);
    s.append(t5);
    CHECK_EQ(s.size(), static_cast<size_t>(6));
    CHECK(is_permutation(s.order(), 6));
    CHECK_EQ(s.order().back(), 5);
    CHECK_EQ(s.order()[0], 2);
    CHECK_EQ(s.current_index(), 2);
    for (int k = 0; k < 5; ++k) {
        CHECK(s.advance(false));
    }
    CHECK_EQ(s.current_index(), 5);

    // insert_next in identity order.
    PlayQueue iq;
    iq.set_items(make_queue_items(4), 1);
    const Track x = make_queue_track(99);
    iq.insert_next(x);
    CHECK_EQ(iq.size(), static_cast<size_t>(5));
    CHECK_EQ(iq.current_index(), 1);
    CHECK(iq.current()->title == L"T1");
    CHECK(iq.track_at(2) != nullptr && iq.track_at(2)->title == L"T99");
    CHECK(iq.order() == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK(iq.advance(false));
    CHECK_EQ(iq.current_index(), 2);
    CHECK(iq.current()->title == L"T99");
    CHECK(iq.advance(false));
    CHECK_EQ(iq.current_index(), 3);
    CHECK(iq.current()->title == L"T2");
    CHECK(iq.previous());
    CHECK(iq.current()->title == L"T99");

    // insert_next while positioned at the last item.
    PlayQueue last;
    last.set_items(make_queue_items(4), 3);
    last.insert_next(x);
    CHECK_EQ(last.size(), static_cast<size_t>(5));
    CHECK_EQ(last.current_index(), 3);
    CHECK(last.order() == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK(last.advance(false));
    CHECK_EQ(last.current_index(), 4);
    CHECK(last.current()->title == L"T99");

    // insert_next with no current track.
    PlayQueue empty_q;
    empty_q.insert_next(make_queue_track(7));
    CHECK_EQ(empty_q.size(), static_cast<size_t>(1));
    CHECK_EQ(empty_q.current_index(), -1);
    CHECK(empty_q.order() == std::vector<int>({0}));
    empty_q.append(make_queue_track(8));
    CHECK_EQ(empty_q.size(), static_cast<size_t>(2));
    CHECK(empty_q.order() == std::vector<int>({0, 1}));
    CHECK_EQ(empty_q.current_index(), -1);
    CHECK(!empty_q.advance(true));

    // insert_next while shuffled puts the new item right after the current one in order.
    PlayQueue sq;
    sq.set_shuffle(true);
    sq.set_items(items, 2);
    const std::vector<int> old_order = sq.order();
    sq.insert_next(x);
    CHECK_EQ(sq.size(), static_cast<size_t>(6));
    CHECK(is_permutation(sq.order(), 6));
    CHECK_EQ(sq.current_index(), 2);
    CHECK_EQ(sq.order()[0], 2);
    CHECK_EQ(sq.order()[1], 3);
    CHECK(sq.track_at(3) != nullptr && sq.track_at(3)->title == L"T99");
    CHECK_EQ(sq.order()[2], old_order[1] > 2 ? old_order[1] + 1 : old_order[1]);
    CHECK(sq.advance(false));
    CHECK_EQ(sq.current_index(), 3);
    CHECK(sq.current()->title == L"T99");

    // remove_at in identity order.
    PlayQueue rq;
    rq.set_items(items, 2);
    rq.remove_at(0);
    CHECK_EQ(rq.size(), static_cast<size_t>(4));
    CHECK_EQ(rq.current_index(), 1);
    CHECK(rq.current()->title == L"T2");
    CHECK(rq.order() == std::vector<int>({0, 1, 2, 3}));
    rq.remove_at(1); // removes the current track
    CHECK_EQ(rq.size(), static_cast<size_t>(3));
    CHECK_EQ(rq.current_index(), 1);
    CHECK(rq.current()->title == L"T3");
    CHECK(rq.order() == std::vector<int>({0, 1, 2}));
    rq.remove_at(2); // removes the last track, current stays on the new last
    CHECK_EQ(rq.size(), static_cast<size_t>(2));
    CHECK_EQ(rq.current_index(), 1);
    CHECK(rq.current()->title == L"T3");
    CHECK(!rq.advance(false));
    CHECK(rq.previous());
    CHECK(rq.current()->title == L"T1");
    rq.remove_at(99);
    CHECK_EQ(rq.size(), static_cast<size_t>(2));
    rq.remove_at(0);
    CHECK_EQ(rq.current_index(), 0);
    CHECK(rq.current()->title == L"T3");
    rq.remove_at(0);
    CHECK(rq.empty());
    CHECK_EQ(rq.current_index(), -1);
    CHECK(rq.order().empty());
    CHECK(!rq.advance(true));
    CHECK(!rq.previous());

    // remove_at of the current track while shuffled continues with the next in play order.
    PlayQueue sr;
    sr.set_shuffle(true);
    sr.set_items(items, 2);
    const std::vector<int> order = sr.order();
    sr.remove_at(2);
    CHECK_EQ(sr.size(), static_cast<size_t>(4));
    CHECK(is_permutation(sr.order(), 4));
    const int expected_next = order[1] > 2 ? order[1] - 1 : order[1];
    CHECK_EQ(sr.current_index(), expected_next);
    CHECK_EQ(sr.order()[0], expected_next);
    std::vector<int> seen;
    seen.push_back(sr.current_index());
    while (sr.advance(false)) {
        seen.push_back(sr.current_index());
    }
    std::sort(seen.begin(), seen.end());
    CHECK(seen == std::vector<int>({0, 1, 2, 3}));

    // Removing a non-current item keeps the current track playing.
    PlayQueue nr;
    nr.set_shuffle(true);
    nr.set_items(items, 3);
    const int cur_before = nr.current_index();
    const int removed = cur_before == 0 ? 1 : 0;
    nr.remove_at(static_cast<size_t>(removed));
    CHECK_EQ(nr.size(), static_cast<size_t>(4));
    CHECK(nr.current()->title == L"T3");
    CHECK(is_permutation(nr.order(), 4));
    const int expected_cur = cur_before > removed ? cur_before - 1 : cur_before;
    CHECK_EQ(nr.current_index(), expected_cur);
    CHECK_EQ(nr.order()[0], expected_cur);

    // clear() resets items and position.
    nr.clear();
    CHECK(nr.empty());
    CHECK_EQ(nr.current_index(), -1);
    CHECK(nr.order().empty());
    CHECK(!nr.advance(false));
}

void test_queue_snapshot()
{
    auto snapshot = std::make_shared<const std::vector<Track>>(make_queue_items(7));
    const std::vector<uint32_t> indices = {5, 2, 6, 1};

    // Snapshot-backed queue with filtered/sorted indices.
    PlayQueue q;
    q.set_snapshot_items(snapshot, indices, 2); // row 2 -> source track T6
    CHECK_EQ(q.size(), static_cast<size_t>(4));
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current() != nullptr && q.current()->title == L"T6");
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3}));
    CHECK(q.track_at(0) != nullptr && q.track_at(0)->title == L"T5");
    CHECK(q.track_at(1) != nullptr && q.track_at(1)->title == L"T2");
    CHECK(q.track_at(3) != nullptr && q.track_at(3)->title == L"T1");
    CHECK(q.track_at(4) == nullptr);

    // Advance/previous/repeat across snapshot entries.
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.current()->title == L"T1");
    CHECK(!q.advance(false));
    CHECK_EQ(q.current_index(), 3);
    q.set_repeat(RepeatMode::All);
    CHECK(q.advance(true));
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.current()->title == L"T5");
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.current()->title == L"T1");
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T6");
    q.set_repeat(RepeatMode::Off);

    // Invalid indices are skipped and the current row maps to its track.
    PlayQueue filtered;
    filtered.set_snapshot_items(snapshot, {1, 99, 3}, 2);
    CHECK_EQ(filtered.size(), static_cast<size_t>(2));
    CHECK_EQ(filtered.current_index(), 1);
    CHECK(filtered.current() != nullptr && filtered.current()->title == L"T3");

    // Mixed queue: snapshot entries plus owned ad-hoc tracks.
    q.set_shuffle(false);
    q.set_current(2);
    const Track extra = make_queue_track(99);
    const uint64_t rev_before = q.revision();
    q.append(extra);
    CHECK(q.revision() > rev_before);
    CHECK_EQ(q.size(), static_cast<size_t>(5));
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3, 4}));
    CHECK(q.track_at(4) != nullptr && q.track_at(4)->title == L"T99");
    CHECK(q.current() != nullptr && q.current()->title == L"T6");

    q.insert_next(make_queue_track(98));
    CHECK_EQ(q.size(), static_cast<size_t>(6));
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3, 4, 5}));
    CHECK(q.track_at(3) != nullptr && q.track_at(3)->title == L"T98");
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.advance(false));
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.current()->title == L"T98");
    CHECK(q.previous());
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T6");

    // Removing the current owned item continues with the next playable row.
    q.advance(false); // current row 3 (owned T98)
    q.remove_at(3);
    CHECK_EQ(q.size(), static_cast<size_t>(5));
    CHECK_EQ(q.current_index(), 3);
    CHECK(q.current() != nullptr && q.current()->title == L"T1");
    CHECK(q.order() == std::vector<int>({0, 1, 2, 3, 4}));

    // Remove snapshot entries around the current row.
    q.remove_at(0); // removes T5, current shifts to row 2 (T1)
    CHECK_EQ(q.size(), static_cast<size_t>(4));
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T1");
    q.remove_at(2); // removes current T1, continues with owned T99
    CHECK_EQ(q.size(), static_cast<size_t>(3));
    CHECK_EQ(q.current_index(), 2);
    CHECK(q.current()->title == L"T99");
    q.remove_at(0); // removes T2, current shifts to row 1 (T99)
    CHECK_EQ(q.size(), static_cast<size_t>(2));
    CHECK_EQ(q.current_index(), 1);
    CHECK(q.current()->title == L"T99");
    q.remove_at(1); // removes last owned item, current becomes T6
    CHECK_EQ(q.size(), static_cast<size_t>(1));
    CHECK_EQ(q.current_index(), 0);
    CHECK(q.current() != nullptr && q.current()->title == L"T6");
    const std::vector<Track> flat = q.materialize();
    CHECK_EQ(flat.size(), static_cast<size_t>(1));
    CHECK(flat[0].title == L"T6");

    // Shuffle with snapshot + owned append, then remove the current snapshot row.
    PlayQueue sq;
    sq.set_shuffle(true);
    sq.set_snapshot_items(snapshot, {0, 1, 2, 3, 4}, 1);
    CHECK(is_permutation(sq.order(), 5));
    CHECK_EQ(sq.order()[0], 1);
    CHECK(sq.current() != nullptr && sq.current()->title == L"T1");
    const std::vector<int> order = sq.order();
    sq.append(make_queue_track(50));
    CHECK_EQ(sq.size(), static_cast<size_t>(6));
    CHECK(is_permutation(sq.order(), 6));
    CHECK_EQ(sq.order().back(), 5);
    CHECK_EQ(sq.order()[0], 1);
    sq.remove_at(1);
    CHECK_EQ(sq.size(), static_cast<size_t>(5));
    CHECK(is_permutation(sq.order(), 5));
    const int expected_next = order[1] > 1 ? order[1] - 1 : order[1];
    CHECK_EQ(sq.current_index(), expected_next);
    CHECK(sq.current() != nullptr);

    // set_current keeps items/order alive and rebuilds order around the row.
    PlayQueue jump;
    jump.set_snapshot_items(snapshot, {0, 1, 2, 3}, 0);
    jump.set_shuffle(true);
    jump.set_current(2);
    CHECK_EQ(jump.size(), static_cast<size_t>(4));
    CHECK_EQ(jump.current_index(), 2);
    CHECK_EQ(jump.order()[0], 2);
    CHECK(is_permutation(jump.order(), 4));
    CHECK(jump.current() != nullptr && jump.current()->title == L"T2");

    // Queue keeps its snapshot alive after the caller/library replaces it.
    auto old_snapshot = std::make_shared<const std::vector<Track>>(make_queue_items(3));
    PlayQueue life;
    life.set_snapshot_items(old_snapshot, {2, 0}, 0);
    const Track* pinned = life.current();
    CHECK(pinned != nullptr && pinned->title == L"T2");
    old_snapshot.reset();
    auto replacement = std::make_shared<const std::vector<Track>>(make_queue_items(5));
    CHECK(life.current() == pinned);
    CHECK(life.current()->title == L"T2");
    CHECK(life.track_at(1) != nullptr && life.track_at(1)->title == L"T0");
    life.set_snapshot_items(replacement, {4, 1}, 1);
    CHECK(life.current() != nullptr && life.current()->title == L"T1");

    // Owned fallback compaction on repeated removals keeps remaining rows valid.
    PlayQueue big;
    big.set_items(make_queue_items(120), 0);
    for (int i = 0; i < 117; ++i) {
        big.remove_at(0);
    }
    CHECK_EQ(big.size(), static_cast<size_t>(3));
    CHECK_EQ(big.current_index(), 0);
    CHECK(big.track_at(0) != nullptr && big.track_at(0)->title == L"T117");
    CHECK(big.track_at(1) != nullptr && big.track_at(1)->title == L"T118");
    CHECK(big.track_at(2) != nullptr && big.track_at(2)->title == L"T119");
    const std::vector<Track> remaining = big.materialize();
    CHECK_EQ(remaining.size(), static_cast<size_t>(3));
    CHECK(remaining[0].title == L"T117");
    CHECK(remaining[2].title == L"T119");
    big.append(make_queue_track(121));
    CHECK_EQ(big.size(), static_cast<size_t>(4));
    CHECK(big.track_at(3) != nullptr && big.track_at(3)->title == L"T121");
    big.clear();
    CHECK(big.empty());

    // Manual playlist move keeps the currently playing track.
    PlayQueue moved;
    moved.set_items(make_queue_items(5), 2);
    moved.move_item(0, 4);
    CHECK(moved.track_at(0) != nullptr && moved.track_at(0)->title == L"T1");
    CHECK(moved.track_at(4) != nullptr && moved.track_at(4)->title == L"T0");
    CHECK_EQ(moved.current_index(), 1);
    CHECK(moved.current() != nullptr && moved.current()->title == L"T2");
    moved.move_item(4, 0);
    CHECK(moved.track_at(0) != nullptr && moved.track_at(0)->title == L"T0");
    CHECK_EQ(moved.current_index(), 2);

    // Full reorder by permutation maps the current row and keeps snapshot data.
    auto snap = std::make_shared<const std::vector<Track>>(make_queue_items(4));
    PlayQueue reordered;
    reordered.set_snapshot_items(snap, {0, 1, 2, 3}, 1);
    CHECK(reordered.reorder({3, 1, 0, 2}));
    CHECK(reordered.track_at(0) != nullptr && reordered.track_at(0)->title == L"T3");
    CHECK(reordered.track_at(1) != nullptr && reordered.track_at(1)->title == L"T1");
    CHECK_EQ(reordered.current_index(), 1);
    CHECK(!reordered.reorder({0, 1, 1, 2}));
}

} // namespace core_tests
