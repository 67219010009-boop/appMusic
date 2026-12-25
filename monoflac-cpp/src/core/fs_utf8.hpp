#pragma once

#include <filesystem>
#include <string>

namespace monoflac {

// Converts a UTF-8 std::string into std::filesystem::path cleanly on both POSIX and Windows.
// On Windows, std::filesystem::path(std::string) uses the ANSI codepage, which breaks
// Japanese/Thai filenames unless constructed from char8_t (UTF-8).
inline std::filesystem::path utf8Path(const std::string& utf8) {
#ifdef _WIN32
    return std::filesystem::path(
        reinterpret_cast<const char8_t*>(utf8.data()),
        reinterpret_cast<const char8_t*>(utf8.data() + utf8.size()));
#else
    return std::filesystem::path(utf8);
#endif
}

// Converts a std::filesystem::path back into a UTF-8 std::string cleanly on both POSIX and Windows.
inline std::string pathToUtf8(const std::filesystem::path& p) {
#ifdef _WIN32
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
#else
    return p.string();
#endif
}

}  // namespace monoflac
