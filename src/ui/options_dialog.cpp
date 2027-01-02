#include "options_dialog.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include "app_icon.h"
#include "app_version.h"
#include "assoc_support.h"
#include "core/profile.h"
#include "core/update_check.h"
#include "dialog_chrome.h"
#include "gfx.h"
#include "platform/profile_store.h"
#include "platform/shell_settings.h"
#include "platform/update_client.h"
#include "platform/util.h"
#include "shell_integration.h"
#include "text.h"
#include "themed_edit.h"
#include "win_foreground.h"

namespace {

// Distinct in dev mode so App's FindWindow cannot raise the installed
// app's Options window (and vice versa).
const wchar_t* options_class()
{
    return lm_dev_mode() ? L"LightMusic-DEV.OptionsWindow" : L"LightMusic.OptionsWindow";
}
constexpr UINT kAssocRefreshMessage = WM_APP + 41;
constexpr UINT kUpdateNotifyMessage = WM_APP + 42;
constexpr UINT kProfileNotifyMessage = WM_APP + 43;
constexpr UINT kShellNotifyMessage = WM_APP + 44;
constexpr UINT_PTR kProfileTimerId = 9;
constexpr UINT_PTR kProfileStatusTimerId = 10;
constexpr int kAssocCount = lm::assoc::kCount;
const auto& kAssocExts = lm::assoc::kExts;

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
    R_STARTUP,
    R_SHORTCUT_START,
    R_SHORTCUT_DESKTOP,
    R_CUE_REPLACE,
    R_CUE_ADD,
    R_CUE_IGNORE,
    R_SHELL_INTEGRATE,
    R_SHELL_ICONS,
    R_ASSOC0, // association rows take R_ASSOC0..R_ASSOC0+kAssocCount-1: keep buttons clear of that range
    R_ASSOC_ALL = R_ASSOC0 + kAssocCount,
    R_AUTOPLAY_YT,
    R_REC_SUBGENRE,
    R_REC_ERA,
    R_REC_DEFAULT,
    R_UPDATE,
    R_PROFILE,
    R_ABOUT,
    R_ABOUT_GITHUB,
    R_PAGE0, // R_PAGE0..R_PAGE0+OPTION_PAGE_COUNT-1: left page selector items
    R_NONE = -1,
};

enum OptionPage {
    PAGE_PLAYBACK = 0,
    PAGE_RECOMMENDATIONS,
    PAGE_APPEARANCE,
    PAGE_SYSTEM,
    PAGE_INTEGRATION,
    PAGE_PROFILE_ABOUT,
    OPTION_PAGE_COUNT
};

enum class RowKind {
    Toggle,
    Button,
    Edit,
    EditToggle,
    Segmented,
    Slider,
    Assoc,
    Update,
    Profile,
    About
};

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
    RECT secondary_rect{};
    RECT progress_rect{};
    RECT credit1{};
    RECT credit2{};
    bool enabled = true;
    // Shared action-row layout (Profile, Update, About): wrapped text lines
    // on the left and buttons on the right (or wrapped below when narrow).
    std::vector<std::wstring> label_lines;
    std::vector<std::wstring> desc_lines;
    std::vector<std::wstring> extra_lines;
    std::vector<RECT> label_line_rects;
    std::vector<RECT> desc_line_rects;
    std::vector<RECT> extra_line_rects;
    std::vector<std::wstring> credit_lines;
    std::vector<RECT> credit_line_rects;
    RECT text_block{};
    bool buttons_below = false;
};

struct Card {
    RECT rect{};
    RECT header_rect{};
    std::wstring section;
    int last_row = -1;
};

struct PageItem {
    RECT hit{};
    RECT text_rect{};
    std::wstring label;
    int page = 0;
};

// Logical dialog geometry: left page selector + one options page on the right.
constexpr int kWinW = 760;
constexpr int kWinH = 560;
constexpr int kCaptionH = 36;
constexpr int kCaptionButtonW = 46;
constexpr int kPad = 16;
constexpr int kColGap = 12;
constexpr int kSidebarW = 176;
constexpr int kPageItemH = 36;
constexpr int kPageItemGap = 2;
constexpr int kCardGap = 10;
constexpr DWORD kOptionsStyle = WS_POPUP | WS_CLIPCHILDREN;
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
constexpr wchar_t kAboutRepoLabel[] = L"LightMusic on GitHub";
constexpr wchar_t kAboutRepoUrl[] = L"https://github.com/LightSuite/LightMusic";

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

enum class ProfilePhase { Idle, Busy, Pending, Done, Error };

struct ProfileJob {
    std::mutex mutex;
    bool done = false;
    bool ok = false;
    bool is_export = false;
    std::wstring error;
    std::wstring status;
    std::wstring detail;
    std::wstring source_path;
    ProfileBundle bundle;
    ProfilePreview preview;
};

struct AssocJob {
    std::mutex mutex;
    unsigned seq = 0;
    bool enable = false;
    bool done = false;
    bool needs_confirmation = false;
    std::vector<shell_integration::ExtToggle> changes;
    std::vector<bool> states;
};

struct ShellJob {
    std::mutex mutex;
    unsigned seq = 0;
    bool integrate = false;
    bool icons = false;
    bool done = false;
    bool ok = false;
    std::wstring note;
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
    ProfilePhase profile_phase = ProfilePhase::Idle;
    std::shared_ptr<ProfileJob> profile_job;
    std::wstring profile_status;
    std::wstring profile_detail;
    ProfileBundle pending_bundle;
    std::wstring pending_source_path;
    int profile_spin = 0;
    ULONGLONG profile_flash_until = 0;
    int profile_hover_button = 0; // 1 = secondary/left (Export/Discard), 2 = primary/right (Import/Apply)
    bool skip_commit_on_close = false; // Apply already staged the imported profile
    std::array<bool, kAssocCount> assoc{};
    bool shortcut_start = false;
    bool shortcut_desktop = false;
    bool startup = false;
    bool assoc_busy = false;
    unsigned assoc_seq = 0;
    std::shared_ptr<AssocJob> assoc_job;
    std::wstring assoc_note;
    bool shell_integrate = true;
    bool shell_icons = true;
    bool shell_available = false;
    bool shell_busy = false;
    unsigned shell_seq = 0;
    std::shared_ptr<ShellJob> shell_job;
    std::wstring shell_note;
    bool suppress_edit_events = false;
    bool slider_drag = false;
    int slider_drag_id = R_NONE;
    RECT drag_slider_track_screen{};
    std::vector<Row> rows;
    std::vector<Card> cards;
    std::vector<RECT> separators;
    std::vector<PageItem> pages;
    RECT sidebar_rect{};
    int page = PAGE_PLAYBACK;
    int hover_row = R_NONE;
    int pressed_row = R_NONE;
    DialogChrome chrome;
    DialogChromeHit chrome_hover = DialogChromeHit::None;
    DialogChromeHit chrome_pressed = DialogChromeHit::None;
    bool tracking = false;
    RECT rc_assoc_desc{};
    HICON caption_icon = nullptr;
    // Windowless render size (tests harness only): when hwnd is null,
    // layout/paint use these instead of GetClientRect.
    int render_w = 0;
    int render_h = 0;
    ProfileImportRequest* import_out = nullptr;
};

std::wstring update_version_label(const OptionsState* state)
{
    const UpdateRelease& release = state->update_release;
    if (!release.tag.empty())
        return release.tag;
    if (!release.version.empty())
        return L"v" + release.version;
    return L"the update";
}

bool update_button_enabled(const OptionsState* state)
{
    switch (state->update_phase) {
    case UpdatePhase::Idle:
    case UpdatePhase::UpToDate:
    case UpdatePhase::Available:
    case UpdatePhase::Downloading:
    case UpdatePhase::Ready:
    case UpdatePhase::Error:
        return true;
    default:
        return false;
    }
}

bool update_button_primary(const OptionsState* state)
{
    return state->update_phase == UpdatePhase::Available || state->update_phase == UpdatePhase::Ready ||
           state->update_phase == UpdatePhase::Error;
}

const wchar_t* update_button_label(const OptionsState* state)
{
    switch (state->update_phase) {
    case UpdatePhase::Idle:
    case UpdatePhase::DevDisabled:
        return L"Check";
    case UpdatePhase::Checking:
        return L"Checking...";
    case UpdatePhase::UpToDate:
        return L"Check again";
    case UpdatePhase::Available:
        return L"Download";
    case UpdatePhase::Downloading:
        return L"Cancel";
    case UpdatePhase::Ready:
        return L"Install";
    case UpdatePhase::Installing:
        return L"Installing...";
    case UpdatePhase::Error:
        if (!state->update_installer_path.empty())
            return L"Install";
        if (state->update_release.found)
            return L"Download";
        return L"Retry";
    }
    return L"Check";
}

std::wstring update_status_line(const OptionsState* state)
{
    const std::wstring version = update_version_label(state);
    switch (state->update_phase) {
    case UpdatePhase::Idle:
        return L"Check GitHub for the latest version.";
    case UpdatePhase::Checking:
        return L"Checking for updates...";
    case UpdatePhase::UpToDate:
        return std::wstring(L"Up to date (v") + LIGHTMUSIC_VERSION_WIDE + L").";
    case UpdatePhase::Available: {
        std::wstring text = version + L" is available";
        if (state->update_release.size_bytes > 0) {
            wchar_t size[32] = {};
            swprintf(size, 32, L" (%.1f MB)", static_cast<double>(state->update_release.size_bytes) /
                                                   (1024.0 * 1024.0));
            text += size;
        }
        return text + L".";
    }
    case UpdatePhase::Downloading: {
        if (state->update_total > 0) {
            const uint64_t percent =
                std::min<uint64_t>(100, state->update_received * 100 / state->update_total);
            return L"Downloading " + version + L" - " + std::to_wstring(percent) + L"%";
        }
        return L"Downloading " + version;
    }
    case UpdatePhase::Ready:
        return version + L" is ready to install.";
    case UpdatePhase::Installing:
        return L"Installing " + version;
    case UpdatePhase::Error:
        return state->update_error.empty() ? L"Update failed." : state->update_error;
    case UpdatePhase::DevDisabled:
        return L"Updates are disabled in DEV mode.";
    }
    return std::wstring();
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

void refresh_assoc_flags(OptionsState* state)
{
    for (int i = 0; i < kAssocCount; ++i)
        state->assoc[static_cast<size_t>(i)] = ext_associated_with_us(kAssocExts[i]);
}

void start_assoc_apply(OptionsState* state, std::vector<shell_integration::ExtToggle> changes,
                       bool enable)
{
    if (!state->hwnd || state->assoc_busy || changes.empty())
        return;
    auto job = std::make_shared<AssocJob>();
    job->seq = ++state->assoc_seq;
    job->enable = enable;
    job->changes = changes;
    state->assoc_job = job;
    state->assoc_busy = true;
    const HWND hwnd = state->hwnd;
    std::thread([job, hwnd]() {
        const HRESULT com =
            CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        bool needs_confirmation = false;
        std::vector<bool> states = shell_integration::apply_associations(
            job->changes, /*interactive=*/true, &needs_confirmation);
        if (SUCCEEDED(com))
            CoUninitialize();
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->states = std::move(states);
            job->needs_confirmation = needs_confirmation;
            job->done = true;
        }
        PostMessageW(hwnd, kAssocRefreshMessage, static_cast<WPARAM>(job->seq), 0);
    }).detach();
}

