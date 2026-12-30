#include "test_util.h"

#include <string>

#include "assoc_hash.h"
#include "assoc_support.h"
#include "startup_support.h"

void run_assoc_hash_tests()
{
    using assoc_hash::compute_legacy_hash;
    using assoc_hash::compute_userchoice_latest_hash;

    // Vectors produced by the reference managed engine (PS-SFTA 2.0.1).
    CHECK_EQ(compute_userchoice_latest_hash(L"abc"), std::string("zlBh77ahVSk="));

    const std::wstring sample =
        L".mp3s-1-5-21-3189877592-2274200890-1404665189-1001LightMusic.mp3"
        L"01db520e5e240400d9087240-1a6f-40cc-9ea2-3349035204d6"
        L"{3822B7CA-C2F4-4889-B8CC-4CE39A8FB81C}"
        L"12345678-1234-1234-1234-123456789abc";
    CHECK_EQ(compute_userchoice_latest_hash(sample), std::string("VBnnqRaopGQ="));

    std::wstring upper = sample;
    for (wchar_t& c : upper) {
        if (c >= L'a' && c <= L'z')
            c = static_cast<wchar_t>(c - L'a' + L'A');
    }
    CHECK_EQ(compute_userchoice_latest_hash(upper), std::string("VBnnqRaopGQ="));

    const std::wstring legacy =
        L".mp3s-1-5-21-3189877592-2274200890-1404665189-1001lightmusic.mp3"
        L"01db520e5e24040user choice set via windows user experience "
        L"{d18b6dd5-6124-4341-9318-804003bafa0b}";
    CHECK_EQ(compute_legacy_hash(legacy), std::string("U6Es7iiWOJU="));
    CHECK_EQ(compute_legacy_hash(L""), std::string());
    CHECK_EQ(compute_legacy_hash(L"ab"), std::string());

    // Shared supported-extension list and startup Run command formatting.
    CHECK_EQ(lm::assoc::kCount, 10);
    CHECK(lm::assoc::is_supported_ext(L".mp3"));
    CHECK(lm::assoc::is_supported_ext(L".FLAC"));
    CHECK(!lm::assoc::is_supported_ext(L".txt"));
    const std::wstring run_cmd = lm::startup::run_command(L"C:\\Program Files\\LightMusic\\LightMusic.exe");
    CHECK_EQ(run_cmd, std::wstring(L"\"C:\\Program Files\\LightMusic\\LightMusic.exe\" --minimized"));
    CHECK(lm::startup::is_lightmusic_command(run_cmd));
    CHECK(!lm::startup::is_lightmusic_command(L"\"C:\\Other\\app.exe\" --minimized"));
}
