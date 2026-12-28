#include "source_sidebar.h"

#include <algorithm>
#include <cmath>

#include "explorer.h"
#include "text_fold.h"
#include "util.h"

void SourceSidebar::set_dpi(int dpi)
{
    dpi_ = dpi > 0 ? dpi : 96;
    rebuild();
}

void SourceSidebar::set_font_scale(double scale)
{
    const double clamped = std::clamp(scale, 0.6, 1.4);
    if (std::abs(clamped - font_scale_) < 0.001)
        return;
    font_scale_ = clamped;
    rebuild();
}

void SourceSidebar::set_bounds(const RECT& bounds)
{
    if (bounds.left == bounds_.left && bounds.top == bounds_.top &&
        bounds.right == bounds_.right && bounds.bottom == bounds_.bottom)
        return;
    // Width-only change (splitter drag): row topology/heights are unchanged,
    // only rect.right and the tab strip move. Update in place instead of a
    // full rebuild per drag step.
    const bool width_only = bounds.top == bounds_.top && bounds.bottom == bounds_.bottom &&
                            bounds.left == bounds_.left && !rows_.empty();
    bounds_ = bounds;
    if (width_only) {
        auto S = [this](int v) { return MulDiv(v, dpi_, 96); };
        auto H = [this](int v) {
            return MulDiv(static_cast<int>(std::lround(v * font_scale_)), dpi_, 96);
        };
        const int row_right = bounds_.right - S(6);
        for (Row& row : rows_)
            row.rect.right = row_right;
        for (Row& row : visible_rows_)
            row.rect.right = row_right;
        rc_tabs_outer_ = { bounds_.left + S(4), bounds_.top + H(6), bounds_.right - S(4),
                           bounds_.top + H(6) + H(32) };
        const int tab_w =
            std::max(1, static_cast<int>((rc_tabs_outer_.right - rc_tabs_outer_.left - S(4)) / 3));
        int tab_x = rc_tabs_outer_.left + S(2);
        for (int i = 0; i < 3; ++i) {
            rc_tabs_[i] = { tab_x, rc_tabs_outer_.top + S(2), tab_x + tab_w,
                            rc_tabs_outer_.bottom - S(2) };
            tab_x += tab_w;
        }
        rc_tabs_[2].right = rc_tabs_outer_.right - S(2);
        rc_thumb_ = need_scrollbar_ ? scrollbar::thumb_rect(scrollbar_layout(), scrollbar_metrics())
                                    : RECT{};
        return;
    }
    rebuild();
}

void SourceSidebar::prune_folder_multi_to(const std::vector<std::wstring>& keep,
                                          bool allow_within)
{
    std::vector<std::wstring> next;
    for (const std::wstring& path : folder_multi_) {
        for (const std::wstring& kept : keep) {
            if (path_equals(path, kept) ||
                (allow_within && path_is_within_folder(path, kept))) {
                next.push_back(path);
                break;
            }
        }
    }
    folder_multi_ = std::move(next);
}

std::vector<std::wstring> SourceSidebar::folder_paths_in_order() const
{
    std::vector<std::wstring> out;
    for (const Row& row : rows_) {
        if (row.type == Row::RootRow && row.root < roots_.size())
            out.push_back(roots_[row.root].path);
        else if (row.type == Row::ChildRow && row.root < roots_.size() &&
                 row.child < roots_[row.root].children.size())
            out.push_back(roots_[row.root].children[row.child].path);
    }
    return out;
}

void SourceSidebar::set_roots(const std::vector<std::wstring>& roots)
{
    // Called often (queue/playback notifications); keep the tree and its
    // lazy-expanded children untouched when the root list is unchanged.
    bool same = roots.size() == roots_.size();
    if (same) {
        for (size_t i = 0; i < roots.size(); ++i) {
            if (!path_equals(roots_[i].path, roots[i])) {
                same = false;
                break;
            }
        }
    }
    if (same)
        return;

    std::vector<Root> next;
    next.reserve(roots.size());
    for (const std::wstring& path : roots) {
        Root fresh;
        fresh.path = path;
        fresh.name = path_display_name(path);
        for (const Root& old : roots_) {
            if (path_equals(old.path, path)) {
                fresh.expanded = old.expanded;
                fresh.loaded = old.loaded;
                fresh.children = old.children;
                break;
            }
        }
        next.push_back(std::move(fresh));
    }
    roots_ = std::move(next);
    // Drop batch-selected paths whose root no longer exists (they would
    // otherwise be counted by the folder menu but match no tracks).
    {
        std::vector<std::wstring> root_paths;
        root_paths.reserve(roots_.size());
        for (const Root& node : roots_)
            root_paths.push_back(node.path);
        prune_folder_multi_to(root_paths, true);
    }
    rebuild();
}

