#pragma once

#include <string>

namespace cat {

#ifndef CATCURSOR_VERSION_STR
#define CATCURSOR_VERSION_STR "1.1.7"
#endif

inline constexpr const char* kAppVersion = CATCURSOR_VERSION_STR;
inline constexpr const char* kRepoUrl = "https://github.com/Nemo-TuTu/CatCursor-Native";
inline constexpr const char* kReleasesLatestUrl = "https://github.com/Nemo-TuTu/CatCursor-Native/releases/latest";

// Parses "v1.1.5" or "1.2.0" into {major, minor, patch}. Returns false on invalid input.
inline bool parseSemVer(const std::string& raw, int out[3]) {
    size_t i = 0;
    while (i < raw.size() && (raw[i] == 'v' || raw[i] == 'V' || raw[i] == ' ')) ++i;
    int nums[3] = {0, 0, 0};
    int part = 0;
    bool anyDigit = false;
    while (i < raw.size() && part < 3) {
        char c = raw[i];
        if (c >= '0' && c <= '9') {
            anyDigit = true;
            nums[part] = nums[part] * 10 + (c - '0');
            if (nums[part] > 99999) return false;
        } else if (c == '.') {
            if (!anyDigit) return false;
            ++part;
            anyDigit = false;
        } else {
            break;
        }
        ++i;
    }
    if (!anyDigit) return false;
    out[0] = nums[0];
    out[1] = nums[1];
    out[2] = nums[2];
    return true;
}

// Returns -1 if a < b, 0 if equal (or invalid), +1 if a > b.
inline int compareSemVer(const std::string& a, const std::string& b) {
    int va[3]{}, vb[3]{};
    if (!parseSemVer(a, va) || !parseSemVer(b, vb)) return 0;
    for (int k = 0; k < 3; ++k) {
        if (va[k] != vb[k]) return (va[k] < vb[k]) ? -1 : 1;
    }
    return 0;
}

// Extracts release tag (e.g. "v1.1.5") from a GitHub redirect Location like ".../releases/tag/v1.1.5".
inline std::string extractTagFromReleaseUrl(const std::string& url) {
    const std::string marker = "/releases/tag/";
    size_t pos = url.find(marker);
    if (pos == std::string::npos) return {};
    pos += marker.size();
    size_t end = pos;
    while (end < url.size() && url[end] != '?' && url[end] != '#' && url[end] != '/' &&
           url[end] != '\r' && url[end] != '\n' && url[end] != ' ') {
        ++end;
    }
    return url.substr(pos, end - pos);
}

} // namespace cat
