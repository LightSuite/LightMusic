#include "sections.h"

#include <utility>

#include "explorer.h"
#include "text_fold.h"

namespace {

bool is_blank(const std::wstring& value)
{
    for (wchar_t c : value) {
        if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n') {
            return false;
        }
    }
    return true;
}

} // namespace

TrackSection track_section_for_track(const Track& track, const SmartViewOptions& options)
{
    const SmartEffectiveFields fields = smart_effective_fields(track, options);
    const std::wstring folder = parent_folder_path(track.path);

    TrackSection section;
    if (!folder.empty()) {
        section.key = L"f:" + path_fold_key(folder);
    } else {
        section.key = L"a:" + text_fold_key(fields.artist) + L"\x1f" +
                      text_fold_key(fields.album);
    }

    if (!is_blank(fields.album)) {
        if (!is_blank(fields.artist)) {
            section.label = fields.artist + L" - " + fields.album;
        } else {
            section.label = fields.album;
        }
    } else {
        const std::wstring leaf = path_display_name(folder);
        section.label = is_blank(leaf) ? std::wstring(L"Unknown album") : leaf;
    }
    return section;
}

std::vector<TrackSectionSpan> build_track_sections(const std::vector<Track>& tracks,
                                                   const SmartViewOptions& options)
{
    std::vector<TrackSectionSpan> spans;
    if (tracks.empty())
        return spans;
    for (size_t i = 0; i < tracks.size(); ++i) {
        TrackSection section = track_section_for_track(tracks[i], options);
        if (!spans.empty() && spans.back().key == section.key)
            continue;
        TrackSectionSpan span;
        span.row_start = i;
        span.key = std::move(section.key);
        span.label = std::move(section.label);
        spans.push_back(std::move(span));
    }
    return spans;
}
