#include "test_util.h"
#include <string>
int run_tray_render(const std::wstring& out_dir, bool full); int run_volume_pilot(const std::wstring& out_dir);
int run_main_render(const std::wstring& out_dir, bool full); int run_clicks_qa(const std::wstring& out_dir);
int run_ux_qa(const std::wstring& out_dir, const std::wstring& area_filter); int run_dialogs_render(const std::wstring& out_dir, bool full);
static std::wstring arg_wide(const char* p) {
    std::wstring s;
    for (; *p; ++p) s.push_back(static_cast<wchar_t>(*p));
    return s;
}
int main(int argc, char** argv) {
    if (argc < 3) {
    /* fall through to the test run below */ } else if (std::string(argv[1]) == "--qa-volume") {
        return run_volume_pilot(arg_wide(argv[2]));
    } else if (std::string(argv[1]) == "--render-tray") {
        return run_tray_render(arg_wide(argv[2]), argc >= 4 && std::string(argv[3]) == "all");
    } else if (std::string(argv[1]) == "--render-main") {
        return run_main_render(arg_wide(argv[2]), argc >= 4 && std::string(argv[3]) == "all");
    } else if (std::string(argv[1]) == "--qa-clicks") {
        return run_clicks_qa(arg_wide(argv[2]));
    } else if (std::string(argv[1]) == "--qa-ux") {
        return run_ux_qa(arg_wide(argv[2]), argc >= 4 ? arg_wide(argv[3]) : std::wstring());
    } else if (std::string(argv[1]) == "--render-dialogs") {
        return run_dialogs_render(arg_wide(argv[2]), argc >= 4 && std::string(argv[3]) == "all");
    }
    run_core_tests(); run_explorer_tests(); run_playlist_tests(); run_smart_views_tests(); run_artwork_tests(); run_audio_tests();
    run_youtube_tests(); run_radio_search_tests(); run_assoc_hash_tests(); run_cue_tests(); run_track_list_tests();
    run_playlist_scroll_tests(); run_update_tests(); run_sidebar_actions_tests(); run_playback_rules_tests();
    if (g_test_failures != 0) { std::printf("TEST_FAILED %d/%d checks failed\n", g_test_failures, g_test_checks); return 1; }
    std::printf("TEST_OK %d checks\n", g_test_checks); return 0;
}
