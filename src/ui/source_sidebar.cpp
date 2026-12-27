#include "source_sidebar.h"

#include <algorithm>
#include <cmath>

#include "explorer.h"
#include "format.h"
#include "text_fold.h"
#include "util.h"

namespace {

const wchar_t* smart_section_label(SmartGroupKind kind)
{
    switch (kind) {
    case SmartGroupKind::Artist: return L"ARTISTS";
    case SmartGroupKind::Album: return L"ALBUMS";
    case SmartGroupKind::Genre: return L"GENRES";
    }
    return L"";
}

const wchar_t* smart_empty_label(SmartGroupKind kind)
{
    switch (kind) {
    case SmartGroupKind::Artist: return L"No artists";
    case SmartGroupKind::Album: return L"No albums";
    case SmartGroupKind::Genre: return L"No genres";
    }
    return L"";
}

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

int SourceSidebar::smart_slot(SmartGroupKind kind)
{
    switch (kind) {
    case SmartGroupKind::Artist: return 0;
    case SmartGroupKind::Album: return 1;
    case SmartGroupKind::Genre: return 2;
    }
    return 0;
}

SmartGroupKind SourceSidebar::smart_slot_kind(int slot)
{
    if (slot == 1)
        return SmartGroupKind::Album;
    if (slot == 2)
        return SmartGroupKind::Genre;
    return SmartGroupKind::Artist;
}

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
                           bounds_.top + H(6) + H(26) };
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

