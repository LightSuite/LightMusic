#include "test_util.h"

namespace core_tests {

void test_formatting();
void test_track_display();
void test_track_queue_display();
void test_settings();
void test_scan();
void test_library();
void test_cache();
void test_queue_basic();
void test_queue_shuffle();
void test_queue_mutations();
void test_queue_snapshot();
void test_tags_media();
void test_utf8_helpers();
void test_text_fold_and_paths();
void test_sections();
void test_library_sort();
void test_dev_identity();

} // namespace core_tests

void run_core_tests()
{
    core_tests::test_formatting();
    core_tests::test_track_display();
    core_tests::test_track_queue_display();
    core_tests::test_settings();
    core_tests::test_scan();
    core_tests::test_library();
    core_tests::test_cache();
    core_tests::test_queue_basic();
    core_tests::test_queue_shuffle();
    core_tests::test_queue_mutations();
    core_tests::test_queue_snapshot();
    core_tests::test_tags_media();
    core_tests::test_utf8_helpers();
    core_tests::test_text_fold_and_paths();
    core_tests::test_sections();
    core_tests::test_library_sort();
    core_tests::test_dev_identity();
}
