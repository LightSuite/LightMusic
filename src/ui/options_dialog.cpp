#include "options_dialog.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>
#include <string>
#include <vector>

#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>

#include "app_icon.h"
#include "gfx.h"
#include "shell_integration.h"
#include "text.h"

namespace {

constexpr wchar_t kOptionsClass[] = L"LightMusic.OptionsWindow";
constexpr int kAssocCount = 10;
const wchar_t* const kAssocExts[kAssocCount] = {
    L".mp3", L".flac", L".wav", L".aac", L".m4a", L".wma", L".mp2", L".ogg", L".opus", L".aiff",
};

enum RowId {
    R_LOGVOL,
    R_FADE_EN,
    R_THEME_SYS,
    R_THEME_LIGHT,
    R_THEME_DARK,
    R_ZOOM,
    R_RG_EN,
    R_RG_DEFAULT,
    R_RG_ANALYSE,
    R_RG_USE_TAGS,
    R_RG_ALBUM,
    R_TRAY,
    R_SHORTCUT_START,
    R_SHORTCUT_DESKTOP,
    R_ASSOC0, // association rows take R_ASSOC0..R_ASSOC0+kAssocCount-1: keep buttons clear of that range
    R_NONE = -1,
};

enum class RowKind { Toggle, Edit, EditToggle, Segmented, Slider, Assoc };

struct Row {
    RowKind kind = RowKind::Toggle;
    int id = R_NONE;
    int ids[3] = { R_NONE, R_NONE, R_NONE };
    int id_count = 0;
    int assoc_index = -1;
    std::wstring label;
    std::wstring desc;
    RECT hit{}; // click/hover target for toggle, edit and association rows
    RECT label_rect{};
    RECT desc_rect{};
    RECT switch_rect{};
    RECT edit_frame{};
    RECT suffix_rect{};
    RECT seg_container{};
    RECT seg_cells[3]{};
    RECT slider_track{};
    RECT slider_hit{};
    RECT value_rect{};
    bool enabled = true;
};

struct Card {
    RECT rect{};
    std::wstring section;
    int last_row = -1;
};

// Logical dialog geometry (see layout_dialog for the two-column grid).
constexpr int kWinW = 760;
constexpr int kWinH = 520;
constexpr int kCaptionH = 32;
constexpr int kCaptionButtonW = 46;
constexpr int kPad = 16;
constexpr int kColGap = 12;
constexpr int kCardGap = 10;
constexpr DWORD kOptionsStyle = WS_POPUP;
constexpr int kCardTop = 10;
constexpr int kSectionH = 16;
constexpr int kSectionGap = 4;
constexpr int kRowH = 46;
constexpr int kSegRowH = 54;
constexpr int kCardBottom = 8;
constexpr int kRowInset = 16;
constexpr int kSwitchW = 40;
constexpr int kSwitchH = 20;
constexpr int kEditH = 30;
constexpr int kEditW = 56;

struct OptionsState {
    HWND hwnd = nullptr;
    HWND edits[4] = { nullptr, nullptr, nullptr, nullptr }; // fade, rg default, preamp analyse, preamp tags
    HBRUSH edit_brush = nullptr;
    HFONT edit_font = nullptr;
    int edit_line_h = 16;
    double font_factor = 1.0;
    Theme theme;
    UiFonts fonts;
    UiFont caption_font; // native title-bar size, independent of app zoom
    int dpi = 96;
    AppSettings working;
    std::function<void(const AppSettings&)> on_change;
    std::array<bool, kAssocCount> assoc{};
    bool shortcut_start = false;
    bool shortcut_desktop = false;
    bool suppress_edit_events = false;
    bool slider_drag = false;
    RECT drag_slider_track_screen{};
    std::vector<Row> rows;
    std::vector<Card> cards;
    std::vector<RECT> separators;
    int hover_row = R_NONE;
    int pressed_row = R_NONE;
    int caption_hover = 0;   // 1 = minimize, 2 = close
    int caption_pressed = 0;
    bool tracking = false;
    RECT rc_assoc_desc{};
    RECT rc_hint{};
    RECT rc_caption{};
    RECT rc_icon{};
    RECT rc_min{};
    RECT rc_close{};
    HICON caption_icon = nullptr;
};

bool point_in(const RECT& r, POINT pt)
{
    return pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
}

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

int line_height_for(HFONT font)
{
    if (!font)
        return 16;
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return 16;
    HGDIOBJ old = SelectObject(dc, font);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SelectObject(dc, old);
    DeleteDC(dc);
    return tm.tmHeight;
}

int edit_index_for_row(int row_id)
{
    switch (row_id) {
    case R_FADE_EN: return 0;
    case R_RG_DEFAULT: return 1;
    case R_RG_ANALYSE: return 2;
    case R_RG_USE_TAGS: return 3;
    default: return -1;
    }
}

// ---- File associations (HKCU\Software\Classes) ---------------------------

bool ext_associated_with_us(const wchar_t* ext)
{
    return shell_integration::ext_associated_with_us(ext);
}

void set_ext_association(const wchar_t* ext, bool on)
{
    shell_integration::set_ext_association(ext, on);
}

// ---- Row metadata -----------------------------------------------------------

const wchar_t* seg_label(int id)
{
    switch (id) {
    case R_THEME_SYS: return L"System";
    case R_THEME_LIGHT: return L"Light";
    case R_THEME_DARK: return L"Dark";
    default: return L"";
    }
}

bool row_checked(const OptionsState* state, int id)
{
    const AppSettings& s = state->working;
    switch (id) {
    case R_LOGVOL: return s.log_volume;
    case R_FADE_EN: return s.fade_enabled;
    case R_THEME_SYS: return s.theme_mode == 0;
    case R_THEME_LIGHT: return s.theme_mode == 1;
    case R_THEME_DARK: return s.theme_mode == 2;
    case R_RG_EN: return s.replaygain_enabled;
    case R_RG_ANALYSE: return s.replaygain_analyse_on_fly;
    case R_RG_USE_TAGS: return s.replaygain_use_tags;
    case R_RG_ALBUM: return s.replaygain_album_source;
    case R_TRAY: return s.tray_enabled;
    case R_SHORTCUT_START: return state->shortcut_start;
    case R_SHORTCUT_DESKTOP: return state->shortcut_desktop;
    default:
        if (id >= R_ASSOC0 && id < R_ASSOC0 + kAssocCount)
            return state->assoc[static_cast<size_t>(id - R_ASSOC0)];
        return false;
    }
}

void toggle_row(OptionsState* state, int id)
{
    AppSettings& s = state->working;
    switch (id) {
    case R_LOGVOL: s.log_volume = !s.log_volume; break;
    case R_FADE_EN: s.fade_enabled = !s.fade_enabled; break;
    case R_THEME_SYS: s.theme_mode = 0; break;
    case R_THEME_LIGHT: s.theme_mode = 1; break;
    case R_THEME_DARK: s.theme_mode = 2; break;
    case R_RG_EN: s.replaygain_enabled = !s.replaygain_enabled; break;
    case R_RG_ANALYSE: s.replaygain_analyse_on_fly = !s.replaygain_analyse_on_fly; break;
    case R_RG_USE_TAGS: s.replaygain_use_tags = !s.replaygain_use_tags; break;
    case R_RG_ALBUM: s.replaygain_album_source = !s.replaygain_album_source; break;
    case R_TRAY: s.tray_enabled = !s.tray_enabled; break;
    case R_SHORTCUT_START: state->shortcut_start = !state->shortcut_start; break;
    case R_SHORTCUT_DESKTOP: state->shortcut_desktop = !state->shortcut_desktop; break;
    default:
        if (id >= R_ASSOC0 && id < R_ASSOC0 + kAssocCount) {
            bool& value = state->assoc[static_cast<size_t>(id - R_ASSOC0)];
            value = !value;
        }
        break;
    }
}

bool is_theme_option(int id)
{
    return id == R_THEME_SYS || id == R_THEME_LIGHT || id == R_THEME_DARK;
}

std::wstring format_int(int value)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%d", value);
    return buf;
}

