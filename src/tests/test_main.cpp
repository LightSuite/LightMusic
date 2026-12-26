#include "test_util.h"

int main()
{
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

    if (g_test_failures != 0) {
        std::printf("TEST_FAILED %d/%d checks failed\n", g_test_failures, g_test_checks);
        return 1;
    }
    std::printf("TEST_OK %d checks\n", g_test_checks);
    return 0;
}
