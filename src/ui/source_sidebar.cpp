#include "source_sidebar.h"

#include <algorithm>
#include <cmath>

#include "explorer.h"
#include "format.h"
#include "text_fold.h"
#include "util.h"

namespace {

const wchar_t* smart_group_icon(SmartGroupKind kind)
{
    switch (kind) {
    case SmartGroupKind::Artist: return glyph::kArtist;
    case SmartGroupKind::Album: return glyph::kAlbum;
    case SmartGroupKind::Genre: return glyph::kGenre;
    }
    return glyph::kMusicNote;
}

} // namespace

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

void SourceSidebar::set_counts(size_t all_tracks)
{
    all_count_ = all_tracks;
}

void SourceSidebar::set_selection(const SidebarSelection& selection)
{
    selection_ = selection;
    if (selection_.kind == SidebarSelection::Child)
        selection_.root = std::min(selection_.root, roots_.empty() ? 0 : roots_.size() - 1);
}

void SourceSidebar::set_playlist_multi_selection(bool youtube,
                                                 const std::vector<size_t>& indices)
{
    std::vector<size_t> next;
    next.reserve(indices.size());
    const size_t limit = youtube ? youtube_playlists_.size() : playlists_.size();
    for (size_t index : indices) {
        if (index >= limit)
            continue;
        if (std::find(next.begin(), next.end(), index) == next.end())
            next.push_back(index);
    }
    std::sort(next.begin(), next.end());
    std::vector<size_t>& target = youtube ? youtube_multi_ : playlist_multi_;
    if (target == next)
        return;
    target = std::move(next);
}

const std::vector<size_t>& SourceSidebar::playlist_multi_selection(bool youtube) const
{
    return youtube ? youtube_multi_ : playlist_multi_;
}

int SourceSidebar::consume_playlist_lists_changed()
{
    const int changed = playlist_lists_changed_;
    playlist_lists_changed_ = 0;
    return changed;
}

bool SourceSidebar::is_playlist_multi_selected(bool youtube, size_t index) const
{
    const std::vector<size_t>& list = youtube ? youtube_multi_ : playlist_multi_;
    return std::binary_search(list.begin(), list.end(), index);
}

void SourceSidebar::set_folder_multi_selection(const std::vector<std::wstring>& paths)
{
    std::vector<std::wstring> next;
    next.reserve(paths.size());
    for (const std::wstring& path : paths) {
        if (path.empty())
            continue;
        bool seen = false;
        for (const std::wstring& kept : next) {
            if (path_equals(kept, path)) {
                seen = true;
                break;
            }
        }
        if (!seen)
            next.push_back(path);
    }
    if (next == folder_multi_)
        return;
    folder_multi_ = std::move(next);
}

const std::vector<std::wstring>& SourceSidebar::folder_multi_selection() const
{
    return folder_multi_;
}

bool SourceSidebar::is_folder_multi_selected(const std::wstring& path) const
{
    for (const std::wstring& kept : folder_multi_) {
        if (path_equals(kept, path))
            return true;
    }
    return false;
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

void SourceSidebar::set_artwork_ready_callback(std::function<void()> callback)
{
    artwork_.set_on_ready(std::move(callback));
}

void SourceSidebar::release_caches()
{
    artwork_.clear();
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
                                          int hidden_index, int home_index)
{
    const bool liked_changed = liked_index != liked_youtube_index_;
    liked_youtube_index_ = liked_index;
    const bool home_changed = home_index != home_youtube_index_;
    home_youtube_index_ = home_index;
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
                !home_changed && !favs_changed && !hidden_changed;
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

void SourceSidebar::set_tab(SidebarTab tab)
{
    if (tab_ == tab)
        return;
    tab_ = tab;
    playlist_multi_.clear();
    youtube_multi_.clear();
    folder_multi_.clear();
    first_row_ = 0;
    rebuild();
}

void SourceSidebar::set_queue_origin(const SidebarSelection& origin, bool active)
{
    queue_origin_ = origin;
    has_queue_origin_ = active;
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
            return r.type == Row::LastSearchRow && r.last_source == origin.last_source &&
                   r.last_index == origin.last_index;
        });
    default:
        return -1;
    }
}

bool SourceSidebar::set_playing_source(const SidebarSelection& playing)
{
    if (playing == playing_source_)
        return false;
    playing_source_ = playing;
    return true;
}