std::wstring format_double(double value)
{
    wchar_t buf[32];
    swprintf(buf, 32, L"%.2f", value);
    return buf;
}

void set_edit_text_quiet(OptionsState* state, HWND edit, const std::wstring& text)
{
    if (!edit)
        return;
    const bool previous = state->suppress_edit_events;
    state->suppress_edit_events = true;
    SetWindowTextW(edit, text.c_str());
    state->suppress_edit_events = previous;
}

// ---- Layout (LightAPO Settings style: section cards, label+description rows,
// pill switches, segmented controls, two columns grouped by category). --------

void layout_dialog(OptionsState* state)
{
    RECT cr{};
    GetClientRect(state->hwnd, &cr);
    const int w = cr.right - cr.left;
    auto S = [state](int v) { return S_of(state, v); };

    state->rows.clear();
    state->cards.clear();
    state->separators.clear();

    // Custom caption: themed app icon, title, minimize and close buttons with
    // native Windows 11 caption-bar proportions (DPI-scaled, zoom-independent).
    const int caption_h = D_of(state, kCaptionH);
    const int button_w = D_of(state, kCaptionButtonW);
    const int icon_sz = D_of(state, 16);
    const int icon_left = D_of(state, 12);
    state->rc_caption = { 0, 0, w, caption_h };
    state->rc_close = { std::max(0, w - button_w), 0, w, caption_h };
    state->rc_min = { std::max(0, w - 2 * button_w), 0, std::max(0, w - button_w), caption_h };
    state->rc_icon = { icon_left, (caption_h - icon_sz) / 2, icon_left + icon_sz,
                       (caption_h + icon_sz) / 2 };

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
                        const wchar_t* label, const wchar_t* desc, bool enabled) {
        Card& card = state->cards[static_cast<size_t>(card_index)];
        const int row_h = S(kRowH);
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

    auto add_toggle = [&](int card_index, int col_x, int& y, int id, const wchar_t* label,
                          const wchar_t* desc, bool enabled = true) {
        const int idx = push_row(card_index, col_x, y, RowKind::Toggle, id, label, desc, enabled);
        Row& r = state->rows[static_cast<size_t>(idx)];
        const int cy = (r.hit.top + r.hit.bottom) / 2;
        const int ir = inner_right(col_x);
        r.switch_rect = { ir - S(kSwitchW), cy - S(kSwitchH) / 2, ir, cy + S(kSwitchH) / 2 };
        const int tr = r.switch_rect.left - S(12);
        const int lx = inner_left(col_x);
        r.label_rect = { lx, r.hit.top + S(3), tr, r.hit.top + S(23) };
        r.desc_rect = { lx, r.hit.top + S(23), tr, r.hit.top + S(41) };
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
            r.switch_rect = { ir - S(kSwitchW), cy - S(kSwitchH) / 2, ir, cy + S(kSwitchH) / 2 };
            right_limit = r.switch_rect.left - S(10);
        }
        const int suffix_w =
            std::max(S(18), static_cast<int>(text_measure(state->fonts.small, unit).cx) + S(2));
        r.suffix_rect = { right_limit - suffix_w, cy - S(9), right_limit, cy + S(9) };
        const int er = r.suffix_rect.left - S(6);
        r.edit_frame = { er - S(kEditW), cy - S(kEditH) / 2, er, cy + S(kEditH) / 2 };
        const int tr = r.edit_frame.left - S(10);
        const int lx = inner_left(col_x);
        r.label_rect = { lx, r.hit.top + S(3), tr, r.hit.top + S(23) };
        r.desc_rect = { lx, r.hit.top + S(23), tr, r.hit.top + S(41) };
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

    // Left column: Playback, Appearance, System.
    {
        const int card = begin_card(left_x, y_left, L"PLAYBACK");
        add_toggle(card, left_x, y_left, R_LOGVOL, L"Logarithmic volume control",
                   L"Finer volume control at low levels.");
        add_edit_row(card, left_x, y_left, RowKind::EditToggle, R_FADE_EN, L"Fade between tracks",
                     L"Fade out and in on track change.", L"sec", true, true);
        end_card(card, y_left);
    }
    {
        const int card = begin_card(left_x, y_left, L"APPEARANCE");
        add_segmented(card, left_x, y_left, L"Theme", R_THEME_SYS, R_THEME_LIGHT, R_THEME_DARK);
        add_slider(card, left_x, y_left, R_ZOOM, L"Zoom level");
        end_card(card, y_left);
    }
    {
        const int card = begin_card(left_x, y_left, L"SYSTEM");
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
        const int eh = std::min(frame_h - S(4), state->edit_line_h + S(2));
        const int ew = std::max(1, static_cast<int>(f.right - f.left) - 2 * inset_x);
        const int ex = f.left + inset_x;
        const int ey = f.top + (frame_h - eh) / 2;
        MoveWindow(edit, ex, ey, ew, std::max(1, eh), FALSE);
        EnableWindow(edit, row.enabled ? TRUE : FALSE);
    }
}