void start_shell_apply(OptionsState* state)
{
    if (!state->hwnd || state->shell_busy || !state->shell_available)
        return;
    auto job = std::make_shared<ShellJob>();
    job->seq = ++state->shell_seq;
    job->integrate = state->shell_integrate;
    job->icons = state->shell_icons;
    state->shell_job = job;
    state->shell_busy = true;
    state->shell_note.clear();
    const HWND hwnd = state->hwnd;
    std::thread([job, hwnd]() {
        std::wstring note;
        const bool ok = lm::shellcfg::apply_shell_options(job->integrate, job->icons, L"", note);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->ok = ok;
            job->note = note;
            job->done = true;
        }
        PostMessageW(hwnd, kShellNotifyMessage, static_cast<WPARAM>(job->seq), 0);
    }).detach();
}

// ---- Row metadata -----------------------------------------------------------

const wchar_t* seg_label(int id)
{
    switch (id) {
    case R_THEME_SYS: return L"System";
    case R_THEME_LIGHT: return L"Light";
    case R_THEME_DARK: return L"Dark";
    case R_CUE_REPLACE: return L"Replace";
    case R_CUE_ADD: return L"Add both";
    case R_CUE_IGNORE: return L"Ignore";
    default: return L"";
    }
}

bool all_formats_associated(const OptionsState* state)
{
    for (int i = 0; i < kAssocCount; ++i) {
        if (!state->assoc[static_cast<size_t>(i)])
            return false;
    }
    return true;
}

bool row_checked(const OptionsState* state, int id)
{
    const AppSettings& s = state->working;
    switch (id) {
    case R_ASSOC_ALL: return all_formats_associated(state);
    case R_LOGVOL: return s.log_volume;
    case R_FADE_EN: return s.fade_enabled;
    case R_THEME_SYS: return s.theme_mode == 0;
    case R_THEME_LIGHT: return s.theme_mode == 1;
    case R_THEME_DARK: return s.theme_mode == 2;
    case R_CUE_REPLACE: return s.cue_import_mode == 1;
    case R_CUE_ADD: return s.cue_import_mode == 2;
    case R_CUE_IGNORE: return s.cue_import_mode == 0;
    case R_SHELL_INTEGRATE: return state->shell_integrate;
    case R_SHELL_ICONS: return state->shell_icons;
    case R_NUMBERED_FIRST: return s.sort_numbered_first;
    case R_RG_EN: return s.replaygain_enabled;
    case R_RG_ANALYSE: return s.replaygain_analyse_on_fly;
    case R_RG_USE_TAGS: return s.replaygain_use_tags;
    case R_RG_ALBUM: return s.replaygain_album_source;
    case R_AUTOPLAY_YT: return s.autoplay_youtube;
    case R_TRAY: return s.tray_enabled;
    case R_STARTUP: return state->startup;
    case R_SHORTCUT_START: return state->shortcut_start;
    case R_SHORTCUT_DESKTOP: return state->shortcut_desktop;
    default:
        if (id >= R_ASSOC0 && id < R_ASSOC0 + kAssocCount)
            return state->assoc[static_cast<size_t>(id - R_ASSOC0)];
        return false;
    }
}

// Numeric field of a row: follows the row's enabled state and, for combined
// edit+switch rows, its own switch (greyed like the ReplayGain dependents
// when the switch is off). The switch itself stays clickable when the row is
// enabled (e.g. enabling Fade between tracks from off).
bool row_edit_enabled(const OptionsState* state, const Row& row)
{
    if (!row.enabled)
        return false;
    if (row.kind == RowKind::EditToggle)
        return row_checked(state, row.id);
    return true;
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
    case R_CUE_REPLACE: s.cue_import_mode = 1; break;
    case R_CUE_ADD: s.cue_import_mode = 2; break;
    case R_CUE_IGNORE: s.cue_import_mode = 0; break;
    case R_NUMBERED_FIRST: s.sort_numbered_first = !s.sort_numbered_first; break;
    case R_RG_EN: s.replaygain_enabled = !s.replaygain_enabled; break;
    case R_RG_ANALYSE: s.replaygain_analyse_on_fly = !s.replaygain_analyse_on_fly; break;
    case R_RG_USE_TAGS: s.replaygain_use_tags = !s.replaygain_use_tags; break;
    case R_RG_ALBUM: s.replaygain_album_source = !s.replaygain_album_source; break;
    case R_AUTOPLAY_YT: s.autoplay_youtube = !s.autoplay_youtube; break;
    case R_TRAY: s.tray_enabled = !s.tray_enabled; break;
    case R_STARTUP: state->startup = !state->startup; break;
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

// Greedy word wrap for the shared action-row component. Returns at least one
// (possibly empty) line for non-empty paragraphs; breaks over-long words so a
// narrow column never overflows into the buttons.
std::vector<std::wstring> wrap_action_lines(const UiFont& font, const std::wstring& text,
                                            int max_width)
{
    std::vector<std::wstring> lines;
    if (text.empty())
        return lines;
    if (max_width <= 0) {
        lines.push_back(text);
        return lines;
    }
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t para_end = text.find(L'\n', pos);
        const bool has_para = para_end == std::wstring::npos;
        if (has_para)
            para_end = text.size();
        const std::wstring para = text.substr(pos, para_end - pos);
        if (para.empty()) {
            lines.push_back(L"");
        } else {
            size_t start = 0;
            while (start < para.size()) {
                while (start < para.size() && para[start] == L' ')
                    ++start;
                if (start >= para.size())
                    break;
                // Find the longest prefix that fits (break at spaces when
                // possible, else hard-break the word).
                size_t best = 0;
                size_t i = start;
                size_t last_space = std::wstring::npos;
                while (i < para.size()) {
                    if (para[i] == L' ')
                        last_space = i;
                    const std::wstring candidate = para.substr(start, i - start + 1);
                    if (text_measure(font, candidate).cx > max_width) {
                        if (last_space != std::wstring::npos && last_space > start)
                            best = last_space;
                        else
                            best = i;  // hard break at the overflowing char
                        break;
                    }
                    ++i;
                    best = i;
                }
                if (best <= start)
                    best = std::min(para.size(), start + 1);
                std::wstring line = para.substr(start, best - start);
                while (!line.empty() && line.back() == L' ')
                    line.pop_back();
                lines.push_back(line);
                start = best;
                while (start < para.size() && para[start] == L' ')
                    ++start;
            }
        }
        if (has_para)
            break;
        pos = para_end + 1;
    }
    if (lines.empty())
        lines.push_back(L"");
    return lines;
}

// ---- Layout (LightAPO Settings style: section cards, label+description rows,
// pill switches, segmented controls, two columns grouped by category). --------

