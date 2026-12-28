#pragma once

#include <cstddef>
#include <string>
#include <vector>

struct RadioStation {
    std::wstring id;
    std::wstring name;
    std::wstring url;
    std::wstring format; // mp3, aac, aacp
    std::wstring favicon{}; // station logo URL (http/https), empty when none
};

struct RadioCategory {
    std::wstring id;
    std::wstring name;
    std::wstring description;
    std::vector<RadioStation> stations;
};

// Curated internet radio catalog (Icecast/Shoutcast direct streams).
const std::vector<RadioCategory>& radio_catalog();

// Sidebar/group display order: fixed countries first, then the rest.
struct RadioCatalogSidebarOrder {
    std::vector<size_t> indices; // into radio_catalog()
    size_t country_count = 0;
};
RadioCatalogSidebarOrder radio_catalog_sidebar_order();
