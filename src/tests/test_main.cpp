#include "test_util.h"

#include <string>

int run_tray_render(const std::wstring& out_dir, bool full);
int run_volume_pilot(const std::wstring& out_dir);
int run_main_render(const std::wstring& out_dir, bool full);
int run_clicks_qa(const std::wstring& out_dir);
int run_ux_qa(const std::wstring& out_dir, const std::wstring& area_filter);
int run_dialogs_render(const std::wstring& out_dir, bool full);

int main(int argc, char** argv)
{
    if (argc >= 3 && std::string(argv[1]) == "--qa-volume") {
        std::wstring dir;
        for (const char* p = argv[2]; *p; ++p)
            dir.push_back(static_cast<wchar_t>(*p));
        return run_volume_pilot(dir);
    }
    if (argc >= 3 && std::string(argv[1]) == "--render-tray") {
        std::wstring dir;
        for (const char* p = argv[2]; *p; ++p)
            dir.push_back(static_cast<wchar_t>(*p));
        return run_tray_render(dir, argc >= 4 && std::string(argv[3]) == "all");
    }
    if (argc >= 3 && std::string(argv[1]) == "--render-main") {
        std::wstring dir;
        for (const char* p = argv[2]; *p; ++p)
            dir.push_back(static_cast<wchar_t>(*p));
        return run_main_render(dir, argc >= 4 && std::string(argv[3]) == "all");
    }
    if (argc >= 3 && std::string(argv[1]) == "--qa-clicks") {
        std::wstring dir;
        for (const char* p = argv[2]; *p; ++p)
            dir.push_back(static_cast<wchar_t>(*p));
        return run_clicks_qa(dir);
    }
    if (argc >= 3 && std::string(argv[1]) == "--qa-ux") {
        std::wstring dir;
        for (const char* p = argv[2]; *p; ++p)
            dir.push_back(static_cast<wchar_t>(*p));
        std::wstring area;
        if (argc >= 4) {
            for (const char* p = argv[3]; *p; ++p)
                area.push_back(static_cast<wchar_t>(*p));
        }
        return run_ux_qa(dir, area);
    }
    if (argc >= 3 && std::string(argv[1]) == "--render-dialogs") {
        std::wstring dir;
        for (const char* p = argv[2]; *p; ++p)
            dir.push_back(static_cast<wchar_t>(*p));
        return run_dialogs_render(dir, argc >= 4 && std::string(argv[3]) == "all");
    }
    run_core_tests();
    run_explorer_tests();
    run_playlist_tests();
    run_smart_views_tests();
    run_artwork_tests();
    run_audio_tests();
    run_youtube_tests();
    run_radio_search_tests();
    run_assoc_hash_tests();
    run_cue_tests();
    run_track_list_tests();
    run_playlist_scroll_tests();
    run_update_tests();
    run_sidebar_actions_tests();
    run_playback_rules_tests();

    if (g_test_failures != 0) {
        std::printf("TEST_FAILED %d/%d checks failed\n", g_test_failures, g_test_checks);
        return 1;
    }
    std::printf("TEST_OK %d checks\n", g_test_checks);
    return 0;
}