int caption_button_at(const OptionsState* state, POINT pt)
{
    if (point_in(state->rc_close, pt))
        return 2;
    if (point_in(state->rc_min, pt))
        return 1;
    return 0;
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
        if (row.kind == RowKind::Assoc && point_in(row.hit, pt))
            return row.id;
    }
    return R_NONE;
}

// ---- Live apply helpers ------------------------------------------------------

double read_edit_double(HWND edit, double fallback);
int read_edit_int(HWND edit, int fallback);

bool commit_edits(OptionsState* state, bool rewrite)
{
    AppSettings& s = state->working;
    bool changed = false;
    const int fade = std::clamp(read_edit_int(state->edits[0], s.fade_seconds), 0, 30);
    if (fade != s.fade_seconds) {
        s.fade_seconds = fade;
        changed = true;
    }
    auto apply_double = [&](HWND edit, double& value) {
        const double parsed = std::clamp(read_edit_double(edit, value), -30.0, 30.0);
        if (parsed != value) {
            value = parsed;
            changed = true;
        }
    };
    apply_double(state->edits[1], s.replaygain_default_db);
    apply_double(state->edits[2], s.replaygain_preamp_analyse_db);
    apply_double(state->edits[3], s.replaygain_preamp_tags_db);
    if (rewrite) {
        set_edit_text_quiet(state, state->edits[0], format_int(s.fade_seconds));
        set_edit_text_quiet(state, state->edits[1], format_double(s.replaygain_default_db));
        set_edit_text_quiet(state, state->edits[2], format_double(s.replaygain_preamp_analyse_db));
        set_edit_text_quiet(state, state->edits[3], format_double(s.replaygain_preamp_tags_db));
    }
    return changed;
}

void sync_shortcut_settings(OptionsState* state)
{
    state->working.shortcut_start_menu = state->shortcut_start;
    state->working.shortcut_desktop = state->shortcut_desktop;
}

void notify_changed(OptionsState* state)
{
    sync_shortcut_settings(state);
    if (state->on_change)
        state->on_change(state->working);
}

