#include "test_util.h"

#include <string>
#include <vector>

#include "app_version.h"
#include "assoc_registry.h"
#include "assoc_support.h"
#include "launch_args.h"
#include "shell_settings.h"
#include "startup_support.h"

void run_shell_tests()
{
    using namespace lm::assocreg;

    // ---- Association registry pure validators --------------------------------
    CHECK(valid_extension(L".mp3"));
    CHECK(valid_extension(L".FLAC"));
    CHECK(valid_extension(L".tar.gz"));
    CHECK(valid_extension(L".m4a"));
    CHECK(!valid_extension(nullptr));
    CHECK(!valid_extension(L""));
    CHECK(!valid_extension(L"."));
    CHECK(!valid_extension(L"mp3"));
    CHECK(!valid_extension(L".."));
    CHECK(!valid_extension(L".a..b"));
    CHECK(!valid_extension(L".a\\b"));
    CHECK(!valid_extension(L".a/b"));
    CHECK(!valid_extension(L".a b"));
    CHECK(!valid_extension(L".mp3."));
    std::wstring too_long = L"." + std::wstring(90, L'a');
    CHECK(!valid_extension(too_long.c_str()));

    CHECK(valid_progid(L"LightMusic.mp3"));
    CHECK(valid_progid(L"Applications.LightMusic.exe"));
    CHECK(!valid_progid(L"Applications\\LightMusic.exe"));
    CHECK(!valid_progid(nullptr));
    CHECK(!valid_progid(L""));
    CHECK(!valid_progid(L" leading"));
    CHECK(!valid_progid(L"trailing "));
    CHECK(!valid_progid(L"bad/path"));
    CHECK(!valid_progid(L"bad:path"));
    CHECK(!valid_progid(L"bad\\path"));
    CHECK(!valid_progid(L"bad\npath"));
    std::wstring long_pid(129, L'a');
    CHECK(!valid_progid(long_pid.c_str()));

    CHECK(progid_equal(L"LightMusic.mp3", L"lightmusic.MP3"));
    CHECK(!progid_equal(L"LightMusic.mp3", L"LightMusic.flac"));
    CHECK(is_own_choice(L"LightMusic.mp3", L"lightmusic.mp3"));
    CHECK(!is_own_choice(L"", L"LightMusic.mp3"));
    CHECK(!is_own_choice(L"Other.App", L"LightMusic.mp3"));
    CHECK(is_own_progid_for_ext(L"LightMusic.mp3", L".mp3"));
    CHECK(is_own_progid_for_ext(L"lightmusic.FLAC", L".flac"));
    CHECK(is_own_progid_for_ext(L"Applications\\LightMusic.exe", L".mp3"));
    CHECK(is_own_progid_for_ext(L"applications\\lightmusic.exe", L".wav"));
    CHECK(!is_own_progid_for_ext(L"LightMusic.flac", L".mp3"));
    CHECK(!is_own_progid_for_ext(L"Applications\\Other.exe", L".mp3"));
    CHECK(!is_own_progid_for_ext(L"", L".mp3"));
    CHECK(!is_own_progid_for_ext(L"LightMusic.mp3", nullptr));

    // ---- Shared supported-extension list + startup formatting ----------------
    CHECK_EQ(lm::assoc::kCount, 10);
    CHECK(lm::assoc::is_supported_ext(L".mp3"));
    CHECK(lm::assoc::is_supported_ext(L".FLAC"));
    CHECK(!lm::assoc::is_supported_ext(L".txt"));
    const std::wstring run_cmd =
        lm::startup::run_command(L"C:\\Program Files\\LightMusic\\LightMusic.exe");
    CHECK_EQ(run_cmd,
             std::wstring(L"\"C:\\Program Files\\LightMusic\\LightMusic.exe\" --minimized"));
    CHECK(lm::startup::is_lightmusic_command(run_cmd));
    CHECK(!lm::startup::is_lightmusic_command(L"\"C:\\Other\\app.exe\" --minimized"));

    // ---- CLI argument parsing -------------------------------------------------
    using lm::launch::Args;
    using lm::launch::Mode;
    using lm::launch::parse_args;
    using lm::launch::parse_path_list_text;

    {
        Args a = parse_args({ L"C:\\Music\\a.mp3", L"--minimized" }, false);
        CHECK(a.mode == Mode::Play);
        CHECK(a.start_minimized);
        CHECK(!a.dev_mode);
        CHECK_EQ(a.paths.size(), size_t{1});
        CHECK_EQ(a.paths[0], std::wstring(L"C:\\Music\\a.mp3"));
    }
    {
        Args a = parse_args({ L"--play", L"C:\\Music\\song one.mp3" }, false);
        CHECK(a.mode == Mode::Play);
        CHECK_EQ(a.paths.size(), size_t{1});
        CHECK_EQ(a.paths[0], std::wstring(L"C:\\Music\\song one.mp3"));
    }
    {
        Args a = parse_args({ L"--enqueue", L"a.mp3", L"b.flac" }, false);
        CHECK(a.mode == Mode::Enqueue);
        CHECK_EQ(a.paths.size(), size_t{2});
        CHECK_EQ(a.paths[1], std::wstring(L"b.flac"));
    }
    {
        // Bare --list is the enqueue overflow form.
        Args a = parse_args({ L"--list", L"C:\\tmp\\sel.txt" }, false);
        CHECK(a.mode == Mode::Enqueue);
        CHECK_EQ(a.list_path, std::wstring(L"C:\\tmp\\sel.txt"));
        CHECK(a.paths.empty());
    }
    {
        Args a = parse_args({ L"--play", L"--list", L"C:\\tmp\\sel.txt" }, false);
        CHECK(a.mode == Mode::Play);
        CHECK_EQ(a.list_path, std::wstring(L"C:\\tmp\\sel.txt"));
    }
    {
        Args a = parse_args({ L"--silent", L"--dev", L"--tray" }, true);
        CHECK(a.start_silent);
        CHECK(a.start_minimized);
        CHECK(a.dev_mode);
    }
    {
        Args a = parse_args({ L"--dev" }, true);
        CHECK(a.dev_mode);
        CHECK(!a.start_silent);
    }

    {
        const std::string bytes =
            std::string("\xEF\xBB\xBF") + "C:\\one.mp3\r\nC:\\two two.flac\n\nC:\\three.ogg\n";
        const std::vector<std::wstring> paths = parse_path_list_text(bytes);
        CHECK_EQ(paths.size(), size_t{3});
        CHECK_EQ(paths[0], std::wstring(L"C:\\one.mp3"));
        CHECK_EQ(paths[1], std::wstring(L"C:\\two two.flac"));
        CHECK_EQ(paths[2], std::wstring(L"C:\\three.ogg"));
        CHECK(parse_path_list_text("").empty());
        CHECK(parse_path_list_text("\r\n\n").empty());
        // UTF-8 decoding (non-ASCII path).
        const std::string utf8 = "C:\\M\xC3\xBCsik\\\xC3\xA9.mp3\n";
        const std::vector<std::wstring> wide = parse_path_list_text(utf8);
        CHECK_EQ(wide.size(), size_t{1});
        CHECK_EQ(wide[0], std::wstring(L"C:\\M\u00FCsik\\\u00E9.mp3"));
    }

    // ---- Shell settings pure helpers -----------------------------------------
    using namespace lm::shellcfg;
    CHECK_EQ(package_prefix(), std::wstring(L"LightMusic.ShellExtension_"));
    CHECK_EQ(package_version_prefix(L"1.5.40"),
             std::wstring(L"LightMusic.ShellExtension_1.5.40.0_"));
    CHECK_EQ(package_current_prefix(),
             std::wstring(L"LightMusic.ShellExtension_") + LIGHTMUSIC_VERSION_WIDE + L".0_");
    CHECK_EQ(msix_file_name(), std::wstring(L"LightMusic.identity.msix"));
    CHECK_EQ(shell_dll_name(), std::wstring(L"lmshellext.dll"));
    CHECK(shell_files_sufficient(true, true, false));
    CHECK(!shell_files_sufficient(true, false, false));
    CHECK(!shell_files_sufficient(false, true, false));
    CHECK(!shell_files_sufficient(true, true, true));
}