void SourceSidebar::set_playlists(const std::vector<std::wstring>& names,
                                  const std::vector<size_t>& counts,
                                  const std::vector<std::wstring>& art_paths, int liked_index)
{
    // Called from every sidebar sync; skip the rebuild when nothing changed.
    const bool liked_changed = liked_index != liked_playlist_index_;
    liked_playlist_index_ = liked_index;
    if (names.size() == playlists_.size() && !liked_changed) {
        bool same = true;
        for (size_t i = 0; i < names.size(); ++i) {
            const size_t count = i < counts.size() ? counts[i] : 0;
            const std::wstring art = i < art_paths.size() ? art_paths[i] : std::wstring();
            if (playlists_[i].name != names[i] || playlists_[i].count != count ||
                playlists_[i].art_path != art) {
                same = false;
                break;
            }
        }
        if (same)
            return;
    }
    playlist_multi_.clear();
    playlist_lists_changed_ |= 1;
    playlists_.clear();
    playlists_.reserve(names.size());
    for (size_t i = 0; i < names.size(); ++i) {
        PlaylistItem item;
        item.name = names[i];
        item.count = i < counts.size() ? counts[i] : 0;
        item.art_path = i < art_paths.size() ? art_paths[i] : std::wstring();
        playlists_.push_back(std::move(item));
    }
    rebuild();
}

std::vector<size_t> SourceSidebar::visible_playlist_indices(bool youtube) const
{
    std::vector<size_t> out;
    for (const Row& row : rows_) {
        if (youtube && row.type == Row::YouTubePlaylistRow)
            out.push_back(row.youtube);
        else if (!youtube && row.type == Row::PlaylistRow)
            out.push_back(row.playlist);
    }
    return out;
}

void SourceSidebar::set_radio_counts(size_t default_count, size_t user_count,
                                     const std::vector<std::wstring>& default_names,
                                     const std::vector<std::wstring>& default_formats,
                                     const std::vector<std::wstring>& group_names,
                                     const std::vector<size_t>& group_starts,
                                     const std::vector<size_t>& group_counts,
                                     int separator_after)
{
    // Called from every sidebar sync; skip the rebuild when nothing changed.
    if (default_count == radio_default_count_ && user_count == radio_user_count_ &&
        default_names == radio_default_names_ &&
        default_formats == radio_default_formats_ &&
        group_names == radio_group_names_ && group_starts == radio_group_starts_ &&
        group_counts == radio_group_counts_ && separator_after == radio_separator_after_)
        return;
    radio_default_count_ = default_count;
    radio_user_count_ = user_count;
    radio_default_names_ = default_names;
    radio_default_formats_ = default_formats;
    radio_group_names_ = group_names;
    radio_group_starts_ = group_starts;
    radio_group_counts_ = group_counts;
    radio_separator_after_ = separator_after;
    if (radio_group_expanded_.size() != group_names.size())
        radio_group_expanded_.assign(group_names.size(), 0);
    rebuild();
}

void SourceSidebar::toggle_radio_group(int group)
{
    if (group < 0 || static_cast<size_t>(group) >= radio_group_expanded_.size())
        return;
    const RowAnchor anchor = capture_anchor();
    radio_group_expanded_[static_cast<size_t>(group)] =
        !radio_group_expanded_[static_cast<size_t>(group)];
    rebuild();
    restore_anchor(anchor);
}

bool SourceSidebar::is_radio_group_expanded(int group) const
{
    return group >= 0 && static_cast<size_t>(group) < radio_group_expanded_.size() &&
           radio_group_expanded_[static_cast<size_t>(group)];
}

void SourceSidebar::set_tree_expanded(SidebarTree tree, bool expand)
{
    const RowAnchor anchor = capture_anchor();
    switch (tree) {
    case SidebarTree::Folders:
        folders_expanded_ = expand;
        if (expand) {
            for (size_t r = 0; r < roots_.size(); ++r) {
                if (!roots_[r].loaded)
                    load_children(r);
                roots_[r].expanded = true;
            }
        } else {
            for (Root& root : roots_)
                root.expanded = false;
        }
        break;
    case SidebarTree::Countries:
    case SidebarTree::Categories: {
        const int count = static_cast<int>(radio_group_names_.size());
        const int split = std::clamp(radio_separator_after_, 0, count);
        if (tree == SidebarTree::Countries)
            countries_expanded_ = expand;
        else
            categories_expanded_ = expand;
        const int begin = tree == SidebarTree::Countries ? 0 : split;
        const int end = tree == SidebarTree::Countries ? split : count;
        for (int g = begin; g < end; ++g) {
            if (static_cast<size_t>(g) < radio_group_expanded_.size())
                radio_group_expanded_[static_cast<size_t>(g)] = expand ? 1 : 0;
        }
        break;
    }
    case SidebarTree::Favs:
        favs_expanded_ = expand;
        favs_mtv_expanded_ = expand;
        favs_tatw_expanded_ = expand;
        favs_numetal_expanded_ = expand;
        favs_pop_expanded_ = expand;
        favs_dnb_expanded_ = expand;
        favs_liquid_expanded_ = expand;
        break;
    }
    rebuild();
    restore_anchor(anchor);
    if (!expand && tree == SidebarTree::Folders)
        prune_folder_multi_to(folder_paths_in_order(), false);
}

void SourceSidebar::expand_youtube_favs_group(int group)
{
    tab_ = SidebarTab::YouTube;
    favs_expanded_ = true;
    switch (group) {
    case 0: favs_mtv_expanded_ = true; break;
    case 1: favs_tatw_expanded_ = true; break;
    case 2: favs_numetal_expanded_ = true; break;
    case 3: favs_pop_expanded_ = true; break;
    case 4: favs_dnb_expanded_ = true; break;
    case 5: favs_liquid_expanded_ = true; break;
    default: break;
    }
    rebuild();
    ensure_visible();
}