void layout_dialog(OptionsState* state)
{
    int w = state->render_w;
    int h = state->render_h;
    if (state->hwnd) {
        RECT cr{};
        GetClientRect(state->hwnd, &cr);
        w = cr.right - cr.left;
        h = cr.bottom - cr.top;
    }
    auto S = [state](int v) { return S_of(state, v); };

    state->rows.clear();
    state->cards.clear();
    state->separators.clear();
    state->pages.clear();
    state->rc_assoc_desc = RECT{};
    if (state->page < 0 || state->page >= OPTION_PAGE_COUNT)
        state->page = PAGE_PLAYBACK;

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

    const int side_x = S(kPad);
    const int side_top = caption_h + S(kPad);
    const int side_w = S(kSidebarW);
    const int side_bottom = h - S(kPad);
    state->sidebar_rect = { side_x, side_top, side_x + side_w, side_bottom };
    {
        static const wchar_t* const labels[OPTION_PAGE_COUNT] = {
            L"Playback", L"Recommendations", L"Appearance", L"System", L"Integration",
            L"Profile & about",
        };
        const int item_h = S(kPageItemH);
        const int item_gap = S(kPageItemGap);
        const int px = side_x + S(8);
        const int pw = side_w - S(16);
        int py = side_top + S(8);
        for (int i = 0; i < OPTION_PAGE_COUNT; ++i) {
            PageItem item;
            item.page = i;
            item.label = labels[i];
            item.hit = { px, py, px + pw, py + item_h };
            item.text_rect = { px + S(12), py, px + pw - S(8), py + item_h };
            state->pages.push_back(item);
            py += item_h + item_gap;
        }
    }
    const int col_w = std::max(S(120), w - S(kPad) - (side_x + side_w + S(kColGap)));
    const int left_x = side_x + side_w + S(kColGap);
    int y_left = caption_h + S(kPad);

    auto inner_left = [&S](int col_x) { return col_x + S(kRowInset); };
    auto inner_right = [col_w, &S](int col_x) { return col_x + col_w - S(kRowInset); };

    auto begin_card = [&](int col_x, int& y, const wchar_t* section) {
        const int index = static_cast<int>(state->cards.size());
        Card card;
        card.rect = { col_x, y, col_x + col_w, y };
        card.header_rect = { col_x + S(kRowInset), y + S(kCardTop),
                             col_x + col_w - S(kRowInset),
                             y + S(kCardTop) + S(kSectionH) };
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

    auto add_button_row = [&](int card_index, int col_x, int& y, int id,
                              const wchar_t* label, const wchar_t* desc,
                              const wchar_t* button_label) {
        const int idx = push_row(card_index, col_x, y, RowKind::Button, id, label, desc, true);
        Row& r = state->rows[static_cast<size_t>(idx)];
        const int cy = (r.hit.top + r.hit.bottom) / 2;
        const int ir = inner_right(col_x);
        const int button_w = std::max(
            S(96), static_cast<int>(text_measure(state->fonts.button, button_label).cx) +
                       S(24));
        r.action_rect = { ir - button_w, cy - S(16), ir, cy + S(16) };
        const int tr = r.action_rect.left - S(12);
        const int lx = inner_left(col_x);
        r.label_rect = { lx, r.hit.top + S(3), tr, r.hit.top + S(23) };
        r.desc_rect = { lx, r.hit.top + S(23), tr, r.hit.top + S(41) };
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

    // Shared action row for Profile export/import, Application update and
    // About: wrapped text block on the left, equal-height (32 px, min 96 px)
    // buttons on the right vertically centered with the text block. When the
    // column is too narrow for both, buttons wrap below the text so text and
    // buttons can never overlap. All action buttons use secondary style.
    auto add_action_row = [&](int card_index, int col_x, int& y, RowKind kind, int id,
                              const std::wstring& title, const std::wstring& desc,
                              const std::wstring& extra, const UiFont& title_font,
                              const UiFont& desc_font, const UiFont& extra_font,
                              const std::vector<std::wstring>& button_labels, bool enabled,
                              int progress_mode) -> int {
        const int lx = inner_left(col_x);
        const int ir = inner_right(col_x);
        const int inner_w = std::max(1, ir - lx);
        const int btn_h = S(32);
        const int btn_gap = S(8);
        const int text_gap = S(12);
        const int title_lh = S(20);
        const int desc_lh = S(16);
        const int extra_lh = S(16);
        const int vgap = S(2);
        const size_t nbtn = button_labels.size();
        std::vector<int> bw(nbtn, S(96));
        int widest = S(96);
        for (size_t i = 0; i < nbtn; ++i) {
            bw[i] = std::max(S(96), static_cast<int>(
                                        text_measure(state->fonts.button, button_labels[i]).cx) +
                                        S(24));
            widest = std::max(widest, bw[i]);
        }
        if (kind == RowKind::Profile) {
            for (int& w : bw)
                w = widest;  // equal size for the stacked sibling actions
        }
        int total_btn = 0;
        for (size_t i = 0; i < nbtn; ++i)
            total_btn += bw[i];
        if (nbtn > 1)
            total_btn += btn_gap * static_cast<int>(nbtn - 1);
        const int min_text_w = S(180);
        const bool side = inner_w >= total_btn + text_gap + min_text_w;
        const int text_w = std::max(1, side ? inner_w - total_btn - text_gap : inner_w);

        std::vector<std::wstring> title_lines = wrap_action_lines(title_font, title, text_w);
        std::vector<std::wstring> desc_lines = wrap_action_lines(desc_font, desc, text_w);
        std::vector<std::wstring> extra_lines = wrap_action_lines(extra_font, extra, text_w);
        const int title_h = static_cast<int>(title_lines.size()) * title_lh;
        const int desc_h = static_cast<int>(desc_lines.size()) * desc_lh;
        const int extra_h = extra_lines.empty()
                                ? 0
                                : vgap + static_cast<int>(extra_lines.size()) * extra_lh;
        const int text_h = title_h + desc_h + extra_h;
        const int main_h = side ? std::max(text_h, btn_h) : text_h + (nbtn ? S(12) + btn_h : 0);
        const int progress_h = progress_mode ? S(14) : 0;
        const int content_top = y;
        const int content_h = main_h + progress_h;

        Row r;
        r.kind = kind;
        r.id = id;
        r.label = title;
        r.desc = desc;
        r.enabled = enabled;
        r.buttons_below = !side;
        r.hit = { lx, content_top, ir, content_top + content_h };
        const int text_x = lx;
        const int text_y = side ? content_top + (main_h - text_h) / 2 : content_top;
        r.text_block = { text_x, text_y, text_x + text_w, text_y + text_h };
        int ly = text_y;
        for (const std::wstring& line : title_lines) {
            r.label_lines.push_back(line);
            r.label_line_rects.push_back({ text_x, ly, text_x + text_w, ly + title_lh });
            ly += title_lh;
        }
        for (const std::wstring& line : desc_lines) {
            r.desc_lines.push_back(line);
            r.desc_line_rects.push_back({ text_x, ly, text_x + text_w, ly + desc_lh });
            ly += desc_lh;
        }
        if (!extra_lines.empty()) {
            ly += vgap;
            for (const std::wstring& line : extra_lines) {
                r.extra_lines.push_back(line);
                r.extra_line_rects.push_back({ text_x, ly, text_x + text_w, ly + extra_lh });
                ly += extra_lh;
            }
        }
        if (nbtn) {
            const int btn_top = side ? content_top + (main_h - btn_h) / 2
                                     : content_top + text_h + S(12);
            int bx = ir - total_btn;
            for (size_t i = 0; i < nbtn; ++i) {
                const RECT br{ bx, btn_top, bx + bw[i], btn_top + btn_h };
                if (nbtn == 1)
                    r.action_rect = br;
                else if (i == 0)
                    r.secondary_rect = br;
                else
                    r.action_rect = br;
                bx += bw[i] + btn_gap;
            }
        }
        if (progress_mode) {
            const int py = content_top + main_h + S(10);
            r.progress_rect = { lx, py, ir, py + S(4) };
        }
        const int idx = static_cast<int>(state->rows.size());
        state->rows.push_back(std::move(r));
        state->cards[static_cast<size_t>(card_index)].last_row = idx;
        y = content_top + content_h;
        return idx;
    };

    switch (state->page) {
    case PAGE_PLAYBACK: {
        const int card = begin_card(left_x, y_left, L"PLAYBACK");
        add_toggle(card, left_x, y_left, R_LOGVOL, L"Logarithmic volume control",
                   L"Finer volume control at low levels.");
        add_edit_row(card, left_x, y_left, RowKind::EditToggle, R_FADE_EN, L"Fade between tracks",
                     L"Fade out and in on track change.", L"sec", true, true);
        add_toggle(card, left_x, y_left, R_AUTOPLAY_YT, L"Recommended for you (YouTube)",
                   L"Show recommendations and continue at queue end.");
        end_card(card, y_left);
        const int rg_card = begin_card(left_x, y_left, L"REPLAYGAIN");
        // (Recommendation weights live on their own high-weight page.)
        const bool rg_on = state->working.replaygain_enabled;
        add_toggle(rg_card, left_x, y_left, R_RG_EN, L"ReplayGain normalization",
                   L"Match loudness between tracks during playback.");
        add_edit_row(rg_card, left_x, y_left, RowKind::Edit, R_RG_DEFAULT, L"Default value",
                     L"Used when a file has no ReplayGain value.", L"dB", rg_on, false);
        add_edit_row(rg_card, left_x, y_left, RowKind::EditToggle, R_RG_ANALYSE,
                     L"Analyse on the fly", L"Preamp offset in dB.", L"dB", rg_on, true);
        add_edit_row(rg_card, left_x, y_left, RowKind::EditToggle, R_RG_USE_TAGS,
                     L"Use values from tags", L"Preamp offset in dB.", L"dB", rg_on, true);
        add_toggle(rg_card, left_x, y_left, R_RG_ALBUM, L"Use album gain when available",
                   L"Prefer album gain over track gain.", rg_on);
        end_card(rg_card, y_left);
        break;
    }
    case PAGE_RECOMMENDATIONS: {
        const int card = begin_card(left_x, y_left, L"RECOMMENDATION BALANCE");
        add_slider(card, left_x, y_left, R_REC_SUBGENRE, L"Subgenre weight");
        add_slider(card, left_x, y_left, R_REC_ERA, L"Era weight");
        add_button_row(card, left_x, y_left, R_REC_DEFAULT, L"Default balance",
                       L"LightMusic default (era-aware) active.", L"Default");
        end_card(card, y_left);
        break;
    }
    case PAGE_APPEARANCE: {
        const int card = begin_card(left_x, y_left, L"APPEARANCE");
        add_segmented(card, left_x, y_left, L"Theme", R_THEME_SYS, R_THEME_LIGHT, R_THEME_DARK);
        add_slider(card, left_x, y_left, R_ZOOM, L"Zoom level");
        add_toggle(card, left_x, y_left, R_NUMBERED_FIRST, L"Numbered items first",
                   L"Vol 1, Vol 2... before unnumbered specials.");
        end_card(card, y_left);
        break;
    }
    case PAGE_SYSTEM: {
        const int card = begin_card(left_x, y_left, L"SYSTEM");
        add_segmented(card, left_x, y_left, L"Cue sheets", R_CUE_REPLACE, R_CUE_ADD,
                      R_CUE_IGNORE);
        add_toggle(card, left_x, y_left, R_TRAY, L"Show tray icon",
                   L"Keep the LightMusic icon in the system tray.");
        add_toggle(card, left_x, y_left, R_STARTUP, L"Start with Windows",
                   L"Start minimized in the tray at sign-in.");
        add_toggle(card, left_x, y_left, R_SHORTCUT_START, L"Start menu shortcut",
                   L"Add LightMusic to the Windows Start menu.");
        add_toggle(card, left_x, y_left, R_SHORTCUT_DESKTOP, L"Desktop shortcut",
                   L"Add a LightMusic shortcut on the Desktop.");
        end_card(card, y_left);
        break;
    }
    case PAGE_INTEGRATION: {
        const int card = begin_card(left_x, y_left, L"FILE ASSOCIATIONS");
        const int lx = inner_left(left_x);
        const int ir = inner_right(left_x);
        state->rc_assoc_desc = { lx, y_left, ir, y_left + S(18) };
        y_left += S(18) + S(6);
        {
            const int all_h = S(24);
            Row all;
            all.kind = RowKind::Assoc;
            all.id = R_ASSOC_ALL;
            all.label = L"Select all";
            all.hit = { lx, y_left, ir, y_left + all_h };
            all.label_rect = { lx + S(26), y_left, ir, y_left + all_h };
            state->rows.push_back(all);
            y_left += all_h + S(2);
        }
        const int col_gap = S(8);
        const int cell_w = (ir - lx - col_gap * 2) / 3;
        const int cell_h = S(24);
        for (int i = 0; i < kAssocCount; ++i) {
            const int col = i % 3;
            const int row_index = i / 3;
            Row row;
            row.kind = RowKind::Assoc;
            row.id = R_ASSOC0 + i;
            row.assoc_index = i;
            row.label = kAssocExts[i];
            const int cx = lx + col * (cell_w + col_gap);
            const int cy = y_left + row_index * cell_h;
            row.hit = { cx, cy, cx + cell_w, cy + cell_h };
            row.label_rect = { cx + S(26), cy, cx + cell_w, cy + cell_h };
            state->rows.push_back(row);
        }
        y_left += cell_h * 4;
        end_card(card, y_left);
        {
            const int ex_card = begin_card(left_x, y_left, L"EXPLORER");
            const bool shell_enabled = state->shell_available && !state->shell_busy;
            const wchar_t* integrate_desc =
                !state->shell_available
                    ? L"Installed build required for Explorer menu"
                    : (state->shell_note.empty()
                           ? L"Add LightMusic to the Explorer context menu."
                           : state->shell_note.c_str());
            add_toggle(ex_card, left_x, y_left, R_SHELL_INTEGRATE, L"Integrate with Explorer",
                       integrate_desc, shell_enabled);
            add_toggle(ex_card, left_x, y_left, R_SHELL_ICONS, L"Icons in context menu",
                       L"Show icons in the Explorer context menu.", shell_enabled);
            end_card(ex_card, y_left);
        }
        break;
    }
    case PAGE_PROFILE_ABOUT: {
        const int lx = inner_left(left_x);
        const int ir = inner_right(left_x);
        auto push_card = [&](const wchar_t* section) {
            const int index = static_cast<int>(state->cards.size());
            Card c;
            c.rect = { left_x, y_left, left_x + col_w, y_left };
            c.section = section;
            c.header_rect = { lx, y_left + S(16), ir, y_left + S(16) + S(kSectionH) };
            state->cards.push_back(c);
            y_left = c.header_rect.bottom + S(8);
            return index;
        };

        // ---- Profile & Update card (shared action-row component) ----------
        const int card = push_card(L"PROFILE & UPDATE");
        const bool busy = state->profile_phase == ProfilePhase::Busy;
        const bool pending = state->profile_phase == ProfilePhase::Pending;
        const std::wstring export_label = pending ? L"Discard" : L"Export...";
        const std::wstring import_label = pending ? L"Apply" : L"Import...";
        // Status line lives below the profile description, only while a
        // completion/error flash is active (hidden in Idle/Pending/Busy).
        const bool show_status =
            (state->profile_phase == ProfilePhase::Done ||
             state->profile_phase == ProfilePhase::Error) &&
            !state->profile_status.empty();
        add_action_row(card, left_x, y_left, RowKind::Profile, R_PROFILE,
                       L"Profile export / import",
                       L"Settings, playlists, radio, YouTube and history.",
                       show_status ? state->profile_status : L"",
                       state->fonts.body, state->fonts.small, state->fonts.small_strong,
                       { export_label, import_label }, !busy, busy ? 1 : 0);
        // Equal space above and below the divider (16 px logical each).
        y_left += S(16);
        state->separators.push_back({ lx, y_left, ir, y_left + 1 });
        y_left += 1 + S(16);
        add_action_row(card, left_x, y_left, RowKind::Update, R_UPDATE,
                       L"Application update", update_status_line(state), L"",
                       state->fonts.body, state->fonts.small, state->fonts.small,
                       { update_button_label(state) }, update_button_enabled(state),
                       state->update_phase == UpdatePhase::Downloading ? 2 : 0);
        y_left += S(16);
        state->cards[static_cast<size_t>(card)].rect.bottom = y_left;
        y_left += S(kCardGap);

        // ---- About & Credits card -----------------------------------------
        const int about_card = push_card(L"ABOUT & CREDITS");
        const int about_idx =
            add_action_row(about_card, left_x, y_left, RowKind::About, R_ABOUT,
                           std::wstring(L"LightMusic ") + LIGHTMUSIC_VERSION_WIDE,
                           L"Created by Daniel Khadour \u00B7 MIT License", L"",
                           state->fonts.body_strong, state->fonts.small_strong,
                           state->fonts.small, { kAboutRepoLabel }, true, 0);
        Row& about_row = state->rows[static_cast<size_t>(about_idx)];
        const std::wstring credits =
            L"Audio decoding: Windows Media Foundation, stb_vorbis, libopus/opusfile, "
            L"libogg. YouTube: yt-dlp.";
        about_row.credit_lines =
            wrap_action_lines(state->fonts.small, credits, std::max(1, ir - lx));
        y_left += S(10);
        for (size_t i = 0; i < about_row.credit_lines.size(); ++i) {
            about_row.credit_line_rects.push_back(
                { lx, y_left, ir, y_left + S(16) });
            y_left += S(16);
        }
        about_row.credit1 = { lx, about_row.credit_line_rects.empty()
                                      ? y_left
                                      : about_row.credit_line_rects.front().top,
                              ir, y_left };
        y_left += S(16);
        state->cards[static_cast<size_t>(about_card)].rect.bottom = y_left;
        y_left += S(kCardGap);
        break;
    }
    default:
        break;
    }

    // Place EDIT children vertically centred inside their painted frames and
    // hide the ones that belong to a non-active page.
    bool edit_shown[4] = { false, false, false, false };
    for (const Row& row : state->rows) {
        if (row.edit_frame.right <= row.edit_frame.left)
            continue;
        const int edit_index = edit_index_for_row(row.id);
        HWND edit = edit_index >= 0 ? state->edits[edit_index] : nullptr;
        if (!edit)
            continue;
        edit_shown[edit_index] = true;
        const RECT& f = row.edit_frame;
        const int inset_x = S(8);
        const int frame_h = static_cast<int>(f.bottom - f.top);
        const int eh = std::min(frame_h - S(4), state->edit_helper.line_height() + S(2));
        const int ew = std::max(1, static_cast<int>(f.right - f.left) - 2 * inset_x);
        const int ex = f.left + inset_x;
        const int ey = f.top + (frame_h - eh) / 2;
        MoveWindow(edit, ex, ey, ew, std::max(1, eh), FALSE);
        EnableWindow(edit, row_edit_enabled(state, row) ? TRUE : FALSE);
        ShowWindow(edit, SW_SHOWNA);
    }
    for (int i = 0; i < 4; ++i) {
        if (!edit_shown[i] && state->edits[i])
            ShowWindow(state->edits[i], SW_HIDE);
    }
}

int profile_button_at(const OptionsState* state, POINT pt);
void request_close(OptionsState* state);

int row_at_point(const OptionsState* state, POINT pt)
{
    for (const PageItem& item : state->pages) {
        if (point_in(item.hit, pt))
            return R_PAGE0 + item.page;
    }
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
        if (row.kind == RowKind::Button) {
            if (point_in(row.action_rect, pt))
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
        if (row.kind == RowKind::Profile) {
            if (profile_button_at(state, pt) != 0)
                return row.id;
            continue;
        }
        if (row.kind == RowKind::About) {
            if (point_in(row.action_rect, pt))
                return R_ABOUT_GITHUB;
            continue;
        }
        if (row.kind == RowKind::Assoc && !state->assoc_busy && point_in(row.hit, pt))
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
    state->edit_helper.set_font(state->fonts.body);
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

int slider_percent_from_x(const OptionsState* state, int id, int client_x)
{
    RECT track{};
    int x = client_x;
    if (state->slider_drag && state->slider_drag_id == id) {
        POINT pt{ client_x, 0 };
        ClientToScreen(state->hwnd, &pt);
        x = pt.x;
        track = state->drag_slider_track_screen;
    } else {
        bool found = false;
        for (const Row& row : state->rows) {
            if (row.kind == RowKind::Slider && row.id == id) {
                track = row.slider_track;
                found = true;
                break;
            }
        }
        if (!found)
            return -1;
    }
    const double frac = slider_fraction_at(x, track);
    return snap_step(static_cast<int>(std::lround(frac * 100.0)), 5, 0, 100);
}

void set_recommend_pct_live(OptionsState* state, int subgenre_pct)
{
    const int value = std::clamp(subgenre_pct, 0, 100);
    const bool changed = value != state->working.recommend_subgenre_pct ||
                         !state->working.recommend_custom_balance;
    state->working.recommend_subgenre_pct = value;
    state->working.recommend_custom_balance = true;
    if (changed)
        notify_changed(state);
}

void set_recommend_default_live(OptionsState* state)
{
    const bool changed = state->working.recommend_custom_balance ||
                         state->working.recommend_subgenre_pct !=
                             kRecommendSubgenreDefaultPct;
    state->working.recommend_custom_balance = false;
    state->working.recommend_subgenre_pct = kRecommendSubgenreDefaultPct;
    if (changed)
        notify_changed(state);
}

void drag_weight_live(OptionsState* state, int id, int client_x)
{
    const int pct = slider_percent_from_x(state, id, client_x);
    if (pct < 0)
        return;
    set_recommend_pct_live(state, id == R_REC_ERA ? 100 - pct : pct);
}

void refresh_caption_icon(OptionsState* state)
{
    if (state->caption_icon) {
        DestroyIcon(state->caption_icon);
        state->caption_icon = nullptr;
    }
    const int px = std::max(16, D_of(state, 20));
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
    state->edit_helper.set_theme(state->theme);
    apply_window_theme(state->hwnd, state->theme);
    apply_rounded_corners(state->hwnd);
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

// ---- In-app update flow (check -> download -> install) -----------------------

void sync_update_from_job(OptionsState* state)
{
    const std::shared_ptr<UpdateJob> job = state->update_job;
    if (!job)
        return;
    std::lock_guard<std::mutex> lock(job->mutex);
    state->update_phase = job->phase;
    if (job->release.found)
        state->update_release = job->release;
    state->update_error = job->error;
    if (!job->installer_path.empty())
        state->update_installer_path = job->installer_path;
    state->update_received = job->received;
    state->update_total = job->total;
}

void start_update_check(OptionsState* state)
{
    if (!state->hwnd || lm_dev_mode())
        return;
    auto job = std::make_shared<UpdateJob>();
    job->phase = UpdatePhase::Checking;
    state->update_job = job;
    state->update_phase = UpdatePhase::Checking;
    state->update_error.clear();
    state->update_release = UpdateRelease{};
    state->update_installer_path.clear();
    state->update_received = 0;
    state->update_total = 0;
    const HWND hwnd = state->hwnd;
    std::thread([job, hwnd]() {
        UpdateRelease release;
        std::wstring error;
        const bool ok = fetch_latest_release(release, error);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            if (job->cancel.load())
                return;
            if (ok) {
                job->release = release;
                job->phase = update_is_newer(LIGHTMUSIC_VERSION_WIDE, release.version)
                                 ? UpdatePhase::Available
                                 : UpdatePhase::UpToDate;
            } else {
                job->phase = UpdatePhase::Error;
                job->error = error.empty() ? L"Could not check for updates." : error;
            }
        }
        PostMessageW(hwnd, kUpdateNotifyMessage, 0, 0);
    }).detach();
}

void start_update_download(OptionsState* state)
{
    if (!state->hwnd || !state->update_release.found)
        return;
    const std::wstring dest = update_download_path(state->update_release);
    if (dest.empty()) {
        state->update_phase = UpdatePhase::Error;
        state->update_error = L"Could not create the update download folder.";
        return;
    }
    auto job = std::make_shared<UpdateJob>();
    job->phase = UpdatePhase::Downloading;
    job->release = state->update_release;
    job->total = state->update_release.size_bytes;
    state->update_job = job;
    state->update_phase = UpdatePhase::Downloading;
    state->update_error.clear();
    state->update_installer_path.clear();
    state->update_received = 0;
    state->update_total = job->total;
    const HWND hwnd = state->hwnd;
    std::thread([job, hwnd, dest]() {
        uint64_t last_post = 0;
        auto on_progress = [&](uint64_t received, uint64_t total) -> bool {
            if (job->cancel.load())
                return false;
            const uint64_t now = GetTickCount64();
            const bool post = last_post == 0 || now - last_post >= 80;
            if (now - last_post >= 80)
                last_post = now;
            {
                std::lock_guard<std::mutex> lock(job->mutex);
                job->received = received;
                job->total = total > 0 ? total : job->release.size_bytes;
            }
            if (post)
                PostMessageW(hwnd, kUpdateNotifyMessage, 0, 0);
            return true;
        };
        std::wstring error;
        const bool ok = download_update_installer(job->release, dest, on_progress, error);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            if (job->cancel.load())
                return;
            if (ok) {
                job->phase = UpdatePhase::Ready;
                job->installer_path = dest;
            } else {
                job->phase = UpdatePhase::Error;
                job->error = error.empty() ? L"Download failed." : error;
            }
        }
        PostMessageW(hwnd, kUpdateNotifyMessage, 0, 0);
    }).detach();
}

void start_update_install(OptionsState* state)
{
    if (!state->hwnd || state->update_installer_path.empty())
        return;
    const std::wstring dir = exe_dir();
    if (dir.empty() || !file_exists(state->update_installer_path)) {
        state->update_phase = UpdatePhase::Error;
        state->update_error = L"The downloaded installer is no longer available.";
        return;
    }
    const std::wstring params =
        L"--unattended --relaunch --no-shortcuts --no-assoc --dir \"" + dir + L"\"";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS;
    sei.lpVerb = L"runas";
    sei.lpFile = state->update_installer_path.c_str();
    sei.lpParameters = params.c_str();
    sei.lpDirectory = dir.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) {
        const DWORD error = GetLastError();
        state->update_phase = UpdatePhase::Error;
        state->update_error = error == ERROR_CANCELLED
                                  ? L"Administrator permission was declined."
                                  : L"Could not start the update installer.";
        return;
    }
    auto job = std::make_shared<UpdateJob>();
    job->phase = UpdatePhase::Installing;
    job->release = state->update_release;
    job->installer_path = state->update_installer_path;
    state->update_job = job;
    state->update_phase = UpdatePhase::Installing;
    state->update_error.clear();
    HANDLE process = sei.hProcess;
    const HWND hwnd = state->hwnd;
    if (process) {
        std::thread([job, hwnd, process]() {
            const DWORD waited = WaitForSingleObject(process, 10u * 60u * 1000u);
            DWORD code = 0;
            if (waited == WAIT_OBJECT_0)
                GetExitCodeProcess(process, &code);
            CloseHandle(process);
            bool failed = false;
            if (waited == WAIT_OBJECT_0 && code != 0) {
                std::lock_guard<std::mutex> lock(job->mutex);
                if (!job->cancel.load()) {
                    job->phase = UpdatePhase::Error;
                    job->error = L"Update installer failed (exit code " +
                                 std::to_wstring(code) + L").";
                    failed = true;
                }
            }
            if (failed)
                PostMessageW(hwnd, kUpdateNotifyMessage, 0, 0);
        }).detach();
    }
}

void cancel_update_download(OptionsState* state)
{
    if (state->update_job)
        state->update_job->cancel.store(true);
    state->update_job.reset();
    state->update_phase =
        state->update_release.found &&
                update_is_newer(LIGHTMUSIC_VERSION_WIDE, state->update_release.version)
            ? UpdatePhase::Available
            : UpdatePhase::Idle;
    state->update_received = 0;
    state->update_total = state->update_release.size_bytes;
    state->update_error.clear();
}

void handle_update_action(OptionsState* state)
{
    if (lm_dev_mode())
        return;
    switch (state->update_phase) {
    case UpdatePhase::Idle:
    case UpdatePhase::UpToDate:
        start_update_check(state);
        break;
    case UpdatePhase::Available:
        start_update_download(state);
        break;
    case UpdatePhase::Downloading:
        cancel_update_download(state);
        break;
    case UpdatePhase::Ready:
        start_update_install(state);
        break;
    case UpdatePhase::Error:
        if (!state->update_installer_path.empty())
            start_update_install(state);
        else if (state->update_release.found)
            start_update_download(state);
        else
            start_update_check(state);
        break;
    default:
        break;
    }
}

void cancel_update_on_close(OptionsState* state)
{
    if (state->update_job && state->update_phase != UpdatePhase::Installing)
        state->update_job->cancel.store(true);
}

// ---- Profile export / staged import ----------------------------------------

std::wstring profile_idle_status()
{
    return L"Export or import your profile.";
}

std::wstring profile_idle_detail()
{
    return L"Settings, playlists, radio, YouTube and history.";
}

bool profile_busy(const OptionsState* state)
{
    return state->profile_phase == ProfilePhase::Busy;
}

const Row* profile_row(const OptionsState* state)
{
    for (const Row& row : state->rows) {
        if (row.kind == RowKind::Profile)
            return &row;
    }
    return nullptr;
}

int profile_button_at(const OptionsState* state, POINT pt)
{
    const Row* row = profile_row(state);
    if (!row)
        return 0;
    if (point_in(row->secondary_rect, pt))
        return 1;
    if (point_in(row->action_rect, pt))
        return 2;
    return 0;
}

void set_profile_timer(OptionsState* state, bool on)
{
    if (!state->hwnd)
        return;
    if (on)
        SetTimer(state->hwnd, kProfileTimerId, 80, nullptr);
    else
        KillTimer(state->hwnd, kProfileTimerId);
}

void reset_profile_to_idle(OptionsState* state)
{
    state->profile_phase = ProfilePhase::Idle;
    state->profile_status.clear();
    state->profile_detail.clear();
    state->profile_flash_until = 0;
    state->pending_bundle = ProfileBundle{};
    state->pending_source_path.clear();
    state->profile_job.reset();
    set_profile_timer(state, false);
    if (state->hwnd)
        KillTimer(state->hwnd, kProfileStatusTimerId);
}

void show_profile_result(OptionsState* state, bool error, const wchar_t* message)
{
    state->profile_phase = error ? ProfilePhase::Error : ProfilePhase::Done;
    state->profile_status = message ? message : L"";
    state->profile_detail.clear();
    state->profile_flash_until = GetTickCount64() + 2500;
    if (state->hwnd)
        SetTimer(state->hwnd, kProfileStatusTimerId, 200, nullptr);
}

void sync_profile_from_job(OptionsState* state)
{
    const std::shared_ptr<ProfileJob> job = state->profile_job;
    if (!job)
        return;
    bool done = false;
    bool ok = false;
    bool is_export = false;
    std::wstring error;
    std::wstring status;
    std::wstring detail;
    std::wstring source;
    ProfileBundle bundle;
    ProfilePreview preview;
    {
        std::lock_guard<std::mutex> lock(job->mutex);
        done = job->done;
        if (!done)
            return;
        ok = job->ok;
        is_export = job->is_export;
        error = job->error;
        status = job->status;
        detail = job->detail;
        source = job->source_path;
        if (!is_export && ok) {
            bundle = job->bundle;
            preview = job->preview;
        }
    }
    state->profile_job.reset();
    set_profile_timer(state, false);
    (void)status;
    (void)detail;
    (void)error;
    if (is_export) {
        if (ok)
            show_profile_result(state, false, L"Profile exported.");
        else
            show_profile_result(state, true, L"Profile export failed.");
    } else {
        if (ok) {
            state->profile_phase = ProfilePhase::Pending;
            state->pending_bundle = std::move(bundle);
            state->pending_source_path = source;
            state->profile_status.clear();
            state->profile_detail.clear();
            state->profile_flash_until = 0;
            (void)preview;
        } else {
            show_profile_result(state, true, L"Profile import failed.");
        }
    }
}

void start_profile_export(OptionsState* state)
{
    if (!state->hwnd || profile_busy(state))
        return;
    std::wstring initial = L"LightMusic-profile.lmprofile";
    const KnownFolders known = current_known_folders();
    if (!known.documents.empty() && profile_path_is_dir(known.documents))
        initial = join_path(known.documents, initial);
    std::vector<wchar_t> file(4096, L'\0');
    lstrcpynW(file.data(), initial.c_str(), static_cast<int>(file.size()));
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = state->hwnd;
    ofn.lpstrFilter = L"LightMusic profile (*.lmprofile)\0*.lmprofile\0All files (*.*)\0*.*\0\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = file.data();
    ofn.nMaxFile = static_cast<DWORD>(file.size());
    ofn.lpstrDefExt = L"lmprofile";
    ofn.lpstrTitle = L"Export LightMusic profile";
    ofn.Flags = OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn))
        return;
    const std::wstring target = file.data();
    const AppSettings settings = state->working;
    const std::wstring data_dir = app_data_dir();
    auto job = std::make_shared<ProfileJob>();
    job->is_export = true;
    state->profile_job = job;
    state->profile_phase = ProfilePhase::Busy;
    state->profile_status.clear();
    state->profile_detail.clear();
    state->profile_flash_until = 0;
    state->profile_spin = 0;
    set_profile_timer(state, true);
    if (state->hwnd)
        InvalidateRect(state->hwnd, nullptr, FALSE);
    const HWND hwnd = state->hwnd;
    std::thread([job, settings, data_dir, target, hwnd]() {
        std::wstring error;
        std::wstring status;
        bool ok = false;
        const ProfileBundle bundle =
            collect_profile_bundle(settings, data_dir, LIGHTMUSIC_VERSION_WIDE);
        if (write_profile_file(target, bundle, error)) {
            ok = true;
            status = L"Profile exported.";
        }
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->ok = ok;
            job->error = error;
            job->status = status;
            job->detail = target;
            job->done = true;
        }
        if (hwnd)
            PostMessageW(hwnd, kProfileNotifyMessage, 0, 0);
    }).detach();
}

