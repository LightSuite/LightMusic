#include "qa_ux_common.h"

int run_ux_qa(const std::wstring& out_dir, const std::wstring& area_filter)
{
    int only_area = -1; // -1 = all areas
    if (!area_filter.empty()) {
        std::wstring f = area_filter;
        for (wchar_t& ch : f) {
            if (ch >= L'a' && ch <= L'z')
                ch = static_cast<wchar_t>(ch - L'a' + L'A');
        }
        if (f == L"ALL") {
            only_area = -1;
        } else if (f.size() == 1 && f[0] >= L'A' && f[0] <= L'E') {
            only_area = static_cast<int>(f[0] - L'A');
        } else {
            std::printf("QA_FAIL args.unknown_area filter=%s\n",
                        qaux::to_utf8(area_filter).c_str());
            std::printf("QA_DONE failures=1\n");
            return 1;
        }
    }

    using namespace qaux;
    lm_set_dev_mode(true);
    g_out_dir = out_dir;
    g_failures = 0;
    for (int i = 0; i < 5; ++i) {
        g_section_pass[i] = 0;
        g_section_fail[i] = 0;
    }
    if (!text_init()) {
        std::printf("QA_FAIL init text_init\nQA_DONE failures=1\n");
        return 1;
    }
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    if (!render_guard_selftest("ux")) {
        std::printf("QA_FAIL init guard_selftest\nQA_DONE failures=1\n");
        return 1;
    }
    set_themed_menu_test_hook(&menu_test_hook);

    if (only_area < 0 || only_area == 0) {
        run_a_local();
        run_a_radio();
        run_a_youtube();
        run_a_sidebar();
    }
    if (only_area < 0 || only_area == 1) {
        run_b_local();
        run_b_youtube();
        run_b_radio();
        run_b_restored();
        run_b_chrome();
    }
    if (only_area < 0 || only_area == 2)
        test_area_c();
    if (only_area < 0 || only_area == 3) {
        run_d_menus();
        run_d_goto_song();
        run_d_like_shortcut();
        run_d_saved_playlists();
    }
    if (only_area < 0 || only_area == 4)
        test_area_e();

    set_themed_menu_test_hook(nullptr);
    cleanup_fake_youtube_files();
    std::printf("QA_SUMMARY A=%d/%d B=%d/%d C=%d/%d D=%d/%d E=%d/%d\n",
                g_section_pass[0], g_section_pass[0] + g_section_fail[0],
                g_section_pass[1], g_section_pass[1] + g_section_fail[1],
                g_section_pass[2], g_section_pass[2] + g_section_fail[2],
                g_section_pass[3], g_section_pass[3] + g_section_fail[3],
                g_section_pass[4], g_section_pass[4] + g_section_fail[4]);
    std::printf("QA_DONE failures=%d\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
