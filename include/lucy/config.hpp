#pragma once

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <system_error>
#include <vector>

namespace lucy::config {
namespace fs = std::filesystem;

inline std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

struct Values {
    std::map<std::string, std::string> values;
    std::map<std::string, fs::path> origins;

    std::string get(const std::string& key, const std::string& fallback = {}) const {
        const auto it = values.find(key);
        return it == values.end() ? fallback : it->second;
    }

    fs::path path(const std::string& key, const fs::path& fallback = {}) const {
        const auto it = values.find(key);
        if (it == values.end() || it->second.empty()) return fallback;
        fs::path value = it->second;
        const std::string raw = value.string();
        if (!raw.empty() && raw[0] == '~') {
#ifdef _WIN32
            const char* home = std::getenv("USERPROFILE");
#else
            const char* home = std::getenv("HOME");
#endif
            if (home) value = fs::path(home) / raw.substr(raw.size() > 1 && (raw[1] == '/' || raw[1] == '\\') ? 2 : 1);
        }
        if (value.is_relative()) {
            auto origin = origins.find(key);
            if (origin != origins.end()) value = origin->second / value;
        }
        std::error_code ec;
        auto absolute = fs::absolute(value, ec);
        return ec ? value.lexically_normal() : absolute.lexically_normal();
    }
};

inline std::string parse_value(std::string value) {
    value = trim(std::move(value));
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        std::string out;
        for (std::size_t i = 1; i + 1 < value.size(); ++i) {
            if (value[i] == '\\' && i + 2 < value.size()) {
                const char next = value[++i];
                if (next == 'n') out += '\n';
                else if (next == 't') out += '\t';
                else out += next;
            } else out += value[i];
        }
        return out;
    }
    if (value.size() >= 2 && value.front() == '\'' && value.back() == '\'')
        return value.substr(1, value.size() - 2);
    return value;
}

inline void read_file(const fs::path& file, Values& result) {
    std::ifstream input(file);
    if (!input) return;
    std::string section, line;
    while (std::getline(input, line)) {
        bool quoted = false, escaped = false;
        std::size_t comment = std::string::npos;
        for (std::size_t i = 0; i < line.size(); ++i) {
            const char c = line[i];
            if (escaped) { escaped = false; continue; }
            if (quoted && c == '\\') { escaped = true; continue; }
            if (c == '"' || c == '\'') quoted = !quoted;
            else if (c == '#' && !quoted) { comment = i; break; }
        }
        if (comment != std::string::npos) line.erase(comment);
        line = trim(std::move(line));
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        const auto equal = line.find('=');
        if (equal == std::string::npos) continue;
        const std::string key = trim(line.substr(0, equal));
        if (key.empty()) continue;
        const std::string full_key = section.empty() ? key : section + "." + key;
        result.values[full_key] = parse_value(line.substr(equal + 1));
        result.origins[full_key] = file.parent_path();
    }
}

inline fs::path home_config_file() {
#ifdef _WIN32
    const char* home = std::getenv("USERPROFILE");
    if (home && *home) return fs::path(home) / ".lucyrc";
    const char* drive = std::getenv("HOMEDRIVE");
    const char* path = std::getenv("HOMEPATH");
    if (drive && *drive && path && *path) return fs::path(std::string(drive) + path) / ".lucyrc";
#else
    const char* home = std::getenv("HOME");
    if (home && *home) return fs::path(home) / ".lucyrc";
#endif
    return {};
}

// Lucy has one user-level configuration file, just like ~/.bashrc.
// Project and installation directories never contribute another .lucyrc.
inline Values load(fs::path = {}, fs::path = {}) {
    Values result;
    const fs::path user_file = home_config_file();
    if (!user_file.empty()) read_file(user_file, result);
    return result;
}

} // namespace lucy::config