void refresh_edit_font(OptionsState* state)
{
    if (state->edit_font) {
        DeleteObject(state->edit_font);
        state->edit_font = nullptr;
    }
    const int font_px = std::max(9, static_cast<int>(std::lround(state->fonts.body.pixel_size)));
    state->edit_font = CreateFontW(-font_px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                                   state->fonts.body.face.c_str());
    state->edit_line_h = line_height_for(state->edit_font);
    for (HWND edit : state->edits) {
        if (edit)
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(state->edit_font), TRUE);
    }
}

void resize_window_for_scale(OptionsState* state)
{
    if (!state->hwnd)
        return;
    const int cw = S_of(state, kWinW);
    const int ch = S_of(state, kWinH) + D_of(state, kCaptionH);
    RECT outer{ 0, 0, cw, ch };
    AdjustWindowRectExForDpi(&outer, kOptionsStyle, FALSE, 0, static_cast<UINT>(state->dpi));
    const int w = outer.right - outer.left;
    const int h = outer.bottom - outer.top;
    RECT rc{};
    GetWindowRect(state->hwnd, &rc);
    // Anchor the top-left corner so the zoom slider stays under the pointer
    // while dragging and the dialog grows/shrinks in place.
    int x = rc.left;
    int y = rc.top;
    HMONITOR mon = MonitorFromWindow(state->hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        x = std::clamp(x, static_cast<int>(mi.rcWork.left),
                       std::max(static_cast<int>(mi.rcWork.left),
                                static_cast<int>(mi.rcWork.right) - w));
        y = std::clamp(y, static_cast<int>(mi.rcWork.top),
                       std::max(static_cast<int>(mi.rcWork.top),
                                static_cast<int>(mi.rcWork.bottom) - h));
    }
    SetWindowPos(state->hwnd, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}

int snap_zoom(int zoom)
{
    zoom = std::clamp(zoom, 70, 130);
    const int snapped = static_cast<int>(std::lround(static_cast<double>(zoom) / 5.0)) * 5;
    return std::clamp(snapped, 70, 130);
}

int zoom_from_track_x(const RECT& track, int x)
{
    const int width = std::max(1, static_cast<int>(track.right - track.left));
    const double frac = std::clamp(
        static_cast<double>(x - track.left) / static_cast<double>(width), 0.0, 1.0);
    return snap_zoom(70 + static_cast<int>(std::lround(frac * 60.0)));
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

void refresh_caption_icon(OptionsState* state)
{
    if (state->caption_icon) {
        DestroyIcon(state->caption_icon);
        state->caption_icon = nullptr;
    }
    const int px = std::max(16, D_of(state, 16));
    state->caption_icon = create_themed_app_icon(state->theme, px);
}

void apply_visual_state(OptionsState* state, bool fonts_changed)
{
    if (fonts_changed) {
        state->fonts = make_ui_fonts(state->dpi, state->working.zoom_percent);
        state->font_factor = ui_font_scale_from_fonts(state->fonts, state->dpi);
        resize_window_for_scale(state);
    }
    refresh_edit_font(state);
    state->theme = load_theme(state->working.theme_mode);
    refresh_caption_icon(state);
    if (state->edit_brush)
        DeleteObject(state->edit_brush);
    state->edit_brush = CreateSolidBrush(state->theme.control);
    apply_window_theme(state->hwnd, state->theme);
    layout_dialog(state);
    InvalidateRect(state->hwnd, nullptr, TRUE);
    for (HWND edit : state->edits) {
        if (edit)
            InvalidateRect(edit, nullptr, TRUE);
    }
    UpdateWindow(state->hwnd);
    for (HWND edit : state->edits) {
        if (edit && IsWindowVisible(edit))
            UpdateWindow(edit);
    }
}

void set_zoom_live(OptionsState* state, int zoom)
{
    zoom = snap_zoom(zoom);
    if (zoom == state->working.zoom_percent)
        return;
    state->working.zoom_percent = zoom;
    notify_changed(state);
    apply_visual_state(state, true);
}

// ---- Painting ---------------------------------------------------------------

void draw_switch(Canvas& canvas, const RECT& rect, bool on, bool enabled, const Theme& theme)
{
    const COLORREF track = on && enabled ? theme.accent : theme.track;
    const COLORREF border = on && enabled ? theme.accent : theme.border;
    canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, (rect.bottom - rect.top) / 2, track,
                 border);
    const int cy = (rect.top + rect.bottom) / 2;
    const int knob_r = (rect.bottom - rect.top) * 3 / 10;
    const int cx = on && enabled ? rect.right - (rect.bottom - rect.top) / 2
                                 : rect.left + (rect.bottom - rect.top) / 2;
    canvas.fill_circle(cx, cy, knob_r, RGB(255, 255, 255));
}

void paint_dialog(OptionsState* state, HDC dc)
{
    RECT cr{};
    GetClientRect(state->hwnd, &cr);
    const int w = cr.right - cr.left;
    const int h = cr.bottom - cr.top;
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
    {
        canvas.fill_rect(0, 0, w, state->rc_caption.bottom - 1, theme.bg);
        canvas.fill_rect(0, state->rc_caption.bottom - 1, w, state->rc_caption.bottom,
                         theme.border);
        if (state->caption_icon) {
            canvas.sync_gdi();
            DrawIconEx(canvas.dc(), state->rc_icon.left - canvas.origin_x(),
                       state->rc_icon.top - canvas.origin_y(), state->caption_icon,
                       state->rc_icon.right - state->rc_icon.left,
                       state->rc_icon.bottom - state->rc_icon.top, 0, nullptr, DI_NORMAL);
            GdiFlush();
        }
        RECT tr{ state->rc_icon.right + S(8), 0, state->rc_min.left - S(8),
                 state->rc_caption.bottom };
        if (tr.right > tr.left)
            canvas.text(state->caption_font, L"Options", tr, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text);

        const bool min_hot = state->caption_hover == 1;
        const bool min_down = state->caption_pressed == 1 && min_hot;
        if (min_down) {
            canvas.fill_rect(state->rc_min.left, state->rc_min.top, state->rc_min.right,
                             state->rc_min.bottom, style_press_fill(theme));
        } else if (min_hot) {
            canvas.fill_rect(state->rc_min.left, state->rc_min.top, state->rc_min.right,
                             state->rc_min.bottom, style_hover_fill(theme));
        }
        canvas.text(state->fonts.icons_small, L"\uE921", state->rc_min, DT_CENTER,
                    min_hot ? theme.text : theme.text2);

        const bool close_hot = state->caption_hover == 2;
        const bool close_down = state->caption_pressed == 2 && close_hot;
        if (close_down) {
            canvas.fill_rect(state->rc_close.left, state->rc_close.top, state->rc_close.right,
                             state->rc_close.bottom, style_press_fill(theme));
        } else if (close_hot) {
            canvas.fill_rect(state->rc_close.left, state->rc_close.top, state->rc_close.right,
                             state->rc_close.bottom, theme.bad);
        }
        canvas.text(state->fonts.icons_small, L"\uE8BB", state->rc_close, DT_CENTER,
                    close_hot ? RGB(255, 255, 255) : theme.text2);
    }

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
                    L"Shown in the Windows \"Open with\" list for these formats.",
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

        if (row.kind == RowKind::Slider) {
            canvas.text(state->fonts.body, row.label, row.label_rect, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text);
            const int zoom = std::clamp(state->working.zoom_percent, 70, 130);
            canvas.text(state->fonts.body, std::to_wstring(zoom) + L"%", row.value_rect, DT_RIGHT,
                        theme.text);
            const RECT& track = row.slider_track;
            const int cy = (track.top + track.bottom) / 2;
            const int l = track.left;
            const int r = track.right;
            const double frac = static_cast<double>(zoom - 70) / 60.0;
            const int mid = l + static_cast<int>(std::lround(frac * (r - l)));
            const int half = std::max(1, S(2));
            canvas.round_fill(l, cy - half, r, cy + half, half, theme.track);
            if (mid > l)
                canvas.round_fill(l, cy - half, mid, cy + half, half, theme.accent);
            canvas.fill_circle(mid, cy, S(7), theme.accent);
            canvas.fill_circle(mid, cy, S(3), theme.bg);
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
            canvas.text(state->fonts.body, row.label, row.label_rect, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text);
            continue;
        }

        if (row.kind == RowKind::Assoc) {
            const int sz = S(16);
            const int cy = (row.hit.top + row.hit.bottom) / 2;
            const int cx = row.hit.left + S(4);
            if (row_checked(state, row.id)) {
                canvas.round_fill(cx, cy - sz / 2, cx + sz, cy + sz / 2, S(4), theme.accent);
                canvas.text(state->fonts.icons_small, L"\uE73E",
                            RECT{ cx, cy - sz / 2, cx + sz, cy + sz / 2 }, DT_CENTER,
                            theme.on_accent);
            } else {
                canvas.boxed(cx, cy - sz / 2, cx + sz, cy + sz / 2, S(4), theme.control,
                             theme.border);
            }
            canvas.text(state->fonts.body, row.label, row.label_rect, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text);
            continue;
        }

        canvas.text(state->fonts.body, row.label, row.label_rect, DT_LEFT | DT_END_ELLIPSIS, fg);
        if (!row.desc.empty()) {
            canvas.text(state->fonts.small, row.desc, row.desc_rect, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text2);
        }
        if (row.switch_rect.right > row.switch_rect.left) {
            draw_switch(canvas, row.switch_rect, row_checked(state, row.id), enabled, theme);
        }
        if (row.edit_frame.right > row.edit_frame.left) {
            const int edit_index = edit_index_for_row(row.id);
            const bool focused = edit_index >= 0 && state->edits[edit_index] &&
                                 GetFocus() == state->edits[edit_index];
            const int thickness = focused ? std::max(1, S(2)) : 1;
            canvas.ring(row.edit_frame.left, row.edit_frame.top, row.edit_frame.right,
                        row.edit_frame.bottom, S(4), thickness,
                        focused ? theme.accent : theme.border, theme.control);
            const wchar_t* suffix = row.id == R_FADE_EN ? L"sec" : L"dB";
            canvas.text(state->fonts.small, suffix, row.suffix_rect, DT_RIGHT,
                        enabled ? theme.text2 : style_disabled(theme));
        }
    }
    canvas.end(0, 0);
}

