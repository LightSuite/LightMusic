#include "test_util.h"

#include <string>
#include <vector>

#include "core/explorer.h"
#include "core/text_fold.h"

namespace {

Track make_track(const wchar_t* path)
{
    Track t;
    t.path = path;
    return t;
}

} // namespace

void run_explorer_tests()
{
    // path_is_within_folder: boundary and case-insensitivity.
    CHECK(path_is_within_folder(L"F:\\SoulseekQt\\Korn\\Issues\\01.mp3", L"F:\\SoulseekQt\\Korn"));
    CHECK(path_is_within_folder(L"f:\\soulseekqt\\KORN\\issues\\01.mp3", L"F:\\SoulseekQt\\Korn"));
    CHECK(path_is_within_folder(L"F:\\SoulseekQt\\Korn", L"F:\\SoulseekQt\\Korn\\"));
    CHECK(!path_is_within_folder(L"F:\\SoulseekQt\\Korn2\\01.mp3", L"F:\\SoulseekQt\\Korn"));
    CHECK(!path_is_within_folder(L"F:\\SoulseekQt\\Korn.mp3", L"F:\\SoulseekQt\\Korn"));
    CHECK(!path_is_within_folder(L"D:\\Other\\01.mp3", L"F:\\SoulseekQt"));

    // list_folder_entries: immediate subfolders first, then direct files.
    std::vector<Track> tracks = {
        make_track(L"F:\\SoulseekQt\\Korn\\Issues\\01.mp3"),
        make_track(L"F:\\SoulseekQt\\Korn\\Issues\\02.flac"),
        make_track(L"F:\\SoulseekQt\\Korn\\Issues\\Bonus\\03.mp3"),
        make_track(L"F:\\SoulseekQt\\Korn\\b-side.mp3"),
        make_track(L"F:\\SoulseekQt\\Korn\\a-side.mp3"),
        make_track(L"F:\\SoulseekQt\\Korn2\\nope.mp3"),
        make_track(L"F:\\SoulseekQt\\Other\\x.mp3"),
    };
    auto entries = list_folder_entries(tracks, L"F:\\SoulseekQt\\Korn");
    CHECK_EQ(entries.size(), 3u);
    if (entries.size() == 3) {
        CHECK(entries[0].is_folder);
        CHECK_EQ(entries[0].name, std::wstring(L"Issues"));
        CHECK_EQ(entries[0].full_path, std::wstring(L"F:\\SoulseekQt\\Korn\\Issues"));
        CHECK(!entries[1].is_folder);
        CHECK_EQ(entries[1].name, std::wstring(L"a-side.mp3"));
        CHECK_EQ(entries[1].full_path, std::wstring(L"F:\\SoulseekQt\\Korn\\a-side.mp3"));
        CHECK_EQ(entries[1].track_index, 4u);
        CHECK(!entries[2].is_folder);
        CHECK_EQ(entries[2].name, std::wstring(L"b-side.mp3"));
        CHECK_EQ(entries[2].track_index, 3u);
    }

    // Subfolder listing: nested "Bonus" folder first, then direct files.
    auto issues = list_folder_entries(tracks, L"F:\\SoulseekQt\\Korn\\Issues");
    CHECK_EQ(issues.size(), 3u);
    if (issues.size() == 3) {
        CHECK(issues[0].is_folder);
        CHECK_EQ(issues[0].name, std::wstring(L"Bonus"));
        CHECK_EQ(issues[0].full_path, std::wstring(L"F:\\SoulseekQt\\Korn\\Issues\\Bonus"));
        CHECK(!issues[1].is_folder);
        CHECK_EQ(issues[1].name, std::wstring(L"01.mp3"));
        CHECK_EQ(issues[1].track_index, 0u);
        CHECK_EQ(issues[2].name, std::wstring(L"02.flac"));
        CHECK_EQ(issues[2].track_index, 1u);
    }

    // Folder casing from index is preserved even when query uses different case.
    auto lower_entries = list_folder_entries(tracks, L"f:\\soulseekqt\\korn");
    CHECK_EQ(lower_entries.size(), 3u);
    if (lower_entries.size() >= 1) {
        CHECK(lower_entries[0].is_folder);
        CHECK_EQ(lower_entries[0].name, std::wstring(L"Issues"));
    }

    // Unknown folder / empty folder path.
    CHECK(list_folder_entries(tracks, L"F:\\SoulseekQt\\Missing").empty());
    CHECK(list_folder_entries(tracks, L"").empty());

    // Natural ordering for sibling folders and files (Vol 2 before Vol 10).
    std::vector<Track> numbered = {
        make_track(L"F:\\Music\\Trance In Motion vol  (10)\\mix.mp3"),
        make_track(L"F:\\Music\\Trance In Motion vol  (2)\\mix.mp3"),
        make_track(L"F:\\Music\\Trance In Motion vol  (1)\\mix.mp3"),
    };
    auto numbered_entries = list_folder_entries(numbered, L"F:\\Music");
    CHECK_EQ(numbered_entries.size(), 3u);
    if (numbered_entries.size() == 3) {
        CHECK_EQ(numbered_entries[0].name, std::wstring(L"Trance In Motion vol  (1)"));
        CHECK_EQ(numbered_entries[1].name, std::wstring(L"Trance In Motion vol  (2)"));
        CHECK_EQ(numbered_entries[2].name, std::wstring(L"Trance In Motion vol  (10)"));
    }
    // Numbered folders come before unnumbered specials (toggleable setting).
    std::vector<Track> with_special = numbered;
    with_special.push_back(make_track(L"F:\\Music\\Trance In Motion (Special Mix)\\mix.mp3"));
    auto special_entries = list_folder_entries(with_special, L"F:\\Music");
    CHECK_EQ(special_entries.size(), 4u);
    if (special_entries.size() == 4) {
        CHECK_EQ(special_entries[0].name, std::wstring(L"Trance In Motion vol  (1)"));
        CHECK_EQ(special_entries[1].name, std::wstring(L"Trance In Motion vol  (2)"));
        CHECK_EQ(special_entries[2].name, std::wstring(L"Trance In Motion vol  (10)"));
        CHECK_EQ(special_entries[3].name, std::wstring(L"Trance In Motion (Special Mix)"));
    }
    text_set_numbered_first(false);
    auto alpha_entries = list_folder_entries(with_special, L"F:\\Music");
    CHECK_EQ(alpha_entries.size(), 4u);
    if (alpha_entries.size() == 4) {
        CHECK_EQ(alpha_entries[0].name, std::wstring(L"Trance In Motion (Special Mix)"));
        CHECK_EQ(alpha_entries[1].name, std::wstring(L"Trance In Motion vol  (1)"));
    }
    text_set_numbered_first(true);

    // relative_path_segments for the breadcrumb.
    auto segs = relative_path_segments(L"F:\\SoulseekQt", L"F:\\SoulseekQt\\Korn\\Issues");
    CHECK_EQ(segs.size(), 2u);
    if (segs.size() == 2) {
        CHECK_EQ(segs[0], std::wstring(L"Korn"));
        CHECK_EQ(segs[1], std::wstring(L"Issues"));
    }
    CHECK(relative_path_segments(L"F:\\SoulseekQt", L"F:\\SoulseekQt").empty());
    CHECK(relative_path_segments(L"F:\\SoulseekQt", L"F:\\SoulseekQt\\").empty());
    CHECK(relative_path_segments(L"F:\\SoulseekQt", L"F:\\Other\\Korn").empty());

    // parent_folder_path for Up navigation.
    CHECK_EQ(parent_folder_path(L"F:\\SoulseekQt\\Korn\\Issues"), std::wstring(L"F:\\SoulseekQt\\Korn"));
    CHECK_EQ(parent_folder_path(L"F:\\SoulseekQt\\Korn\\Issues\\"), std::wstring(L"F:\\SoulseekQt\\Korn"));
    CHECK_EQ(parent_folder_path(L"F:\\SoulseekQt\\Korn"), std::wstring(L"F:\\SoulseekQt"));
    CHECK_EQ(parent_folder_path(L"F:\\SoulseekQt"), std::wstring(L"F:\\"));
    CHECK(parent_folder_path(L"F:\\").empty());
    CHECK(parent_folder_path(L"").empty());
}
