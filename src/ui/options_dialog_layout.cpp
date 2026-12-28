#include "options_dialog_internal.h"

#include <algorithm>
#include <cmath>

int S_of(const OptionsState* state, int v)
{
    return MulDiv(static_cast<int>(std::lround(v * state->font_factor)), state->dpi, 96);
}

// Native-size caption metrics: follow DPI only, never the app zoom, so the
// window buttons match the main window's native title bar.
int D_of(const OptionsState* state, int v)
{
    return MulDiv(v, state->dpi, 96);
}

int snap_zoom(int zoom)
{
    return snap_step(zoom, 5, 90, 110);
}

int zoom_from_track_x(const RECT& track, int x)
{
    // Horizontal zoom slider: 90..110% (20 point range).
    const double frac = slider_fraction_at(x, track);
    return snap_zoom(90 + static_cast<int>(std::lround(frac * 20.0)));
}

int zoom_from_x(const OptionsState* state, int client_x)
{
    if (state->slider_drag) {
        // Map through screen coordinates captured at drag start so live window
        // rescaling cannot feed back into the value and make the dialog shake.
        POINT pt{ client_x, 0 };
        ClientToScreen(state->hwnd, &pt);
        return zoom_from_track_x(state->drag_slider_track_screen, pt.x);
    }
    for (const Row& row : state->rows) {
        if (row.kind != RowKind::Slider || row.id != R_ZOOM)
            continue;
        return zoom_from_track_x(row.slider_track, client_x);
    }
    return state->working.zoom_percent;
}

// ---- Layout (LightAPO Settings style: section cards, label+description rows,
// pill switches, segmented controls, two columns grouped by category). --------

