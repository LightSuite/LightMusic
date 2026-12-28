#pragma once

// Internal declarations shared between the App implementation translation units
// (app*.cpp). Not included by public headers or tests.

#include "app.h"

namespace lm_app {

using SearchResultCache = std::vector<std::pair<std::wstring, std::vector<Track>>>;

std::wstring normalize_root(std::wstring path);
std::vector<uint32_t> track_indices_under_folder(const std::vector<Track>& tracks,
                                                 const std::wstring& folder);
const std::vector<Track>* find_search_cache(const SearchResultCache& cache,
                                            const std::wstring& query);
void store_search_cache(SearchResultCache& cache, const std::wstring& query,
                        const std::vector<Track>& results);
void toggle_sort_state(int& column, bool& descending, int next_column);
float volume_gain_from_percent(int percent, bool logarithmic);
double analyse_track_gain_db(const std::wstring& path);
int radio_category_for_flat_index(int flat_index, const RadioCategory*& category_out);
const wchar_t* fav_group_label(int group);
bool fav_group_contains(int group, const std::wstring& playlist_id);
std::wstring youtube_favs_group_name(const std::wstring& playlist_id);
bool youtube_dead_error(const std::wstring& error);
std::wstring sanitize_radio_field(const std::wstring& value);
std::wstring sanitize_search_query(const std::wstring& query);

} // namespace lm_app