void SourceSidebar::expand_radio_favs()
{
    tab_ = SidebarTab::Radio;
    countries_expanded_ = true;
    categories_expanded_ = true;
    rebuild();
}

void SourceSidebar::expand_radio_group(const std::wstring& name)
{
    tab_ = SidebarTab::Radio;
    countries_expanded_ = true;
    categories_expanded_ = true;
    int group = -1;
    for (size_t i = 0; i < radio_group_names_.size(); ++i) {
        if (radio_group_names_[i] == name)
            group = static_cast<int>(i);
    }
    if (group >= 0 && static_cast<size_t>(group) < radio_group_expanded_.size())
        radio_group_expanded_[static_cast<size_t>(group)] = 1;
    rebuild();
    if (group >= 0) {
        for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
            const Row& row = rows_[static_cast<size_t>(i)];
            if (row.type == Row::SectionRadioGroup && row.fav_group == group) {
                first_row_ = i;
                break;
            }
        }
        rebuild();
    }
}

void SourceSidebar::set_youtube_playlists(const std::vector<std::wstring>& names,
                                          const std::vector<size_t>& counts,
                                          const std::vector<std::wstring>& art_paths,
                                          int liked_index,
                                          const std::vector<int>& mtv_indices,
                                          const std::vector<int>& tatw_indices,
                                          const std::vector<int>& numetal_indices,
                                          const std::vector<int>& pop_indices,
                                          const std::vector<int>& dnb_indices,
                                          const std::vector<int>& liquid_indices,
                                          int hidden_index)
{
    const bool liked_changed = liked_index != liked_youtube_index_;
    liked_youtube_index_ = liked_index;
    auto to_valid = [&names](const std::vector<int>& src) {
        std::vector<size_t> out;
        for (const int idx : src) {
            if (idx >= 0 && static_cast<size_t>(idx) < names.size())
                out.push_back(static_cast<size_t>(idx));
        }
        return out;
    };
    std::vector<size_t> next_mtv = to_valid(mtv_indices);
    std::vector<size_t> next_tatw = to_valid(tatw_indices);
    std::vector<size_t> next_numetal = to_valid(numetal_indices);
    std::vector<size_t> next_pop = to_valid(pop_indices);
    std::vector<size_t> next_dnb = to_valid(dnb_indices);
    std::vector<size_t> next_liquid = to_valid(liquid_indices);
    const bool favs_changed = next_mtv != youtube_mtv_indices_ ||
                              next_tatw != youtube_tatw_indices_ ||
                              next_numetal != youtube_numetal_indices_ ||
                              next_pop != youtube_pop_indices_ ||
                              next_dnb != youtube_dnb_indices_ ||
                              next_liquid != youtube_liquid_indices_;
    const bool hidden_changed = hidden_index != youtube_hidden_index_;
    std::vector<PlaylistItem> next;
    const size_t n = std::min(names.size(), counts.size());
    next.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        PlaylistItem item;
        item.name = names[i];
        item.count = counts[i];
        item.art_path = i < art_paths.size() ? art_paths[i] : std::wstring();
        next.push_back(std::move(item));
    }
    bool same = next.size() == youtube_playlists_.size() && !liked_changed &&
                !favs_changed && !hidden_changed;
    if (same) {
        for (size_t i = 0; i < next.size(); ++i) {
            if (next[i].name != youtube_playlists_[i].name ||
                next[i].count != youtube_playlists_[i].count ||
                next[i].art_path != youtube_playlists_[i].art_path) {
                same = false;
                break;
            }
        }
    }
    if (same)
        return;
    youtube_multi_.clear();
    playlist_lists_changed_ |= 2;
    youtube_playlists_ = std::move(next);
    youtube_mtv_indices_ = std::move(next_mtv);
    youtube_tatw_indices_ = std::move(next_tatw);
    youtube_numetal_indices_ = std::move(next_numetal);
    youtube_pop_indices_ = std::move(next_pop);
    youtube_dnb_indices_ = std::move(next_dnb);
    youtube_liquid_indices_ = std::move(next_liquid);
    youtube_hidden_index_ = hidden_index;
    rebuild();
}

void SourceSidebar::set_recent_searches(std::vector<SidebarRecentEntry> youtube,
                                        std::vector<SidebarRecentEntry> radio)
{
    // Called from every sidebar sync; skip the rebuild when nothing changed.
    const auto same_entries = [](const std::vector<SidebarRecentEntry>& a,
                                 const std::vector<SidebarRecentEntry>& b) {
        if (a.size() != b.size())
            return false;
        for (size_t i = 0; i < a.size(); ++i) {
            if (a[i].source != b[i].source || a[i].index != b[i].index ||
                a[i].label != b[i].label)
                return false;
        }
        return true;
    };
    if (same_entries(youtube, recent_yt_searches_) &&
        same_entries(radio, recent_radio_searches_))
        return;
    recent_yt_searches_ = std::move(youtube);
    recent_radio_searches_ = std::move(radio);
    rebuild();
}