void layout_dialog(OptionsState* state)
{
    int w = state->render_w;
    if (state->hwnd) {
        RECT cr{};
        GetClientRect(state->hwnd, &cr);
        w = cr.right - cr.left;
    }
    auto S = [state](int v) { return S_of(state, v); };

    state->rows.clear();
    state->cards.clear();
    state->separators.clear();

    // Custom caption: themed app icon, title, minimize and close buttons with
    // native Windows 11 caption-bar proportions (DPI-scaled, zoom-independent).
    const int caption_h = D_of(state, kCaptionH);
    DialogChromeSpec chrome_spec;
    chrome_spec.caption_h = caption_h;
    chrome_spec.button_w = D_of(state, kCaptionButtonW);
    chrome_spec.show_minimize = true;
    chrome_spec.show_close = true;
    chrome_spec.icon_size = D_of(state, 20);
    chrome_spec.icon_left = D_of(state, 16);
    chrome_spec.icon_title_gap = D_of(state, 10);
    chrome_spec.title_right_gap = D_of(state, 8);
    chrome_spec.divider = true;
    state->chrome = layout_dialog_chrome(chrome_spec, w);

    const int content_w = w - 2 * S(kPad);
    const int col_w = (content_w - S(kColGap)) / 2;
    const int left_x = S(kPad);
    const int right_x = left_x + col_w + S(kColGap);
    int y_left = caption_h + S(kPad);
    int y_right = y_left;

    auto inner_left = [&S](int col_x) { return col_x + S(kRowInset); };
    auto inner_right = [col_w, &S](int col_x) { return col_x + col_w - S(kRowInset); };

    auto begin_card = [&](int col_x, int& y, const wchar_t* section) {
        const int index = static_cast<int>(state->cards.size());
        Card card;
        card.rect = { col_x, y, col_x + col_w, y };
        card.section = section;
        state->cards.push_back(card);
        y += S(kCardTop + kSectionH + kSectionGap);
        return index;
    };
    auto end_card = [&](int index, int& y) {
        y += S(kCardBottom);
        state->cards[static_cast<size_t>(index)].rect.bottom = y;
        y += S(kCardGap);
    };

    auto push_row = [&](int card_index, int col_x, int& y, RowKind kind, int id,
                        const wchar_t* label, const wchar_t* desc, bool enabled,
                        int row_h_logical = kRowH) {
        Card& card = state->cards[static_cast<size_t>(card_index)];
        const int row_h = S(row_h_logical);
        if (card.last_row >= 0) {
            state->separators.push_back({ inner_left(col_x), y, inner_right(col_x), y + 1 });
        }
        Row row;
        row.kind = kind;
        row.id = id;
        row.label = label ? label : L"";
        row.desc = desc ? desc : L"";
        row.enabled = enabled;
        row.hit = { col_x + S(2), y, col_x + col_w - S(2), y + row_h };
        state->rows.push_back(row);
        card.last_row = static_cast<int>(state->rows.size()) - 1;
        y += row_h;
        return static_cast<int>(state->rows.size()) - 1;
    };

    auto set_switch_rect = [&](Row& r, int ir, int cy) {
        r.switch_rect = { ir - S(kSwitchW), cy - S(kSwitchH) / 2, ir, cy + S(kSwitchH) / 2 };
    };
    auto set_label_desc = [&](Row& r, int lx, int tr) {
        r.label_rect = { lx, r.hit.top + S(3), tr, r.hit.top + S(23) };
        r.desc_rect = { lx, r.hit.top + S(23), tr, r.hit.top + S(41) };
    };

    auto add_toggle = [&](int card_index, int col_x, int& y, int id, const wchar_t* label,
                          const wchar_t* desc, bool enabled = true) {
        const int idx = push_row(card_index, col_x, y, RowKind::Toggle, id, label, desc, enabled);
        Row& r = state->rows[static_cast<size_t>(idx)];
        const int cy = (r.hit.top + r.hit.bottom) / 2;
        const int ir = inner_right(col_x);
        set_switch_rect(r, ir, cy);
        const int tr = r.switch_rect.left - S(12);
        set_label_desc(r, inner_left(col_x), tr);
    };

    auto add_edit_row = [&](int card_index, int col_x, int& y, RowKind kind, int id,
                            const wchar_t* label, const wchar_t* desc, const wchar_t* unit,
                            bool enabled, bool with_switch) {
        const int idx = push_row(card_index, col_x, y, kind, id, label, desc, enabled);
        Row& r = state->rows[static_cast<size_t>(idx)];
        const int cy = (r.hit.top + r.hit.bottom) / 2;
        const int ir = inner_right(col_x);
        int right_limit = ir;
        if (with_switch) {
            set_switch_rect(r, ir, cy);
            right_limit = r.switch_rect.left - S(10);
        }
        const int suffix_w =
            std::max(S(18), static_cast<int>(text_measure(state->fonts.small, unit).cx) + S(2));
        r.suffix_rect = { right_limit - suffix_w, cy - S(9), right_limit, cy + S(9) };
        const int er = r.suffix_rect.left - S(6);
        r.edit_frame = { er - S(kEditW), cy - S(kEditH) / 2, er, cy + S(kEditH) / 2 };
        const int tr = r.edit_frame.left - S(10);
        set_label_desc(r, inner_left(col_x), tr);
    };

    auto add_segmented = [&](int card_index, int col_x, int& y, const wchar_t* label, int id0,
                             int id1, int id2) {
        const int idx =
            push_row(card_index, col_x, y, RowKind::Segmented, R_NONE, label, L"", true);
        Row& r = state->rows[static_cast<size_t>(idx)];
        r.id_count = 3;
        r.ids[0] = id0;
        r.ids[1] = id1;
        r.ids[2] = id2;
        int widths[3];
        int total = 0;
        for (int i = 0; i < 3; ++i) {
            const int text_w =
                static_cast<int>(text_measure(state->fonts.button, seg_label(r.ids[i])).cx);
            widths[i] = std::max(S(52), text_w + S(20));
            total += widths[i];
        }
        const int ir = inner_right(col_x);
        const int seg_top = r.hit.top + S(9);
        r.seg_container = { ir - (total + S(4)), seg_top, ir, seg_top + S(28) };
        int x = r.seg_container.left + S(2);
        for (int i = 0; i < 3; ++i) {
            r.seg_cells[i] = { x, r.seg_container.top + S(2), x + widths[i],
                               r.seg_container.bottom - S(2) };
            x += widths[i];
        }
        const int lx = inner_left(col_x);
        r.label_rect = { lx, r.hit.top + S(13), r.seg_container.left - S(12), r.hit.top + S(33) };
    };

    auto add_slider = [&](int card_index, int col_x, int& y, int id, const wchar_t* label) {
        const int idx = push_row(card_index, col_x, y, RowKind::Slider, id, label, L"", true);
        Row& r = state->rows[static_cast<size_t>(idx)];
        const int cy = (r.hit.top + r.hit.bottom) / 2;
        const int ir = inner_right(col_x);
        r.value_rect = { ir - S(46), r.hit.top, ir, r.hit.bottom };
        const int track_w = S(140);
        const int track_r = r.value_rect.left - S(8);
        const int track_l = track_r - track_w;
        r.slider_track = { track_l, cy - S(2), track_r, cy + S(2) };
        r.slider_hit = { track_l - S(10), r.hit.top, track_r + S(10), r.hit.bottom };
        const int lx = inner_left(col_x);
        r.label_rect = { lx, r.hit.top + S(13), track_l - S(12), r.hit.top + S(33) };
    };

    auto add_update_row = [&](int card_index, int col_x, int& y) {
        const int idx = push_row(card_index, col_x, y, RowKind::Update, R_UPDATE,
                                 L"Application update", L"", true, 62);
        Row& r = state->rows[static_cast<size_t>(idx)];
        const int lx = inner_left(col_x);
        const int ir = inner_right(col_x);
        const int cy = (r.hit.top + r.hit.bottom) / 2;
        const int bw = S(104);
        const int bh = S(30);
        r.action_rect = { ir - bw, cy - bh / 2, ir, cy + bh / 2 };
        const int tr = r.action_rect.left - S(12);
        r.label_rect = { lx, r.hit.top + S(6), tr, r.hit.top + S(24) };
        r.desc_rect = { lx, r.hit.top + S(25), tr, r.hit.top + S(43) };
        r.progress_rect = { lx, r.hit.top + S(49), tr, r.hit.top + S(53) };
    };

    // Left column: Playback, Appearance, System.
    {
        const int card = begin_card(left_x, y_left, L"PLAYBACK");
        add_toggle(card, left_x, y_left, R_LOGVOL, L"Logarithmic volume control",
                   L"Finer volume control at low levels.");
        add_edit_row(card, left_x, y_left, RowKind::EditToggle, R_FADE_EN, L"Fade between tracks",
                     L"Fade out and in on track change.", L"sec", true, true);
        add_toggle(card, left_x, y_left, R_AUTOPLAY_YT, L"Recommended for you (YouTube)",
                   L"Show recommendations and continue at queue end.");
        end_card(card, y_left);
    }
    {
        const int card = begin_card(left_x, y_left, L"APPEARANCE");
        add_segmented(card, left_x, y_left, L"Theme", R_THEME_SYS, R_THEME_LIGHT, R_THEME_DARK);
        add_slider(card, left_x, y_left, R_ZOOM, L"Zoom level");
        add_toggle(card, left_x, y_left, R_NUMBERED_FIRST, L"Numbered items first",
                   L"Vol 1, Vol 2... before unnumbered specials.");
        end_card(card, y_left);
    }
    {
        const int card = begin_card(left_x, y_left, L"SYSTEM");
        add_segmented(card, left_x, y_left, L"Cue sheets", R_CUE_REPLACE, R_CUE_ADD,
                      R_CUE_IGNORE);
        add_toggle(card, left_x, y_left, R_TRAY, L"Show tray icon",
                   L"Keep the LightMusic icon in the system tray.");
        add_toggle(card, left_x, y_left, R_SHORTCUT_START, L"Start menu shortcut",
                   L"Add LightMusic to the Windows Start menu.");
        add_toggle(card, left_x, y_left, R_SHORTCUT_DESKTOP, L"Desktop shortcut",
                   L"Add a LightMusic shortcut on the Desktop.");
        end_card(card, y_left);
    }

    // Right column: ReplayGain, File associations.
    {
        const int card = begin_card(right_x, y_right, L"REPLAYGAIN");
        const bool rg_on = state->working.replaygain_enabled;
        add_toggle(card, right_x, y_right, R_RG_EN, L"ReplayGain normalization",
                   L"Match loudness between tracks during playback.");
        add_edit_row(card, right_x, y_right, RowKind::Edit, R_RG_DEFAULT, L"Default value",
                     L"Used when a file has no ReplayGain value.", L"dB", rg_on, false);
        add_edit_row(card, right_x, y_right, RowKind::EditToggle, R_RG_ANALYSE,
                     L"Analyse on the fly", L"Preamp offset in dB.", L"dB", rg_on, true);
        add_edit_row(card, right_x, y_right, RowKind::EditToggle, R_RG_USE_TAGS,
                     L"Use values from tags", L"Preamp offset in dB.", L"dB", rg_on, true);
        add_toggle(card, right_x, y_right, R_RG_ALBUM, L"Use album gain when available",
                   L"Prefer album gain over track gain.", rg_on);
        end_card(card, y_right);
    }
    {
        const int card = begin_card(right_x, y_right, L"FILE ASSOCIATIONS");
        const int lx = inner_left(right_x);
        const int ir = inner_right(right_x);
        state->rc_assoc_desc = { lx, y_right, ir, y_right + S(18) };
        y_right += S(18) + S(6);
        {
            const int all_h = S(24);
            Row all;
            all.kind = RowKind::Assoc;
            all.id = R_ASSOC_ALL;
            all.label = L"Select all";
            all.hit = { lx, y_right, ir, y_right + all_h };
            all.label_rect = { lx + S(26), y_right, ir, y_right + all_h };
            state->rows.push_back(all);
            y_right += all_h + S(2);
        }
        const int cell_w = (ir - lx - S(12)) / 2;
        const int cell_h = S(26);
        for (int i = 0; i < kAssocCount; ++i) {
            const int col = i % 2;
            const int row_index = i / 2;
            Row row;
            row.kind = RowKind::Assoc;
            row.id = R_ASSOC0 + i;
            row.assoc_index = i;
            row.label = kAssocExts[i];
            const int cx = lx + col * (cell_w + S(12));
            const int cy = y_right + row_index * cell_h;
            row.hit = { cx, cy, cx + cell_w, cy + cell_h };
            row.label_rect = { cx + S(26), cy, cx + cell_w, cy + cell_h };
            state->rows.push_back(row);
        }
        y_right += cell_h * 5;
        end_card(card, y_right);
    }
    {
        const int card = begin_card(right_x, y_right, L"UPDATE");
        add_update_row(card, right_x, y_right);
        end_card(card, y_right);
    }

    const int content_bottom = std::max(y_left, y_right) - S(kCardGap);
    state->rc_hint = { S(kPad) + S(4), content_bottom + S(8), w - S(kPad),
                       content_bottom + S(8) + S(16) };

    // Place EDIT children vertically centred inside their painted frames.
    for (const Row& row : state->rows) {
        if (row.edit_frame.right <= row.edit_frame.left)
            continue;
        const int edit_index = edit_index_for_row(row.id);
        HWND edit = edit_index >= 0 ? state->edits[edit_index] : nullptr;
        if (!edit)
            continue;
        const RECT& f = row.edit_frame;
        const int inset_x = S(8);
        const int frame_h = static_cast<int>(f.bottom - f.top);
        const int eh = std::min(frame_h - S(4), state->edit_helper.line_height() + S(2));
        const int ew = std::max(1, static_cast<int>(f.right - f.left) - 2 * inset_x);
        const int ex = f.left + inset_x;
        const int ey = f.top + (frame_h - eh) / 2;
        MoveWindow(edit, ex, ey, ew, std::max(1, eh), FALSE);
        EnableWindow(edit, row_edit_enabled(state, row) ? TRUE : FALSE);
    }
}

int row_at_point(const OptionsState* state, POINT pt)
{
    for (const Row& row : state->rows) {
        if (!row.enabled)
            continue;
        if (row.kind == RowKind::Segmented) {
            for (int i = 0; i < row.id_count; ++i) {
                if (point_in(row.seg_cells[i], pt))
                    return row.ids[i];
            }
            continue;
        }
        if (row.kind == RowKind::Slider) {
            if (point_in(row.slider_hit, pt))
                return row.id;
            continue;
        }
        if (row.kind == RowKind::Toggle || row.kind == RowKind::EditToggle) {
            // Only the switch itself toggles; the label/description row is inert.
            if (row.switch_rect.right > row.switch_rect.left && point_in(row.switch_rect, pt))
                return row.id;
            continue;
        }
        if (row.kind == RowKind::Edit)
            continue; // edit child or its frame handles the click
        if (row.kind == RowKind::Update) {
            if (update_button_enabled(state) && point_in(row.action_rect, pt))
                return row.id;
            continue;
        }
        if (row.kind == RowKind::Assoc && point_in(row.hit, pt))
            return row.id;
    }
    return R_NONE;
}
