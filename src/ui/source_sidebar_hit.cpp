#include "source_sidebar.h"
#include <algorithm>
#include <cmath>

int SourceSidebar::playlist_drop_index(int y, bool youtube) const {
    const int rows_top = static_cast<int>(bounds_.top) + tabs_total_height(); if (y < rows_top || y > bounds_.bottom) return -1; int insert = -1;
    for (const Row& row : visible_rows_) {
        if (row.type != (youtube ? Row::YouTubePlaylistRow : Row::PlaylistRow)) { continue; } const size_t idx = youtube ? row.youtube : row.playlist;
        if (y < (row.rect.top + row.rect.bottom) / 2) { return static_cast<int>(idx); } insert = static_cast<int>(idx) + 1;
    }
    return insert;
}

void SourceSidebar::scroll_rows(int delta) { if (rows_.empty()) return; const int next = std::clamp(first_row_ + delta, 0, max_first_row_);
    if (next == first_row_) { return; } first_row_ = next; rebuild();
}

scrollbar::Layout SourceSidebar::scrollbar_layout() const {
    // The painted thumb is only a few px wide; the grab strip is wider than the
    // track list gutter so hold-dragging is actually possible.
    RECT sb_bounds = bounds_; sb_bounds.top += tabs_total_height(); return scrollbar::make_layout(dpi_, sb_bounds, 16, 2);
}
scrollbar::Metrics SourceSidebar::scrollbar_metrics() const {
    return scrollbar::pixel_metrics(content_h_, std::max<int>(0, bounds_.bottom - bounds_.top - tabs_total_height()), first_row_, max_first_row_);
}
bool SourceSidebar::thumb_hit(POINT pt) const { return scrollbar::hit_test(scrollbar_layout(), scrollbar_metrics(), pt) == scrollbar::Hit::Thumb; }
bool SourceSidebar::scrollbar_track_hit(POINT pt) const { return scrollbar::hit_test(scrollbar_layout(), scrollbar_metrics(), pt) == scrollbar::Hit::Track; }
void SourceSidebar::scroll_from_thumb_top(int thumb_top) {
    const scrollbar::Layout layout = scrollbar_layout(); const scrollbar::Metrics metrics = scrollbar_metrics();
    if (!scrollbar::need_scrollbar(metrics) || max_first_row_ <= 0) { return; } first_row_ = scrollbar::scroll_from_thumb_top(layout, metrics, thumb_top); rebuild();
}

int SourceSidebar::selected_row_index() const { int child_root_fallback = -1, radio_header_fallback = -1;
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) { const Row& row = rows_[i];
        switch (selection_.kind) {
        case SidebarSelection::None: return -1;
        case SidebarSelection::AllTracks: if (row.type == Row::AllTracks) return i; break;
        case SidebarSelection::RadioDefault:
            // Exact station row only (returning the first station bounced ensure_visible
            // to the top on every click). The section header stands in when collapsed.
            if (radio_header_fallback < 0 && (row.type == Row::SectionCountries || row.type == Row::SectionCategories))
                radio_header_fallback = i;
            if (row.type == Row::RadioDefault && row.root == selection_.root) { return i; } break;
        case SidebarSelection::RadioUser: if (row.type == Row::RadioUser) return i; break;
        case SidebarSelection::RadioSearch: break; // search view without history entry
        case SidebarSelection::LastSearch:
            if (row.type == Row::LastSearchRow && recent_search_matches(row.last_source, row.last_index, selection_.last_source, selection_.last_index)) { return i; } break;
        case SidebarSelection::Root: if (row.type == Row::RootRow && row.root == selection_.root) return i; break;
        case SidebarSelection::Child:
            if (row.type == Row::ChildRow && row.root == selection_.root && row.child == selection_.child) return i;
            // Root precedes its children: only stand in when no exact row exists
            // (parent collapsed or child not loaded), else ensure_visible jumps up.
            if (row.type == Row::RootRow && row.root == selection_.root) { child_root_fallback = i; } break;
        case SidebarSelection::Playlist:
            if (row.type == Row::PlaylistRow && row.playlist == selection_.playlist) { return i; } break;
        case SidebarSelection::YouTubePlaylist:
            if (row.type == Row::YouTubePlaylistRow && row.youtube == selection_.youtube) { return i; } break;
        case SidebarSelection::YouTubeSearch: break; // search view without history entry
        case SidebarSelection::SmartGroup:
        case SidebarSelection::SmartList:
            if (row.type == Row::SmartListRow && row.smart_kind == selection_.smart_kind) { return i; } break;
        }
    }
    return child_root_fallback >= 0 ? child_root_fallback : radio_header_fallback;
}