int SourceSidebar::tabs_total_height() const
{
    return MulDiv(static_cast<int>(std::lround(42.0 * font_scale_)), dpi_, 96);
}

int SourceSidebar::queue_origin_row() const
{
    if (!has_queue_origin_)
        return -1;
    const SidebarSelection& origin = queue_origin_;
    auto find_row = [&](auto&& pred) {
        for (int i = 0; i < static_cast<int>(visible_rows_.size()); ++i) {
            if (pred(visible_rows_[static_cast<size_t>(i)]))
                return i;
        }
        return -1;
    };
    switch (origin.kind) {
    case SidebarSelection::AllTracks:
        return find_row([](const Row& r) { return r.type == Row::AllTracks; });
    case SidebarSelection::Playlist: {
        const int direct = find_row([&](const Row& r) {
            return r.type == Row::PlaylistRow && r.playlist == origin.playlist;
        });
        return direct >= 0
                   ? direct
                   : find_row([](const Row& r) { return r.type == Row::SectionPlaylists; });
    }
    case SidebarSelection::Root:
    case SidebarSelection::Child: {
        if (origin.kind == SidebarSelection::Child) {
            const int child = find_row([&](const Row& r) {
                return r.type == Row::ChildRow && r.root == origin.root &&
                       r.child == origin.child;
            });
            if (child >= 0)
                return child;
        }
        const int root = find_row([&](const Row& r) {
            return r.type == Row::RootRow && r.root == origin.root;
        });
        return root >= 0
                   ? root
                   : find_row([](const Row& r) { return r.type == Row::SectionFolders; });
    }
    case SidebarSelection::SmartGroup:
    case SidebarSelection::SmartList:
        return find_row([&](const Row& r) {
            return r.type == Row::SmartListRow && r.smart_kind == origin.smart_kind;
        });
    case SidebarSelection::RadioUser: {
        const int direct =
            find_row([](const Row& r) { return r.type == Row::RadioUser; });
        return direct >= 0
                   ? direct
                   : find_row([](const Row& r) { return r.type == Row::SectionMyRadios; });
    }
    case SidebarSelection::RadioDefault: {
        const int direct = find_row([&](const Row& r) {
            return r.type == Row::RadioDefault && r.root == origin.root;
        });
        if (direct >= 0)
            return direct;
        int group = -1;
        for (size_t g = 0; g < radio_group_counts_.size(); ++g) {
            const size_t begin = g < radio_group_starts_.size() ? radio_group_starts_[g] : 0;
            if (origin.root >= begin && origin.root < begin + radio_group_counts_[g]) {
                group = static_cast<int>(g);
                break;
            }
        }
        if (group >= 0) {
            const int header = find_row([&](const Row& r) {
                return r.type == Row::SectionRadioGroup && r.fav_group == group;
            });
            if (header >= 0)
                return header;
            const int split =
                std::clamp(radio_separator_after_, 0,
                           static_cast<int>(radio_group_names_.size()));
            return find_row([&](const Row& r) {
                return r.type == (group < split ? Row::SectionCountries
                                                  : Row::SectionCategories);
            });
        }
        return -1;
    }
    case SidebarSelection::YouTubePlaylist: {
        const int direct = find_row([&](const Row& r) {
            return r.type == Row::YouTubePlaylistRow && r.youtube == origin.youtube;
        });
        if (direct >= 0)
            return direct;
        const std::vector<size_t>* fav_lists[6] = { &youtube_mtv_indices_,
                                                    &youtube_tatw_indices_,
                                                    &youtube_numetal_indices_,
                                                    &youtube_pop_indices_,
                                                    &youtube_dnb_indices_,
                                                    &youtube_liquid_indices_ };
        for (int g = 0; g < 6; ++g) {
            bool inside = false;
            for (const size_t fav : *fav_lists[g]) {
                if (fav == origin.youtube)
                    inside = true;
            }
            if (!inside)
                continue;
            const int group_header = find_row([&](const Row& r) {
                return r.type == Row::SectionFavsGroup && r.fav_group == g;
            });
            if (group_header >= 0)
                return group_header;
            return find_row([](const Row& r) { return r.type == Row::SectionFavs; });
        }
        return find_row([](const Row& r) { return r.type == Row::SectionYouTube; });
    }
    case SidebarSelection::LastSearch:
        return find_row([&](const Row& r) {
            return r.type == Row::LastSearchRow &&
                   recent_search_matches(r.last_source, r.last_index, origin.last_source,
                                         origin.last_index);
        });
    default:
        return -1;
    }
}

