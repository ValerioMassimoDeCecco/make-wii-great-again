#pragma once

#include <algorithm>
#include <string>

// Entry point of the static (AOT) PowerPC -> C++ recompiler.
// Shared by the make-wii-great-again CLI and by Make Wii Great Again Studio, which embeds it.
int RunMakeWiiGreatAgainRecompiler(int argc, char* argv[]);

// File stem used for the generated sources (<stem>.cpp, <stem>_N.cpp, <stem>_shared.hpp)
// and for the recompiled executable (<stem>.exe / <stem>). Spaces, parentheses and
// commas are kept; invalid filename characters and control characters become '_',
// trailing dots/spaces are dropped, and device paths or empty stems fall back to "game".
inline std::string RecompilerOutputStem(const std::string& inputPath) {
    std::string raw = inputPath;
    std::replace(raw.begin(), raw.end(), '\\', '/');
    while (!raw.empty() && raw.back() == '/') raw.pop_back();
    const size_t slash = raw.find_last_of('/');
    std::string name = (slash == std::string::npos) ? raw : raw.substr(slash + 1);
    // Drive roots (C:), raw devices (\\.\PhysicalDriveN) and /dev nodes have no file stem.
    const bool deviceOrRoot = raw.rfind("//./", 0) == 0 || raw.rfind("/dev/", 0) == 0 ||
                              (raw.size() >= 2 && raw.size() <= 3 && raw[1] == ':');
    if (deviceOrRoot) name.clear();
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos && dot != 0) name.erase(dot);

    std::string stem;
    stem.reserve(name.size());
    for (unsigned char ch : name) {
        if (ch < 0x20 || ch == 0x7F) {
            stem.push_back('_');
        } else if (ch == '<' || ch == '>' || ch == ':' || ch == '"' || ch == '|' ||
                   ch == '?' || ch == '*' || ch == ';') {
            // ';' is valid on Windows/Linux but separates CMake list elements.
            stem.push_back('_');
        } else {
            stem.push_back(static_cast<char>(ch));
        }
    }
    while (!stem.empty() && (stem.back() == '.' || stem.back() == ' ')) stem.pop_back();
    if (stem.empty()) stem = "game";
    return stem;
}