void SourceSidebar::ensure_visible() { const int idx = selected_row_index(); if (idx < 0) return;
    if (idx < first_row_) { first_row_ = idx; rebuild(); return; }
    // Painted rows start at rows_top + H(2) (see rebuild), while rows_[i].rect stores
    // content coordinates from rows_top + H(8). Recompute using the painted content
    // top so a fully visible last row never triggers a spurious one-row scroll.
    auto H = [this](int v) { return MulDiv(static_cast<int>(std::lround(v * font_scale_)), dpi_, 96); };
    const int content_top = static_cast<int>(bounds_.top) + tabs_total_height() + H(2); for (int guard = 0; guard <= static_cast<int>(rows_.size()); ++guard) {
        rebuild(); if (idx >= static_cast<int>(rows_.size())) return; int actual_top = content_top;
        for (int i = first_row_; i < idx && i < static_cast<int>(rows_.size()); ++i)
            actual_top += rows_[i].rect.bottom - rows_[i].rect.top;
        if (actual_top + (rows_[idx].rect.bottom - rows_[idx].rect.top) <= bounds_.bottom && actual_top >= bounds_.top) return;
        if (first_row_ >= idx || first_row_ >= max_first_row_) { return; } ++first_row_;
    }
}

bool SourceSidebar::center_selected_row() { rebuild(); const int idx = selected_row_index();
    if (idx < 0 || idx >= static_cast<int>(rows_.size()) || bounds_.bottom <= bounds_.top) return false;
    const int rows_top = static_cast<int>(bounds_.top) + tabs_total_height();
    const int view_h = std::max(1, static_cast<int>(bounds_.bottom) - rows_top), pad_top = MulDiv(2, dpi_, 96); int center = 0; for (int i = 0; i <= idx; ++i) {
        const int h = rows_[i].rect.bottom - rows_[i].rect.top; center += (i == idx) ? h / 2 : h;
    }
    // Row center relative to rows_top: pad_top + center - scroll_offset(first).
    const int desired = std::max(0, pad_top + center - view_h / 2); int first = 0, acc = 0; for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        const int h = rows_[i].rect.bottom - rows_[i].rect.top;
        if (acc + h > desired) { first = i; break; }
        acc += h; first = i + 1;
    }
    first_row_ = std::clamp(first, 0, max_first_row_); rebuild();
    ensure_visible(); // guarantee full visibility (clamped edges, tall rows)
    return selected_row_index() >= 0;
}

