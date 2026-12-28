#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "options_dialog.h"
#include "app_version.h"
#include "core/update_check.h"
#include "dialog_chrome.h"
#include "gfx.h"
#include "platform/util.h"
#include "text.h"
#include "themed_edit.h"
#include "theme.h"
#include "ui_style.h"

// Internal shared types, constants, and declarations for the Options dialog.
// Global-scope so the split translation units and the unity-included test
// harness all see the exact same symbols.

// Distinct in dev mode so App's FindWindow cannot raise the installed
// app's Options window (and vice versa).
inline const wchar_t* options_class()
{
    return lm_dev_mode() ? L"LightMusic-DEV.OptionsWindow" : L"LightMusic.OptionsWindow";
}
inline constexpr UINT kAssocRefreshMessage = WM_APP + 41;
inline constexpr UINT kUpdateNotifyMessage = WM_APP + 42;
inline constexpr int kAssocCount = 10;
inline const wchar_t* const kAssocExts[kAssocCount] = {
    L".mp3", L".flac", L".wav", L".aac", L".m4a", L".wma", L".mp2", L".ogg", L".opus", L".aiff",
};

enum RowId {
    R_LOGVOL,
    R_FADE_EN,
    R_THEME_SYS,
    R_THEME_LIGHT,
    R_THEME_DARK,
    R_ZOOM,
    R_NUMBERED_FIRST,
    R_RG_EN,
    R_RG_DEFAULT,
    R_RG_ANALYSE,
    R_RG_USE_TAGS,
    R_RG_ALBUM,
    R_TRAY,
    R_SHORTCUT_START,
    R_SHORTCUT_DESKTOP,
    R_CUE_REPLACE,
    R_CUE_ADD,
    R_CUE_IGNORE,
    R_ASSOC0, // association rows take R_ASSOC0..R_ASSOC0+kAssocCount-1: keep buttons clear of that range
    R_ASSOC_ALL = R_ASSOC0 + kAssocCount,
    R_AUTOPLAY_YT,
    R_UPDATE,
    R_NONE = -1,
};

enum class RowKind { Toggle, Edit, EditToggle, Segmented, Slider, Assoc, Update };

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
    RECT action_rect{};
    RECT progress_rect{};
    bool enabled = true;
};

struct Card {
    RECT rect{};
    std::wstring section;
    int last_row = -1;
};

// Logical dialog geometry (see layout_dialog for the two-column grid).
inline constexpr int kWinW = 760;
inline constexpr int kWinH = 660;
inline constexpr int kCaptionH = 36;
inline constexpr int kCaptionButtonW = 46;
inline constexpr int kPad = 16;
inline constexpr int kColGap = 12;
inline constexpr int kCardGap = 10;
inline constexpr DWORD kOptionsStyle = WS_POPUP | WS_CLIPCHILDREN;
inline constexpr int kCardTop = 10;
inline constexpr int kSectionH = 16;
inline constexpr int kSectionGap = 4;
inline constexpr int kRowH = 46;
inline constexpr int kCardBottom = 8;
inline constexpr int kRowInset = 16;
inline constexpr int kSwitchW = 40;
inline constexpr int kSwitchH = 20;
inline constexpr int kEditH = 30;
inline constexpr int kEditW = 56;

enum class UpdatePhase {
    Idle,
    Checking,
    UpToDate,
    Available,
    Downloading,
    Ready,
    Installing,
    Error,
    DevDisabled,
};

struct UpdateJob {
    std::mutex mutex;
    std::atomic<bool> cancel{ false };
    UpdatePhase phase = UpdatePhase::Checking;
    UpdateRelease release;
    std::wstring error;
    std::wstring installer_path;
    uint64_t received = 0;
    uint64_t total = 0;
};

struct OptionsState {
    HWND hwnd = nullptr;
    HWND edits[4] = { nullptr, nullptr, nullptr, nullptr }; // fade, rg default, preamp analyse, preamp tags
    ThemedEdit edit_helper;
    double font_factor = 1.0;
    Theme theme;
    UiFonts fonts;
    UiFont caption_font; // native title-bar size, independent of app zoom
    int dpi = 96;
    AppSettings working;
    std::function<void(const AppSettings&)> on_change;
    UpdatePhase update_phase = UpdatePhase::Idle;
    UpdateRelease update_release;
    std::wstring update_error;
    std::wstring update_installer_path;
    uint64_t update_received = 0;
    uint64_t update_total = 0;
    std::shared_ptr<UpdateJob> update_job;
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
    DialogChrome chrome;
    DialogChromeHit chrome_hover = DialogChromeHit::None;
    DialogChromeHit chrome_pressed = DialogChromeHit::None;
    bool tracking = false;
    RECT rc_assoc_desc{};
    RECT rc_hint{};
    HICON caption_icon = nullptr;
    // Windowless render size (tests harness only): when hwnd is null,
    // layout/paint use these instead of GetClientRect.
    int render_w = 0;
    int render_h = 0;
};

// ---- Model / edit metadata (options_dialog.cpp) -----------------------------
std::wstring format_int(int value);
std::wstring format_double(double value);
std::wstring format_edit_value(const OptionsState* state, int row_id);
const wchar_t* seg_label(int id);
bool row_checked(const OptionsState* state, int id);
bool row_edit_enabled(const OptionsState* state, const Row& row);
int edit_index_for_row(int row_id);

// ---- Layout / point helpers (options_dialog_layout.cpp) --------------------
int S_of(const OptionsState* state, int v);
int D_of(const OptionsState* state, int v);
void layout_dialog(OptionsState* state);
int row_at_point(const OptionsState* state, POINT pt);
int snap_zoom(int zoom);
int zoom_from_track_x(const RECT& track, int x);
int zoom_from_x(const OptionsState* state, int client_x);

// ---- Update state machine (options_dialog_update.cpp) ----------------------
bool update_button_enabled(const OptionsState* state);
bool update_button_primary(const OptionsState* state);
const wchar_t* update_button_label(const OptionsState* state);
std::wstring update_status_line(const OptionsState* state);
void sync_update_from_job(OptionsState* state);
void handle_update_action(OptionsState* state);
void cancel_update_on_close(OptionsState* state);

// ---- Paint (options_dialog_paint.cpp) --------------------------------------
void paint_dialog(OptionsState* state, HDC dc);
