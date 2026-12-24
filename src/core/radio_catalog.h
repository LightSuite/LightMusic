#pragma once

#include <string>
#include <vector>

struct RadioStation {
    std::wstring id;
    std::wstring name;
    std::wstring url;
    std::wstring format; // mp3, aac, aacp
};

struct RadioCategory {
    std::wstring id;
    std::wstring name;
    std::wstring description;
    std::vector<RadioStation> stations;
};

// Curated internet radio catalog (Icecast/Shoutcast direct streams).
const std::vector<RadioCategory>& radio_catalog();