bool SourceSidebar::is_section_expanded(SidebarSection section) const
{
    switch (section) {
    case SidebarSection::Library: return library_expanded_;
    case SidebarSection::MyRadios: return my_radios_expanded_;
    case SidebarSection::RecentRadio: return recent_radio_expanded_;
    case SidebarSection::RecentYouTube: return recent_youtube_expanded_;
    case SidebarSection::MyYouTube: return youtube_expanded_;
    case SidebarSection::Countries: return countries_expanded_;
    case SidebarSection::Categories: return categories_expanded_;
    case SidebarSection::Favs: return favs_expanded_;
    case SidebarSection::FavsMtv: return favs_mtv_expanded_;
    case SidebarSection::FavsTatw: return favs_tatw_expanded_;
    case SidebarSection::FavsNumetal: return favs_numetal_expanded_;
    case SidebarSection::FavsPop: return favs_pop_expanded_;
    case SidebarSection::FavsDnb: return favs_dnb_expanded_;
    case SidebarSection::FavsLiquid: return favs_liquid_expanded_;
    case SidebarSection::Playlists: return playlists_expanded_;
    case SidebarSection::Folders: return folders_expanded_;
    }
    return false;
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
            // Home recommendations sit above Liked Songs at the section top.
            if (home_youtube_index_ >= 0 &&
                static_cast<size_t>(home_youtube_index_) < youtube_playlists_.size()) {
                Row home;
                home.type = Row::YouTubePlaylistRow;
                home.youtube = static_cast<size_t>(home_youtube_index_);
                home.rect = { row_left, y, row_right, y + RH };
                rows_.push_back(home);
                y += RH;
            }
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
                    static_cast<int>(i) == home_youtube_index_ ||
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

int SourceSidebar::playlist_drop_index(int y, bool youtube) const
{
    const int rows_top = static_cast<int>(bounds_.top) + tabs_total_height();
    if (y < rows_top || y > bounds_.bottom)
        return -1;
    int insert = -1;
    for (const Row& row : visible_rows_) {
        const bool match = youtube ? row.type == Row::YouTubePlaylistRow
                                   : row.type == Row::PlaylistRow;
        if (!match)
            continue;
        if (youtube && static_cast<int>(row.youtube) == home_youtube_index_)
            continue;
        const size_t idx = youtube ? row.youtube : row.playlist;
        const int mid = (row.rect.top + row.rect.bottom) / 2;
        if (y < mid)
            return static_cast<int>(idx);
        insert = static_cast<int>(idx) + 1;
    }
    return insert;
}

void SourceSidebar::set_playlist_drag(bool active, bool youtube, int from_index, int drop_index)
{
    playlist_drag_active_ = active;
    playlist_drag_youtube_ = youtube;
    playlist_drag_from_ = from_index;
    playlist_drag_drop_ = drop_index;
}

void SourceSidebar::scroll_rows(int delta)
{
    if (rows_.empty())
        return;
    const int next = std::clamp(first_row_ + delta, 0, max_first_row_);
    if (next == first_row_)
        return;
    first_row_ = next;
    rebuild();
}

scrollbar::Layout SourceSidebar::scrollbar_layout() const
{
    // The painted thumb is only a few px wide; the grab strip is wider than
    // the track list gutter so hold-dragging is actually possible.
    RECT sb_bounds = bounds_;
    sb_bounds.top += tabs_total_height();
    return scrollbar::make_layout(dpi_, sb_bounds, 16, scrollbar::kThumbInsetLogical);
}

scrollbar::Metrics SourceSidebar::scrollbar_metrics() const
{
    return scrollbar::pixel_metrics(
        content_h_,
        std::max<int>(0, bounds_.bottom - bounds_.top - tabs_total_height()),
        first_row_, max_first_row_);
}

RECT SourceSidebar::row_rect_for_hit(const SidebarHit& hit) const
{
    // visible_rows_ holds clipped screen coordinates (rows_ keeps unscrolled
    // content coordinates from rebuild), so only visible rows can be
    // repainted in place; callers fall back to a full sidebar invalidate when
    // the hit has no visible row.
    for (const Row& row : visible_rows_) {
        bool match = false;
        switch (hit.kind) {
        case SidebarHit::AllTracks:
            match = row.type == Row::AllTracks;
            break;
        case SidebarHit::Playlist:
            match = row.type == Row::PlaylistRow && row.playlist == hit.playlist;
            break;
        case SidebarHit::Root:
            match = row.type == Row::RootRow && row.root == hit.root;
            break;
        case SidebarHit::Child:
            match = row.type == Row::ChildRow && row.root == hit.root && row.child == hit.child;
            break;
        case SidebarHit::SmartList:
            match = row.type == Row::SmartListRow && row.smart_kind == hit.smart_kind &&
                    row.smart_index == hit.smart_index;
            break;
        case SidebarHit::RadioUser:
            match = row.type == Row::RadioUser;
            break;
        case SidebarHit::RadioDefault:
            match = row.type == Row::RadioDefault && row.root == hit.root;
            break;
        case SidebarHit::LastSearch:
            match = row.type == Row::LastSearchRow && row.last_source == hit.last_source &&
                    row.last_index == hit.last_index;
            break;
        case SidebarHit::YouTubePlaylist:
            match = row.type == Row::YouTubePlaylistRow && row.youtube == hit.youtube;
            break;
        case SidebarHit::FavsGroupHeader:
            match = row.type == Row::SectionFavsGroup && row.fav_group == hit.fav_group;
            break;
        case SidebarHit::RadioGroupHeader:
            match = row.type == Row::SectionRadioGroup && row.fav_group == hit.fav_group;
            break;
        case SidebarHit::LibraryHeader:
            match = row.type == Row::SectionLibrary;
            break;
        case SidebarHit::PlaylistsHeader:
            match = row.type == Row::SectionPlaylists;
            break;
        case SidebarHit::FoldersHeader:
            match = row.type == Row::SectionFolders;
            break;
        case SidebarHit::MyRadiosHeader:
            match = row.type == Row::SectionMyRadios;
            break;
        case SidebarHit::RecentHeader:
            match = row.type == Row::SectionRecent;
            break;
        case SidebarHit::CountriesHeader:
            match = row.type == Row::SectionCountries;
            break;
        case SidebarHit::CategoriesHeader:
            match = row.type == Row::SectionCategories;
            break;
        case SidebarHit::YouTubeHeader:
            match = row.type == Row::SectionYouTube;
            break;
        case SidebarHit::FavsHeader:
            match = row.type == Row::SectionFavs;
            break;
        default:
            return RECT{};
        }
        if (match)
            return row.rect;
    }
    return RECT{};
}

bool SourceSidebar::thumb_hit(POINT pt) const
{
    return scrollbar::hit_test(scrollbar_layout(), scrollbar_metrics(), pt) ==
           scrollbar::Hit::Thumb;
}

bool SourceSidebar::scrollbar_track_hit(POINT pt) const
{
    return scrollbar::hit_test(scrollbar_layout(), scrollbar_metrics(), pt) ==
           scrollbar::Hit::Track;
}

void SourceSidebar::scroll_from_thumb_top(int thumb_top)
{
    const scrollbar::Layout layout = scrollbar_layout();
    const scrollbar::Metrics metrics = scrollbar_metrics();
    if (!scrollbar::need_scrollbar(metrics) || max_first_row_ <= 0)
        return;
    first_row_ = scrollbar::scroll_from_thumb_top(layout, metrics, thumb_top);
    rebuild();
}

void SourceSidebar::set_scrollbar_active(bool hot, bool dragging)
{
    scrollbar_hot_ = hot;
    scrollbar_drag_ = dragging;
}

int SourceSidebar::selected_row_index() const
{
    int child_root_fallback = -1;
    int radio_header_fallback = -1;
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        const Row& row = rows_[i];
        switch (selection_.kind) {
        case SidebarSelection::None:
            return -1;
        case SidebarSelection::AllTracks:
            if (row.type == Row::AllTracks)
                return i;
            break;
        case SidebarSelection::RadioDefault:
            // Exact station row only: returning the first station made
            // ensure_visible() bounce the viewport to the top of the list
            // on every station click. The section header stands in when
            // the section is collapsed (no station rows exist).
            if (radio_header_fallback < 0 &&
                (row.type == Row::SectionCountries || row.type == Row::SectionCategories))
                radio_header_fallback = i;
            if (row.type == Row::RadioDefault && row.root == selection_.root)
                return i;
            break;
        case SidebarSelection::RadioUser:
            if (row.type == Row::RadioUser)
                return i;
            break;
        case SidebarSelection::RadioSearch:
            break; // search view without a history entry: no row stands in
        case SidebarSelection::LastSearch:
            if (row.type == Row::LastSearchRow && row.last_source == selection_.last_source &&
                row.last_index == selection_.last_index)
                return i;
            break;
        case SidebarSelection::Root:
            if (row.type == Row::RootRow && row.root == selection_.root)
                return i;
            break;
        case SidebarSelection::Child:
            if (row.type == Row::ChildRow && row.root == selection_.root &&
                row.child == selection_.child)
                return i;
            // The root row precedes its children, so it must NOT win over an
            // exact child match below it (that made ensure_visible() jump
            // the viewport to the expanded root on every child click).
            // Only stand in for the child when no exact row exists (parent
            // collapsed or child not loaded).
            if (row.type == Row::RootRow && row.root == selection_.root)
                child_root_fallback = i;
            break;
        case SidebarSelection::Playlist:
            if (row.type == Row::PlaylistRow && row.playlist == selection_.playlist)
                return i;
            break;
        case SidebarSelection::YouTubePlaylist:
            if (row.type == Row::YouTubePlaylistRow && row.youtube == selection_.youtube)
                return i;
            break;
        case SidebarSelection::YouTubeSearch:
            break; // search view without a history entry: no row stands in
        case SidebarSelection::SmartGroup:
        case SidebarSelection::SmartList:
            // The kind's LIBRARY entry row stands in for both the list
            // view and any group view of that kind.
            if (row.type == Row::SmartListRow && row.smart_kind == selection_.smart_kind)
                return i;
            break;
        }
    }
    if (child_root_fallback >= 0)
        return child_root_fallback;
    return radio_header_fallback;
}

