#include "test_util.h"

#include <string>

#include "update_check.h"

namespace {

void test_versions()
{
    CHECK_EQ(normalize_version(L"v1.5.0"), std::wstring(L"1.5.0"));
    CHECK_EQ(normalize_version(L" 2.10 "), std::wstring(L"2.10"));
    CHECK_EQ(normalize_version(L""), std::wstring(L""));
    CHECK_EQ(compare_versions(L"1.5.0", L"v1.5.0"), 0);
    CHECK_EQ(compare_versions(L"1.5.0", L"1.5"), 0);
    CHECK(compare_versions(L"1.6.0", L"1.5.0") > 0);
    CHECK(compare_versions(L"1.5.10", L"1.5.2") > 0);
    CHECK(compare_versions(L"2.0", L"1.99.99") > 0);
    CHECK(compare_versions(L"1.5.0", L"1.5.1") < 0);
    CHECK(update_is_newer(L"1.5.0", L"v1.6.0"));
    CHECK(!update_is_newer(L"1.5.0", L"v1.5.0"));
    CHECK(!update_is_newer(L"1.5.0", L"1.4.9"));
}

void test_release_json()
{
    const std::string digest(64, 'a');
    const std::string json =
        "{\"tag_name\":\"v1.6.0\",\"draft\":false,\"prerelease\":false,"
        "\"body\":\"notes with \\\"quotes\\\" and {braces}\",\"assets\":["
        "{\"name\":\"LightMusic-v1.6.0-win64-setup.exe.sha256\","
        "\"browser_download_url\":\"https://github.com/LightSuite/LightMusic/releases/download/v1.6.0/checksum\","
        "\"size\":101},"
        "{\"name\":\"LightMusic-v1.6.0-win64.zip\","
        "\"browser_download_url\":\"https://github.com/LightSuite/LightMusic/releases/download/v1.6.0/LightMusic-v1.6.0-win64.zip\","
        "\"size\":5000},"
        "{\"name\":\"LightMusic-v1.6.0-win64-setup.exe\","
        "\"browser_download_url\":\"https://github.com/LightSuite/LightMusic/releases/download/v1.6.0/LightMusic-v1.6.0-win64-setup.exe\","
        "\"size\":10383274,\"digest\":\"sha256:" +
        digest +
        "\"}]}";
    UpdateRelease release;
    std::wstring error;
    CHECK(parse_github_latest_release_json(json, release, &error));
    CHECK(release.found);
    CHECK_EQ(release.tag, std::wstring(L"v1.6.0"));
    CHECK_EQ(release.version, std::wstring(L"1.6.0"));
    CHECK_EQ(release.setup_name, std::wstring(L"LightMusic-v1.6.0-win64-setup.exe"));
    CHECK_EQ(release.setup_url,
             std::wstring(L"https://github.com/LightSuite/LightMusic/releases/download/v1.6.0/"
                          L"LightMusic-v1.6.0-win64-setup.exe"));
    CHECK_EQ(release.size_bytes, uint64_t{ 10383274 });
    CHECK_EQ(release.sha256, std::wstring(digest.begin(), digest.end()));

    UpdateRelease bad;
    CHECK(!parse_github_latest_release_json("", bad));
    CHECK(!parse_github_latest_release_json("{\"tag_name\":\"v1.6.0\",\"assets\":[]}", bad));
    CHECK(!parse_github_latest_release_json(
        "{\"tag_name\":\"v1.6.0\",\"assets\":[{\"name\":\"LightMusic-v1.6.0-win64.zip\","
        "\"browser_download_url\":\"https://github.com/x.zip\"}]}",
        bad));

    UpdateRelease name;
    name.setup_name = L"..\\evil/name?.exe";
    const std::wstring safe = update_installer_file_name(name);
    CHECK(safe.find(L'\\') == std::wstring::npos);
    CHECK(safe.find(L'/') == std::wstring::npos);
    CHECK(safe.size() >= 4 && safe.substr(safe.size() - 4) == L".exe");
    CHECK_EQ(update_installer_file_name(UpdateRelease{}),
             std::wstring(L"LightMusic-update-setup.exe"));
}

} // namespace

void run_update_tests()
{
    test_versions();
    test_release_json();
}