double read_edit_double(HWND edit, double fallback)
{
    if (!edit)
        return fallback;
    wchar_t buf[64] = {};
    GetWindowTextW(edit, buf, static_cast<int>(std::size(buf)));
    wchar_t* end = nullptr;
    const double value = std::wcstod(buf, &end);
    return end == buf ? fallback : value;
}

int read_edit_int(HWND edit, int fallback)
{
    if (!edit)
        return fallback;
    wchar_t buf[64] = {};
    GetWindowTextW(edit, buf, static_cast<int>(std::size(buf)));
    wchar_t* end = nullptr;
    const long value = std::wcstol(buf, &end, 10);
    return end == buf ? fallback : static_cast<int>(value);
}

LRESULT CALLBACK edit_subclass_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam,
                                    UINT_PTR id, DWORD_PTR ref)
{
    auto* state = reinterpret_cast<OptionsState*>(ref);
    if (msg == WM_KEYDOWN && state) {
        if (wparam == VK_RETURN) {
            // Enter takes the field value and drops focus from the edit so the
            // blinking caret stops and the value shows as committed.
            if (commit_edits(state, true))
                notify_changed(state);
            if (state->hwnd) {
                SetFocus(state->hwnd);
                InvalidateRect(state->hwnd, nullptr, FALSE);
                UpdateWindow(state->hwnd);
            }
            return 0;
        }
        if (wparam == VK_ESCAPE) {
            const bool changed = commit_edits(state, true);
            if (changed)
                notify_changed(state);
            PostMessageW(state->hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
    } else if (msg == WM_CHAR && (wparam == L'\r' || wparam == L'\n' || wparam == 27)) {
        return 0;
    } else if (msg == WM_ERASEBKGND && state && state->edit_brush) {
        // Visual-styles EDIT ignores WM_CTLCOLOREDIT brushes (stays white in
        // dark theme); erase with the theme brush ourselves.
        RECT rc{};
        GetClientRect(hwnd, &rc);
        FillRect(reinterpret_cast<HDC>(wparam), &rc, state->edit_brush);
        return 1;
    } else if (msg == WM_SETFOCUS || msg == WM_KILLFOCUS) {
        if (state && state->hwnd)
            InvalidateRect(state->hwnd, nullptr, FALSE);
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, edit_subclass_proc, id);
    }
    return DefSubclassProc(hwnd, msg, wparam, lparam);
}

void request_close(OptionsState* state)
{
    if (state->hwnd)
        PostMessageW(state->hwnd, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK options_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam)
{
    auto* state = reinterpret_cast<OptionsState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        state = static_cast<OptionsState*>(create->lpCreateParams);
        if (state) {
            state->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        }
    }
    if (!state)
        return DefWindowProcW(hwnd, msg, wparam, lparam);

    switch (msg) {
    case WM_NCHITTEST: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        ScreenToClient(hwnd, &pt);
        if (caption_button_at(state, pt))
            return HTCLIENT;
        if (point_in(state->rc_caption, pt))
            return HTCAPTION;
        return HTCLIENT;
    }
    case WM_GETMINMAXINFO: {
        auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
        if (info) {
            const int cw = S_of(state, kWinW);
            const int ch = S_of(state, kWinH) + D_of(state, kCaptionH);
            RECT outer{ 0, 0, cw, ch };
            AdjustWindowRectExForDpi(&outer, kOptionsStyle, FALSE, 0,
                                     static_cast<UINT>(state->dpi));
            info->ptMinTrackSize.x = outer.right - outer.left;
            info->ptMinTrackSize.y = outer.bottom - outer.top;
            info->ptMaxTrackSize = info->ptMinTrackSize;
        }
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((wparam & 0xFFF0) == SC_MAXIMIZE)
            return 0;
        if ((wparam & 0xFFF0) == SC_CLOSE) {
            request_close(state);
            return 0;
        }
        break;
    case WM_SIZE:
        layout_dialog(state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC dc = BeginPaint(hwnd, &ps);
        paint_dialog(state, dc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        SetBkColor(dc, state->theme.control);
        SetTextColor(dc, msg == WM_CTLCOLOREDIT ? state->theme.text
                                                : style_disabled(state->theme));
        SetBkMode(dc, OPAQUE);
        return reinterpret_cast<LRESULT>(state->edit_brush);
    }
    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        const int code = HIWORD(wparam);
        if (id >= 2000 && id < 2004) {
            if (code == EN_CHANGE && !state->suppress_edit_events) {
                if (commit_edits(state, false))
                    notify_changed(state);
            } else if (code == EN_KILLFOCUS) {
                if (commit_edits(state, true))
                    notify_changed(state);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        if (state->slider_drag) {
            set_zoom_live(state, zoom_from_x(state, pt.x));
            state->hover_row = R_ZOOM;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        bool repaint = false;
        const int cap = state->caption_pressed == 0 ? caption_button_at(state, pt)
                                                    : state->caption_pressed;
        if (cap != state->caption_hover) {
            state->caption_hover = cap;
            repaint = true;
        }
        const int hot =
            state->pressed_row == R_NONE ? row_at_point(state, pt) : state->pressed_row;
        if (hot != state->hover_row) {
            state->hover_row = hot;
            repaint = true;
        }
        if (repaint)
            InvalidateRect(hwnd, nullptr, FALSE);
        if (!state->tracking) {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = hwnd;
            if (TrackMouseEvent(&track))
                state->tracking = true;
        }
        return 0;
    }
    case WM_MOUSELEAVE:
        state->tracking = false;
        if (state->pressed_row == R_NONE && state->caption_pressed == 0 &&
            (state->hover_row != R_NONE || state->caption_hover != 0)) {
            state->hover_row = R_NONE;
            state->caption_hover = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        const int cap = caption_button_at(state, pt);
        if (cap != 0) {
            SetFocus(hwnd);
            state->caption_pressed = cap;
            state->caption_hover = cap;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        for (const Row& row : state->rows) {
            if (row.kind == RowKind::Slider && point_in(row.slider_hit, pt)) {
                SetFocus(hwnd);
                state->slider_drag = true;
                state->drag_slider_track_screen = row.slider_track;
                POINT tl{ row.slider_track.left, 0 };
                POINT br{ row.slider_track.right, 0 };
                ClientToScreen(hwnd, &tl);
                ClientToScreen(hwnd, &br);
                state->drag_slider_track_screen.left = tl.x;
                state->drag_slider_track_screen.right = br.x;
                state->hover_row = row.id;
                state->pressed_row = row.id;
                SetCapture(hwnd);
                set_zoom_live(state, zoom_from_x(state, pt.x));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        // Clicking the frame around an edit focuses it instead of toggling a row.
        for (const Row& row : state->rows) {
            if (row.edit_frame.right > row.edit_frame.left && point_in(row.edit_frame, pt)) {
                const int edit_index = edit_index_for_row(row.id);
                HWND edit = edit_index >= 0 ? state->edits[edit_index] : nullptr;
                if (edit && IsWindowEnabled(edit))
                    SetFocus(edit);
                return 0;
            }
        }
        SetFocus(hwnd);
        const int hit = row_at_point(state, pt);
        state->hover_row = hit;
        if (hit != R_NONE) {
            state->pressed_row = hit;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        if (state->caption_pressed != 0) {
            const int pressed = state->caption_pressed;
            state->caption_pressed = 0;
            if (GetCapture() == hwnd)
                ReleaseCapture();
            if (caption_button_at(state, pt) == pressed) {
                if (pressed == 1)
                    ShowWindow(hwnd, SW_MINIMIZE);
                else
                    request_close(state);
            }
            state->caption_hover = caption_button_at(state, pt);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (state->slider_drag) {
            const int zoom = zoom_from_x(state, pt.x);
            state->slider_drag = false;
            state->pressed_row = R_NONE;
            if (GetCapture() == hwnd)
                ReleaseCapture();
            set_zoom_live(state, zoom);
            state->hover_row = row_at_point(state, pt);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        const int pressed = state->pressed_row;
        state->pressed_row = R_NONE;
        if (GetCapture() == hwnd)
            ReleaseCapture();
        if (pressed != R_NONE && row_at_point(state, pt) == pressed) {
            if (pressed >= R_ASSOC0 && pressed < R_ASSOC0 + kAssocCount) {
                toggle_row(state, pressed);
                const int index = pressed - R_ASSOC0;
                set_ext_association(kAssocExts[index],
                                    state->assoc[static_cast<size_t>(index)]);
                shell_integration::ensure_openwith_registration();
            } else {
                const bool theme_clicked = is_theme_option(pressed);
                const bool rg_clicked = pressed == R_RG_EN;
                toggle_row(state, pressed);
                if (theme_clicked) {
                    apply_visual_state(state, false);
                } else if (rg_clicked) {
                    layout_dialog(state);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    for (HWND edit : state->edits) {
                        if (edit)
                            InvalidateRect(edit, nullptr, TRUE);
                    }
                }
                if (pressed == R_SHORTCUT_START) {
                    state->shortcut_start =
                        shell_integration::apply_shortcut(true, state->shortcut_start);
                } else if (pressed == R_SHORTCUT_DESKTOP) {
                    state->shortcut_desktop =
                        shell_integration::apply_shortcut(false, state->shortcut_desktop);
                }
                notify_changed(state);
            }
        }
        state->hover_row = row_at_point(state, pt);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (state->slider_drag) {
            state->slider_drag = false;
            state->pressed_row = R_NONE;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (state->caption_pressed != 0) {
            state->caption_pressed = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (state->pressed_row != R_NONE) {
            state->pressed_row = R_NONE;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (state->hover_row == R_ZOOM) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
            if (delta != 0) {
                set_zoom_live(state, state->working.zoom_percent + (delta > 0 ? 5 : -5));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        return 0;
    case WM_KEYDOWN:
        if (wparam == VK_ESCAPE) {
            if (commit_edits(state, true))
                notify_changed(state);
            request_close(state);
        }
        return 0;
    case WM_CLOSE:
        if (commit_edits(state, true))
            notify_changed(state);
        DestroyWindow(hwnd);
        return 0;
    case WM_NCDESTROY:
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(nullptr));
        state->hwnd = nullptr;
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

void register_options_class()
{
    static bool registered = false;
    if (registered)
        return;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = options_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = kOptionsClass;
    RegisterClassExW(&wc);
    registered = true;
}

} // namespace

void show_options_dialog(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi,
                         const AppSettings& current,
                         const std::function<void(const AppSettings&)>& on_change)
{
    register_options_class();
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (dpi <= 0)
        dpi = 96;

    OptionsState state;
    state.theme = theme;
    state.fonts = fonts;
    state.dpi = dpi;
    state.caption_font = make_ui_font(12, 400, L"Segoe UI Variable Text", dpi);
    state.font_factor = ui_font_scale_from_fonts(fonts, dpi);
    state.working = current;
    state.on_change = on_change;
    for (int i = 0; i < kAssocCount; ++i) {
        state.assoc[static_cast<size_t>(i)] = ext_associated_with_us(kAssocExts[i]);
    }
    state.shortcut_start = shell_integration::shortcut_is_current(true);
    state.shortcut_desktop = shell_integration::shortcut_is_current(false);
    sync_shortcut_settings(&state);
    state.edit_brush = CreateSolidBrush(theme.control);
    refresh_edit_font(&state);
    refresh_caption_icon(&state);

    const int cw = S_of(&state, kWinW);
    const int ch = S_of(&state, kWinH) + D_of(&state, kCaptionH);
    RECT outer_rc{ 0, 0, cw, ch };
    AdjustWindowRectExForDpi(&outer_rc, kOptionsStyle, FALSE, 0, static_cast<UINT>(dpi));
    const int w = outer_rc.right - outer_rc.left;
    const int h = outer_rc.bottom - outer_rc.top;
    const bool has_owner = owner && IsWindow(owner);

    // Fixed-size borderless window with a custom caption (minimize/close,
    // maximize disabled), centred on the work area of the owner's monitor.
    int x = 0;
    int y = 0;
    HMONITOR mon = MonitorFromWindow(has_owner ? owner : GetDesktopWindow(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(mon, &mi)) {
        const int work_w = static_cast<int>(mi.rcWork.right - mi.rcWork.left);
        const int work_h = static_cast<int>(mi.rcWork.bottom - mi.rcWork.top);
        x = static_cast<int>(mi.rcWork.left) + (work_w - w) / 2;
        y = static_cast<int>(mi.rcWork.top) + (work_h - h) / 2;
    } else {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        x = work.left + ((work.right - work.left) - w) / 2;
        y = work.top + ((work.bottom - work.top) - h) / 2;
    }

    HWND hwnd = CreateWindowExW(0, kOptionsClass, L"Options", kOptionsStyle, x, y, w, h, owner,
                                nullptr, instance, &state);
    if (!hwnd) {
        if (state.caption_icon)
            DestroyIcon(state.caption_icon);
        if (state.edit_brush)
            DeleteObject(state.edit_brush);
        if (state.edit_font)
            DeleteObject(state.edit_font);
        return;
    }
    state.hwnd = hwnd;
    apply_window_theme(hwnd, theme);

    auto make_edit = [&](int index, const std::wstring& value) {
        state.edits[index] = CreateWindowExW(
            0, L"EDIT", value.c_str(),
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL | ES_LEFT, 0, 0, 10, 10, hwnd,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(2000 + index)), instance, nullptr);
        HWND edit = state.edits[index];
        if (edit) {
            SendMessageW(edit, WM_SETFONT, reinterpret_cast<WPARAM>(state.edit_font), TRUE);
            SetWindowSubclass(edit, edit_subclass_proc, 1,
                              reinterpret_cast<DWORD_PTR>(&state));
        }
        return edit;
    };
    make_edit(0, format_int(state.working.fade_seconds));
    make_edit(1, format_double(state.working.replaygain_default_db));
    make_edit(2, format_double(state.working.replaygain_preamp_analyse_db));
    make_edit(3, format_double(state.working.replaygain_preamp_tags_db));

    layout_dialog(&state);

    // Subwindow behaviour: the owner stays enabled so the main window can be
    // used and clicked while Options stays open; the owned popup stays above
    // its owner and comes back to the front when clicked.
    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    SetForegroundWindow(hwnd);
    if (state.edits[0])
        SetFocus(state.edits[0]);

    bool quit_requested = false;
    while (IsWindow(hwnd) && !quit_requested) {
        MSG msg{};
        const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
        if (got <= 0) {
            if (got == 0)
                PostQuitMessage(static_cast<int>(msg.wParam));
            quit_requested = true;
            break;
        }
        if ((msg.hwnd == hwnd || IsChild(hwnd, msg.hwnd)) && IsDialogMessageW(hwnd, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    if (state.caption_icon)
        DestroyIcon(state.caption_icon);
    if (state.edit_brush)
        DeleteObject(state.edit_brush);
    if (state.edit_font)
        DeleteObject(state.edit_font);
}
