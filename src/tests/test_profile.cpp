#include "test_util.h"

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>
#include <vector>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "core/profile.h"
#include "core/scan.h"
#include "core/settings.h"
#include "platform/platform_internal.h"
#include "platform/profile_store.h"

namespace {

namespace fs = std::filesystem;

fs::path make_profile_temp(const wchar_t* name)
{
    std::error_code ec;
    fs::path base = fs::temp_directory_path(ec);
    if (ec)
        base = fs::path(L".");
    wchar_t buf[80];
    std::swprintf(buf, 80, L"lm_profile_%lu_%llu_%s",
                  static_cast<unsigned long>(GetCurrentProcessId()),
                  static_cast<unsigned long long>(GetTickCount64()), name);
    fs::path dir = base / buf;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

bool write_file(const fs::path& path, const std::string& text)
{
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return out.good();
}

std::string read_file(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

void test_profile_roundtrip()
{
    ProfileBundle bundle;
    bundle.app_version = L"1.5.20";
    bundle.exported_at_unix = 1767000000;
    AppSettings s;
    s.volume = 42;
    s.library_roots = { L"F:\\Music\\Library" };
    s.imported_files = { L"F:\\Loose\\a.flac" };
    s.user_radios.push_back(UserRadio{ L"Station", L"https://radio.example/s", L"mp3",
                                       L"https://radio.example/favicon.png",
                                       L"https://radio.example" });
    s.youtube_listen_history = { L"vidA\t1767000001", L"vidB\t1767000000" };
    s.local_listen_history = { L"Artist\tTitle\t1767000002" };
    s.youtube_home_seed = L"vidA";
    s.playback_history = { L"0\tF:\\Music\\Library\\a.flac\tTitle\tArtist\tAlbum\tflac\t180.0" };
    s.youtube_last_song_searches = { L"query\t1767000003" };
    bundle.settings_ini = settings_to_ini(s);
    bundle.playlists.push_back(ProfilePlaylistFile{ L"Liked Songs",
        "\xEF\xBB\xBF#EXTM3U\r\n#PLAYLIST:Liked Songs\r\nF:\\Music\\Library\\a.flac\r\n" });
    bundle.youtube_playlists =
        "LMYOUTUBE 1\nP\tlocal_liked\tlocal\tLiked Songs\nE\tvid1\tSong\tArtist\t200.0\n";
    bundle.session = "LMSESSION 2\ncurrent=0\nposition=1.5\nPATHS\nF:\\Music\\Library\\a.flac\n";

    const std::string encoded = serialize_profile(bundle);
    CHECK(encoded.rfind("LMPROFILE 1\n", 0) == 0);
    CHECK(encoded.find("schema=1") != std::string::npos);
    CHECK(encoded.find("app_version=1.5.20") != std::string::npos);
    CHECK(encoded.find("exported_at=1767000000") != std::string::npos);

    ProfileBundle parsed;
    std::wstring error;
    CHECK(parse_profile(encoded, parsed, error));
    CHECK_EQ(parsed.app_version, std::wstring(L"1.5.20"));
    CHECK_EQ(parsed.exported_at_unix, 1767000000ll);
    CHECK_EQ(parsed.playlists.size(), static_cast<size_t>(1));
    CHECK_EQ(parsed.playlists[0].name, std::wstring(L"Liked Songs"));
    CHECK(parsed.playlists[0].bytes == bundle.playlists[0].bytes);
    CHECK(parsed.youtube_playlists == bundle.youtube_playlists);
    CHECK(parsed.session == bundle.session);
    const AppSettings restored = settings_from_ini(parsed.settings_ini);
    CHECK_EQ(restored.volume, 42);
    CHECK_EQ(restored.youtube_listen_history.size(), static_cast<size_t>(2));
    CHECK_EQ(restored.local_listen_history.size(), static_cast<size_t>(1));
    CHECK_EQ(restored.youtube_home_seed, std::wstring(L"vidA"));
    CHECK_EQ(restored.playback_history.size(), static_cast<size_t>(1));
    CHECK_EQ(restored.user_radios.size(), static_cast<size_t>(1));
    CHECK_EQ(restored.youtube_last_song_searches.size(), static_cast<size_t>(1));
    CHECK_EQ(restored.library_roots.size(), static_cast<size_t>(1));

    // Validation: wrong header, schema, corrupt base64, truncated section.
    CHECK(!parse_profile("NOTPROFILE\n", parsed, error));
    std::string bad_schema = encoded;
    const size_t schema_pos = bad_schema.find("schema=1");
    if (schema_pos != std::string::npos)
        bad_schema[schema_pos + 7] = '9';
    CHECK(!parse_profile(bad_schema, parsed, error));
    std::string no_end = encoded.substr(0, encoded.find("END\n"));
    CHECK(!parse_profile(no_end, parsed, error));
    std::string bad_b64 = encoded;
    const size_t settings_pos = bad_b64.find("settings=");
    if (settings_pos != std::string::npos)
        bad_b64[settings_pos + 9] = '!';
    CHECK(!parse_profile(bad_b64, parsed, error));

    // Base64 round-trip including padding sizes and binary NUL bytes.
    const std::string binary("a\0b\xFF\x01", 5);
    std::string decoded;
    CHECK(base64_decode(base64_encode(binary), decoded));
    CHECK(decoded == binary);
}

void test_profile_remap_and_staging()
{
    KnownFolders known;
    known.user_profile = L"C:\\Users\\New";
    known.music = L"C:\\Users\\New\\Music";
    known.desktop = L"C:\\Users\\New\\Desktop";
    known.documents = L"C:\\Users\\New\\Documents";
    known.downloads = L"C:\\Users\\New\\Downloads";
    known.pictures = L"C:\\Users\\New\\Pictures";
    known.videos = L"C:\\Users\\New\\Videos";

    std::wstring out;
    CHECK(remap_known_folder_path(L"D:\\Users\\Old\\Music\\Band\\a.flac", known, out));
    CHECK_EQ(out, std::wstring(L"C:\\Users\\New\\Music\\Band\\a.flac"));
    CHECK(remap_known_folder_path(L"c:/users/old/onedrive/Documents/x.txt", known, out));
    CHECK_EQ(out, std::wstring(L"C:\\Users\\New\\Documents\\x.txt"));
    CHECK(remap_known_folder_path(L"E:\\Users\\Old\\Videos\\clip.mp4", known, out));
    CHECK_EQ(out, std::wstring(L"C:\\Users\\New\\Videos\\clip.mp4"));
    // Custom private folders are never guessed across drives.
    CHECK(!remap_known_folder_path(L"F:\\SoulseekQt\\complete\\Korn\\a.flac", known, out));

    ProfilePlaylistFile playlist;
    playlist.name = L"Mix";
    playlist.bytes =
        "#EXTM3U\r\n#PLAYLIST:Mix\r\n"
        "D:\\Users\\Old\\Music\\Band\\a.flac\r\n"
        "D:\\Users\\Old\\Music\\Band\\missing.flac\r\n"
        "F:\\Custom\\keep.flac\r\n";
    auto exists = [](const std::wstring& p) {
        return p == L"C:\\Users\\New\\Music\\Band\\a.flac" || p == L"F:\\Custom\\keep.flac";
    };
    int remapped = 0;
    ProfilePlaylistFile rewritten = rewrite_playlist_paths(playlist, known, exists, remapped);
    CHECK_EQ(remapped, 1);
    CHECK(rewritten.bytes.find("C:\\Users\\New\\Music\\Band\\a.flac") != std::string::npos);
    CHECK(rewritten.bytes.find("D:\\Users\\Old\\Music\\Band\\missing.flac") != std::string::npos);
    CHECK(rewritten.bytes.find("F:\\Custom\\keep.flac") != std::string::npos);
    CHECK_EQ(count_missing_playlist_entries(rewritten, exists), 1);

    // Staged import close state machine.
    ProfileBundle bundle;
    bundle.settings_ini = L"volume=50\n";
    ProfileImportRequest request;
    CHECK(resolve_staged_import_on_close(true, bundle, L"a.lmprofile", false, request));
    CHECK(request.has_staged);
    CHECK_EQ(request.source_path, std::wstring(L"a.lmprofile"));
    CHECK(!resolve_staged_import_on_close(true, bundle, L"a.lmprofile", true, request));
    CHECK(!request.has_staged);
    CHECK(!resolve_staged_import_on_close(false, bundle, L"a.lmprofile", false, request));
    ProfileBundle empty;
    CHECK(!resolve_staged_import_on_close(true, empty, L"a.lmprofile", false, request));
}

void test_profile_apply_missing_roots()
{
    const fs::path root = make_profile_temp(L"apply");
    const fs::path data = root / L"data";
    const fs::path music = root / L"Music";
    std::error_code ec;
    fs::create_directories(music / L"Lib", ec);
    fs::create_directories(data / L"playlists", ec);
    write_file(music / L"Lib" / L"a.mp3", "not real audio");
    write_file(data / L"config.ini", "volume=10\n");
    write_file(data / L"youtube_playlists.txt", "LMYOUTUBE 1\nP\told\tlocal\tOld\n");
    write_file(data / L"session.dat", "LMSESSION 2\ncurrent=0\nPATHS\n");
    write_file(data / L"playlists" / L"Old.m3u8", "#EXTM3U\r\nF:\\old.mp3\r\n");

    KnownFolders known;
    known.user_profile = root.wstring();
    known.music = music.wstring();
    known.desktop = (root / L"Desktop").wstring();
    known.documents = (root / L"Documents").wstring();
    known.downloads = (root / L"Downloads").wstring();
    known.pictures = (root / L"Pictures").wstring();
    known.videos = (root / L"Videos").wstring();

    AppSettings incoming;
    incoming.volume = 55;
    incoming.library_roots = { L"C:\\Users\\Old\\Music\\Lib", L"Q:\\Private\\Missing" };
    incoming.imported_files = { L"C:\\Users\\Old\\Music\\Lib\\gone.mp3" };
    incoming.user_radios.push_back(UserRadio{ L"Web Radio", L"https://radio.example/s", L"mp3",
                                              L"", L"" });
    incoming.youtube_listen_history = { L"vidX\t1767000100" };
    incoming.local_listen_history = { L"Artist\tSong\t1767000101" };
    incoming.youtube_home_seed = L"vidX";
    incoming.playback_history = { L"0\tC:\\Users\\Old\\Music\\Lib\\a.mp3\tA\tB\tC\tmp3\t100.0" };

    ProfileBundle bundle;
    bundle.app_version = L"1.5.20";
    bundle.exported_at_unix = 1767000200;
    bundle.settings_ini = settings_to_ini(incoming);
    ProfilePlaylistFile playlist;
    playlist.name = L"Imported Mix";
    playlist.bytes = "#EXTM3U\r\n#PLAYLIST:Imported Mix\r\n"
                     "C:\\Users\\Old\\Music\\Lib\\a.mp3\r\n"
                     "C:\\Users\\Old\\Music\\Lib\\missing.mp3\r\n";
    bundle.playlists.push_back(playlist);
    bundle.youtube_playlists =
        "LMYOUTUBE 1\nP\tpl1\thttps://youtube.com/playlist?list=PL1\tMy List\n"
        "E\tvid1\tSong\tArtist\t180.0\n";
    bundle.session = "LMSESSION 2\ncurrent=0\nposition=2.0\nPATHS\n";

    ProfilePreview preview = preview_profile_bundle(bundle, known);
    CHECK_EQ(preview.library_roots, 2);
    CHECK_EQ(preview.roots_remapped, 1);
    CHECK_EQ(preview.roots_missing, 1);
    CHECK_EQ(preview.saved_playlists, 1);
    CHECK_EQ(preview.playlist_entries, 2);
    CHECK_EQ(preview.playlist_entries_remapped, 1);
    CHECK_EQ(preview.playlist_entries_missing, 1);
    CHECK_EQ(preview.user_radios, 1);
    CHECK_EQ(preview.youtube_playlists, 1);
    CHECK_EQ(preview.youtube_entries, 1);
    CHECK_EQ(preview.youtube_history, 1);
    CHECK_EQ(preview.local_history, 1);
    CHECK_EQ(preview.playback_history, 1);
    CHECK(preview.has_home_seed);

    ProfileApplyResult result;
    std::wstring error;
    CHECK(apply_profile_bundle(bundle, data.wstring(), known, result, error));
    CHECK(error.empty());
    CHECK_EQ(result.roots_applied, 1);
    CHECK_EQ(result.roots_remapped, 1);
    CHECK_EQ(result.roots_direct, 0);
    CHECK_EQ(result.roots_missing, 1);
    CHECK_EQ(result.playlists_imported, 1);
    CHECK_EQ(result.playlist_entries_remapped, 1);
    CHECK_EQ(result.playlist_entries_missing, 1);
    CHECK_EQ(result.user_radios, 1);
    CHECK_EQ(result.youtube_playlists, 1);
    CHECK_EQ(result.youtube_entries, 1);
    CHECK_EQ(result.ignored_missing, 3); // 1 root + 1 imported file + 1 playlist entry
    CHECK(profile_path_is_dir(result.backup_dir));
    CHECK(profile_path_is_file(result.backup_dir + L"\\config.ini"));
    CHECK(profile_path_is_file(result.backup_dir + L"\\playlists\\Old.m3u8"));

    CHECK_EQ(result.settings.library_roots.size(), static_cast<size_t>(1));
    CHECK_EQ(result.settings.library_roots[0],
             (music / L"Lib").wstring());
    CHECK_EQ(result.settings.imported_files.size(), static_cast<size_t>(0));
    CHECK_EQ(result.settings.user_radios.size(), static_cast<size_t>(1));
    CHECK_EQ(result.settings.user_radios[0].name, std::wstring(L"Web Radio"));
    CHECK_EQ(result.settings.youtube_listen_history.size(), static_cast<size_t>(1));
    CHECK_EQ(result.settings.local_listen_history.size(), static_cast<size_t>(1));
    CHECK_EQ(result.settings.youtube_home_seed, std::wstring(L"vidX"));
    CHECK_EQ(result.settings.playback_history.size(), static_cast<size_t>(1));

    CHECK(!fs::exists(data / L"playlists" / L"Old.m3u8"));
    CHECK(fs::exists(data / L"playlists" / L"Imported Mix.m3u8"));
    const std::string new_playlist = read_file(data / L"playlists" / L"Imported Mix.m3u8");
    CHECK(new_playlist.find("Music\\Lib\\a.mp3") != std::string::npos);
    CHECK(new_playlist.find("missing.mp3") != std::string::npos);
    const std::string meta = read_file(data / L"profile-import-meta.txt");
    CHECK(meta.find("roots_missing=1") != std::string::npos);
    CHECK(meta.find("Q:\\Private\\Missing") != std::string::npos);

    // Radio/YouTube data have no filesystem dependency: imported intact.
    const std::string yt = read_file(data / L"youtube_playlists.txt");
    CHECK(yt == bundle.youtube_playlists);
    CHECK(read_file(data / L"session.dat") == bundle.session);

    // Invalid bundle (duplicate playlist names) fails without touching files.
    const std::string config_before = read_file(data / L"config.ini");
    ProfileBundle dup = bundle;
    dup.playlists.push_back(dup.playlists[0]);
    ProfileApplyResult failed_result;
    CHECK(!apply_profile_bundle(dup, data.wstring(), known, failed_result, error));
    CHECK(!error.empty());
    CHECK(read_file(data / L"config.ini") == config_before);

    // Optimized single-walk scan helper returns both file classes.
    const fs::path scan_root = root / L"walk";
    fs::create_directories(scan_root / L"Sub", ec);
    write_file(scan_root / L"b.mp3", "x");
    write_file(scan_root / L"Sub" / L"a.flac", "x");
    write_file(scan_root / L"Sub" / L"list.cue", "x");
    write_file(scan_root / L"top.cue", "x");
    std::vector<std::wstring> audio;
    std::vector<std::wstring> cues;
    list_audio_and_cue_files(scan_root.wstring(), audio, cues);
    CHECK_EQ(audio.size(), static_cast<size_t>(2));
    CHECK_EQ(cues.size(), static_cast<size_t>(2));
    CHECK_EQ(list_audio_files(scan_root.wstring()).size(), audio.size());
    CHECK_EQ(list_cue_files(scan_root.wstring()).size(), cues.size());

    std::error_code cleanup;
    fs::remove_all(root, cleanup);
}

void test_profile_export_files()
{
    const fs::path root = make_profile_temp(L"export");
    std::error_code ec;
    fs::create_directories(root / L"playlists", ec);
    fs::create_directories(root / L"youtube" / L"thumbs", ec);
    write_file(root / L"playlists" / L"Liked Songs.m3u8",
               "#EXTM3U\r\n#PLAYLIST:Liked Songs\r\nF:\\a.flac\r\n");
    write_file(root / L"youtube_playlists.txt",
               "LMYOUTUBE 1\nP\tlocal_liked\tlocal\tLiked Songs\n");
    write_file(root / L"session.dat", "LMSESSION 2\ncurrent=0\nPATHS\nF:\\a.flac\n");
    write_file(root / L"youtube" / L"thumbs" / L"junk.jpg", "cache");
    AppSettings s;
    s.volume = 77;
    s.youtube_egress_state = { L"default\troute\t999" };
    s.window_x = 120;
    s.window_y = 80;
    s.playback_history = { L"0\tF:\\a.flac\tA\tB\tC\tflac\t100.0" };
    s.local_listen_history = { L"B\tA\t1767000000" };
    const ProfileBundle bundle = collect_profile_bundle(s, root.wstring(), L"1.5.20");
    CHECK_EQ(bundle.app_version, std::wstring(L"1.5.20"));
    CHECK_EQ(bundle.playlists.size(), static_cast<size_t>(1));
    CHECK_EQ(bundle.playlists[0].name, std::wstring(L"Liked Songs"));
    CHECK(bundle.session.find("LMSESSION") != std::string::npos);
    CHECK(bundle.youtube_playlists.find("local_liked") != std::string::npos);
    CHECK(bundle.youtube_playlists.find("junk") == std::string::npos);
    const AppSettings exported = settings_from_ini(bundle.settings_ini);
    CHECK(exported.youtube_egress_state.empty());
    CHECK_EQ(exported.window_x, -32000);
    CHECK_EQ(exported.volume, 77);
    CHECK_EQ(exported.playback_history.size(), static_cast<size_t>(1));
    CHECK_EQ(exported.local_listen_history.size(), static_cast<size_t>(1));

    const fs::path out_file = root / L"test.lmprofile";
    std::wstring error;
    CHECK(write_profile_file(out_file.wstring(), bundle, error));
    ProfileBundle read_back;
    CHECK(read_profile_file(out_file.wstring(), read_back, error));
    CHECK_EQ(read_back.playlists.size(), static_cast<size_t>(1));
    CHECK_EQ(read_back.youtube_playlists, bundle.youtube_playlists);
    CHECK_EQ(read_back.session, bundle.session);
    CHECK_EQ(settings_from_ini(read_back.settings_ini).volume, 77);
    fs::remove_all(root, ec);
}

} // namespace

void run_profile_tests()
{
    test_profile_roundtrip();
    test_profile_remap_and_staging();
    test_profile_apply_missing_roots();
    test_profile_export_files();
}
