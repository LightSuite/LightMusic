// Pure geometry tests for the queue panel "Recommended for you" reveal:
// 1-track and 40-track queues with the current row at the start, middle and
// end. Verifies the three scroll rules from the UX spec without a window.
#include "test_util.h"
#include "core/track.h"
#include "playlist_sidebar.h"
#include "text.h"
#include "ui_style.h"
#include <string>
#include <vector>
namespace {
Track make_queue_track(int index) {
    Track t; t.title = L"Track " + std::to_wstring(index); t.artist = L"Artist";
    t.path = L"C:\\fake\\track" + std::to_wstring(index) + L".mp3"; t.duration_sec = 180.0; return t;
}
class FakeQueueModel : public QueueRowModel {
public:
    explicit FakeQueueModel(int queue_n, int current, int rec_n = 20) {
        for (int i = 0; i < queue_n; ++i) queue_.push_back(make_queue_track(i));
        for (int i = 0; i < rec_n; ++i) {
            Track t = make_queue_track(100 + i); t.path = L"yt:" + std::to_wstring(100 + i); recommended_.push_back(t);
        }
        current_ = current;
    }
    size_t queue_size() const override { return queue_.size(); }
    const Track* queue_track(size_t index) const override { return index < queue_.size() ? &queue_[index] : nullptr; }
    int queue_current_index() const override { return current_; }
    size_t autoplay_size() const override { return recommended_.size(); }
    const Track* autoplay_track(size_t index) const override {
        return index < recommended_.size() ? &recommended_[index] : nullptr;
    }
    std::wstring autoplay_seed_title() const override { return L"Seed"; }
    bool autoplay_enabled() const override { return enabled_; }
    void set_enabled(bool on) { enabled_ = on; }
private:
    std::vector<Track> queue_; std::vector<Track> recommended_; int current_ = -1; bool enabled_ = true;
};
void configure(PlaylistSidebar& ps, bool full_mode) {
    ps.set_dpi(96); ps.set_fonts(make_ui_fonts(96, 100)); ps.set_full_mode(full_mode);
    ps.set_bounds(RECT{ 0, 0, full_mode ? 480 : 320, 340 }); // rows viewport ~300px
}
} // namespace
void run_playlist_scroll_tests() {
    const bool text_ok = text_init(); CHECK(text_ok);
    if (!text_ok) return;
    for (bool full : { false, true }) {
        auto run_case = [&](int queue_n, int current, int expected_scroll, bool check_cur, bool check_rec, bool reclick) {
            FakeQueueModel model(queue_n, current); PlaylistSidebar ps; configure(ps, full); ps.sync_rows(model, 1);
            ps.reveal_autoplay(model.queue_size(), model.queue_current_index()); CHECK_EQ(ps.scroll_row(), expected_scroll);
            if (check_cur) { const RECT cur = ps.queue_row_rect(current); CHECK(cur.bottom > cur.top); }
            if (check_rec) { const RECT rec = ps.autoplay_row_rect(0); CHECK(rec.bottom > rec.top); }
            if (reclick) {
                const int before = ps.scroll_row(); ps.reveal_autoplay(model.queue_size(), model.queue_current_index());
                CHECK_EQ(ps.scroll_row(), before);
            }
        };
        /* 1-track queue: current and the recommended row already fit. */ run_case(1, 0, 0, true, true, false);
        // 40-track queue, current at the start: current+recommended cannot
        // fit together -> scroll to the recommended header (after 40 rows).
        run_case(40, 0, 40, false, true, false);
        /* 40-track queue, current in the middle: same long-queue rule. */ run_case(40, 20, 40, false, true, false);
        // 40-track queue, current at the end: current + header + recommended row fit -> minimal scroll keeping current at the top; clicking
        // again when the recommended row is already visible must not scroll.
        run_case(40, 39, 39, true, true, true);
    }
    text_shutdown();
}
