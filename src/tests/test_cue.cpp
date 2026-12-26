#include "test_util.h"

#include <string>
#include <vector>

#include "cue.h"
#include "track.h"
#include "utf8.h"

namespace {

std::vector<uint8_t> bytes_of(const std::string& text)
{
    return std::vector<uint8_t>(text.begin(), text.end());
}

Track physical_track(const std::wstring& path, double duration)
{
    Track track;
    track.path = path;
    track.title = L"File Title";
    track.artist = L"File Artist";
    track.album = L"File Album";
    track.duration_sec = duration;
    track.format_ext = L"mp3";
    return track;
}

void test_cue_parse()
{
    const std::string text =
        "PERFORMER \"Album Artist\"\r\n"
        "TITLE \"The Album\"\r\n"
        "FILE \"mix.mp3\" MP3\r\n"
        "  TRACK 01 AUDIO\r\n"
        "    TITLE \"Intro\"\r\n"
        "    INDEX 01 00:00:00\r\n"
        "  TRACK 02 AUDIO\r\n"
        "    TITLE \"Second Song\"\r\n"
        "    PERFORMER \"Guest\"\r\n"
        "    INDEX 00 02:10:00\r\n"
        "    INDEX 01 02:11:57\r\n"
        "  TRACK 03 AUDIO\r\n"
        "    TITLE \"Third\"\r\n"
        "    INDEX 01 10:57:45\r\n";
    CueSheet sheet;
    CHECK(parse_cue_sheet(bytes_of(text), sheet));
    CHECK_EQ(sheet.album_title, std::wstring(L"The Album"));
    CHECK_EQ(sheet.album_performer, std::wstring(L"Album Artist"));
    CHECK_EQ(sheet.files.size(), size_t{1});
    CHECK_EQ(sheet.files[0].file_name, std::wstring(L"mix.mp3"));
    CHECK_EQ(sheet.files[0].tracks.size(), size_t{3});
    CHECK(sheet.files[0].tracks[0].has_index);
    CHECK_EQ(sheet.files[0].tracks[1].start_sec > 131.0 &&
                 sheet.files[0].tracks[1].start_sec < 132.0,
             true); // 02:11:57 at 75fps = 131.76, INDEX 01 wins over 00
    CHECK(!parse_cue_sheet(bytes_of("not a cue sheet\n"), sheet));
    CHECK(!parse_cue_sheet({}, sheet));

    // UTF-8 BOM is stripped, titles decode as UTF-8.
    std::string bom_text = std::string("\xEF\xBB\xBF", 3) +
                           "FILE \"x.flac\" WAVE\r\n"
                           "  TRACK 01 AUDIO\r\n"
                           "    TITLE \"Caf\xC3\xA9\"\r\n"
                           "    INDEX 01 00:00:00\r\n";
    CHECK(parse_cue_sheet(bytes_of(bom_text), sheet));
    CHECK_EQ(sheet.files[0].tracks[0].title, std::wstring(L"Caf\u00E9"));
}

void test_cue_expand()
{
    const std::wstring dir = L"C:\\Music\\Album";
    const Track mix = physical_track(dir + L"\\mix.mp3", 600.0);
    const Track other = physical_track(dir + L"\\other.mp3", 200.0);

    CueSheet sheet;
    sheet.album_title = L"The Album";
    sheet.album_performer = L"Album Artist";
    CueFileEntry file;
    file.file_name = L"mix.mp3";
    file.tracks = {
        { 1, L"Intro", L"", 0.0, true },
        { 2, L"Second", L"Guest", 130.0, true },
        { 3, L"", L"", 300.0, true },
    };
    sheet.files = { file };
    const std::vector<std::pair<std::wstring, CueSheet>> sheets = {
        { dir + L"\\mix.cue", sheet },
    };
    const std::vector<Track> physical = { mix, other };

    // Replace: the covered file disappears, segments take its slot.
    const std::vector<Track> replaced = expand_cue_tracks(physical, sheets, kCueModeReplace);
    CHECK_EQ(replaced.size(), size_t{4});
    CHECK_EQ(replaced[0].title, std::wstring(L"Intro"));
    CHECK_EQ(replaced[0].path, dir + L"\\mix.mp3#cue01");
    CHECK_EQ(replaced[0].duration_sec, 130.0);
    CHECK_EQ(replaced[1].artist, std::wstring(L"Guest"));
    CHECK_EQ(replaced[1].album, std::wstring(L"The Album"));
    CHECK_EQ(replaced[2].title, std::wstring(L"File Title")); // no cue title: file tag
    CHECK_EQ(replaced[2].artist, std::wstring(L"Album Artist")); // album performer
    CHECK_EQ(replaced[2].cue_end_sec, 600.0); // last segment ends at file duration
    CHECK_EQ(replaced[3].path, dir + L"\\other.mp3");

    // Add: physical file stays, segments follow it.
    const std::vector<Track> added = expand_cue_tracks(physical, sheets, kCueModeAdd);
    CHECK_EQ(added.size(), size_t{5});
    CHECK_EQ(added[0].path, dir + L"\\mix.mp3");
    CHECK(is_cue_track_path(added[1].path));

    // Ignore: unchanged.
    const std::vector<Track> ignored = expand_cue_tracks(physical, sheets, kCueModeIgnore);
    CHECK_EQ(ignored.size(), size_t{2});

    // Cue referencing a missing file changes nothing.
    CueSheet orphan = sheet;
    orphan.files[0].file_name = L"missing.mp3";
    const std::vector<std::pair<std::wstring, CueSheet>> orphan_sheets = {
        { dir + L"\\orphan.cue", orphan },
    };
    CHECK_EQ(expand_cue_tracks(physical, orphan_sheets, kCueModeReplace).size(), size_t{2});

    // Fragment helpers.
    CHECK(is_cue_track_path(L"C:\\a\\b.mp3#cue12"));
    CHECK(!is_cue_track_path(L"C:\\a\\b.mp3"));
    CHECK(!is_cue_track_path(L"C:\\a\\b#cue.mp3"));
    CHECK_EQ(cue_real_path(L"C:\\a\\b.mp3#cue03"), std::wstring(L"C:\\a\\b.mp3"));
    CHECK_EQ(cue_real_path(L"C:\\a\\b.mp3"), std::wstring(L"C:\\a\\b.mp3"));
}

} // namespace

void run_cue_tests()
{
    test_cue_parse();
    test_cue_expand();
}