void SourceSidebar::toggle_section(SidebarSection section)
{
    const RowAnchor anchor = capture_anchor();
    switch (section) {
    case SidebarSection::Library:
        library_expanded_ = !library_expanded_;
        break;
    case SidebarSection::MyRadios:
        my_radios_expanded_ = !my_radios_expanded_;
        break;
    case SidebarSection::RecentRadio:
        recent_radio_expanded_ = !recent_radio_expanded_;
        break;
    case SidebarSection::RecentYouTube:
        recent_youtube_expanded_ = !recent_youtube_expanded_;
        break;
    case SidebarSection::MyYouTube:
        youtube_expanded_ = !youtube_expanded_;
        break;
    case SidebarSection::Countries:
        countries_expanded_ = !countries_expanded_;
        break;
    case SidebarSection::Categories:
        categories_expanded_ = !categories_expanded_;
        break;
    case SidebarSection::Favs:
        favs_expanded_ = !favs_expanded_;
        break;
    case SidebarSection::FavsMtv:
        favs_mtv_expanded_ = !favs_mtv_expanded_;
        break;
    case SidebarSection::FavsTatw:
        favs_tatw_expanded_ = !favs_tatw_expanded_;
        break;
    case SidebarSection::FavsNumetal:
        favs_numetal_expanded_ = !favs_numetal_expanded_;
        break;
    case SidebarSection::FavsPop:
        favs_pop_expanded_ = !favs_pop_expanded_;
        break;
    case SidebarSection::FavsDnb:
        favs_dnb_expanded_ = !favs_dnb_expanded_;
        break;
    case SidebarSection::FavsLiquid:
        favs_liquid_expanded_ = !favs_liquid_expanded_;
        break;
    case SidebarSection::Playlists:
        playlists_expanded_ = !playlists_expanded_;
        break;
    case SidebarSection::Folders:
        folders_expanded_ = !folders_expanded_;
        break;
    }
    rebuild();
    restore_anchor(anchor);
}

SourceSidebar::RowAnchor SourceSidebar::capture_anchor() const
{
    RowAnchor anchor;
    if (visible_rows_.empty())
        return anchor;
    const Row& row = visible_rows_.front();
    anchor.valid = true;
    anchor.type = static_cast<int>(row.type);
    anchor.root = row.root;
    anchor.child = row.child;
    anchor.playlist = row.playlist;
    anchor.youtube = row.youtube;
    anchor.smart_kind = static_cast<int>(row.smart_kind);
    anchor.smart_index = row.smart_index;
    anchor.fav_group = row.fav_group;
    return anchor;
}

void SourceSidebar::restore_anchor(const RowAnchor& anchor)
{
    if (!anchor.valid)
        return;
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        const Row& row = rows_[static_cast<size_t>(i)];
        if (static_cast<int>(row.type) != anchor.type)
            continue;
        bool match = false;
        switch (row.type) {
        case Row::RootRow:
            match = row.root == anchor.root;
            break;
        case Row::ChildRow:
            match = row.root == anchor.root && row.child == anchor.child;
            break;
        case Row::PlaylistRow:
            match = row.playlist == anchor.playlist;
            break;
        case Row::YouTubePlaylistRow:
            match = row.youtube == anchor.youtube;
            break;
        case Row::RadioDefault:
            // 102 station rows share the type; match the station index.
            match = row.root == anchor.root;
            break;
        case Row::SectionFavsGroup:
        case Row::SectionRadioGroup:
            match = row.fav_group == anchor.fav_group;
            break;
        case Row::SmartListRow:
            match = static_cast<int>(row.smart_kind) == anchor.smart_kind;
            break;
        default:
            match = true; // singleton rows (sections, All Tracks, radio groups)
            break;
        }
        if (match) {
            first_row_ = i;
            rebuild();
            return;
        }
    }
}

bool SourceSidebar::is_expanded(size_t root) const
{
    return root < roots_.size() && roots_[root].expanded;
}

void SourceSidebar::set_expanded(size_t root, bool expanded)
{
    if (root >= roots_.size())
        return;
    if (roots_[root].expanded == expanded)
        return;
    const RowAnchor anchor = capture_anchor();
    if (expanded && !roots_[root].loaded)
        load_children(root);
    roots_[root].expanded = expanded;
    rebuild();
    restore_anchor(anchor);
    if (!expanded)
        prune_folder_multi_to(folder_paths_in_order(), false);
}

void SourceSidebar::toggle_expanded(size_t root)
{
    if (root >= roots_.size())
        return;
    const RowAnchor anchor = capture_anchor();
    const bool collapsing = roots_[root].expanded;
    if (collapsing) {
        roots_[root].expanded = false;
    } else {
        if (!roots_[root].loaded)
            load_children(root);
        roots_[root].expanded = true;
    }
    rebuild();
    restore_anchor(anchor);
    if (collapsing)
        prune_folder_multi_to(folder_paths_in_order(), false);
}

void SourceSidebar::resort_children()
{
    bool changed = false;
    for (Root& node : roots_) {
        if (!node.loaded)
            continue;
        std::vector<Child> sorted = node.children;
        std::sort(sorted.begin(), sorted.end(), [](const Child& a, const Child& b) {
            const int cmp = text_name_compare(a.name, b.name);
            return cmp != 0 ? cmp < 0 : a.path < b.path;
        });
        if (sorted.size() != node.children.size()) {
            node.children = std::move(sorted);
            changed = true;
            continue;
        }
        for (size_t i = 0; i < sorted.size(); ++i) {
            if (!path_equals(sorted[i].path, node.children[i].path)) {
                changed = true;
                break;
            }
        }
        node.children = std::move(sorted);
    }
    if (changed)
        rebuild();
}