void SourceSidebar::ensure_visible()
{
    const int idx = selected_row_index();
    if (idx < 0)
        return;
    if (idx < first_row_) {
        first_row_ = idx;
        rebuild();
        return;
    }
    // Painted rows start at rows_top + H(2) (see rebuild), while rows_[i].rect
    // stores content coordinates from rows_top + H(8). Recompute using the
    // painted content top so a fully visible last row never triggers a
    // spurious one-row scroll on click/play.
    auto H = [this](int v) {
        return MulDiv(static_cast<int>(std::lround(v * font_scale_)), dpi_, 96);
    };
    const int content_top = static_cast<int>(bounds_.top) + tabs_total_height() + H(2);
    for (int guard = 0; guard <= static_cast<int>(rows_.size()); ++guard) {
        rebuild();
        if (idx >= static_cast<int>(rows_.size()))
            return;
        int actual_top = content_top;
        for (int i = first_row_; i < idx && i < static_cast<int>(rows_.size()); ++i)
            actual_top += rows_[i].rect.bottom - rows_[i].rect.top;
        const int actual_bottom = actual_top + (rows_[idx].rect.bottom - rows_[idx].rect.top);
        if (actual_bottom <= bounds_.bottom && actual_top >= bounds_.top)
            return;
        if (first_row_ >= idx || first_row_ >= max_first_row_)
            return;
        ++first_row_;
    }
}

bool SourceSidebar::center_selected_row()
{
    rebuild();
    const int idx = selected_row_index();
    if (idx < 0 || idx >= static_cast<int>(rows_.size()) || bounds_.bottom <= bounds_.top)
        return false;
    const int rows_top = static_cast<int>(bounds_.top) + tabs_total_height();
    const int view_h = std::max(1, static_cast<int>(bounds_.bottom) - rows_top);
    const int pad_top = MulDiv(2, dpi_, 96); // same content_top offset as rebuild()
    int center = 0;
    for (int i = 0; i <= idx; ++i) {
        const int h = rows_[i].rect.bottom - rows_[i].rect.top;
        center += (i == idx) ? h / 2 : h;
    }
    // Row center relative to rows_top: pad_top + center - scroll_offset(first).
    const int desired = std::max(0, pad_top + center - view_h / 2);
    int first = 0;
    int acc = 0;
    for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
        const int h = rows_[i].rect.bottom - rows_[i].rect.top;
        if (acc + h > desired) {
            first = i;
            break;
        }
        acc += h;
        first = i + 1;
    }
    first_row_ = std::clamp(first, 0, max_first_row_);
    rebuild();
    ensure_visible(); // guarantee full visibility (clamped edges, tall rows)
    return selected_row_index() >= 0;
}