void start_profile_import(OptionsState* state)
{
    if (!state->hwnd || profile_busy(state))
        return;
    std::vector<wchar_t> file(4096, L'\0');
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = state->hwnd;
    ofn.lpstrFilter = L"LightMusic profile (*.lmprofile)\0*.lmprofile\0All files (*.*)\0*.*\0\0";
    ofn.nFilterIndex = 1;
    ofn.lpstrFile = file.data();
    ofn.nMaxFile = static_cast<DWORD>(file.size());
    ofn.lpstrTitle = L"Import LightMusic profile";
    ofn.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&ofn))
        return;
    const std::wstring source = file.data();
    const KnownFolders known = current_known_folders();
    auto job = std::make_shared<ProfileJob>();
    job->is_export = false;
    job->source_path = source;
    state->profile_job = job;
    state->profile_phase = ProfilePhase::Busy;
    state->profile_status.clear();
    state->profile_detail.clear();
    state->profile_flash_until = 0;
    state->profile_spin = 0;
    set_profile_timer(state, true);
    if (state->hwnd)
        InvalidateRect(state->hwnd, nullptr, FALSE);
    const HWND hwnd = state->hwnd;
    std::thread([job, source, known, hwnd]() {
        ProfileBundle bundle;
        std::wstring error;
        bool ok = read_profile_file(source, bundle, error);
        ProfilePreview preview;
        if (ok)
            preview = preview_profile_bundle(bundle, known);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->ok = ok;
            job->error = error;
            job->detail = source;
            if (ok) {
                job->bundle = std::move(bundle);
                job->preview = std::move(preview);
            }
            job->done = true;
        }
        if (hwnd)
            PostMessageW(hwnd, kProfileNotifyMessage, 0, 0);
    }).detach();
}

