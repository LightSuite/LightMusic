#pragma once

#include <string>

// Append-only, thread-safe action log for field diagnosis:
// %LOCALAPPDATA%\LightMusic\logs\lightmusic.log (rotates to
// lightmusic.1.log past ~1 MB). One timestamped line per action:
// playback requests/results, decode aborts, seeks, yt-dlp jobs and
// their per-attempt outcomes, stream/search/download drains. Writes
// are best-effort and never throw into callers.
void lm_log(const wchar_t* category, const std::wstring& message);

// Optional startup timeline trace (--startup-trace): records elapsed ms since
// wWinMain entry into the normal action log under the "startup" category.
void lm_startup_trace_enable(bool enabled);
void lm_startup_mark(const wchar_t* stage);