SidebarHit SourceSidebar::hit_test(POINT pt) const
{
    SidebarHit hit;
    if (!point_in(bounds_, pt))
        return hit;
    if (point_in(rc_tabs_[0], pt)) {
        hit.kind = SidebarHit::TabLocal;
        hit.rect = rc_tabs_[0];
        return hit;
    }
    if (point_in(rc_tabs_[1], pt)) {
        hit.kind = SidebarHit::TabRadio;
        hit.rect = rc_tabs_[1];
        return hit;
    }
    if (point_in(rc_tabs_[2], pt)) {
        hit.kind = SidebarHit::TabYouTube;
        hit.rect = rc_tabs_[2];
        return hit;
    }
    auto S = [this](int v) { return MulDiv(v, dpi_, 96); };
    // 24px action button (+ / ×) vertically centered in the 40px row.
    auto action_rect = [&](const RECT& r) {
        const int mid = (r.top + r.bottom) / 2;
        return RECT{ r.right - S(28), mid - S(12), r.right - S(4), mid + S(12) };
    };
    for (const Row& row : visible_rows_) {
        switch (row.type) {
        case Row::SectionFolders: {
            const RECT add = action_rect(row.rect);
            if (point_in(add, pt)) {
                hit.kind = SidebarHit::AddFolder;
                hit.rect = add;
                return hit;
            }
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::FoldersHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::SectionPlaylists: {
            const RECT add = action_rect(row.rect);
            if (point_in(add, pt)) {
                hit.kind = SidebarHit::PlaylistsAdd;
                hit.rect = add;
                return hit;
            }
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::PlaylistsHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::SectionLibrary:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::LibraryHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SectionMyRadios: {
            const RECT add = action_rect(row.rect);
            if (point_in(add, pt)) {
                hit.kind = SidebarHit::RadioAdd;
                hit.rect = add;
                return hit;
            }
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::MyRadiosHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::SectionCountries:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::CountriesHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SectionCategories:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::CategoriesHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SectionFavs: {
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::FavsHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::SectionFavsGroup: {
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::FavsGroupHeader;
                hit.fav_group = row.fav_group;
                hit.chevron = pt.x < row.rect.left + S(42);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::SectionRadioGroup: {
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::RadioGroupHeader;
                hit.fav_group = row.fav_group;
                hit.chevron = pt.x < row.rect.left + S(42);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::SectionYouTube: {
            const RECT add = action_rect(row.rect);
            if (point_in(add, pt)) {
                hit.kind = SidebarHit::YouTubeAdd;
                hit.rect = add;
                return hit;
            }
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::YouTubeHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::SectionRecent: {
            const RECT clear = action_rect(row.rect);
            if (point_in(clear, pt)) {
                hit.kind = SidebarHit::LastSearchClear;
                hit.last_source = row.last_source;
                hit.rect = clear;
                return hit;
            }
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::RecentHeader;
                hit.last_source = row.last_source;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::LastSearchRow:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::LastSearch;
                hit.last_source = row.last_source;
                hit.last_index = row.last_index;
                hit.rect = row.rect;
                return hit;
            }
            break;

        case Row::YouTubePlaylistRow:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::YouTubePlaylist;
                hit.youtube = row.youtube;
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::PlaylistsEmpty:
            break;
        case Row::PlaylistRow:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::Playlist;
                hit.playlist = row.playlist;
                hit.rect = row.rect;
                hit.on_name = pt.x >= row.rect.left + S(62) &&
                              pt.x < row.rect.right - S(66);
                return hit;
            }
            break;
        case Row::AllTracks:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::AllTracks;
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::RadioDefault:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::RadioDefault;
                hit.root = row.root;
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::RadioUser:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::RadioUser;
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SmartListRow:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::SmartList;
                hit.smart_kind = row.smart_kind;
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::RootRow:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::Root;
                hit.root = row.root;
                hit.chevron = pt.x < row.rect.left + S(42);
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::ChildRow:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::Child;
                hit.root = row.root;
                hit.child = row.child;
                hit.rect = row.rect;
                return hit;
            }
            break;
        default:
            break;
        }
    }
    return hit;
}

void SourceSidebar::paint(Canvas& canvas, const Theme& theme, const UiFonts& fonts,
                          const SidebarHit& hover) const
{
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    artwork_.begin_paint();
    artwork_.drain_results();
    auto S = [&canvas](int v) { return canvas.s(v); };
    // Narrow rail mode: large cover tiles only, no section labels/labels.
    const bool narrow = false;
    canvas.fill_rect(bounds_.left, bounds_.top, bounds_.right - 1, bounds_.bottom, theme.bg);
    canvas.fill_rect(bounds_.right - 1, bounds_.top, bounds_.right, bounds_.bottom, theme.border);

    // Local | Radio | YouTube source switch (fixed above the scrolling rows).
    if (rc_tabs_outer_.right > rc_tabs_outer_.left &&
        rc_tabs_outer_.bottom > rc_tabs_outer_.top) {
        // Segmented standard-button corners (UI §9 F6): 8px outer track and
        // 6px segment highlight, not a capsule/pill.
        canvas.boxed(rc_tabs_outer_.left, rc_tabs_outer_.top, rc_tabs_outer_.right,
                     rc_tabs_outer_.bottom, S(ui_metrics::kSegmentRadius), theme.control,
                     theme.border);
        struct TabSpec {
            const wchar_t* label;
            SidebarTab tab;
            SidebarHit::Kind hit;
        };
        static const TabSpec kTabs[3] = {
            { L"Local", SidebarTab::Local, SidebarHit::TabLocal },
            { L"Radio", SidebarTab::Radio, SidebarHit::TabRadio },
            { L"YouTube", SidebarTab::YouTube, SidebarHit::TabYouTube },
        };
        for (int i = 0; i < 3; ++i) {
            const RECT& sr = rc_tabs_[i];
            if (sr.right <= sr.left)
                continue;
            const bool active = tab_ == kTabs[i].tab;
            const bool hot = hover.kind == kTabs[i].hit;
            const int inner_r = S(ui_metrics::kSegmentInnerRadius);
            const wchar_t* tab_glyph = kTabs[i].tab == SidebarTab::Local  ? glyph::kMusicNote
                                       : kTabs[i].tab == SidebarTab::Radio ? glyph::kVolume
                                                                           : glyph::kPlay;
            if (active) {
                canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r, theme.accent);
                canvas.text(narrow ? fonts.icons_large : fonts.body_strong,
                            narrow ? tab_glyph : kTabs[i].label, sr, DT_CENTER, theme.on_accent);
            } else {
                if (hot)
                    canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r,
                                      style_hover_fill(theme));
                canvas.text(narrow ? fonts.icons_large : fonts.body_strong,
                            narrow ? tab_glyph : kTabs[i].label, sr, DT_CENTER,
                            hot ? theme.text : theme.text2);
            }
        }
    }

    const std::wstring all_text = format_number(all_count_);
    const std::wstring radio_default_text = format_number(radio_default_count_);
    const std::wstring radio_user_text = format_number(radio_user_count_);

    // One section-header style for every tab: optional chevron at +4,
    // uppercase label at +28, optional 24px action button at the right
    // edge, vertically centered in the 40px row. Marked headers (collapsed
    // parent of the playing source / queue origin) use the same accent
    // label + tinted background as marked rows (no icon marker, UI §2).
    auto paint_section = [&](const RECT& r, const wchar_t* label, bool hot, bool has_chevron,
                             bool expanded, const wchar_t* right_glyph, bool right_hot,
                             const UiFont& right_font, bool marked) {
        const int section_bg_right = need_scrollbar_ ? r.right - S(6) : r.right;
        if (marked)
            canvas.round_fill(r.left, r.top, section_bg_right, r.bottom,
                              S(ui_metrics::kRadiusHover), style_current_side(theme));
        else if (hot)
            canvas.round_fill(r.left, r.top, section_bg_right, r.bottom,
                              S(ui_metrics::kRadiusHover), style_hover_fill(theme));
        if (has_chevron) {
            RECT ch{ r.left + S(4), r.top, r.left + S(24), r.bottom };
            canvas.text(fonts.icons_small,
                        expanded ? glyph::kChevronDown : glyph::kChevronRight, ch, DT_CENTER,
                        marked ? theme.accent : (hot ? theme.text : theme.text2));
        }
        RECT tr{ r.left + S(28), r.top, r.right - S(32), r.bottom };
        canvas.text(fonts.section, label, tr, DT_LEFT,
                    marked ? theme.accent : (hot ? theme.text : theme.text2));
        if (right_glyph) {
            const int mid = (r.top + r.bottom) / 2;
            RECT btn{ r.right - S(28), mid - S(12), r.right - S(4), mid + S(12) };
            if (right_hot)
                canvas.round_fill(btn.left, btn.top, btn.right, btn.bottom,
                                  S(ui_metrics::kRadiusHover), style_hover_fill(theme));
            // The +/× glyph ink sits ~1px high in its em box: nudge the
            // glyph (not the button fill) down onto the header line.
            RECT glyph{ btn.left, btn.top + S(1), btn.right, btn.bottom + S(1) };
            canvas.text(right_font, right_glyph, glyph, DT_CENTER,
                        right_hot ? theme.text : theme.text2);
        }
    };

    // 32x32 tile slot for final rows: level-1 rows at +22, children of
    // a chevron row one 16px step further right (indent 1). Narrow rail mode
    // uses larger centered cover/icon tiles.
    auto tile_rect = [&](const RECT& r, int indent) {
        const int sz = narrow ? std::min(S(48), static_cast<int>(r.bottom - r.top) - S(6))
                              : std::min(S(32), static_cast<int>(r.bottom - r.top) - S(8));
        const int left = narrow ? r.left + ((r.right - r.left) - sz) / 2
                                : r.left + S(22) + S(indent * 16);
        const int top = (r.top + r.bottom) / 2 - sz / 2;
        return RECT{ left, top, left + sz, top + sz };
    };
    auto paint_tile_icon = [&](const RECT& gr, const wchar_t* icon, COLORREF color) {
        if (narrow) {
            canvas.round_fill(gr.left, gr.top, gr.right, gr.bottom, S(10),
                              style_chip_bg(theme));
            canvas.text(fonts.icons_play, icon, gr, DT_CENTER, color);
        } else {
            canvas.text(fonts.icons, icon, gr, DT_CENTER, color);
        }
    };

    // Playing-source / queue-origin marker (UI §2): accent label + subtle
    // accent-tinted row background + left accent rail, matching the main
    // track list current row. Selected rows use neutral gray (selected wins
    // the background; the label stays accent while playing). No icon marker:
    // leading covers/icons are untouched.
    const int origin_row = queue_origin_row();
    // Selection/hover fills stop 6 scaled px before the scrollbar
    // (mirrors the 6px left margin; the thumb starts at right-6).
    const int bg_inset = need_scrollbar_ ? S(6) : 0;
    auto paint_row_state = [&](const RECT& r, int bg_right, bool selected, bool hot, bool marked,
                               int rail_inset) {
        if (selected) {
            canvas.round_fill(r.left, r.top, bg_right, r.bottom,
                              S(ui_metrics::kRadiusHover), style_selected_side(theme));
        } else if (marked) {
            canvas.round_fill(r.left, r.top, bg_right, r.bottom,
                              S(ui_metrics::kRadiusHover), style_current_side(theme));
        } else if (hot) {
            canvas.round_fill(r.left, r.top, bg_right, r.bottom,
                              S(ui_metrics::kRadiusHover), style_hover_fill(theme));
        }
        if (marked) {
            canvas.round_fill(r.left + S(3), r.top + S(rail_inset), r.left + S(6),
                              r.bottom - S(rail_inset), S(1), theme.accent);
        }
    };
    for (int vis_i = 0; vis_i < static_cast<int>(visible_rows_.size()); ++vis_i) {
        const Row& row = visible_rows_[static_cast<size_t>(vis_i)];
        const RECT r = row.rect;
        const int bg_right = r.right - bg_inset;
        const bool origin_here = vis_i == origin_row;
        switch (row.type) {
        case Row::SectionLibrary:
            paint_section(r, L"LIBRARY", hover.kind == SidebarHit::LibraryHeader, true,
                          library_expanded_, nullptr, false, fonts.icons, origin_here);
            break;
        case Row::SectionMyRadios:
            paint_section(r, L"MY RADIOS",
                          hover.kind == SidebarHit::MyRadiosHeader ||
                              hover.kind == SidebarHit::RadioAdd,
                          true, my_radios_expanded_, glyph::kAdd,
                          hover.kind == SidebarHit::RadioAdd, fonts.icons, origin_here);
            break;
        case Row::SectionCountries:
            paint_section(r, L"COUNTRIES",
                          hover.kind == SidebarHit::CountriesHeader, true,
                          countries_expanded_, nullptr, false, fonts.icons, origin_here);
            break;
        case Row::SectionCategories:
            paint_section(r, L"CATEGORIES",
                          hover.kind == SidebarHit::CategoriesHeader, true,
                          categories_expanded_, nullptr, false, fonts.icons, origin_here);
            break;
        case Row::SectionRadioGroup: {
            const bool header_hot = hover.kind == SidebarHit::RadioGroupHeader &&
                                    hover.fav_group == row.fav_group;
            const bool expanded =
                row.fav_group >= 0 &&
                static_cast<size_t>(row.fav_group) < radio_group_expanded_.size() &&
                radio_group_expanded_[static_cast<size_t>(row.fav_group)];
            const bool marked = origin_here;
            if (marked)
                canvas.round_fill(r.left, r.top, bg_right, r.bottom,
                                  S(ui_metrics::kRadiusHover), style_current_side(theme));
            else if (header_hot)
                canvas.round_fill(r.left, r.top, bg_right, r.bottom,
                                  S(ui_metrics::kRadiusHover), style_hover_fill(theme));
            RECT ch{ r.left + S(20), r.top, r.left + S(40), r.bottom };
            canvas.text(fonts.icons_small,
                        expanded ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, marked ? theme.accent : (header_hot ? theme.text : theme.text2));
            RECT tr{ r.left + S(44), r.top, r.right - S(8), r.bottom };
            const wchar_t* group_name =
                row.fav_group >= 0 &&
                        static_cast<size_t>(row.fav_group) < radio_group_names_.size()
                    ? radio_group_names_[static_cast<size_t>(row.fav_group)].c_str()
                    : L"";
            canvas.text((header_hot || marked) ? fonts.body_strong : fonts.body, group_name,
                        tr, DT_LEFT,
                        marked ? theme.accent : (header_hot ? theme.text : theme.text2));
            break;
        }
        case Row::SectionFavsGroup: {
            const bool header_hot = hover.kind == SidebarHit::FavsGroupHeader &&
                                    hover.fav_group == row.fav_group;
            const bool expanded = row.fav_group == 0   ? favs_mtv_expanded_
                                : row.fav_group == 1   ? favs_tatw_expanded_
                                : row.fav_group == 2   ? favs_numetal_expanded_
                                : row.fav_group == 3   ? favs_pop_expanded_
                                : row.fav_group == 4   ? favs_dnb_expanded_
                                                       : favs_liquid_expanded_;
            const bool marked = origin_here;
            if (marked)
                canvas.round_fill(r.left, r.top, bg_right, r.bottom,
                                  S(ui_metrics::kRadiusHover), style_current_side(theme));
            else if (header_hot)
                canvas.round_fill(r.left, r.top, bg_right, r.bottom,
                                  S(ui_metrics::kRadiusHover), style_hover_fill(theme));
            RECT ch{ r.left + S(20), r.top, r.left + S(40), r.bottom };
            canvas.text(fonts.icons_small,
                        expanded ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, marked ? theme.accent : (header_hot ? theme.text : theme.text2));
            RECT tr{ r.left + S(44), r.top, r.right - S(8), r.bottom };
            canvas.text((header_hot || marked) ? fonts.body_strong : fonts.body,
                        row.fav_group == 0   ? L"MTV"
                        : row.fav_group == 1 ? L"TATW"
                        : row.fav_group == 2 ? L"NU METAL"
                        : row.fav_group == 3 ? L"POP"
                        : row.fav_group == 4 ? L"DRUM AND BASS"
                                             : L"LIQUID DRUM AND BASS",
                        tr, DT_LEFT,
                        marked ? theme.accent : (header_hot ? theme.text : theme.text2));
            break;
        }
        case Row::SectionFavs:
            paint_section(r, L"LIGHTMUSIC FAVS",
                          hover.kind == SidebarHit::FavsHeader, true, favs_expanded_,
                          nullptr, false, fonts.icons, origin_here);
            break;
        case Row::SectionRecent:
            paint_section(r, L"RECENT",
                          hover.kind == SidebarHit::RecentHeader &&
                              hover.last_source == row.last_source,
                          true,
                          row.last_source == 2 ? recent_radio_expanded_
                                               : recent_youtube_expanded_,
                          glyph::kCancel,
                          hover.kind == SidebarHit::LastSearchClear &&
                              hover.last_source == row.last_source,
                          fonts.icons_small, origin_here);
            break;
        case Row::LastSearchRow: {
            const bool selected = selection_.kind == SidebarSelection::LastSearch &&
                                  selection_.last_source == row.last_source &&
                                  selection_.last_index == row.last_index;
            const bool hot = hover.kind == SidebarHit::LastSearch &&
                             hover.last_source == row.last_source &&
                             hover.last_index == row.last_index;
            const bool playing =
                playing_source_.kind == SidebarSelection::LastSearch &&
                playing_source_.last_source == row.last_source &&
                playing_source_.last_index == row.last_index;
            const bool marked = playing || origin_here;
            paint_row_state(r, bg_right, selected, hot, marked, 6);
            const RECT gr = tile_rect(r, 0);
            const wchar_t* icon = row.last_source == 1 ? glyph::kQueue
                                  : row.last_source == 2 ? glyph::kSearch
                                                         : glyph::kMusicNote;
            paint_tile_icon(gr, icon,
                            marked ? theme.accent : (selected ? theme.text : theme.text2));
            if (!narrow) {
                RECT lr{ r.left + S(62), r.top, r.right - S(12), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body,
                            row.label, lr, DT_LEFT | DT_END_ELLIPSIS,
                            marked ? theme.accent : theme.text);
            }
            break;
        }
        case Row::RadioUser: {
            const bool selected = selection_.kind == SidebarSelection::RadioUser;
            const bool hot = hover.kind == SidebarHit::RadioUser;
            const bool playing = playing_source_.kind == SidebarSelection::RadioUser;
            const bool marked = playing || origin_here;
            paint_row_state(r, bg_right, selected, hot, marked, 6);
            const RECT gr = tile_rect(r, 0);
            paint_tile_icon(gr, glyph::kMusicNote,
                            marked ? theme.accent : (selected ? theme.text : theme.text2));
            if (!narrow) {
                RECT lr{ r.left + S(62), r.top, r.right - S(52), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body,
                            L"Liked Radios", lr, DT_LEFT | DT_END_ELLIPSIS,
                            marked ? theme.accent : theme.text);
                RECT cr{ r.right - S(56), r.top, r.right - S(30), r.bottom };
                canvas.text(fonts.small, radio_user_text, cr, DT_RIGHT, theme.text2);
            }
            break;
        }
        case Row::RadioDefault: {
            const bool selected = selection_.kind == SidebarSelection::RadioDefault &&
                                  selection_.root == row.root;
            const bool hot = hover.kind == SidebarHit::RadioDefault && hover.root == row.root;
            const bool playing = playing_source_.kind == SidebarSelection::RadioDefault &&
                                 playing_source_.root == row.root;
            const bool marked = playing || origin_here;
            paint_row_state(r, bg_right, selected, hot, marked, 6);
            const RECT gr = tile_rect(r, 1);
            paint_tile_icon(gr, glyph::kMusicNote,
                            marked ? theme.accent : (selected ? theme.text : theme.text2));
            if (!narrow) {
                RECT lr{ r.left + S(78), r.top, r.right - S(52), r.bottom };
                const wchar_t* station_name =
                    row.root < radio_default_names_.size()
                        ? radio_default_names_[row.root].c_str()
                        : L"LightMusic Radios";
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body,
                            station_name, lr, DT_LEFT | DT_END_ELLIPSIS,
                            marked ? theme.accent : theme.text);
                RECT cr{ r.right - S(56), r.top, r.right - S(30), r.bottom };
                const wchar_t* station_format =
                    row.root < radio_default_formats_.size()
                        ? radio_default_formats_[row.root].c_str()
                        : radio_default_text.c_str();
                canvas.text(fonts.small, station_format, cr, DT_RIGHT, theme.text2);
            }
            break;
        }
        case Row::SectionYouTube:
            paint_section(r, L"MY YOUTUBE", hover.kind == SidebarHit::YouTubeHeader, true,
                          youtube_expanded_, glyph::kAdd,
                          hover.kind == SidebarHit::YouTubeAdd, fonts.icons, origin_here);
            break;
        case Row::YouTubePlaylistRow: {
            if (row.youtube >= youtube_playlists_.size())
                break;
            const PlaylistItem& item = youtube_playlists_[row.youtube];
            // Same rule as MUSIC FOLDERS: while a batch selection exists,
            // tint ONLY its rows — painting single ∪ multi made the tinted
            // count disagree with the Delete/menu count (multi only).
            const bool selected =
                youtube_multi_.empty()
                    ? (selection_.kind == SidebarSelection::YouTubePlaylist &&
                       selection_.youtube == row.youtube)
                    : is_playlist_multi_selected(true, row.youtube);
            const bool hot = hover.kind == SidebarHit::YouTubePlaylist &&
                             hover.youtube == row.youtube;
            const bool playing = playing_source_.kind == SidebarSelection::YouTubePlaylist &&
                                 playing_source_.youtube == row.youtube;
            const bool marked = playing || origin_here;
            paint_row_state(r, bg_right, selected, hot, marked, 6);
            const int indent_extra = S(row.indent * 16);
            const RECT gr = tile_rect(r, row.indent);
            bool drew_art = false;
            if (!item.art_path.empty()) {
                const int avail =
                    static_cast<int>(std::min(gr.right - gr.left, (r.bottom - r.top) - S(4)));
                const int art_sz = std::min(narrow ? S(48) : S(32), avail);
                if (art_sz > 0) {
                    const int art_l = gr.left + ((gr.right - gr.left) - art_sz) / 2;
                    const int art_t = (r.top + r.bottom) / 2 - art_sz / 2;
                    const RECT ar{ art_l, art_t, art_l + art_sz, art_t + art_sz };
                    drew_art = artwork_.paint(canvas, theme, item.art_path, ar,
                                              narrow ? S(8) : 4);
                }
            }
            if (!drew_art)
                paint_tile_icon(gr,
                                static_cast<int>(row.youtube) == home_youtube_index_
                                    ? glyph::kHome
                                    : glyph::kQueue,
                                marked ? theme.accent : (selected ? theme.text : theme.text2));
            if (!narrow) {
                RECT lr{ r.left + S(62) + indent_extra, r.top, r.right - S(66), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body, item.name, lr,
                            DT_LEFT | DT_END_ELLIPSIS, marked ? theme.accent : theme.text);
                RECT cr{ r.right - S(62), r.top, r.right - S(30), r.bottom };
                canvas.text(fonts.small, format_number(item.count), cr, DT_RIGHT, theme.text2);
                if (static_cast<int>(row.youtube) != home_youtube_index_) {
                    const bool dragging = playlist_drag_active_ && playlist_drag_youtube_ &&
                                          playlist_drag_from_ == static_cast<int>(row.youtube);
                    const COLORREF grip_color =
                        dragging ? theme.accent
                                 : ((selected || hot || marked) ? theme.text : theme.text2);
                    const int gx = static_cast<int>(r.right) - S(19);
                    const int gy = static_cast<int>(r.top + r.bottom) / 2;
                    const int dot = std::max(1, S(1));
                    for (int col = 0; col < 2; ++col) {
                        for (int dy = -1; dy <= 1; ++dy)
                            canvas.fill_circle(gx + col * S(4), gy + dy * S(4), dot,
                                               grip_color);
                    }
                }
            }
            break;
        }
        case Row::SmartListRow: {
            // Artists/Albums/Genres entry into the main group list;
            // highlighted in both the list and a group view of its kind.
            const bool selected =
                (selection_.kind == SidebarSelection::SmartList ||
                 selection_.kind == SidebarSelection::SmartGroup) &&
                selection_.smart_kind == row.smart_kind;
            const bool hot = hover.kind == SidebarHit::SmartList &&
                             hover.smart_kind == row.smart_kind;
            const bool marked = origin_here;
            paint_row_state(r, bg_right, selected, hot, marked, 6);
            const RECT gr = tile_rect(r, 0);
            paint_tile_icon(gr, smart_group_icon(row.smart_kind),
                            marked ? theme.accent : (selected ? theme.text : theme.text2));
            const wchar_t* label = row.smart_kind == SmartGroupKind::Artist  ? L"Artists"
                                   : row.smart_kind == SmartGroupKind::Album ? L"Albums"
                                                                             : L"Genres";
            if (!narrow) {
                RECT lr{ r.left + S(62), r.top, r.right - S(12), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body, label, lr,
                            DT_LEFT | DT_END_ELLIPSIS, marked ? theme.accent : theme.text);
            }
            break;
        }
        case Row::SectionPlaylists:
            paint_section(r, L"PLAYLISTS", hover.kind == SidebarHit::PlaylistsHeader, true,
                          playlists_expanded_, glyph::kAdd,
                          hover.kind == SidebarHit::PlaylistsAdd, fonts.icons, origin_here);
            break;
        case Row::PlaylistsEmpty: {
            if (narrow)
                break;
            RECT tr{ r.left + S(22), r.top, r.right - S(10), r.bottom };
            canvas.text(fonts.small, L"No playlists yet", tr, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text2);
            break;
        }
        case Row::PlaylistRow: {
            if (row.playlist >= playlists_.size())
                break;
            const PlaylistItem& item = playlists_[row.playlist];
            const bool selected =
                playlist_multi_.empty()
                    ? (selection_.kind == SidebarSelection::Playlist &&
                       selection_.playlist == row.playlist)
                    : is_playlist_multi_selected(false, row.playlist);
            const bool hot =
                hover.kind == SidebarHit::Playlist && hover.playlist == row.playlist;
            const bool playing = playing_source_.kind == SidebarSelection::Playlist &&
                                 playing_source_.playlist == row.playlist;
            const bool marked = playing || origin_here;
            paint_row_state(r, bg_right, selected, hot, marked, 6);
            const RECT gr = tile_rect(r, 0);
            bool drew_art = false;
            if (!item.art_path.empty()) {
                const int avail =
                    static_cast<int>(std::min(gr.right - gr.left, (r.bottom - r.top) - S(4)));
                const int art_sz = std::min(narrow ? S(48) : S(32), avail);
                if (art_sz > 0) {
                    const int art_l = gr.left + ((gr.right - gr.left) - art_sz) / 2;
                    const int art_t = (r.top + r.bottom) / 2 - art_sz / 2;
                    const RECT ar{ art_l, art_t, art_l + art_sz, art_t + art_sz };
                    drew_art = artwork_.paint(canvas, theme, item.art_path, ar,
                                              narrow ? S(8) : 4);
                }
            }
            if (!drew_art)
                paint_tile_icon(gr, glyph::kQueue,
                                marked ? theme.accent : (selected ? theme.text : theme.text2));
            if (!narrow) {
                RECT lr{ r.left + S(62), r.top, r.right - S(66), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body, item.name, lr,
                            DT_LEFT | DT_END_ELLIPSIS, marked ? theme.accent : theme.text);
                RECT cr{ r.right - S(62), r.top, r.right - S(30), r.bottom };
                canvas.text(fonts.small, format_number(item.count), cr, DT_RIGHT, theme.text2);
                const bool dragging = playlist_drag_active_ && !playlist_drag_youtube_ &&
                                      playlist_drag_from_ == static_cast<int>(row.playlist);
                const COLORREF grip_color =
                    dragging ? theme.accent
                             : ((selected || hot || marked) ? theme.text : theme.text2);
                const int gx = static_cast<int>(r.right) - S(19);
                const int gy = static_cast<int>(r.top + r.bottom) / 2;
                const int dot = std::max(1, S(1));
                for (int col = 0; col < 2; ++col) {
                    for (int dy = -1; dy <= 1; ++dy)
                        canvas.fill_circle(gx + col * S(4), gy + dy * S(4), dot, grip_color);
                }
            }
            break;
        }
        case Row::SectionFolders:
            paint_section(r, L"MUSIC FOLDERS", hover.kind == SidebarHit::FoldersHeader, true,
                          folders_expanded_, glyph::kAdd,
                          hover.kind == SidebarHit::AddFolder, fonts.icons, origin_here);
            break;
        case Row::AllTracks: {
            const bool selected = selection_.kind == SidebarSelection::AllTracks;
            const bool hot = hover.kind == SidebarHit::AllTracks;
            const bool marked =
                origin_here || playing_source_.kind == SidebarSelection::AllTracks;
            paint_row_state(r, bg_right, selected, hot, marked, 6);
            const RECT gr = tile_rect(r, 0);
            paint_tile_icon(gr, glyph::kMusicNote,
                            marked ? theme.accent : (selected ? theme.text : theme.text2));
            if (!narrow) {
                RECT lr{ r.left + S(62), r.top, r.right - S(52), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body, L"All Tracks",
                            lr, DT_LEFT | DT_END_ELLIPSIS, marked ? theme.accent : theme.text);
                RECT cr{ r.right - S(56), r.top, r.right - S(30), r.bottom };
                canvas.text(fonts.small, all_text, cr, DT_RIGHT, theme.text2);
            }
            break;
        }
        case Row::RootRow:
        case Row::ChildRow: {
            const bool is_root = row.type == Row::RootRow;
            const bool root_expanded = is_root && row.root < roots_.size() && roots_[row.root].expanded;
            const std::wstring& row_path =
                is_root ? roots_[row.root].path
                        : roots_[row.root].children[row.child].path;
            // While a batch selection exists, tint ONLY its rows: painting
            // the single open-view folder on top made the tinted count
            // disagree with the context menu count ("Play N Folders").
            const bool single_selected =
                is_root ? ((selection_.kind == SidebarSelection::Root && selection_.root == row.root) ||
                           (selection_.kind == SidebarSelection::Child && selection_.root == row.root &&
                            !root_expanded))
                        : (selection_.kind == SidebarSelection::Child &&
                           selection_.root == row.root && selection_.child == row.child);
            const bool selected = folder_multi_.empty()
                                      ? single_selected
                                      : is_folder_multi_selected(row_path);
            const bool hot =
                is_root ? (hover.kind == SidebarHit::Root && hover.root == row.root)
                        : (hover.kind == SidebarHit::Child && hover.root == row.root &&
                           hover.child == row.child);
            const bool playing =
                is_root ? (playing_source_.kind == SidebarSelection::Root &&
                           playing_source_.root == row.root)
                        : (playing_source_.kind == SidebarSelection::Child &&
                           playing_source_.root == row.root &&
                           playing_source_.child == row.child);
            const bool marked = playing || origin_here;
            paint_row_state(r, bg_right, selected, hot, marked, 6);
            if (narrow) {
                const bool expanded = is_root && row.root < roots_.size() &&
                                      roots_[row.root].expanded;
                if (is_root) {
                    RECT chev{ r.left + S(20), r.top, r.left + S(40), r.bottom };
                    canvas.text(fonts.icons_small,
                                expanded ? glyph::kChevronDown : glyph::kChevronRight, chev,
                                DT_CENTER, marked ? theme.accent : theme.text2);
                }
                const RECT fg = tile_rect(r, 0);
                paint_tile_icon(fg, expanded ? glyph::kFolderOpen : glyph::kFolder,
                                marked ? theme.accent : (selected ? theme.text : theme.text2));
                break;
            }
            if (is_root) {
                const bool expanded = row.root < roots_.size() && roots_[row.root].expanded;
                RECT chev{ r.left + S(20), r.top, r.left + S(40), r.bottom };
                canvas.text(fonts.icons_small, expanded ? glyph::kChevronDown : glyph::kChevronRight,
                            chev, DT_CENTER, marked ? theme.accent : theme.text2);
                RECT fg{ r.left + S(48), (r.top + r.bottom) / 2 - S(16), r.left + S(80),
                         (r.top + r.bottom) / 2 + S(16) };
                canvas.text(fonts.icons, expanded ? glyph::kFolderOpen : glyph::kFolder, fg,
                            DT_CENTER, marked ? theme.accent : (selected ? theme.text : theme.text2));
                RECT lr{ r.left + S(88), r.top, r.right - S(10), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body,
                            roots_[row.root].name, lr, DT_LEFT | DT_END_ELLIPSIS,
                            marked ? theme.accent : theme.text);
            } else {
                RECT fg{ r.left + S(64), (r.top + r.bottom) / 2 - S(16), r.left + S(96),
                         (r.top + r.bottom) / 2 + S(16) };
                canvas.text(fonts.icons, glyph::kFolder, fg, DT_CENTER,
                            marked ? theme.accent : (selected ? theme.text : theme.text2));
                const std::wstring& name = roots_[row.root].children[row.child].name;
                RECT lr{ r.left + S(104), r.top, r.right - S(10), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body, name, lr,
                            DT_LEFT | DT_END_ELLIPSIS, marked ? theme.accent : theme.text);
            }
            break;
        }
        default:
            break;
        }
    }

    // Sidebar playlist drag-reorder insertion marker (independent of whether
    // the current tab happens to need a scrollbar, e.g. short YouTube lists).
    if (playlist_drag_active_ && playlist_drag_drop_ >= 0) {
        int line_y = -1;
        int first_top = -1;
        int last_bottom = -1;
        for (const Row& row : visible_rows_) {
            const bool match = playlist_drag_youtube_
                                   ? row.type == Row::YouTubePlaylistRow
                                   : row.type == Row::PlaylistRow;
            if (!match)
                continue;
            if (first_top < 0)
                first_top = static_cast<int>(row.rect.top);
            last_bottom = static_cast<int>(row.rect.bottom);
            const int idx = static_cast<int>(playlist_drag_youtube_ ? row.youtube
                                                                     : row.playlist);
            if (idx == playlist_drag_drop_) {
                line_y = static_cast<int>(row.rect.top);
                break;
            }
        }
        if (line_y < 0 && first_top >= 0)
            line_y = last_bottom;
        if (line_y >= 0) {
            const int left = static_cast<int>(bounds_.left) + S(10);
            const int right = static_cast<int>(bounds_.right) - S(10);
            if (right > left) {
                const int th = std::max(2, S(2));
                canvas.round_fill(left, line_y - th / 2, right, line_y - th / 2 + th, S(1),
                                  theme.accent);
            }
        }
    }

    if (need_scrollbar_) {
        scrollbar::paint(canvas, theme, scrollbar_layout(), scrollbar_metrics(), scrollbar_hot_,
                         scrollbar_drag_);
    }
}