void discard_pending_profile(OptionsState* state)
{
    reset_profile_to_idle(state);
    if (state->hwnd)
        InvalidateRect(state->hwnd, nullptr, FALSE);
}

void handle_profile_action(OptionsState* state, POINT pt)
{
    if (profile_busy(state))
        return;
    const int button = profile_button_at(state, pt);
    if (button == 1) {
        if (state->profile_phase == ProfilePhase::Pending)
            discard_pending_profile(state);
        else
            start_profile_export(state);
    } else if (button == 2) {
        if (state->profile_phase == ProfilePhase::Pending) {
            // Explicit confirm (standard): stage the import and close Options right away so the
            // main window applies and reflects the imported profile immediately.
            if (state->import_out) {
                resolve_staged_import_on_close(true, state->pending_bundle,
                                               state->pending_source_path, false,
                                               *state->import_out);
            }
            state->skip_commit_on_close = true;
            state->profile_phase = ProfilePhase::Done;
            state->profile_status.clear();
            state->profile_detail.clear();
            state->profile_flash_until = 0;
            state->pending_bundle = ProfileBundle{};
            state->pending_source_path.clear();
            if (state->hwnd) {
                InvalidateRect(state->hwnd, nullptr, FALSE);
                request_close(state);
            }
        } else {
            start_profile_import(state);
        }
    }
}

