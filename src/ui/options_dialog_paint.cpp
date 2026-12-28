#include "options_dialog_internal.h"

#include <algorithm>
#include <cmath>
#include <string>

void paint_dialog(OptionsState* state, HDC dc)
{
    int w = state->render_w;
    int h = state->render_h;
    if (state->hwnd) {
        RECT cr{};
        GetClientRect(state->hwnd, &cr);
        w = cr.right - cr.left;
        h = cr.bottom - cr.top;
    }
    if (w <= 0 || h <= 0)
        return;
    Canvas canvas;
    if (!canvas.begin(dc, w, h, state->theme.bg, state->dpi))
        return;
    const Theme& theme = state->theme;
    auto S = [&canvas](int v) { return canvas.s(v); };
    canvas.fill_rect(0, 0, w, h, theme.bg);
    canvas.ring(0, 0, w, h, S(8), 1, theme.border, theme.bg);

    // Custom caption: app icon left, title, minimize/close buttons right.
    paint_dialog_chrome(canvas, theme, state->caption_font, state->fonts.icons_small,
                        state->chrome, L"Options", state->caption_icon, state->chrome_hover,
                        state->chrome_pressed);

    // Cards and section headers.
    for (const Card& card : state->cards) {
        canvas.boxed(card.rect.left, card.rect.top, card.rect.right, card.rect.bottom, S(8),
                     theme.card, theme.border);
        RECT sr{ card.rect.left + S(kRowInset), card.rect.top + S(10),
                 card.rect.right - S(kRowInset), card.rect.top + S(10) + S(kSectionH) };
        canvas.text(state->fonts.small_strong, card.section, sr, DT_LEFT | DT_END_ELLIPSIS,
                    theme.text2);
    }

    // Footer hint (native title bar carries the window title and controls).
    if (state->rc_hint.right > state->rc_hint.left) {
        canvas.text(state->fonts.small,
                    L"Changes apply immediately and are saved automatically.", state->rc_hint,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text2);
    }

    // File associations hint.
    if (state->rc_assoc_desc.right > state->rc_assoc_desc.left) {
        canvas.text(state->fonts.small,
                    L"Click a format to make LightMusic its default app.",
                    state->rc_assoc_desc, DT_LEFT | DT_END_ELLIPSIS, theme.text2);
    }

    // Row separators.
    for (const RECT& sep : state->separators) {
        canvas.fill_rect(sep.left, sep.top, sep.right, sep.bottom, theme.border);
    }

    // Rows.
    for (const Row& row : state->rows) {
        const bool enabled = row.enabled;
        const COLORREF fg = enabled ? theme.text : style_disabled(theme);
        auto draw_label = [&](COLORREF color) {
            canvas.text(state->fonts.body, row.label, row.label_rect,
                        DT_LEFT | DT_END_ELLIPSIS, color);
        };

        if (row.kind == RowKind::Update) {
            const bool action_enabled = update_button_enabled(state);
            draw_label(theme.text);
            const std::wstring status = update_status_line(state);
            const bool is_error = state->update_phase == UpdatePhase::Error;
            canvas.text(state->fonts.small, status, row.desc_rect,
                        DT_LEFT | DT_END_ELLIPSIS, is_error ? theme.bad : theme.text2);
            if (state->update_phase == UpdatePhase::Downloading &&
                row.progress_rect.right > row.progress_rect.left) {
                const int radius = S(2);
                canvas.round_fill(row.progress_rect.left, row.progress_rect.top,
                                  row.progress_rect.right, row.progress_rect.bottom, radius,
                                  theme.control);
                double frac = 0.0;
                if (state->update_total > 0) {
                    frac = std::clamp(static_cast<double>(state->update_received) /
                                          static_cast<double>(state->update_total),
                                      0.0, 1.0);
                }
                const int fill_right =
                    row.progress_rect.left +
                    static_cast<int>(std::lround(frac * (row.progress_rect.right -
                                                         row.progress_rect.left)));
                if (fill_right > row.progress_rect.left) {
                    canvas.round_fill(row.progress_rect.left, row.progress_rect.top, fill_right,
                                      row.progress_rect.bottom, radius, theme.accent);
                }
            }
            const bool hot = state->hover_row == row.id && action_enabled;
            const bool down = state->pressed_row == row.id && hot;
            const std::wstring label = update_button_label(state);
            if (!action_enabled) {
                canvas.boxed(row.action_rect.left, row.action_rect.top, row.action_rect.right,
                             row.action_rect.bottom, S(4), theme.control, theme.border);
                canvas.text(state->fonts.button, label, row.action_rect, DT_CENTER,
                            style_disabled(theme));
            } else if (update_button_primary(state)) {
                paint_primary_button(canvas, theme, state->fonts.button, row.action_rect, label,
                                     hot, down, S(4));
            } else {
                paint_neutral_button(canvas, theme, state->fonts.button, row.action_rect, label,
                                     hot, down, S(4));
            }
            continue;
        }

        if (row.kind == RowKind::Slider) {
            draw_label(theme.text);
            const int zoom = std::clamp(state->working.zoom_percent, 90, 110);
            canvas.text(state->fonts.body, std::to_wstring(zoom) + L"%", row.value_rect, DT_RIGHT,
                        theme.text);
            const double frac = static_cast<double>(zoom - 90) / 20.0;
            paint_slider(canvas, theme, row.slider_track, frac, true, false, false);
            continue;
        }

        if (row.kind == RowKind::Segmented) {
            canvas.boxed(row.seg_container.left, row.seg_container.top, row.seg_container.right,
                         row.seg_container.bottom, S(4), theme.control, theme.border);
            for (int i = 0; i < row.id_count; ++i) {
                const int id = row.ids[i];
                const RECT& cell = row.seg_cells[i];
                const bool selected = row_checked(state, id);
                const bool hot = state->hover_row == id;
                if (selected) {
                    const COLORREF fill = state->pressed_row == id && hot
                                              ? style_accent_pressed(theme)
                                              : theme.accent;
                    canvas.round_fill(cell.left, cell.top, cell.right, cell.bottom, S(3), fill);
                }
                canvas.text(state->fonts.button, seg_label(id), cell, DT_CENTER,
                            selected ? theme.on_accent : theme.text);
            }
            draw_label(theme.text);
            continue;
        }

        if (row.kind == RowKind::Assoc) {
            const int sz = S(16);
            const int cy = (row.hit.top + row.hit.bottom) / 2;
            const int cx = row.hit.left + S(4);
            const RECT box{ cx, cy - sz / 2, cx + sz, cy + sz / 2 };
            paint_checkbox(canvas, theme, state->fonts.icons_small, box,
                           row_checked(state, row.id), S(4));
            draw_label(theme.text);
            continue;
        }

        draw_label(fg);
        if (!row.desc.empty()) {
            canvas.text(state->fonts.small, row.desc, row.desc_rect, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text2);
        }
        if (row.switch_rect.right > row.switch_rect.left) {
            paint_switch(canvas, theme, row.switch_rect, row_checked(state, row.id), enabled);
        }
        if (row.edit_frame.right > row.edit_frame.left) {
            const int edit_index = edit_index_for_row(row.id);
            const bool edit_enabled = row_edit_enabled(state, row);
            const bool focused = edit_index >= 0 && state->edits[edit_index] &&
                                 GetFocus() == state->edits[edit_index] && edit_enabled;
            paint_edit_frame(canvas, theme, row.edit_frame, focused, S(4));
            if (!state->hwnd) {
                // Windowless render: the real EDIT child does not exist, so
                // draw its committed value inside the frame (same inset the
                // real child gets in layout_dialog).
                const std::wstring value = format_edit_value(state, row.id);
                if (!value.empty()) {
                    const RECT tr{ row.edit_frame.left + S(8), row.edit_frame.top,
                                   row.edit_frame.right - S(8), row.edit_frame.bottom };
                    canvas.text(state->fonts.body, value, tr, DT_LEFT | DT_END_ELLIPSIS,
                                edit_enabled ? theme.text : style_disabled(theme));
                }
            }
            const wchar_t* suffix = row.id == R_FADE_EN ? L"sec" : L"dB";
            canvas.text(state->fonts.small, suffix, row.suffix_rect, DT_RIGHT,
                        edit_enabled ? theme.text2 : style_disabled(theme));
        }
    }
    canvas.end(0, 0);
}