SidebarHit SourceSidebar::hit_test(POINT pt) const { SidebarHit hit; if (!point_in(bounds_, pt)) return hit;
    const SidebarHit::Kind tab_kinds[3] = { SidebarHit::TabLocal, SidebarHit::TabRadio, SidebarHit::TabYouTube };
    for (int i = 0; i < 3; ++i)
        if (point_in(rc_tabs_[i], pt)) { hit.kind = tab_kinds[i]; hit.rect = rc_tabs_[i]; return hit; }
    auto S = [this](int v) { return MulDiv(v, dpi_, 96); };
    // 24px action button (+ / ×) vertically centered in the 40px row.
    auto action_rect = [&](const RECT& r) { const int mid = (r.top + r.bottom) / 2;
        return RECT{ r.right - S(28), mid - S(12), r.right - S(4), mid + S(12) };
    };
    auto header_hit = [&](const Row& row, SidebarHit::Kind kind, int chev_px) {
        if (!point_in(row.rect, pt)) { return false; } hit.kind = kind; hit.chevron = pt.x < row.rect.left + S(chev_px); hit.rect = row.rect; return true;
    };
    auto action_hit = [&](const Row& row, SidebarHit::Kind kind) { const RECT add = action_rect(row.rect); if (!point_in(add, pt)) return false;
        hit.kind = kind; hit.rect = add; return true;
    };
    auto row_hit = [&](const Row& row, SidebarHit::Kind kind) { if (!point_in(row.rect, pt)) return false; hit.kind = kind; hit.rect = row.rect;
        return true;
    };
    for (const Row& row : visible_rows_) {
        switch (row.type) {
        case Row::SectionFolders:
            if (action_hit(row, SidebarHit::AddFolder)) { return hit; } if (header_hit(row, SidebarHit::FoldersHeader, 26)) return hit; break;
        case Row::SectionPlaylists:
            if (action_hit(row, SidebarHit::PlaylistsAdd)) { return hit; } if (header_hit(row, SidebarHit::PlaylistsHeader, 26)) return hit; break;
        case Row::SectionLibrary: if (header_hit(row, SidebarHit::LibraryHeader, 26)) return hit; break;
        case Row::SectionMyRadios:
            if (action_hit(row, SidebarHit::RadioAdd)) { return hit; } if (header_hit(row, SidebarHit::MyRadiosHeader, 26)) return hit; break;
        case Row::SectionCountries: if (header_hit(row, SidebarHit::CountriesHeader, 26)) return hit; break;
        case Row::SectionCategories: if (header_hit(row, SidebarHit::CategoriesHeader, 26)) return hit; break;
        case Row::SectionFavs: if (header_hit(row, SidebarHit::FavsHeader, 26)) return hit; break;
        case Row::SectionFavsGroup:
        case Row::SectionRadioGroup:
            if (point_in(row.rect, pt)) { hit.kind = row.type == Row::SectionFavsGroup ? SidebarHit::FavsGroupHeader : SidebarHit::RadioGroupHeader;
                hit.fav_group = row.fav_group; hit.chevron = pt.x < row.rect.left + S(42); hit.rect = row.rect; return hit;
            }
            break;
        case Row::SectionYouTube:
            if (action_hit(row, SidebarHit::YouTubeAdd)) { return hit; } if (header_hit(row, SidebarHit::YouTubeHeader, 26)) return hit; break;
        case Row::SectionRecent:
            if (action_hit(row, SidebarHit::LastSearchClear)) { hit.last_source = row.last_source; return hit; }
            if (header_hit(row, SidebarHit::RecentHeader, 26)) { hit.last_source = row.last_source; return hit; }
            break;
        case Row::LastSearchRow:
            if (row_hit(row, SidebarHit::LastSearch)) { hit.last_source = row.last_source; hit.last_index = row.last_index; return hit; }
            break;
        case Row::YouTubePlaylistRow:
            if (row_hit(row, SidebarHit::YouTubePlaylist)) { hit.youtube = row.youtube; return hit; }
            break;
        case Row::PlaylistsEmpty: break;
        case Row::PlaylistRow:
            if (row_hit(row, SidebarHit::Playlist)) { hit.playlist = row.playlist; hit.on_name = pt.x >= row.rect.left + S(62) && pt.x < row.rect.right - S(66);
                return hit;
            }
            break;
        case Row::AllTracks: if (row_hit(row, SidebarHit::AllTracks)) return hit; break;
        case Row::RadioDefault: if (row_hit(row, SidebarHit::RadioDefault)) { hit.root = row.root; return hit; } break;
        case Row::RadioUser: if (row_hit(row, SidebarHit::RadioUser)) return hit; break;
        case Row::SmartListRow: if (row_hit(row, SidebarHit::SmartList)) { hit.smart_kind = row.smart_kind; return hit; } break;
        case Row::RootRow: if (header_hit(row, SidebarHit::Root, 42)) { hit.root = row.root; return hit; } break;
        case Row::ChildRow: if (row_hit(row, SidebarHit::Child)) { hit.root = row.root; hit.child = row.child; return hit; } break;
        default: break;
        }
    }
    return hit;
}
