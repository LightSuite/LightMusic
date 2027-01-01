#pragma once

#include <string>
#include <vector>

// Pure command-line contract shared by main() and shell integration tests.
//
//   LightMusic.exe [--minimized|--tray] [--silent] [--dev]
//                  [--play] <path>...
//                  [--enqueue] <path>...
//                  [--list <file>]          (bare --list means enqueue)
//
// A --list file contains one UTF-8 path per line (CRLF/LF, optional BOM).
namespace lm::launch {

enum class Mode {
    Play,
    Enqueue,
};

struct Args {
    bool start_minimized = false;
    bool start_silent = false;
    bool dev_mode = false;
    Mode mode = Mode::Play;
    std::wstring list_path;
    std::vector<std::wstring> paths;
};

// Pure argv parser. argv excludes the program name. exe_is_dev mirrors the
// renamed LightMusic-DEV.exe detection. --dev sets dev_mode. Bare --list
// selects enqueue mode unless --play/--enqueue was given explicitly.
Args parse_args(const std::vector<std::wstring>& argv, bool exe_is_dev);

// Pure list decoding: one UTF-8 path per line, strips UTF-8 BOM and trailing
// CR, skips blank lines.
std::vector<std::wstring> parse_path_list_text(const std::string& utf8);

// Reads a list file from disk (binary) and decodes it with parse_path_list_text.
bool read_path_list_file(const std::wstring& path, std::vector<std::wstring>& out);

} // namespace lm::launch
