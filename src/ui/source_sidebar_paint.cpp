#include "source_sidebar.h"

#include <algorithm>

#include "format.h"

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
            canvas.round_fill(r.left, r.top, section_bg_right, r.bottom, S(6),
                              style_current_side(theme));
        else if (hot)
            canvas.round_fill(r.left, r.top, section_bg_right, r.bottom, S(6),
                              style_hover_fill(theme));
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
                canvas.round_fill(btn.left, btn.top, btn.right, btn.bottom, S(6),
                                  style_hover_fill(theme));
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
            canvas.round_fill(r.left, r.top, bg_right, r.bottom, S(6),
                              style_selected_side(theme));
        } else if (marked) {
            canvas.round_fill(r.left, r.top, bg_right, r.bottom, S(6),
                              style_current_side(theme));
        } else if (hot) {
            canvas.round_fill(r.left, r.top, bg_right, r.bottom, S(6),
                              style_hover_fill(theme));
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
                canvas.round_fill(r.left, r.top, bg_right, r.bottom, S(6),
                                  style_current_side(theme));
            else if (header_hot)
                canvas.round_fill(r.left, r.top, bg_right, r.bottom, S(6),
                                  style_hover_fill(theme));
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
                canvas.round_fill(r.left, r.top, bg_right, r.bottom, S(6),
                                  style_current_side(theme));
            else if (header_hot)
                canvas.round_fill(r.left, r.top, bg_right, r.bottom, S(6),
                                  style_hover_fill(theme));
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
            const bool selected =
                selection_.kind == SidebarSelection::LastSearch &&
                recent_search_matches(selection_.last_source, selection_.last_index,
                                      row.last_source, row.last_index);
            const bool hot =
                hover.kind == SidebarHit::LastSearch &&
                recent_search_matches(hover.last_source, hover.last_index, row.last_source,
                                      row.last_index);
            const bool playing =
                playing_source_.kind == SidebarSelection::LastSearch &&
                recent_search_matches(playing_source_.last_source, playing_source_.last_index,
                                      row.last_source, row.last_index);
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
                paint_tile_icon(gr, glyph::kQueue,
                                marked ? theme.accent : (selected ? theme.text : theme.text2));
            if (!narrow) {
                RECT lr{ r.left + S(62) + indent_extra, r.top, r.right - S(66), r.bottom };
                canvas.text((selected || marked) ? fonts.body_strong : fonts.body, item.name, lr,
                            DT_LEFT | DT_END_ELLIPSIS, marked ? theme.accent : theme.text);
                RECT cr{ r.right - S(62), r.top, r.right - S(30), r.bottom };
                canvas.text(fonts.small, format_number(item.count), cr, DT_RIGHT, theme.text2);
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
                        canvas.fill_circle(gx + col * S(4), gy + dy * S(4), dot, grip_color);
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
