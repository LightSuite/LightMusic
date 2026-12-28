#include "test_core_common.h"

namespace core_tests {

void test_track_display()
{
    Track t;
    CHECK_EQ(track_display_title(t), std::wstring(L""));
    t.path = L"C:\\Music\\My Song.mp3";
    CHECK_EQ(track_display_title(t), std::wstring(L"My Song"));
    t.title = L"Tagged";
    CHECK_EQ(track_display_title(t), std::wstring(L"Tagged"));
    CHECK_EQ(track_display_artist(t), std::wstring(L"Unknown Artist"));
    t.album_artist = L"Various";
    CHECK_EQ(track_display_artist(t), std::wstring(L"Various"));
    t.artist = L"Real";
    CHECK_EQ(track_display_artist(t), std::wstring(L"Real"));
    CHECK_EQ(track_display_album(t), std::wstring(L"Unknown Album"));
    t.album = L"Disc";
    CHECK_EQ(track_display_album(t), std::wstring(L"Disc"));

    Track t2;
    t2.path = L"C:\\a.b\\noext";
    CHECK_EQ(track_display_title(t2), std::wstring(L"noext"));
    t2.path = L"C:\\a.b\\file.name.flac";
    CHECK_EQ(track_display_title(t2), std::wstring(L"file.name"));
    t2.title = L"   ";
    CHECK_EQ(track_display_title(t2), std::wstring(L"file.name"));

    CHECK_EQ(std::wstring(kUnknownArtist), std::wstring(L"Unknown Artist"));
    CHECK_EQ(std::wstring(kUnknownAlbum), std::wstring(L"Unknown Album"));

    // Whitespace-only tags behave like empty tags.
    Track blank;
    blank.path = L"C:\\Music\\Clip.mp3";
    blank.title = L" \t\r\n ";
    blank.artist = L"   ";
    blank.album_artist = L"\t\n";
    blank.album = L" \r ";
    CHECK_EQ(track_display_title(blank), std::wstring(L"Clip"));
    CHECK_EQ(track_display_artist(blank), std::wstring(kUnknownArtist));
    CHECK_EQ(track_display_album(blank), std::wstring(kUnknownAlbum));
    blank.album_artist = L"Fallback Artist";
    CHECK_EQ(track_display_artist(blank), std::wstring(L"Fallback Artist"));
    blank.artist = L"Primary";
    CHECK_EQ(track_display_artist(blank), std::wstring(L"Primary"));

    CHECK_EQ(track_path_stem(L"C:\\a.b\\noext"), std::wstring(L"noext"));
    CHECK_EQ(track_path_stem(L"C:\\a.b\\file.name.flac"), std::wstring(L"file.name"));
    CHECK_EQ(track_path_stem(L"C:\\Music\\song.mp3"), std::wstring(L"song"));
    CHECK_EQ(track_path_stem(L"C:/Music/song.ogg"), std::wstring(L"song"));
    CHECK_EQ(track_path_stem(L"C:\\Music\\dir\\"), std::wstring(L"dir"));
    CHECK_EQ(track_path_stem(L"C:\\Music\\.hidden"), std::wstring(L".hidden"));
    CHECK_EQ(track_path_stem(L""), std::wstring(L""));
}

void test_track_queue_display()
{
    // Local untagged: subtitle and album stay empty (never "Unknown ..."),
    // so the queue row can center the title; duration formats normally.
    Track local;
    local.path = L"C:\\Music\\Clip.mp3";
    local.duration_sec = 125.0;
    CHECK_EQ(track_queue_subtitle(local), std::wstring(L""));
    CHECK_EQ(track_queue_album(local), std::wstring(L""));
    CHECK_EQ(track_queue_duration_text(local), std::wstring(L"2:05"));
    CHECK(!track_path_is_stream(local.path));
    CHECK(!track_path_is_radio(local.path));

    local.artist = L"Real Artist";
    local.album = L"Real Album";
    CHECK_EQ(track_queue_subtitle(local), std::wstring(L"Real Artist"));
    CHECK_EQ(track_queue_album(local), std::wstring(L"Real Album"));

    // album_artist fills the subtitle when artist is missing.
    Track va;
    va.path = L"C:\\Music\\va.mp3";
    va.album_artist = L"Various";
    CHECK_EQ(track_queue_subtitle(va), std::wstring(L"Various"));

    // Whitespace-only and literal fallback labels count as missing.
    Track blank;
    blank.path = L"C:\\Music\\b.mp3";
    blank.artist = L"  ";
    blank.album = L"Unknown Album";
    CHECK_EQ(track_queue_subtitle(blank), std::wstring(L""));
    CHECK_EQ(track_queue_album(blank), std::wstring(L""));
    blank.artist = L"unknown artist";
    CHECK_EQ(track_queue_subtitle(blank), std::wstring(L""));

    // Radio: subtitle is the stream format (upper-case), else "Radio";
    // the duration text is LIVE regardless of the zero duration.
    Track radio;
    radio.path = L"http://stream.example.com/live";
    radio.title = L"Some Station";
    radio.format_ext = L"aac";
    CHECK(track_path_is_radio(radio.path));
    CHECK(track_path_is_stream(radio.path));
    CHECK_EQ(track_queue_subtitle(radio), std::wstring(L"AAC"));
    CHECK_EQ(track_queue_album(radio), std::wstring(L""));
    CHECK_EQ(track_queue_duration_text(radio), std::wstring(L"LIVE"));
    radio.format_ext = L"";
    CHECK_EQ(track_queue_subtitle(radio), std::wstring(L"Radio"));
    radio.path = L"HTTPS://stream.example.com/live";
    CHECK(track_path_is_radio(radio.path));

    // YouTube: a stream (no group header rule applies in core/track), the
    // channel is the subtitle, and the synthetic playlist album is kept
    // as-is for the Player "From:" line. Missing channel stays empty.
    Track yt;
    yt.path = L"youtube:abc123";
    yt.artist = L"Some Channel";
    yt.album = L"Some Playlist";
    yt.duration_sec = 200.0;
    CHECK(track_path_is_stream(yt.path));
    CHECK(!track_path_is_radio(yt.path));
    CHECK_EQ(track_queue_subtitle(yt), std::wstring(L"Some Channel"));
    CHECK_EQ(track_queue_album(yt), std::wstring(L"Some Playlist"));
    CHECK_EQ(track_queue_duration_text(yt), std::wstring(L"3:20"));
    yt.artist = L"";
    CHECK_EQ(track_queue_subtitle(yt), std::wstring(L""));
}

} // namespace core_tests