void SourceSidebar::set_smart_groups(const std::vector<SmartGroup>& artists,
                                     const std::vector<SmartGroup>& albums,
                                     const std::vector<SmartGroup>& genres)
{
    // Called from every sidebar sync; skip the rebuild when nothing changed.
    const std::vector<SmartGroup>* lists[3] = { &artists, &albums, &genres };
    bool same = true;
    for (int slot = 0; slot < 3 && same; ++slot) {
        const std::vector<SmartGroup>& src = *lists[slot];
        if (src.size() != smart_items_[slot].size()) {
            same = false;
            break;
        }
        for (size_t i = 0; i < src.size(); ++i) {
            const SmartItem& item = smart_items_[slot][i];
            if (item.name != src[i].name || item.artist != src[i].artist ||
                item.count != src[i].track_count) {
                same = false;
                break;
            }
        }
    }
    if (same)
        return;
    for (int slot = 0; slot < 3; ++slot) {
        smart_items_[slot].clear();
        smart_items_[slot].reserve(lists[slot]->size());
        for (const SmartGroup& group : *lists[slot]) {
            SmartItem item;
            item.name = group.name;
            item.artist = group.artist;
            item.count = group.track_count;
            smart_items_[slot].push_back(std::move(item));
        }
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

bool SourceSidebar::any_section_expanded() const
{
    switch (tab_) {
    case SidebarTab::Local:
        if (library_expanded_ || smart_views_expanded_ || playlists_expanded_ ||
            folders_expanded_)
            return true;
        for (const bool slot : smart_expanded_) {
            if (slot)
                return true;
        }
        return false;
    case SidebarTab::Radio:
        if (radio_mother_expanded_ || radio_favs_expanded_)
            return true;
        for (const char group : radio_group_expanded_) {
            if (group)
                return true;
        }
        return false;
    case SidebarTab::YouTube:
        if (youtube_mother_expanded_ || favs_expanded_ || youtube_expanded_)
            return true;
        return favs_mtv_expanded_ || favs_tatw_expanded_ || favs_numetal_expanded_ ||
               favs_pop_expanded_ || favs_dnb_expanded_ || favs_liquid_expanded_;
    }
    return false;
}

void SourceSidebar::toggle_all_sections()
{
    const RowAnchor anchor = capture_anchor();
    const bool expand = !any_section_expanded();
    switch (tab_) {
    case SidebarTab::Local:
        library_expanded_ = expand;
        smart_views_expanded_ = expand;
        for (bool& slot : smart_expanded_)
            slot = expand;
        playlists_expanded_ = expand;
        folders_expanded_ = expand;
        if (!expand) {
            // Collapsing all also folds the folder roots; expanding all
            // leaves roots untouched (no mass child loading).
            for (Root& root : roots_)
                root.expanded = false;
            prune_folder_multi_to(folder_paths_in_order(), false);
        }
        break;
    case SidebarTab::Radio:
        radio_mother_expanded_ = expand;
        radio_favs_expanded_ = expand;
        for (char& group : radio_group_expanded_)
            group = expand ? 1 : 0;
        break;
    case SidebarTab::YouTube:
        youtube_mother_expanded_ = expand;
        favs_expanded_ = expand;
        youtube_expanded_ = expand;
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
    radio_favs_expanded_ = true;
    rebuild();
}

void SourceSidebar::expand_radio_group(const std::wstring& name)
{
    tab_ = SidebarTab::Radio;
    radio_favs_expanded_ = true;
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

void SourceSidebar::set_last_searches(const std::vector<std::wstring>& youtube_songs,
                                      const std::vector<std::wstring>& youtube_playlists,
                                      const std::vector<std::wstring>& radio)
{
    // Called from every sidebar sync; skip the rebuild when nothing changed.
    if (youtube_songs == last_yt_song_searches_ &&
        youtube_playlists == last_yt_playlist_searches_ && radio == last_radio_searches_)
        return;
    last_yt_song_searches_ = youtube_songs;
    last_yt_playlist_searches_ = youtube_playlists;
    last_radio_searches_ = radio;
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

bool SourceSidebar::set_playing_source(const SidebarSelection& playing)
{
    const bool same = playing.kind == playing_source_.kind && playing.root == playing_source_.root &&
                      playing.child == playing_source_.child &&
                      playing.playlist == playing_source_.playlist &&
                      playing.youtube == playing_source_.youtube &&
                      playing.smart_kind == playing_source_.smart_kind;
    if (same)
        return false;
    playing_source_ = playing;
    return true;
}

bool SourceSidebar::is_section_expanded(SidebarSection section) const
{
    switch (section) {
    case SidebarSection::Library: return library_expanded_;
    case SidebarSection::Radio: return radio_favs_expanded_;
    case SidebarSection::YouTube: return youtube_expanded_;
    case SidebarSection::Favs: return favs_expanded_;
    case SidebarSection::FavsMtv: return favs_mtv_expanded_;
    case SidebarSection::FavsTatw: return favs_tatw_expanded_;
    case SidebarSection::FavsNumetal: return favs_numetal_expanded_;
    case SidebarSection::FavsPop: return favs_pop_expanded_;
    case SidebarSection::FavsDnb: return favs_dnb_expanded_;
    case SidebarSection::FavsLiquid: return favs_liquid_expanded_;
    case SidebarSection::RadioMother: return radio_mother_expanded_;
    case SidebarSection::YouTubeMother: return youtube_mother_expanded_;
    case SidebarSection::Artists: return smart_expanded_[0];
    case SidebarSection::Albums: return smart_expanded_[1];
    case SidebarSection::Genres: return smart_expanded_[2];
    case SidebarSection::Playlists: return playlists_expanded_;
    case SidebarSection::Folders: return folders_expanded_;
    case SidebarSection::SmartViews: return smart_views_expanded_;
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
    case SidebarSection::Radio:
        radio_favs_expanded_ = !radio_favs_expanded_;
        break;
    case SidebarSection::YouTube:
        youtube_expanded_ = !youtube_expanded_;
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
    case SidebarSection::RadioMother:
        radio_mother_expanded_ = !radio_mother_expanded_;
        break;
    case SidebarSection::YouTubeMother:
        youtube_mother_expanded_ = !youtube_mother_expanded_;
        break;
    case SidebarSection::Artists:
        smart_expanded_[0] = !smart_expanded_[0];
        break;
    case SidebarSection::Albums:
        smart_expanded_[1] = !smart_expanded_[1];
        break;
    case SidebarSection::Genres:
        smart_expanded_[2] = !smart_expanded_[2];
        break;
    case SidebarSection::Playlists:
        playlists_expanded_ = !playlists_expanded_;
        break;
    case SidebarSection::Folders:
        folders_expanded_ = !folders_expanded_;
        break;
    case SidebarSection::SmartViews:
        smart_views_expanded_ = !smart_views_expanded_;
        break;
    }
    rebuild();
    restore_anchor(anchor);
}

bool SourceSidebar::is_smart_expanded(SmartGroupKind kind) const
{
    return smart_expanded_[smart_slot(kind)];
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
        case Row::SmartGroupRow:
            match = static_cast<int>(row.smart_kind) == anchor.smart_kind &&
                    row.smart_index == anchor.smart_index;
            break;
        case Row::SectionSmart:
        case Row::SmartEmpty:
            // Three of each (one per slot) — the singleton default below
            // restored the viewport to the FIRST smart section instead.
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

void SourceSidebar::toggle_smart_expanded(SmartGroupKind kind)
{
    const RowAnchor anchor = capture_anchor();
    const int slot = smart_slot(kind);
    smart_expanded_[slot] = !smart_expanded_[slot];
    rebuild();
    restore_anchor(anchor);
}

void SourceSidebar::set_smart_expanded(SmartGroupKind kind, bool expanded)
{
    const int slot = smart_slot(kind);
    if (smart_expanded_[slot] == expanded)
        return;
    const RowAnchor anchor = capture_anchor();
    smart_expanded_[slot] = expanded;
    rebuild();
    restore_anchor(anchor);
}

size_t SourceSidebar::smart_group_count(SmartGroupKind kind) const
{
    return smart_items_[smart_slot(kind)].size();
}

const std::wstring& SourceSidebar::smart_group_name(SmartGroupKind kind, size_t index) const
{
    static const std::wstring empty;
    const std::vector<SmartItem>& items = smart_items_[smart_slot(kind)];
    return index < items.size() ? items[index].name : empty;
}

const std::wstring& SourceSidebar::smart_group_artist(SmartGroupKind kind, size_t index) const
{
    static const std::wstring empty;
    const std::vector<SmartItem>& items = smart_items_[smart_slot(kind)];
    return index < items.size() ? items[index].artist : empty;
}

size_t SourceSidebar::smart_group_track_count(SmartGroupKind kind, size_t index) const
{
    const std::vector<SmartItem>& items = smart_items_[smart_slot(kind)];
    return index < items.size() ? items[index].count : 0;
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
    rc_collapse_all_ = RECT{};
    if (bounds_.right <= bounds_.left || bounds_.bottom <= bounds_.top)
        return;

    auto S = [this](int v) { return MulDiv(v, dpi_, 96); };
    auto H = [this](int v) {
        return MulDiv(static_cast<int>(std::lround(v * font_scale_)), dpi_, 96);
    };
    const int row_left = bounds_.left + S(6);
    const int row_right = bounds_.right - S(6);
    const int tabs_h = tabs_total_height();
    rc_tabs_outer_ = { bounds_.left + S(4), bounds_.top + H(6), bounds_.right - S(4),
                       bounds_.top + H(6) + H(26) };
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
        Row row;
        row.type = type;
        row.rect = { row_left, y, row_right, y + height };
        rows_.push_back(row);
        y += height;
    };
    if (tab_ == SidebarTab::Local) {
    {
        const int mother_top = y;
        push_section(Row::SectionLibrary, H(28));
        rc_collapse_all_ = { row_right - S(28), mother_top + S(2),
                             row_right - S(6), mother_top + H(28) - S(2) };
    }
    if (library_expanded_) {
        Row row;
        row.type = Row::AllTracks;
        row.rect = { row_left, y, row_right, y + H(30) };
        rows_.push_back(row);
        y += H(30);
        // Liked Songs lives in LIBRARY (not the PLAYLISTS group below).
        if (liked_playlist_index_ >= 0 &&
            static_cast<size_t>(liked_playlist_index_) < playlists_.size()) {
            Row liked;
            liked.type = Row::PlaylistRow;
            liked.playlist = static_cast<size_t>(liked_playlist_index_);
            liked.rect = { row_left, y, row_right, y + H(30) };
            rows_.push_back(liked);
            y += H(30);
        }
    }

    y += H(10);
    push_section(Row::SectionSmartViews, H(32));
    if (smart_views_expanded_)
    for (int slot = 0; slot < 3; ++slot) {
        const SmartGroupKind kind = smart_slot_kind(slot);
        Row section;
        section.type = Row::SectionSmart;
        section.smart_kind = kind;
        section.rect = { row_left, y, row_right, y + H(32) };
        rows_.push_back(section);
        y += H(32);
        if (!smart_expanded_[slot])
            continue;
        if (smart_items_[slot].empty()) {
            Row empty;
            empty.type = Row::SmartEmpty;
            empty.smart_kind = kind;
            empty.rect = { row_left, y, row_right, y + H(28) };
            rows_.push_back(empty);
            y += H(28);
            continue;
        }
        for (size_t i = 0; i < smart_items_[slot].size(); ++i) {
            Row row;
            row.type = Row::SmartGroupRow;
            row.smart_kind = kind;
            row.smart_index = i;
            row.rect = { row_left, y, row_right, y + H(30) };
            rows_.push_back(row);
            y += H(30);
        }
    }

    y += H(10);
    push_section(Row::SectionPlaylists, H(32));

    if (playlists_expanded_) {
        size_t shown = 0;
        for (size_t p = 0; p < playlists_.size(); ++p) {
            if (static_cast<int>(p) == liked_playlist_index_)
                continue; // already shown in LIBRARY above
            Row row;
            row.type = Row::PlaylistRow;
            row.playlist = p;
            row.rect = { row_left, y, row_right, y + H(30) };
            rows_.push_back(row);
            y += H(30);
            ++shown;
        }
        if (shown == 0 && playlists_.empty()) {
            Row row;
            row.type = Row::PlaylistsEmpty;
            row.rect = { row_left, y, row_right, y + H(28) };
            rows_.push_back(row);
            y += H(28);
        }
    }

    y += H(10);
    push_section(Row::SectionFolders, H(32));

    if (folders_expanded_) {
        for (size_t r = 0; r < roots_.size(); ++r) {
            Row row;
            row.type = Row::RootRow;
            row.root = r;
            row.rect = { row_left, y, row_right, y + H(30) };
            rows_.push_back(row);
            y += H(30);
            if (!roots_[r].expanded)
                continue;
            for (size_t c = 0; c < roots_[r].children.size(); ++c) {
                Row child;
                child.type = Row::ChildRow;
                child.root = r;
                child.child = c;
                child.rect = { row_left, y, row_right, y + H(28) };
                rows_.push_back(child);
                y += H(28);
            }
        }
    }

    } // SidebarTab::Local

    if (tab_ == SidebarTab::Radio) {
        // RADIOS mother section: Liked Radios (the user's own list, outside
        // the Favs subgroup) + LIGHTMUSIC RADIO FAVS + last searches.
        {
            const int mother_top = y;
            push_section(Row::SectionRadioMother, H(32));
            rc_collapse_all_ = { row_right - S(28), mother_top + S(2),
                                 row_right - S(6), mother_top + H(32) - S(2) };
        }
        if (radio_mother_expanded_) {
        // Liked Radios is the user's own list: outside the Favs section,
        // always visible at the top of the mother.
        {
            Row user;
            user.type = Row::RadioUser;
            user.rect = { row_left, y, row_right, y + H(30) };
            rows_.push_back(user);
            y += H(30);
        }
        y += H(10);
        // Our curated catalog as a collapsible section (collapsed by
        // default): one deployed row per station when expanded.
        push_section(Row::SectionRadio, H(32));
        if (radio_favs_expanded_) {
            if (!radio_group_names_.empty()) {
                // One collapsible subgroup per catalog group (countries
                // first, then genres), deployed rows when expanded.
                for (size_t g = 0; g < radio_group_names_.size(); ++g) {
                    if (radio_separator_after_ > 0 &&
                        static_cast<int>(g) == radio_separator_after_) {
                        Row separator;
                        separator.type = Row::SectionRadioSeparator;
                        separator.rect = { row_left, y, row_right, y + H(28) };
                        rows_.push_back(separator);
                        y += H(28);
                    }
                    Row header;
                    header.type = Row::SectionRadioGroup;
                    header.fav_group = static_cast<int>(g);
                    header.rect = { row_left, y, row_right, y + H(28) };
                    rows_.push_back(header);
                    y += H(28);
                    const bool expanded =
                        g < radio_group_expanded_.size() && radio_group_expanded_[g];
                    if (!expanded)
                        continue;
                    const size_t begin = g < radio_group_starts_.size()
                                             ? radio_group_starts_[g]
                                             : 0;
                    const size_t count = g < radio_group_counts_.size()
                                             ? radio_group_counts_[g]
                                             : 0;
                    for (size_t i = begin; i < begin + count &&
                                            i < radio_default_names_.size();
                         ++i) {
                        Row row;
                        row.type = Row::RadioDefault;
                        row.root = i;
                        row.rect = { row_left, y, row_right, y + H(28) };
                        rows_.push_back(row);
                        y += H(28);
                    }
                }
            } else if (radio_default_names_.empty()) {
                Row row;
                row.type = Row::RadioDefault;
                row.rect = { row_left, y, row_right, y + H(30) };
                rows_.push_back(row);
                y += H(30);
            } else {
                for (size_t i = 0; i < radio_default_names_.size(); ++i) {
                    Row row;
                    row.type = Row::RadioDefault;
                    row.root = i;
                    row.rect = { row_left, y, row_right, y + H(28) };
                    rows_.push_back(row);
                    y += H(28);
                }
            }
        }
        if (!last_radio_searches_.empty()) {
                y += H(10);
                Row header;
                header.type = Row::SectionLastSearches;
                header.last_source = 2;
                header.rect = { row_left, y, row_right, y + H(24) };
                rows_.push_back(header);
                y += H(24);
                for (size_t i = 0; i < last_radio_searches_.size(); ++i) {
                    Row entry;
                    entry.type = Row::LastSearchRow;
                    entry.last_source = 2;
                    entry.last_index = i;
                    entry.rect = { row_left, y, row_right, y + H(28) };
                    rows_.push_back(entry);
                    y += H(28);
                }
            }
        }
    }

    if (tab_ == SidebarTab::YouTube) {
        // YOUTUBE mother section: contains the FAVS subgroup, then MY
        // YOUTUBE (liked songs, recents, liked playlists).
        {
            const int mother_top = y;
            push_section(Row::SectionYouTubeMother, H(32));
            rc_collapse_all_ = { row_right - S(28), mother_top + S(2),
                                 row_right - S(6), mother_top + H(32) - S(2) };
        }
        if (youtube_mother_expanded_) {
        // LIGHTMUSIC YOUTUBE FAVS subgroup inside the mother.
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
                push_section(Row::SectionFavs, H(32));
                if (favs_expanded_) {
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
                        Row header;
                        header.type = Row::SectionFavsGroup;
                        header.fav_group = group.id;
                        header.rect = { row_left, y, row_right, y + H(28) };
                        rows_.push_back(header);
                        y += H(28);
                        if (!group.expanded)
                            continue;
                        for (const size_t fav : *group.indices) {
                            if (fav >= youtube_playlists_.size() ||
                                static_cast<int>(fav) == youtube_hidden_index_)
                                continue;
                            Row row;
                            row.type = Row::YouTubePlaylistRow;
                            row.youtube = fav;
                            row.rect = { row_left, y, row_right, y + H(30) };
                            rows_.push_back(row);
                            y += H(30);
                        }
                    }
                    y += H(10);
                }
            }
        }
        push_section(Row::SectionYouTube, H(32));
        if (youtube_expanded_) {
            // Liked Songs always sits at the top of the tab.
            if (liked_youtube_index_ >= 0 &&
                static_cast<size_t>(liked_youtube_index_) < youtube_playlists_.size()) {
                Row liked;
                liked.type = Row::YouTubePlaylistRow;
                liked.youtube = static_cast<size_t>(liked_youtube_index_);
                liked.rect = { row_left, y, row_right, y + H(30) };
                rows_.push_back(liked);
                y += H(30);
            }
            // Last searches: songs and playlists are separate histories,
            // each capped at 10, most recent first. The same query can
            // appear in both lists (searched as songs, then as playlists).
            if (!last_yt_song_searches_.empty() || !last_yt_playlist_searches_.empty()) {
                y += H(10);
                // Explicit kind labels: neither list is a bare "searches".
                if (!last_yt_song_searches_.empty()) {
                    Row header;
                    header.type = Row::SectionLastSearches;
                    header.last_source = 0;
                    header.rect = { row_left, y, row_right, y + H(24) };
                    rows_.push_back(header);
                    y += H(24);
                }
                for (size_t i = 0; i < last_yt_song_searches_.size(); ++i) {
                    Row entry;
                    entry.type = Row::LastSearchRow;
                    entry.last_source = 0;
                    entry.last_index = i;
                    entry.rect = { row_left, y, row_right, y + H(28) };
                    rows_.push_back(entry);
                    y += H(28);
                }
                if (!last_yt_playlist_searches_.empty()) {
                    Row header;
                    header.type = Row::LastSearchPlaylistsHeader;
                    header.last_source = 1;
                    header.rect = { row_left, y, row_right, y + H(22) };
                    rows_.push_back(header);
                    y += H(22);
                    for (size_t i = 0; i < last_yt_playlist_searches_.size(); ++i) {
                        Row entry;
                        entry.type = Row::LastSearchRow;
                        entry.last_source = 1;
                        entry.last_index = i;
                        entry.rect = { row_left, y, row_right, y + H(28) };
                        rows_.push_back(entry);
                        y += H(28);
                    }
                }
            }
            {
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
                bool has_saved = false;
                for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
                    if (static_cast<int>(i) == liked_youtube_index_ ||
                        static_cast<int>(i) == youtube_hidden_index_ || is_fav(i))
                        continue;
                    has_saved = true;
                    break;
                }
                if (has_saved) {
                    y += H(10);
                    push_section(Row::SectionSavedPlaylists, H(24));
                }
                for (size_t i = 0; i < youtube_playlists_.size(); ++i) {
                    if (static_cast<int>(i) == liked_youtube_index_ ||
                        static_cast<int>(i) == youtube_hidden_index_ || is_fav(i))
                        continue; // shown at the tab top / Favs section / hidden
                    Row row;
                    row.type = Row::YouTubePlaylistRow;
                    row.youtube = i;
                    row.rect = { row_left, y, row_right, y + H(30) };
                    rows_.push_back(row);
                    y += H(30);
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
    return scrollbar::make_layout(dpi_, sb_bounds, 16, 2);
}

scrollbar::Metrics SourceSidebar::scrollbar_metrics() const
{
    return scrollbar::pixel_metrics(
        content_h_,
        std::max<int>(0, bounds_.bottom - bounds_.top - tabs_total_height()),
        first_row_, max_first_row_);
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
    const std::wstring wanted_name =
        selection_.kind == SidebarSelection::SmartGroup ? smart_view_fold_key(selection_.smart_name)
                                                         : std::wstring();
    const std::wstring wanted_artist =
        selection_.kind == SidebarSelection::SmartGroup ? smart_view_fold_key(selection_.smart_artist)
                                                         : std::wstring();
    int child_root_fallback = -1;
    int smart_section_fallback = -1;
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
            if (row.type == Row::SectionRadio)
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
            // Section header stands in when collapsed/renamed so programmatic
            // navigation at least scrolls the right section into view. The
            // SMART VIEWS container stands in when the whole group is shut.
            if (row.type == Row::SectionSmartViews)
                smart_section_fallback = i;
            if (row.type == Row::SectionSmart && row.smart_kind == selection_.smart_kind)
                smart_section_fallback = i;
            if (row.type != Row::SmartGroupRow || row.smart_kind != selection_.smart_kind)
                break;
            {
                const std::vector<SmartItem>& items = smart_items_[smart_slot(row.smart_kind)];
                if (row.smart_index >= items.size())
                    break;
                const SmartItem& item = items[row.smart_index];
                if (smart_view_fold_key(item.name) != wanted_name)
                    break;
                if (selection_.smart_kind == SmartGroupKind::Album &&
                    smart_view_fold_key(item.artist) != wanted_artist)
                    break;
                return i;
            }
        }
    }
    if (child_root_fallback >= 0)
        return child_root_fallback;
    if (smart_section_fallback >= 0)
        return smart_section_fallback;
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
    for (int guard = 0; guard <= static_cast<int>(rows_.size()); ++guard) {
        rebuild();
        if (idx >= static_cast<int>(rows_.size()))
            return;
        const int actual_top = rows_[idx].rect.top - scroll_offset_;
        const int actual_bottom = rows_[idx].rect.bottom - scroll_offset_;
        if (actual_bottom <= bounds_.bottom && actual_top >= bounds_.top)
            return;
        if (first_row_ >= idx || first_row_ >= max_first_row_)
            return;
        ++first_row_;
    }
}

SidebarHit SourceSidebar::hit_test(POINT pt) const
{
    SidebarHit hit;
    if (!point_in(bounds_, pt))
        return hit;
    if (point_in(rc_collapse_all_, pt)) {
        hit.kind = SidebarHit::CollapseAllButton;
        hit.rect = rc_collapse_all_;
        return hit;
    }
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
    for (const Row& row : visible_rows_) {
        switch (row.type) {
        case Row::SectionFolders: {
            RECT add{ row.rect.right - S(28), row.rect.top + S(4), row.rect.right - S(4),
                      row.rect.top + S(28) };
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
            RECT add{ row.rect.right - S(28), row.rect.top + S(4), row.rect.right - S(4),
                      row.rect.top + S(28) };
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
        case Row::SectionRadioMother:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::RadioMotherHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SectionYouTubeMother:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::YouTubeMotherHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SectionSmartViews:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::SmartViewsHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SectionSavedPlaylists:
            break; // subheader only: no action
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
        case Row::SectionRadioSeparator:
            break; // divider only: no action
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
        case Row::SectionRadio: {
            RECT add{ row.rect.right - S(28), row.rect.top + S(4), row.rect.right - S(4),
                      row.rect.top + S(28) };
            if (point_in(add, pt)) {
                hit.kind = SidebarHit::RadioAdd;
                hit.rect = add;
                return hit;
            }
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::RadioHeader;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        }
        case Row::SectionYouTube: {
            RECT add{ row.rect.right - S(28), row.rect.top + S(4), row.rect.right - S(4),
                      row.rect.top + S(28) };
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
        case Row::SectionLastSearches:
        case Row::LastSearchPlaylistsHeader: {
            RECT clear{ row.rect.right - S(28), row.rect.top + S(2),
                        row.rect.right - S(4), row.rect.bottom - S(2) };
            if (point_in(clear, pt)) {
                hit.kind = SidebarHit::LastSearchClear;
                hit.last_source = row.last_source;
                hit.rect = clear;
                return hit;
            }
            break; // history subheaders: no other action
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
        case Row::SectionSmart:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::SmartHeader;
                hit.smart_kind = row.smart_kind;
                hit.chevron = pt.x < row.rect.left + S(26);
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SmartGroupRow:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::SmartGroup;
                hit.smart_kind = row.smart_kind;
                hit.smart_index = row.smart_index;
                hit.rect = row.rect;
                return hit;
            }
            break;
        case Row::SmartEmpty:
            break;
        case Row::RootRow:
            if (point_in(row.rect, pt)) {
                hit.kind = SidebarHit::Root;
                hit.root = row.root;
                hit.chevron = pt.x < row.rect.left + S(28);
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
    canvas.fill_rect(bounds_.left, bounds_.top, bounds_.right - 1, bounds_.bottom, theme.bg);
    canvas.fill_rect(bounds_.right - 1, bounds_.top, bounds_.right, bounds_.bottom, theme.border);

    // Local | Radio | YouTube source switch (fixed above the scrolling rows).
    if (rc_tabs_outer_.right > rc_tabs_outer_.left &&
        rc_tabs_outer_.bottom > rc_tabs_outer_.top) {
        const int outer_h = rc_tabs_outer_.bottom - rc_tabs_outer_.top;
        canvas.boxed(rc_tabs_outer_.left, rc_tabs_outer_.top, rc_tabs_outer_.right,
                     rc_tabs_outer_.bottom, outer_h / 2, theme.control, theme.border);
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
            const int inner_r = (sr.bottom - sr.top) / 2;
            if (active) {
                canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r, theme.accent);
                canvas.text(fonts.small_strong, kTabs[i].label, sr, DT_CENTER, theme.on_accent);
            } else {
                if (hot)
                    canvas.round_fill(sr.left, sr.top, sr.right, sr.bottom, inner_r,
                                      style_hover_fill(theme));
                canvas.text(fonts.small_strong, kTabs[i].label, sr, DT_CENTER,
                            hot ? theme.text : theme.text2);
            }
        }
    }

    const std::wstring all_text = format_number(all_count_);
    const std::wstring radio_default_text = format_number(radio_default_count_);
    const std::wstring radio_user_text = format_number(radio_user_count_);

    // Collapse/expand-all icon for the current tab's mother header
    // (far right): a single chevron that flips with the action it will
    // perform (up = collapse all, down = expand all).
    auto paint_collapse_all_icon = [&]() {
        if (rc_collapse_all_.right <= rc_collapse_all_.left)
            return;
        const bool hot = hover.kind == SidebarHit::CollapseAllButton;
        RECT br = rc_collapse_all_;
        if (hot)
            canvas.round_fill(br.left, br.top, br.right, br.bottom, S(6),
                              style_hover_fill(theme));
        // DirectWrite centers the Fluent Icons line box, not the glyph ink:
        // the chevron-up ink sits high in its em box, so nudge this icon's
        // rect down to optically center it (chevron-down needs no nudge).
        if (any_section_expanded()) {
            br.top += S(3);
            br.bottom += S(3);
        }
        canvas.text(fonts.icons_small,
                    any_section_expanded() ? glyph::kChevronUp : glyph::kChevronDown, br,
                    DT_CENTER | DT_VCENTER, hot ? theme.text : theme.text2);
    };

    for (const Row& row : visible_rows_) {
        const RECT r = row.rect;
        switch (row.type) {
        case Row::SectionLibrary: {
            // Mother header: native system accent tint + accent text
            // (hierarchy over the sub-sections below, which stay neutral).
            const bool hot = hover.kind == SidebarHit::LibraryHeader;
            canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                              blend_color(theme.bg, theme.accent, hot ? 0.28 : 0.18));
            RECT ch{ r.left + S(4), r.top, r.left + S(24), r.bottom };
            canvas.text(fonts.icons_small,
                        library_expanded_ ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, theme.accent);
            RECT tr{ r.left + S(28), r.top, r.right - S(8), r.bottom };
            canvas.text(fonts.section, L"LIBRARY", tr, DT_LEFT, theme.accent);
            paint_collapse_all_icon();
            break;
        }
        case Row::SectionRadioMother: {
            const bool hot = hover.kind == SidebarHit::RadioMotherHeader;
            canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                              blend_color(theme.bg, theme.accent, hot ? 0.28 : 0.18));
            RECT ch{ r.left + S(4), r.top + S(4), r.left + S(24), r.top + S(28) };
            canvas.text(fonts.icons_small,
                        radio_mother_expanded_ ? glyph::kChevronDown : glyph::kChevronRight,
                        ch, DT_CENTER, theme.accent);
            RECT tr{ r.left + S(28), r.top + S(4), r.right - S(32), r.top + S(28) };
            canvas.text(fonts.section, L"RADIOS", tr, DT_LEFT, theme.accent);
            paint_collapse_all_icon();
            break;
        }
        case Row::SectionYouTubeMother: {
            const bool hot = hover.kind == SidebarHit::YouTubeMotherHeader;
            canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                              blend_color(theme.bg, theme.accent, hot ? 0.28 : 0.18));
            RECT ch{ r.left + S(4), r.top + S(4), r.left + S(24), r.top + S(28) };
            canvas.text(fonts.icons_small,
                        youtube_mother_expanded_ ? glyph::kChevronDown : glyph::kChevronRight,
                        ch, DT_CENTER, theme.accent);
            RECT tr{ r.left + S(28), r.top + S(4), r.right - S(32), r.top + S(28) };
            canvas.text(fonts.section, L"YOUTUBE", tr, DT_LEFT, theme.accent);
            paint_collapse_all_icon();
            break;
        }
        case Row::SectionRadio: {
            const bool header_hot = hover.kind == SidebarHit::RadioHeader;
            if (header_hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(4), r.top + S(4), r.left + S(24), r.top + S(28) };
            canvas.text(fonts.icons_small,
                        radio_favs_expanded_ ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, header_hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(28), r.top + S(4), r.right - S(32), r.top + S(28) };
            canvas.text(fonts.section, L"LIGHTMUSIC RADIO FAVS", tr, DT_LEFT,
                        header_hot ? theme.text : theme.text2);
            RECT add{ r.right - S(28), r.top + S(4), r.right - S(4), r.top + S(28) };
            const bool hot = hover.kind == SidebarHit::RadioAdd;
            if (hot)
                canvas.round_fill(add.left, add.top, add.right, add.bottom, S(6),
                                  style_hover_fill(theme));
            canvas.text(fonts.icons, glyph::kAdd, add, DT_CENTER,
                        hot ? theme.text : theme.text2);
            break;
        }
        case Row::SectionRadioSeparator: {
            // Pure visual divider between the country subgroups and the
            // pre-existing genre catalog list (no label, no action).
            const int mid = (r.top + r.bottom) / 2;
            const int line_h = std::max(1, S(1));
            canvas.fill_rect(r.left + S(10), mid, r.right - S(10), mid + line_h,
                             theme.border);
            break;
        }
        case Row::SectionRadioGroup: {
            const bool header_hot = hover.kind == SidebarHit::RadioGroupHeader &&
                                    hover.fav_group == row.fav_group;
            const bool expanded =
                row.fav_group >= 0 &&
                static_cast<size_t>(row.fav_group) < radio_group_expanded_.size() &&
                radio_group_expanded_[static_cast<size_t>(row.fav_group)];
            if (header_hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(20), r.top + S(2), r.left + S(40), r.bottom - S(2) };
            canvas.text(fonts.icons_small,
                        expanded ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, header_hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(44), r.top, r.right - S(8), r.bottom };
            const wchar_t* group_name =
                row.fav_group >= 0 &&
                        static_cast<size_t>(row.fav_group) < radio_group_names_.size()
                    ? radio_group_names_[static_cast<size_t>(row.fav_group)].c_str()
                    : L"";
            canvas.text(fonts.section, group_name, tr, DT_LEFT,
                        header_hot ? theme.text : theme.text2);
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
            if (header_hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(20), r.top + S(2), r.left + S(40), r.bottom - S(2) };
            canvas.text(fonts.icons_small,
                        expanded ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, header_hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(44), r.top, r.right - S(8), r.bottom };
            canvas.text(fonts.section,
                        row.fav_group == 0   ? L"MTV"
                        : row.fav_group == 1 ? L"TATW"
                        : row.fav_group == 2 ? L"NU METAL"
                        : row.fav_group == 3 ? L"POP"
                        : row.fav_group == 4 ? L"DRUM AND BASS"
                                             : L"LIQUID DRUM AND BASS",
                        tr, DT_LEFT, header_hot ? theme.text : theme.text2);
            break;
        }
        case Row::SectionFavs: {
            const bool header_hot = hover.kind == SidebarHit::FavsHeader;
            if (header_hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(4), r.top + S(4), r.left + S(24), r.top + S(28) };
            canvas.text(fonts.icons_small,
                        favs_expanded_ ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, header_hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(28), r.top + S(4), r.right - S(8), r.top + S(28) };
            canvas.text(fonts.section, L"LIGHTMUSIC YOUTUBE FAVS", tr, DT_LEFT,
                        header_hot ? theme.text : theme.text2);
            break;
        }
        case Row::SectionLastSearches:
        case Row::LastSearchPlaylistsHeader:
        case Row::SectionSavedPlaylists: {
            const int text_h = S(20);
            const int slack = static_cast<int>(r.bottom - r.top) - text_h;
            const int text_t = r.top + std::max(0, slack) / 2;
            RECT tr{ r.left + S(10), text_t, r.right - S(10), text_t + text_h };
            const wchar_t* label =
                row.type == Row::SectionSavedPlaylists ? L"LIKED PLAYLISTS"
                : row.last_source == 1                 ? L"LAST SEARCHES (PLAYLISTS)"
                : row.last_source == 2                 ? L"LAST SEARCHES"
                                                       : L"LAST SEARCHES (SONGS)";
            canvas.text(fonts.section, label, tr, DT_LEFT, theme.text2);
            if (row.type == Row::SectionLastSearches ||
                row.type == Row::LastSearchPlaylistsHeader) {
                // Clear-recents button (x at the header's right edge).
                RECT clear{ r.right - S(28), r.top + S(2), r.right - S(4),
                            r.bottom - S(2) };
                const bool hot = hover.kind == SidebarHit::LastSearchClear &&
                                 hover.last_source == row.last_source;
                if (hot)
                    canvas.round_fill(clear.left, clear.top, clear.right, clear.bottom,
                                      S(6), style_hover_fill(theme));
                canvas.text(fonts.icons_small, glyph::kCancel, clear, DT_CENTER,
                            hot ? theme.text : theme.text2);
            }
            break;
        }
        case Row::LastSearchRow: {
            const std::vector<std::wstring>& history =
                row.last_source == 2 ? last_radio_searches_
                : row.last_source == 1 ? last_yt_playlist_searches_
                                       : last_yt_song_searches_;
            if (row.last_index >= history.size())
                break;
            const bool selected = selection_.kind == SidebarSelection::LastSearch &&
                                  selection_.last_source == row.last_source &&
                                  selection_.last_index == row.last_index;
            const bool hot = hover.kind == SidebarHit::LastSearch &&
                             hover.last_source == row.last_source &&
                             hover.last_index == row.last_index;
            const bool playing =
                selected && (row.last_source == 2
                                 ? playing_source_.kind == SidebarSelection::RadioSearch
                                 : playing_source_.kind == SidebarSelection::YouTubeSearch);
            if (selected) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_selected_side(theme));
                canvas.round_fill(r.left + S(3), r.top + S(7), r.left + S(6), r.bottom - S(7),
                                  S(1), theme.accent);
            } else if (hot) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            }
            RECT gr{ r.left + S(6), r.top, r.left + S(32), r.bottom };
            const wchar_t* icon = row.last_source == 1 ? glyph::kQueue
                                  : row.last_source == 2 ? glyph::kSearch
                                                         : glyph::kMusicNote;
            canvas.text(fonts.icons, icon, gr, DT_CENTER,
                        playing ? theme.accent : (selected ? theme.text : theme.text2));
            RECT lr{ r.left + S(38), r.top, r.right - S(12), r.bottom };
            canvas.text((selected || playing) ? fonts.body_strong : fonts.body,
                        history[row.last_index], lr, DT_LEFT | DT_END_ELLIPSIS, theme.text);
            break;
        }
        case Row::RadioUser: {
            const bool selected = selection_.kind == SidebarSelection::RadioUser;
            const bool hot = hover.kind == SidebarHit::RadioUser;
            const bool playing = playing_source_.kind == SidebarSelection::RadioUser;
            if (selected) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_selected_side(theme));
                canvas.round_fill(r.left + S(3), r.top + S(7), r.left + S(6), r.bottom - S(7),
                                  S(1), theme.accent);
            } else if (hot) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            }
            RECT gr{ r.left + S(6), r.top, r.left + S(32), r.bottom };
            canvas.text(fonts.icons, glyph::kMusicNote, gr, DT_CENTER,
                        playing ? theme.accent : (selected ? theme.text : theme.text2));
            RECT lr{ r.left + S(38), r.top, r.right - S(52), r.bottom };
            canvas.text((selected || playing) ? fonts.body_strong : fonts.body,
                        L"Liked Radios", lr, DT_LEFT | DT_END_ELLIPSIS, theme.text);
            RECT cr{ r.right - S(56), r.top, r.right - S(12), r.bottom };
            canvas.text(fonts.small, radio_user_text, cr, DT_RIGHT, theme.text2);
            break;
        }
        case Row::RadioDefault: {
            const bool selected = selection_.kind == SidebarSelection::RadioDefault &&
                                  selection_.root == row.root;
            const bool hot = hover.kind == SidebarHit::RadioDefault && hover.root == row.root;
            const bool playing = playing_source_.kind == SidebarSelection::RadioDefault &&
                                 playing_source_.root == row.root;
            if (selected) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_selected_side(theme));
                canvas.round_fill(r.left + S(3), r.top + S(7), r.left + S(6), r.bottom - S(7),
                                  S(1), theme.accent);
            } else if (hot) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            }
            RECT gr{ r.left + S(6), r.top, r.left + S(32), r.bottom };
            canvas.text(fonts.icons, glyph::kMusicNote, gr, DT_CENTER,
                        playing ? theme.accent : (selected ? theme.text : theme.text2));
            RECT lr{ r.left + S(38), r.top, r.right - S(52), r.bottom };
            const wchar_t* station_name =
                row.root < radio_default_names_.size()
                    ? radio_default_names_[row.root].c_str()
                    : L"LightMusic Radios";
            canvas.text((selected || playing) ? fonts.body_strong : fonts.body,
                        station_name, lr, DT_LEFT | DT_END_ELLIPSIS, theme.text);
            RECT cr{ r.right - S(56), r.top, r.right - S(12), r.bottom };
            const wchar_t* station_format =
                row.root < radio_default_formats_.size()
                    ? radio_default_formats_[row.root].c_str()
                    : radio_default_text.c_str();
            canvas.text(fonts.small, station_format, cr, DT_RIGHT, theme.text2);
            break;
        }
        case Row::SectionYouTube: {
            const bool header_hot = hover.kind == SidebarHit::YouTubeHeader;
            if (header_hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(4), r.top + S(4), r.left + S(24), r.top + S(28) };
            canvas.text(fonts.icons_small,
                        youtube_expanded_ ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, header_hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(28), r.top + S(4), r.right - S(32), r.top + S(28) };
            canvas.text(fonts.section, L"MY YOUTUBE", tr, DT_LEFT,
                        header_hot ? theme.text : theme.text2);
            RECT add{ r.right - S(28), r.top + S(4), r.right - S(4), r.top + S(28) };
            const bool hot = hover.kind == SidebarHit::YouTubeAdd;
            if (hot)
                canvas.round_fill(add.left, add.top, add.right, add.bottom, S(6),
                                  style_hover_fill(theme));
            canvas.text(fonts.icons, glyph::kAdd, add, DT_CENTER,
                        hot ? theme.text : theme.text2);
            break;
        }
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
            if (selected) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_selected_side(theme));
                canvas.round_fill(r.left + S(3), r.top + S(7), r.left + S(6), r.bottom - S(7),
                                  S(1), theme.accent);
            } else if (hot) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            }
            RECT gr{ r.left + S(6), r.top, r.left + S(32), r.bottom };
            // Playlist cover takes the icon slot while the row is not the
            // playing source (the accent glyph stays the playing marker);
            // the neutral glyph shows until the thumbnail is decoded.
            bool drew_art = false;
            if (!playing && !item.art_path.empty()) {
                const int avail =
                    static_cast<int>(std::min(gr.right - gr.left, (r.bottom - r.top) - S(4)));
                const int art_sz = std::min(S(20), avail);
                if (art_sz > 0) {
                    const int art_l = gr.left + ((gr.right - gr.left) - art_sz) / 2;
                    const int art_t = (r.top + r.bottom) / 2 - art_sz / 2;
                    const RECT ar{ art_l, art_t, art_l + art_sz, art_t + art_sz };
                    drew_art = artwork_.paint(canvas, theme, item.art_path, ar, 4);
                }
            }
            if (!drew_art)
                canvas.text(fonts.icons, glyph::kQueue, gr, DT_CENTER,
                            playing ? theme.accent : (selected ? theme.text : theme.text2));
            RECT lr{ r.left + S(38), r.top, r.right - S(66), r.bottom };
            canvas.text((selected || playing) ? fonts.body_strong : fonts.body, item.name, lr,
                        DT_LEFT | DT_END_ELLIPSIS, theme.text);
            RECT cr{ r.right - S(62), r.top, r.right - S(30), r.bottom };
            canvas.text(fonts.small, format_number(item.count), cr, DT_RIGHT, theme.text2);
            const bool dragging = playlist_drag_active_ && playlist_drag_youtube_ &&
                                  playlist_drag_from_ == static_cast<int>(row.youtube);
            const COLORREF grip_color =
                dragging ? theme.accent : ((selected || hot) ? theme.text : theme.text2);
            const int gx = static_cast<int>(r.right) - S(19);
            const int gy = static_cast<int>(r.top + r.bottom) / 2;
            const int dot = std::max(1, S(1));
            for (int col = 0; col < 2; ++col) {
                for (int dy = -1; dy <= 1; ++dy)
                    canvas.fill_circle(gx + col * S(4), gy + dy * S(4), dot, grip_color);
            }
            break;
        }
        case Row::SectionSmart: {
            const bool hot =
                hover.kind == SidebarHit::SmartHeader && hover.smart_kind == row.smart_kind;
            const bool expanded = smart_expanded_[smart_slot(row.smart_kind)];
            if (hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(4), r.top, r.left + S(24), r.bottom };
            canvas.text(fonts.icons_small, expanded ? glyph::kChevronDown : glyph::kChevronRight,
                        ch, DT_CENTER, hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(28), r.top, r.right - S(8), r.bottom };
            canvas.text(fonts.section, smart_section_label(row.smart_kind), tr, DT_LEFT,
                        hot ? theme.text : theme.text2);
            break;
        }
        case Row::SmartEmpty: {
            RECT tr{ r.left + S(30), r.top, r.right - S(10), r.bottom };
            canvas.text(fonts.small, smart_empty_label(row.smart_kind), tr,
                        DT_LEFT | DT_END_ELLIPSIS, theme.text2);
            break;
        }
        case Row::SmartGroupRow: {
            const std::vector<SmartItem>& items = smart_items_[smart_slot(row.smart_kind)];
            if (row.smart_index >= items.size())
                break;
            const SmartItem& item = items[row.smart_index];
            bool selected = false;
            if (selection_.kind == SidebarSelection::SmartGroup &&
                selection_.smart_kind == row.smart_kind &&
                smart_view_fold_key(selection_.smart_name) == smart_view_fold_key(item.name)) {
                selected = selection_.smart_kind != SmartGroupKind::Album ||
                           smart_view_fold_key(selection_.smart_artist) ==
                               smart_view_fold_key(item.artist);
            }
            const bool hot = hover.kind == SidebarHit::SmartGroup &&
                             hover.smart_kind == row.smart_kind &&
                             hover.smart_index == row.smart_index;
            if (selected) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_selected_side(theme));
                canvas.round_fill(r.left + S(3), r.top + S(7), r.left + S(6), r.bottom - S(7),
                                  S(1), theme.accent);
            } else if (hot) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            }
            RECT gr{ r.left + S(10), r.top, r.left + S(34), r.bottom };
            canvas.text(fonts.icons, smart_group_icon(row.smart_kind), gr, DT_CENTER,
                        selected ? theme.text : theme.text2);
            RECT lr{ r.left + S(40), r.top, r.right - S(56), r.bottom };
            canvas.text(selected ? fonts.body_strong : fonts.body, item.name, lr,
                        DT_LEFT | DT_END_ELLIPSIS, theme.text);
            RECT cr{ r.right - S(56), r.top, r.right - S(12), r.bottom };
            canvas.text(fonts.small, format_number(item.count), cr, DT_RIGHT, theme.text2);
            break;
        }
        case Row::SectionSmartViews: {
            const bool header_hot = hover.kind == SidebarHit::SmartViewsHeader;
            if (header_hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(4), r.top + S(4), r.left + S(24), r.top + S(28) };
            canvas.text(fonts.icons_small,
                        smart_views_expanded_ ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, header_hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(28), r.top + S(4), r.right - S(10), r.top + S(28) };
            canvas.text(fonts.section, L"SMART VIEWS", tr, DT_LEFT,
                        header_hot ? theme.text : theme.text2);
            break;
        }
        case Row::SectionPlaylists: {
            const bool header_hot = hover.kind == SidebarHit::PlaylistsHeader;
            if (header_hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(4), r.top + S(4), r.left + S(24), r.top + S(28) };
            canvas.text(fonts.icons_small,
                        playlists_expanded_ ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, header_hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(28), r.top + S(4), r.right - S(32), r.top + S(28) };
            canvas.text(fonts.section, L"PLAYLISTS", tr, DT_LEFT,
                        header_hot ? theme.text : theme.text2);
            RECT add{ r.right - S(28), r.top + S(4), r.right - S(4), r.top + S(28) };
            const bool hot = hover.kind == SidebarHit::PlaylistsAdd;
            if (hot)
                canvas.round_fill(add.left, add.top, add.right, add.bottom, S(6),
                                  style_hover_fill(theme));
            canvas.text(fonts.icons, glyph::kAdd, add, DT_CENTER,
                        hot ? theme.text : theme.text2);
            break;
        }
        case Row::PlaylistsEmpty: {
            RECT tr{ r.left + S(10), r.top, r.right - S(10), r.bottom };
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
            if (selected) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_selected_side(theme));
                canvas.round_fill(r.left + S(3), r.top + S(7), r.left + S(6), r.bottom - S(7),
                                  S(1), theme.accent);
            } else if (hot) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            }
            RECT gr{ r.left + S(6), r.top, r.left + S(32), r.bottom };
            bool drew_art = false;
            if (!item.art_path.empty()) {
                const int avail =
                    static_cast<int>(std::min(gr.right - gr.left, (r.bottom - r.top) - S(4)));
                const int art_sz = std::min(S(20), avail);
                if (art_sz > 0) {
                    const int art_l = gr.left + ((gr.right - gr.left) - art_sz) / 2;
                    const int art_t = (r.top + r.bottom) / 2 - art_sz / 2;
                    const RECT ar{ art_l, art_t, art_l + art_sz, art_t + art_sz };
                    drew_art = artwork_.paint(canvas, theme, item.art_path, ar, 4);
                }
            }
            if (!drew_art)
                canvas.text(fonts.icons, glyph::kQueue, gr, DT_CENTER,
                            selected ? theme.text : theme.text2);
            RECT lr{ r.left + S(38), r.top, r.right - S(66), r.bottom };
            canvas.text(selected ? fonts.body_strong : fonts.body, item.name, lr,
                        DT_LEFT | DT_END_ELLIPSIS, theme.text);
            RECT cr{ r.right - S(62), r.top, r.right - S(30), r.bottom };
            canvas.text(fonts.small, format_number(item.count), cr, DT_RIGHT, theme.text2);
            const bool dragging = playlist_drag_active_ && !playlist_drag_youtube_ &&
                                  playlist_drag_from_ == static_cast<int>(row.playlist);
            const COLORREF grip_color =
                dragging ? theme.accent : ((selected || hot) ? theme.text : theme.text2);
            const int gx = static_cast<int>(r.right) - S(19);
            const int gy = static_cast<int>(r.top + r.bottom) / 2;
            const int dot = std::max(1, S(1));
            for (int col = 0; col < 2; ++col) {
                for (int dy = -1; dy <= 1; ++dy)
                    canvas.fill_circle(gx + col * S(4), gy + dy * S(4), dot, grip_color);
            }
            break;
        }
        case Row::SectionFolders: {
            const bool header_hot = hover.kind == SidebarHit::FoldersHeader;
            if (header_hot)
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            RECT ch{ r.left + S(4), r.top + S(4), r.left + S(24), r.top + S(28) };
            canvas.text(fonts.icons_small,
                        folders_expanded_ ? glyph::kChevronDown : glyph::kChevronRight, ch,
                        DT_CENTER, header_hot ? theme.text : theme.text2);
            RECT tr{ r.left + S(28), r.top + S(4), r.right - S(32), r.top + S(28) };
            canvas.text(fonts.section, L"MUSIC FOLDERS", tr, DT_LEFT,
                        header_hot ? theme.text : theme.text2);
            RECT add{ r.right - S(28), r.top + S(4), r.right - S(4), r.top + S(28) };
            const bool hot = hover.kind == SidebarHit::AddFolder;
            if (hot)
                canvas.round_fill(add.left, add.top, add.right, add.bottom, S(6),
                                  style_hover_fill(theme));
            canvas.text(fonts.icons, glyph::kAdd, add, DT_CENTER,
                        hot ? theme.text : theme.text2);
            break;
        }
        case Row::AllTracks: {
            const bool selected = selection_.kind == SidebarSelection::AllTracks;
            const bool hot = hover.kind == SidebarHit::AllTracks;
            if (selected) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_selected_side(theme));
                canvas.round_fill(r.left + S(3), r.top + S(7), r.left + S(6), r.bottom - S(7),
                                  S(1), theme.accent);
            } else if (hot) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            }
            RECT gr{ r.left + S(6), r.top, r.left + S(32), r.bottom };
            canvas.text(fonts.icons, glyph::kMusicNote, gr, DT_CENTER,
                        selected ? theme.text : theme.text2);
            RECT lr{ r.left + S(38), r.top, r.right - S(52), r.bottom };
            canvas.text(selected ? fonts.body_strong : fonts.body, L"All Tracks", lr,
                        DT_LEFT | DT_END_ELLIPSIS, theme.text);
            RECT cr{ r.right - S(56), r.top, r.right - S(12), r.bottom };
            canvas.text(fonts.small, all_text, cr, DT_RIGHT, theme.text2);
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
            if (selected) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_selected_side(theme));
                canvas.round_fill(r.left + S(3), r.top + S(6), r.left + S(6), r.bottom - S(6),
                                  S(1), theme.accent);
            } else if (hot) {
                canvas.round_fill(r.left, r.top, r.right, r.bottom, S(6),
                                  style_hover_fill(theme));
            }

            if (is_root) {
                const bool expanded = row.root < roots_.size() && roots_[row.root].expanded;
                RECT chev{ r.left + S(4), r.top, r.left + S(24), r.bottom };
                canvas.text(fonts.icons_small, expanded ? glyph::kChevronDown : glyph::kChevronRight,
                            chev, DT_CENTER, theme.text2);
                RECT fg{ r.left + S(26), r.top, r.left + S(48), r.bottom };
                canvas.text(fonts.icons, expanded ? glyph::kFolderOpen : glyph::kFolder, fg,
                            DT_CENTER,
                            playing ? theme.accent : (selected ? theme.text : theme.text2));
                RECT lr{ r.left + S(54), r.top, r.right - S(10), r.bottom };
                canvas.text((selected || playing) ? fonts.body_strong : fonts.body,
                            roots_[row.root].name, lr, DT_LEFT | DT_END_ELLIPSIS, theme.text);
            } else {
                RECT fg{ r.left + S(36), r.top, r.left + S(58), r.bottom };
                canvas.text(fonts.icons, glyph::kFolder, fg, DT_CENTER,
                            playing ? theme.accent : (selected ? theme.text : theme.text2));
                const std::wstring& name = roots_[row.root].children[row.child].name;
                RECT lr{ r.left + S(64), r.top, r.right - S(10), r.bottom };
                canvas.text((selected || playing) ? fonts.body_strong : fonts.body, name, lr,
                            DT_LEFT | DT_END_ELLIPSIS, theme.text);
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