// ---- Painting ---------------------------------------------------------------

// Button-like labels share one baseline rule: Canvas::text always centers the
// DirectWrite line box in the control rect, which places the cap/x-height body
// of the font at the control's vertical center for every label. A per-label
// descender nudge shifted descender strings (Export..., Import..., Apply,
// Discard, sidebar pages) up by 2 px and left their body visibly high; keep
// the single metric-based centering instead so all labels align optically.
void paint_button_text(Canvas& canvas, const UiFont& font, const std::wstring& label, RECT rect,
                       UINT align, COLORREF color)
{
    canvas.text(font, label, rect, align, color);
}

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
    // Action-row buttons (Export/Import/Discard/Apply, Check/Download/...,
    // GitHub) all share one secondary neutral style; none uses accent fill.
    auto paint_option_button = [&](const RECT& rect, const std::wstring& label, bool enabled,
                                   bool hot, bool down) {
        const int radius = S(4);
        if (!enabled)
            canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, radius, theme.control,
                         theme.border);
        else
            canvas.boxed(rect.left, rect.top, rect.right, rect.bottom, radius,
                         style_neutral_fill(theme, hot, down), theme.border);
        paint_button_text(canvas, state->fonts.button, label, rect, DT_CENTER,
                          !enabled ? style_disabled(theme) : theme.text);
    };

    // Custom caption: app icon left, title, minimize/close buttons right.
    paint_dialog_chrome(canvas, theme, state->caption_font, state->fonts.icons_small,
                        state->chrome, L"Options", state->caption_icon, state->chrome_hover,
                        state->chrome_pressed);

    // Left page selector.
    if (state->sidebar_rect.right > state->sidebar_rect.left) {
        const RECT& sb = state->sidebar_rect;
        canvas.boxed(sb.left, sb.top, sb.right, sb.bottom, S(8), theme.card, theme.border);
        for (const PageItem& item : state->pages) {
            const bool selected = item.page == state->page;
            const bool hot = state->hover_row == R_PAGE0 + item.page;
            if (selected) {
                const COLORREF fill = state->pressed_row == R_PAGE0 + item.page && hot
                                          ? style_accent_pressed(theme)
                                          : theme.accent;
                canvas.boxed(item.hit.left, item.hit.top, item.hit.right, item.hit.bottom,
                             S(6), fill, fill);
            } else if (hot) {
                canvas.boxed(item.hit.left, item.hit.top, item.hit.right, item.hit.bottom,
                             S(6), theme.control, theme.control);
            }
            paint_button_text(canvas, state->fonts.body, item.label, item.text_rect,
                              DT_LEFT | DT_END_ELLIPSIS,
                              selected ? theme.on_accent : theme.text);
        }
    }

    // Cards and section headers.
    for (const Card& card : state->cards) {
        canvas.boxed(card.rect.left, card.rect.top, card.rect.right, card.rect.bottom, S(8),
                     theme.card, theme.border);
        canvas.text(state->fonts.small_strong, card.section, card.header_rect,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text2);
    }

    // File associations hint / busy status.
    if (state->rc_assoc_desc.right > state->rc_assoc_desc.left) {
        const wchar_t* hint =
            state->assoc_busy
                ? L"Applying association changes..."
                : (!state->assoc_note.empty()
                       ? state->assoc_note.c_str()
                       : L"Click a format to make LightMusic its default app.");
        canvas.text(state->fonts.small, hint, state->rc_assoc_desc,
                    DT_LEFT | DT_END_ELLIPSIS, theme.text2);
    }

    // Row separators.
    for (const RECT& sep : state->separators) {
        canvas.fill_rect(sep.left, sep.top, sep.right, sep.bottom, theme.border);
    }

    // Rows.
    for (const Row& row : state->rows) {
        const bool enabled = row.enabled;
        const COLORREF fg = enabled ? theme.text : style_disabled(theme);

        // Shared painted action-row component (Profile, Update, About):
        // wrapped title/description/status lines on the left, buttons on the
        // right (or wrapped below when the layout stacked them).
        auto paint_action_text = [&](const std::vector<std::wstring>& lines,
                                     const std::vector<RECT>& rects, const UiFont& font,
                                     COLORREF color) {
            for (size_t i = 0; i < lines.size() && i < rects.size(); ++i)
                canvas.text(font, lines[i], rects[i], DT_LEFT | DT_END_ELLIPSIS, color);
        };
        if (row.kind == RowKind::Profile) {
            paint_action_text(row.label_lines, row.label_line_rects, state->fonts.body,
                              theme.text);
            paint_action_text(row.desc_lines, row.desc_line_rects, state->fonts.small,
                              theme.text2);
            const ProfilePhase phase = state->profile_phase;
            const COLORREF status_color = phase == ProfilePhase::Error ? theme.bad : theme.accent;
            paint_action_text(row.extra_lines, row.extra_line_rects,
                              state->fonts.small_strong, status_color);
            const bool busy = phase == ProfilePhase::Busy;
            const bool pending = phase == ProfilePhase::Pending;
            const std::wstring secondary_label = pending ? L"Discard" : L"Export...";
            const std::wstring primary_label = pending ? L"Apply" : L"Import...";
            const bool secondary_enabled = !busy;
            const bool primary_enabled = !busy;
            const bool hot_sec = secondary_enabled && state->profile_hover_button == 1;
            const bool hot_pri = primary_enabled && state->profile_hover_button == 2;
            paint_option_button(row.secondary_rect, secondary_label, secondary_enabled,
                                hot_sec, false);
            paint_option_button(row.action_rect, primary_label, primary_enabled, hot_pri,
                                false);
            if (busy && row.progress_rect.right > row.progress_rect.left) {
                const int radius = S(2);
                canvas.round_fill(row.progress_rect.left, row.progress_rect.top,
                                  row.progress_rect.right, row.progress_rect.bottom, radius,
                                  theme.control);
                const int track_w = static_cast<int>(row.progress_rect.right - row.progress_rect.left);
                const int seg = std::max(1, track_w / 3);
                const int span = track_w + seg;
                const int pos = (state->profile_spin * std::max(1, track_w / 24)) % span;
                const int seg_l = static_cast<int>(row.progress_rect.left) - seg + pos;
                const int seg_r = seg_l + seg;
                const int draw_l = std::max(static_cast<int>(row.progress_rect.left), seg_l);
                const int draw_r = std::min(static_cast<int>(row.progress_rect.right), seg_r);
                if (draw_r > draw_l) {
                    canvas.round_fill(draw_l, row.progress_rect.top, draw_r, row.progress_rect.bottom,
                                      radius, theme.accent);
                }
            }
            continue;
        }

        if (row.kind == RowKind::About) {
            paint_action_text(row.label_lines, row.label_line_rects, state->fonts.body_strong,
                              theme.text);
            paint_action_text(row.desc_lines, row.desc_line_rects, state->fonts.small_strong,
                              theme.text);
            paint_action_text(row.credit_lines, row.credit_line_rects, state->fonts.small,
                              theme.text2);
            const bool hot = row.enabled && state->hover_row == R_ABOUT_GITHUB;
            const bool down = hot && state->pressed_row == R_ABOUT_GITHUB;
            paint_option_button(row.action_rect, kAboutRepoLabel, row.enabled, hot, down);
            continue;
        }

        if (row.kind == RowKind::Update) {
            const bool action_enabled = update_button_enabled(state);
            paint_action_text(row.label_lines, row.label_line_rects, state->fonts.body,
                              theme.text);
            const bool is_error = state->update_phase == UpdatePhase::Error;
            paint_action_text(row.desc_lines, row.desc_line_rects, state->fonts.small,
                              is_error ? theme.bad : theme.text2);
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
            paint_option_button(row.action_rect, update_button_label(state), action_enabled,
                                hot, down);
            continue;
        }

        if (row.kind == RowKind::Button) {
            canvas.text(state->fonts.body, row.label, row.label_rect, DT_LEFT | DT_END_ELLIPSIS,
                        theme.text);
            const wchar_t* desc =
                state->working.recommend_custom_balance
                    ? L"Custom weights active · click Default to restore."
                    : L"LightMusic default (era-aware) active.";
            canvas.text(state->fonts.small, desc, row.desc_rect,
                        DT_LEFT | DT_END_ELLIPSIS, theme.text2);
            const bool hot = state->hover_row == row.id;
            const bool down = state->pressed_row == row.id && hot;
            paint_option_button(row.action_rect, L"Default", true, hot, down);
            continue;
        }

        if (row.kind == RowKind::Slider) {
            int shown = 0;
            double frac = 0.0;
            bool slider_enabled = true;
            if (row.id == R_ZOOM) {
                const int zoom = std::clamp(state->working.zoom_percent, 90, 110);
                shown = zoom;
                frac = static_cast<double>(zoom - 90) / 20.0;
            } else if (!state->working.recommend_custom_balance) {
                slider_enabled = false;
            } else {
                const int sub = std::clamp(state->working.recommend_subgenre_pct, 0, 100);
                shown = row.id == R_REC_ERA ? 100 - sub : sub;
                frac = static_cast<double>(shown) / 100.0;
            }
            canvas.text(state->fonts.body, row.label, row.label_rect, DT_LEFT | DT_END_ELLIPSIS,
                        slider_enabled ? theme.text : theme.text2);
            if (slider_enabled) {
                canvas.text(state->fonts.body, std::to_wstring(shown) + L"%", row.value_rect,
                            DT_RIGHT, theme.text);
                paint_slider(canvas, theme, row.slider_track, frac, true, false, false);
            } else {
                canvas.text(state->fonts.body, L"Auto", row.value_rect, DT_RIGHT, theme.text2);
                paint_slider(canvas, theme, row.slider_track, 0.0, false, false, false);
            }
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
                paint_button_text(canvas, state->fonts.button, seg_label(id), cell, DT_CENTER,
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
            const RECT box{ cx, cy - sz / 2, cx + sz, cy + sz / 2 };
            paint_checkbox(canvas, theme, state->fonts.icons_small, box,
                           row_checked(state, row.id), S(4));
            canvas.text(state->fonts.body, row.label, row.label_rect, DT_LEFT | DT_END_ELLIPSIS,
                        state->assoc_busy ? style_disabled(theme) : theme.text);
            continue;
        }

        canvas.text(state->fonts.body, row.label, row.label_rect, DT_LEFT | DT_END_ELLIPSIS, fg);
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
                std::wstring value;
                switch (row.id) {
                case R_FADE_EN:
                    value = format_int(state->working.fade_seconds);
                    break;
                case R_RG_DEFAULT:
                    value = format_double(state->working.replaygain_default_db);
                    break;
                case R_RG_ANALYSE:
                    value = format_double(state->working.replaygain_preamp_analyse_db);
                    break;
                case R_RG_USE_TAGS:
                    value = format_double(state->working.replaygain_preamp_tags_db);
                    break;
                default:
                    break;
                }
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

void request_close(OptionsState* state)
{
    if (state->hwnd)
        PostMessageW(state->hwnd, WM_CLOSE, 0, 0);
}

void destroy_profile_session(OptionsState* state)
{
    if (state->hwnd) {
        KillTimer(state->hwnd, kProfileTimerId);
        KillTimer(state->hwnd, kProfileStatusTimerId);
    }
    // Closing Options without pressing Apply discards a previewed profile (standard
    // confirmation); only the explicit Apply button stages the import.
    state->profile_phase = ProfilePhase::Idle;
    state->pending_bundle = ProfileBundle{};
    state->pending_source_path.clear();
    state->profile_job.reset();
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
    case WM_NCHITTEST:
        return dialog_chrome_nchittest(state->chrome, hwnd, lparam);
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
    case WM_SETTINGCHANGE:
        if (lparam && lstrcmpiW(reinterpret_cast<LPCWSTR>(lparam), L"ImmersiveColorSet") == 0) {
            if (state->working.theme_mode == 0)
                apply_visual_state(state, false);
            return 0;
        }
        break;
    case WM_DWMCOLORIZATIONCOLORCHANGED:
        if (state->working.theme_mode == 0)
            apply_visual_state(state, false);
        return 0;
    case WM_SIZE:
        layout_dialog(state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wparam) != WA_INACTIVE) {
            if (!state->assoc_busy)
                refresh_assoc_flags(state);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    case kAssocRefreshMessage: {
        if (wparam != 0) {
            const unsigned seq = static_cast<unsigned>(wparam);
            if (state->assoc_job && seq == state->assoc_seq) {
                std::vector<bool> results;
                std::vector<shell_integration::ExtToggle> changes;
                bool enable = false;
                bool needs_confirmation = false;
                bool done = false;
                {
                    std::lock_guard<std::mutex> lock(state->assoc_job->mutex);
                    if (state->assoc_job->seq == seq && state->assoc_job->done) {
                        results = state->assoc_job->states;
                        changes = state->assoc_job->changes;
                        enable = state->assoc_job->enable;
                        needs_confirmation = state->assoc_job->needs_confirmation;
                        done = true;
                    }
                }
                if (done) {
                    state->assoc_busy = false;
                    state->assoc_job.reset();
                    refresh_assoc_flags(state);
                    bool any_failed = false;
                    if (enable) {
                        for (size_t i = 0; i < changes.size() && i < results.size(); ++i) {
                            if (!results[i])
                                any_failed = true;
                        }
                    }
                    if (any_failed)
                        state->assoc_note = L"Could not register LightMusic for some formats.";
                    else if (needs_confirmation)
                        state->assoc_note =
                            L"Registered. Confirm LightMusic in Settings > Default apps.";
                    else
                        state->assoc_note.clear();
                }
            }
        } else if (!state->assoc_busy) {
            refresh_assoc_flags(state);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case kShellNotifyMessage: {
        if (wparam != 0) {
            const unsigned seq = static_cast<unsigned>(wparam);
            if (state->shell_job && seq == state->shell_seq) {
                std::wstring note;
                bool done = false;
                {
                    std::lock_guard<std::mutex> lock(state->shell_job->mutex);
                    if (state->shell_job->seq == seq && state->shell_job->done) {
                        note = state->shell_job->note;
                        done = true;
                    }
                }
                if (done) {
                    state->shell_busy = false;
                    state->shell_job.reset();
                    state->shell_note = note;
                    layout_dialog(state);
                }
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case kUpdateNotifyMessage:
        sync_update_from_job(state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case kProfileNotifyMessage:
        sync_profile_from_job(state);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_TIMER:
        if (wparam == kProfileTimerId) {
            if (profile_busy(state)) {
                ++state->profile_spin;
                InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                KillTimer(hwnd, kProfileTimerId);
            }
            return 0;
        }
        if (wparam == kProfileStatusTimerId) {
            if (state->profile_flash_until != 0 &&
                GetTickCount64() >= state->profile_flash_until) {
                reset_profile_to_idle(state);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        break;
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
        return state->edit_helper.handle_ctlcolor(dc, state->theme, msg == WM_CTLCOLOREDIT);
    }
    case WM_COMMAND: {
        const int id = LOWORD(wparam);
        const int code = HIWORD(wparam);
        if (id >= 2000 && id < 2004)
            state->edit_helper.handle_command(code);
        return 0;
    }
    case WM_MOUSEMOVE: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        if (state->slider_drag) {
            if (state->slider_drag_id == R_ZOOM)
                set_zoom_live(state, zoom_from_x(state, pt.x));
            else
                drag_weight_live(state, state->slider_drag_id, pt.x);
            state->hover_row = state->slider_drag_id;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        bool repaint = false;
        const DialogChromeHit cap = state->chrome_pressed == DialogChromeHit::None
                                        ? dialog_chrome_hit_test(state->chrome, pt)
                                        : state->chrome_pressed;
        if (cap != state->chrome_hover) {
            state->chrome_hover = cap;
            repaint = true;
        }
        const int hot =
            state->pressed_row == R_NONE ? row_at_point(state, pt) : state->pressed_row;
        if (hot != state->hover_row) {
            state->hover_row = hot;
            state->profile_hover_button = 0;
            repaint = true;
        }
        if (hot == R_PROFILE) {
            const int btn = profile_button_at(state, pt);
            if (btn != state->profile_hover_button) {
                state->profile_hover_button = btn;
                repaint = true;
            }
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
        if (state->pressed_row == R_NONE && state->chrome_pressed == DialogChromeHit::None &&
            (state->hover_row != R_NONE || state->chrome_hover != DialogChromeHit::None ||
             state->profile_hover_button != 0)) {
            state->hover_row = R_NONE;
            state->profile_hover_button = 0;
            state->chrome_hover = DialogChromeHit::None;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONDOWN: {
        POINT pt{ static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam)) };
        const DialogChromeHit cap = dialog_chrome_hit_test(state->chrome, pt);
        if (cap != DialogChromeHit::None) {
            SetFocus(hwnd);
            state->chrome_pressed = cap;
            state->chrome_hover = cap;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        for (const Row& row : state->rows) {
            if (row.kind == RowKind::Slider && point_in(row.slider_hit, pt)) {
                SetFocus(hwnd);
                state->slider_drag = true;
                state->slider_drag_id = row.id;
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
                if (row.id == R_ZOOM)
                    set_zoom_live(state, zoom_from_x(state, pt.x));
                else
                    drag_weight_live(state, row.id, pt.x);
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
        if (state->chrome_pressed != DialogChromeHit::None) {
            const DialogChromeHit pressed = state->chrome_pressed;
            state->chrome_pressed = DialogChromeHit::None;
            if (GetCapture() == hwnd)
                ReleaseCapture();
            if (dialog_chrome_hit_test(state->chrome, pt) == pressed) {
                if (pressed == DialogChromeHit::Minimize)
                    ShowWindow(hwnd, SW_MINIMIZE);
                else
                    request_close(state);
            }
            state->chrome_hover = dialog_chrome_hit_test(state->chrome, pt);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (state->slider_drag) {
            const int slider_id = state->slider_drag_id;
            if (slider_id == R_ZOOM) {
                const int zoom = zoom_from_x(state, pt.x);
                state->slider_drag = false;
                state->slider_drag_id = R_NONE;
                set_zoom_live(state, zoom);
            } else {
                drag_weight_live(state, slider_id, pt.x);
                state->slider_drag = false;
                state->slider_drag_id = R_NONE;
            }
            state->pressed_row = R_NONE;
            if (GetCapture() == hwnd)
                ReleaseCapture();
            state->hover_row = row_at_point(state, pt);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        const int pressed = state->pressed_row;
        state->pressed_row = R_NONE;
        if (GetCapture() == hwnd)
            ReleaseCapture();
        if (pressed != R_NONE && row_at_point(state, pt) == pressed) {
            if (pressed >= R_PAGE0 && pressed < R_PAGE0 + OPTION_PAGE_COUNT) {
                const int target = pressed - R_PAGE0;
                if (target != state->page) {
                    state->page = target;
                    state->hover_row = R_NONE;
                    state->slider_drag = false;
                    layout_dialog(state);
                }
            } else if (pressed == R_UPDATE) {
                handle_update_action(state);
            } else if (pressed == R_PROFILE) {
                handle_profile_action(state, pt);
            } else if (pressed == R_ABOUT_GITHUB) {
                if (!lm_dev_mode())
                    ShellExecuteW(nullptr, L"open", kAboutRepoUrl, nullptr, nullptr,
                                  SW_SHOWNORMAL);
            } else if (pressed == R_ASSOC_ALL) {
                if (!state->assoc_busy) {
                    const bool want = !all_formats_associated(state);
                    std::vector<shell_integration::ExtToggle> changes;
                    for (int i = 0; i < kAssocCount; ++i) {
                        const size_t slot = static_cast<size_t>(i);
                        if (state->assoc[slot] == want)
                            continue;
                        state->assoc[slot] = want;
                        changes.push_back(
                            shell_integration::ExtToggle{ kAssocExts[static_cast<size_t>(i)],
                                                          want });
                    }
                    start_assoc_apply(state, std::move(changes), want);
                }
            } else if (pressed >= R_ASSOC0 && pressed < R_ASSOC0 + kAssocCount) {
                if (!state->assoc_busy) {
                    const int index = pressed - R_ASSOC0;
                    const size_t slot = static_cast<size_t>(index);
                    const bool want = !state->assoc[slot];
                    state->assoc[slot] = want;
                    std::vector<shell_integration::ExtToggle> changes;
                    changes.push_back(shell_integration::ExtToggle{
                        kAssocExts[static_cast<size_t>(index)], want });
                    start_assoc_apply(state, std::move(changes), want);
                }
            } else if (pressed == R_SHELL_INTEGRATE) {
                if (!state->shell_busy && state->shell_available) {
                    state->shell_integrate = !state->shell_integrate;
                    start_shell_apply(state);
                    layout_dialog(state);
                }
            } else if (pressed == R_SHELL_ICONS) {
                if (!state->shell_busy && state->shell_available) {
                    state->shell_icons = !state->shell_icons;
                    start_shell_apply(state);
                    layout_dialog(state);
                }
            } else if (pressed == R_REC_DEFAULT) {
                set_recommend_default_live(state);
                InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                const bool theme_clicked = is_theme_option(pressed);
                const bool edit_deps_clicked = pressed == R_RG_EN || pressed == R_FADE_EN;
                toggle_row(state, pressed);
                if (theme_clicked) {
                    apply_visual_state(state, false);
                } else if (edit_deps_clicked) {
                    layout_dialog(state);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    for (HWND edit : state->edits) {
                        if (edit)
                            InvalidateRect(edit, nullptr, TRUE);
                    }
                }
                if (pressed == R_STARTUP) {
                    state->startup = shell_integration::apply_autostart(state->startup);
                } else if (pressed == R_SHORTCUT_START) {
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
            state->slider_drag_id = R_NONE;
            state->pressed_row = R_NONE;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (state->chrome_pressed != DialogChromeHit::None) {
            state->chrome_pressed = DialogChromeHit::None;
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
        if (state->hover_row == R_REC_SUBGENRE || state->hover_row == R_REC_ERA) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wparam);
            if (delta != 0) {
                const int step = delta > 0 ? 5 : -5;
                const int dir = state->hover_row == R_REC_ERA ? -1 : 1;
                set_recommend_pct_live(
                    state, state->working.recommend_subgenre_pct + dir * step);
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
        if (!state->skip_commit_on_close && commit_edits(state, true))
            notify_changed(state);
        cancel_update_on_close(state);
        destroy_profile_session(state);
        DestroyWindow(hwnd);
        return 0;
    case WM_NCDESTROY:
        cancel_update_on_close(state);
        destroy_profile_session(state);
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
    wc.lpszClassName = options_class();
    RegisterClassExW(&wc);
    registered = true;
}

} // namespace

void show_options_dialog(HWND owner, const Theme& theme, const UiFonts& fonts, int dpi,
                         const AppSettings& current,
                         const std::function<void(const AppSettings&)>& on_change,
                         ProfileImportRequest* import_out)
{
    register_options_class();
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    if (dpi <= 0)
        dpi = 96;

    OptionsState state;
    state.import_out = import_out;
    if (import_out)
        *import_out = ProfileImportRequest{};
    state.profile_status = profile_idle_status();
    state.profile_detail = profile_idle_detail();
    state.theme = theme;
    state.fonts = fonts;
    state.dpi = dpi;
    state.caption_font = make_ui_font(12, 400, L"Segoe UI Variable Text", dpi);
    state.font_factor = ui_font_scale_from_fonts(fonts, dpi);
    state.working = current;
    state.on_change = on_change;
    state.update_phase = lm_dev_mode() ? UpdatePhase::DevDisabled : UpdatePhase::Idle;
    refresh_assoc_flags(&state);
    lm::shellcfg::refresh_settings(state.shell_integrate, state.shell_icons);
    state.shell_available = lm::shellcfg::shell_available_in(exe_dir());
    state.startup = shell_integration::autostart_enabled();
    state.shortcut_start = shell_integration::shortcut_is_current(true);
    state.shortcut_desktop = shell_integration::shortcut_is_current(false);
    sync_shortcut_settings(&state);
    state.edit_helper.set_theme(theme);
    state.edit_helper.set_callbacks(ThemedEditCallbacks{
        // Enter takes the field value and drops focus from the edit so the
        // blinking caret stops and the value shows as committed.
        [&state]() {
            if (commit_edits(&state, true))
                notify_changed(&state);
            if (state.hwnd) {
                SetFocus(state.hwnd);
                InvalidateRect(state.hwnd, nullptr, FALSE);
                UpdateWindow(state.hwnd);
            }
        },
        [&state]() {
            const bool changed = commit_edits(&state, true);
            if (changed)
                notify_changed(&state);
            if (state.hwnd)
                PostMessageW(state.hwnd, WM_CLOSE, 0, 0);
        },
        [&state]() {
            if (!state.suppress_edit_events && commit_edits(&state, false))
                notify_changed(&state);
        },
        [&state]() {
            if (commit_edits(&state, true))
                notify_changed(&state);
            if (state.hwnd)
                InvalidateRect(state.hwnd, nullptr, FALSE);
        },
    });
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

    HWND hwnd = CreateWindowExW(0, options_class(), L"Options", kOptionsStyle, x, y, w, h, owner,
                                nullptr, instance, &state);
    if (!hwnd) {
        if (state.caption_icon)
            DestroyIcon(state.caption_icon);
        return;
    }
    state.hwnd = hwnd;
    apply_window_theme(hwnd, theme);
    apply_rounded_corners(hwnd);

    auto make_edit = [&](int index, const std::wstring& value) {
        state.edits[index] = state.edit_helper.create(hwnd, 2000 + index, value);
        return state.edits[index];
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
    force_window_foreground(hwnd);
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
    cancel_update_on_close(&state);
    if (IsWindow(hwnd))
        DestroyWindow(hwnd);
    if (state.caption_icon)
        DestroyIcon(state.caption_icon);
}
