#pragma once

#include <cstdio>
#include <string>

inline int g_test_checks = 0;
inline int g_test_failures = 0;

#define CHECK(cond)                                                            \
    do {                                                                       \
        ++g_test_checks;                                                       \
        if (!(cond)) {                                                         \
            ++g_test_failures;                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
        }                                                                      \
    } while (0)

#define CHECK_EQ(actual, expected)                                             \
    do {                                                                       \
        ++g_test_checks;                                                       \
        if (!((actual) == (expected))) {                                       \
            ++g_test_failures;                                                 \
            std::printf("FAIL %s:%d: expected %s == %s\n", __FILE__, __LINE__, \
                        #actual, #expected);                                   \
        }                                                                      \
    } while (0)

void run_core_tests();
void run_explorer_tests();
void run_playlist_tests();
void run_smart_views_tests();
void run_artwork_tests();
void run_audio_tests();
void run_youtube_tests();
void run_radio_search_tests();
void run_assoc_hash_tests();
void run_cue_tests();
void run_track_list_tests();
void run_playlist_scroll_tests();
void run_update_tests();
void run_sidebar_actions_tests();
void run_playback_rules_tests();