void SourceSidebar::load_children(size_t root)
{
    if (root >= roots_.size())
        return;
    Root& node = roots_[root];
    node.loaded = true;
    node.children.clear();
    const std::wstring pattern = join_path(node.path, L"*");
    WIN32_FIND_DATAW data{};
    HANDLE handle = FindFirstFileW(pattern.c_str(), &data);
    if (handle == INVALID_HANDLE_VALUE)
        return;
    do {
        const DWORD attrs = data.dwFileAttributes;
        if (!(attrs & FILE_ATTRIBUTE_DIRECTORY))
            continue;
        if (attrs & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        if (wcscmp(data.cFileName, L".") == 0 || wcscmp(data.cFileName, L"..") == 0)
            continue;
        Child child;
        child.name = data.cFileName;
        child.path = join_path(node.path, child.name);
        node.children.push_back(std::move(child));
    } while (FindNextFileW(handle, &data));
    FindClose(handle);

    std::sort(node.children.begin(), node.children.end(),
              [](const Child& a, const Child& b) {
                  const int cmp = text_name_compare(a.name, b.name);
                  return cmp != 0 ? cmp < 0 : a.path < b.path;
              });
}

void SourceSidebar::rebuild()
{
    const int keep_first_row = first_row_;
    rows_.clear();
    visible_rows_.clear();
    scroll_offset_ = 0;
    first_row_ = keep_first_row;
    max_first_row_ = 0;
    content_h_ = 0;
    need_scrollbar_ = false;
    rc_thumb_ = RECT{};
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    auto S = [this](int v) { return MulDiv(v, dpi_, 96); };
    auto H = [this](int v) {
        return MulDiv(static_cast<int>(std::lround(v * font_scale_)), dpi_, 96);
    };
    const bool narrow = false;
    const int row_left = bounds_.left + S(6);
    const int row_right = bounds_.right - S(6);
    const int tabs_h = tabs_total_height();
    rc_tabs_outer_ = { bounds_.left + S(4), bounds_.top + H(6), bounds_.right - S(4),
                       bounds_.top + H(6) + H(32) };
    const int tab_w =
        std::max(1, static_cast<int>((rc_tabs_outer_.right - rc_tabs_outer_.left - S(4)) / 3));
    int tab_x = rc_tabs_outer_.left + S(2);
    for (int i = 0; i < 3; ++i) {
        rc_tabs_[i] = { tab_x, rc_tabs_outer_.top + S(2), tab_x + tab_w,
                        rc_tabs_outer_.bottom - S(2) };
        tab_x += tab_w;
    }
    rc_tabs_[2].right = rc_tabs_outer_.right - S(2);
    const int rows_top = bounds_.top + tabs_h;
    int y = rows_top + H(8);

    auto push_section = [&](Row::Type type, int height) {
        if (narrow)
            return; // rail mode: no section header rows
        Row row;
        row.type = type;
        row.rect = { row_left, y, row_right, y + height };
        rows_.push_back(row);
        y += height;
    };
    const int RH = H(narrow ? 56 : 40); // uniform row height; larger cover rail in narrow mode
    if (tab_ == SidebarTab::Local) {
    // LIBRARY is a plain section (no chevron): All Tracks, Liked
    // Songs, then Artists/Albums/Genres rows opening their group
    // list in main.
    push_section(Row::SectionLibrary, RH);
    if (library_expanded_ || narrow) {
        Row row;
        row.type = Row::AllTracks;
        row.rect = { row_left, y, row_right, y + RH };
        rows_.push_back(row);
        y += RH;
        // Liked Songs lives in LIBRARY (not the PLAYLISTS group below).
        if (liked_playlist_index_ >= 0 &&
            static_cast<size_t>(liked_playlist_index_) < playlists_.size()) {
            Row liked;
            liked.type = Row::PlaylistRow;
            liked.playlist = static_cast<size_t>(liked_playlist_index_);
            liked.rect = { row_left, y, row_right, y + RH };
            rows_.push_back(liked);
            y += RH;
        }
        for (int slot = 0; slot < 3; ++slot) {
            Row smart;
            smart.type = Row::SmartListRow;
            smart.smart_kind = slot == 0   ? SmartGroupKind::Artist
                               : slot == 1 ? SmartGroupKind::Album
                                           : SmartGroupKind::Genre;
            smart.rect = { row_left, y, row_right, y + RH };
            rows_.push_back(smart);
            y += RH;
        }
    }

    y += H(16);
    push_section(Row::SectionPlaylists, RH);

    if (playlists_expanded_ || narrow) {
        size_t shown = 0;
        for (size_t p = 0; p < playlists_.size(); ++p) {
            if (static_cast<int>(p) == liked_playlist_index_)
                continue; // already shown in LIBRARY above
            Row row;
            row.type = Row::PlaylistRow;
            row.playlist = p;
            row.rect = { row_left, y, row_right, y + RH };
            rows_.push_back(row);
            y += RH;
            ++shown;
        }
        if (!narrow && shown == 0 && playlists_.empty()) {
            Row row;
            row.type = Row::PlaylistsEmpty;
            row.rect = { row_left, y, row_right, y + RH };
            rows_.push_back(row);
            y += RH;
        }
    }

    y += H(16);
    push_section(Row::SectionFolders, RH);

    if (folders_expanded_ || narrow) {
        for (size_t r = 0; r < roots_.size(); ++r) {
            Row row;
            row.type = Row::RootRow;
            row.root = r;
            row.rect = { row_left, y, row_right, y + RH };
            rows_.push_back(row);
            y += RH;
            if (!roots_[r].expanded)
                continue;
            for (size_t c = 0; c < roots_[r].children.size(); ++c) {
                Row child;
                child.type = Row::ChildRow;
                child.root = r;
                child.child = c;
                child.rect = { row_left, y, row_right, y + RH };
                rows_.push_back(child);
                y += RH;
            }
        }
    }

    } // SidebarTab::Local

    if (tab_ == SidebarTab::Radio) {
        // MY RADIOS (Liked Radios, the user's own list) + RECENT +
        // COUNTRIES / CATEGORIES catalog groups with station children.
        push_section(Row::SectionMyRadios, RH);
        if (my_radios_expanded_ || narrow) {
            Row user;
            user.type = Row::RadioUser;
            user.rect = { row_left, y, row_right, y + RH };
            rows_.push_back(user);
            y += RH;
        }
        if (!recent_radio_searches_.empty()) {
            y += H(16);
            if (!narrow) {
                Row header;
                header.type = Row::SectionRecent;
                header.last_source = 2;
                header.rect = { row_left, y, row_right, y + RH };
                rows_.push_back(header);
                y += RH;
            }
            if (recent_radio_expanded_) {
                for (const SidebarRecentEntry& entry : recent_radio_searches_) {
                    Row row;
                    row.type = Row::LastSearchRow;
                    row.last_source = entry.source;
                    row.last_index = entry.index;
                    row.label = entry.label;
                    row.rect = { row_left, y, row_right, y + RH };
                    rows_.push_back(row);
                    y += RH;
                }
            }
        }
        const int group_count = static_cast<int>(radio_group_names_.size());
        const int split = std::clamp(radio_separator_after_, 0, group_count);
        auto push_radio_groups = [&](int begin, int end) {
            for (int g = begin; g < end; ++g) {
                if (!narrow) {
                    Row header;
                    header.type = Row::SectionRadioGroup;
                    header.fav_group = g;
                    header.rect = { row_left, y, row_right, y + RH };
                    rows_.push_back(header);
                    y += RH;
                }
                const bool expanded =
                    narrow ||
                    (static_cast<size_t>(g) < radio_group_expanded_.size() &&
                     radio_group_expanded_[static_cast<size_t>(g)]);
                if (!expanded)
                    continue;
                const size_t flat_begin =
                    static_cast<size_t>(g) < radio_group_starts_.size()
                        ? radio_group_starts_[static_cast<size_t>(g)]
                        : 0;
                const size_t count =
                    static_cast<size_t>(g) < radio_group_counts_.size()
                        ? radio_group_counts_[static_cast<size_t>(g)]
                        : 0;
                for (size_t i = flat_begin; i < flat_begin + count &&
                                            i < radio_default_names_.size();
                     ++i) {
                    Row row;
                    row.type = Row::RadioDefault;
                    row.root = i;
                    row.rect = { row_left, y, row_right, y + RH };
                    rows_.push_back(row);
                    y += RH;
                }
            }
        };
        y += H(16);
        push_section(Row::SectionCountries, RH);
        if (countries_expanded_)
            push_radio_groups(0, split);
        y += H(16);
        push_section(Row::SectionCategories, RH);
        if (categories_expanded_)
            push_radio_groups(split, group_count);
        if (radio_group_names_.empty() && !radio_default_names_.empty()) {
            // Catalog not synced yet: flat station rows under CATEGORIES.
            for (size_t i = 0; i < radio_default_names_.size(); ++i) {
                Row row;
                row.type = Row::RadioDefault;
                row.root = i;
                row.rect = { row_left, y, row_right, y + RH };
                rows_.push_back(row);
                y += RH;
            }
        }
    }

    if (tab_ == SidebarTab::YouTube) {
        // MY YOUTUBE (Liked Songs + saved playlists) on top, then
        // RECENT (merged song/playlist searches), then the curated
        // LIGHTMUSIC YOUTUBE FAVS catalog.
        push_section(Row::SectionYouTube, RH);
        if (youtube_expanded_ || narrow) {
            // Liked Songs always sits at the top of the section.
            if (liked_youtube_index_ >= 0 &&
                static_cast<size_t>(liked_youtube_index_) < youtube_playlists_.size()) {
                Row liked;
                liked.type = Row::YouTubePlaylistRow;
                liked.youtube = static_cast<size_t>(liked_youtube_index_);
                liked.rect = { row_left, y, row_right, y + RH };
                rows_.push_back(liked);
                y += RH;
            }
            auto is_fav = [this](size_t i) {
                auto contains = [](const std::vector<size_t>& v, size_t needle) {
                    return std::find(v.begin(), v.end(), needle) != v.end();
                };
                return contains(youtube_mtv_indices_, i) ||
                       contains(youtube_tatw_indices_, i) ||
                       contains(youtube_numetal_indices_, i) ||
                       contains(youtube_pop_indices_, i) ||
                       contains(youtube_dnb_indices_, i) ||
                       contains(youtube_liquid_indices_, i);
            };
            for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
                if (static_cast<int>(i) == liked_youtube_index_ ||
                    static_cast<int>(i) == youtube_hidden_index_ || is_fav(i))
                    continue; // shown at the section top / Favs section / hidden
                Row row;
                row.type = Row::YouTubePlaylistRow;
                row.youtube = i;
                row.rect = { row_left, y, row_right, y + RH };
                rows_.push_back(row);
                y += RH;
            }
        }
        if (!recent_yt_searches_.empty()) {
            y += H(16);
            if (!narrow) {
                Row header;
                header.type = Row::SectionRecent;
                header.last_source = 3; // merged YouTube histories
                header.rect = { row_left, y, row_right, y + RH };
                rows_.push_back(header);
                y += RH;
            }
            if (recent_youtube_expanded_) {
                for (const SidebarRecentEntry& entry : recent_yt_searches_) {
                    Row row;
                    row.type = Row::LastSearchRow;
                    row.last_source = entry.source;
                    row.last_index = entry.index;
                    row.label = entry.label;
                    row.rect = { row_left, y, row_right, y + RH };
                    rows_.push_back(row);
                    y += RH;
                }
            }
        }
        {
            auto any_valid = [this](const std::vector<size_t>& indices) {
                for (const size_t fav : indices) {
                    if (fav < youtube_playlists_.size() &&
                        static_cast<int>(fav) != youtube_hidden_index_)
                        return true;
                }
                return false;
            };
            const bool has_mtv = any_valid(youtube_mtv_indices_);
            const bool has_tatw = any_valid(youtube_tatw_indices_);
            const bool has_numetal = any_valid(youtube_numetal_indices_);
            const bool has_pop = any_valid(youtube_pop_indices_);
            const bool has_dnb = any_valid(youtube_dnb_indices_);
            const bool has_liquid = any_valid(youtube_liquid_indices_);
            if (has_mtv || has_tatw || has_numetal || has_pop || has_dnb || has_liquid) {
                y += H(16);
                push_section(Row::SectionFavs, RH);
                if (favs_expanded_ || narrow) {
                    struct GroupDef {
                        const std::vector<size_t>* indices;
                        int id;
                        bool expanded;
                    };
                    const GroupDef groups[] = {
                        { &youtube_mtv_indices_, 0, favs_mtv_expanded_ },
                        { &youtube_tatw_indices_, 1, favs_tatw_expanded_ },
                        { &youtube_numetal_indices_, 2, favs_numetal_expanded_ },
                        { &youtube_pop_indices_, 3, favs_pop_expanded_ },
                        { &youtube_dnb_indices_, 4, favs_dnb_expanded_ },
                        { &youtube_liquid_indices_, 5, favs_liquid_expanded_ },
                    };
                    for (const GroupDef& group : groups) {
                        if (!any_valid(*group.indices))
                            continue;
                        if (!narrow) {
                            Row header;
                            header.type = Row::SectionFavsGroup;
                            header.fav_group = group.id;
                            header.rect = { row_left, y, row_right, y + RH };
                            rows_.push_back(header);
                            y += RH;
                        }
                        if (!group.expanded && !narrow)
                            continue;
                        for (const size_t fav : *group.indices) {
                            if (fav >= youtube_playlists_.size() ||
                                static_cast<int>(fav) == youtube_hidden_index_)
                                continue;
                            Row row;
                            row.type = Row::YouTubePlaylistRow;
                            row.indent = 1; // child of the chevron group row
                            row.youtube = fav;
                            row.rect = { row_left, y, row_right, y + RH };
                            rows_.push_back(row);
                            y += RH;
                        }
                    }
                }
            }
        }
    }

    const int view_h = std::max(1, static_cast<int>(bounds_.bottom - rows_top));
    content_h_ = (y - rows_top) + H(8);
    need_scrollbar_ = scrollbar::need_scrollbar(scrollbar_metrics());
    if (need_scrollbar_) {
        int suffix = S(8);
        int best = static_cast<int>(rows_.size()) - 1;
        for (int i = static_cast<int>(rows_.size()) - 1; i >= 0; --i) {
            const int h = rows_[i].rect.bottom - rows_[i].rect.top;
            if (suffix + h <= view_h) {
                best = i;
                suffix += h;
            } else {
                break;
            }
        }
        max_first_row_ = std::max(0, best);
    }
    first_row_ = std::clamp(first_row_, 0, max_first_row_);
    rc_thumb_ = need_scrollbar_ ? scrollbar::thumb_rect(scrollbar_layout(), scrollbar_metrics())
                                : RECT{};

    for (int i = 0; i < first_row_ && i < static_cast<int>(rows_.size()); ++i)
        scroll_offset_ += rows_[i].rect.bottom - rows_[i].rect.top;

    const int content_top = rows_top + H(2);
    const int content_bottom = bounds_.bottom;
    int cursor_y = content_top;
    for (int i = first_row_; i < static_cast<int>(rows_.size()); ++i) {
        Row row = rows_[i];
        const int h = row.rect.bottom - row.rect.top;
        if (cursor_y + h > content_bottom)
            break;
        row.rect.top = cursor_y;
        row.rect.bottom = cursor_y + h;
        visible_rows_.push_back(row);
        cursor_y += h;
    }

}
