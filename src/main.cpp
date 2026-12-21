#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <cstdint>
#include "lucy/lucy.hpp"
#include "lucy/config.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <string>
#include <vector>
#ifdef _WIN32
#include <process.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace {

#ifndef LUCY_VERSION_STRING
#define LUCY_VERSION_STRING "2.1.0"
#endif
constexpr const char* LUCY_VERSION = LUCY_VERSION_STRING;

void print_usage() {
    std::cout
        << "Lucy " << LUCY_VERSION << "\n"
        << "Usage:\n"
        << "  lucy <file.lucy> [arguments...]\n"
        << "  lucy run <command> [arguments...]\n"
        << "  lucy commands\n"
        << "  lucy tools                  List discovered Lucy tools\n"
        << "  lucy install-tool <package-directory>  Install a local tool package\n"
        << "  lucy uninstall-tool <package-or-command>  Remove a user tool package\n"
        << "  lucy install-tool-shims [directory]  Generate direct command shims\n"
        << "  lucy <tool> [arguments...]  Run an installed/source Lucy tool\n"
        << "  lucy install-binstubs [directory]\n"
        << "  lucy -e <code> [arguments...]\n"
        << "  lucy --check <file.lucy>\n"
        << "  lucy -i | --interactive\n\n"
        << "Options:\n"
        << "  -i, --interactive  Start the REPL\n"
        << "  -e, --eval CODE    Run a line of code\n"
        << "  --check FILE       Check the syntax of FILE without running it\n"
        << "  -h, --help         Show this help\n"
        << "  -v, --version      Show version\n\n"
        << "Project commands are declared in lucy.toml under [commands].\n"
        << "Script arguments are available in ARGV (and argv).\n";
}

std::string trim(std::string value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    const auto last = value.find_last_not_of(" \t\r\n");
    return value.substr(first, last - first + 1);
}

std::string unquote_toml_string(const std::string& value) {
    const std::string v = trim(value);
    if (v.size() < 2 || v.front() != '"' || v.back() != '"')
        throw std::runtime_error("lucy.toml: command entries must be quoted strings");
    std::string out;
    for (std::size_t i = 1; i + 1 < v.size(); ++i) {
        if (v[i] == '\\') {
            if (++i + 1 > v.size()) throw std::runtime_error("lucy.toml: invalid escape");
            if (v[i] == '"' || v[i] == '\\') out += v[i];
            else throw std::runtime_error("lucy.toml: unsupported escape in command path");
        } else {
            out += v[i];
        }
    }
    return out;
}

std::map<std::string, std::string> load_commands(const fs::path& manifest) {
    std::ifstream input(manifest);
    if (!input) throw std::runtime_error("cannot read " + manifest.string());
    std::map<std::string, std::string> commands;
    std::string line;
    bool in_commands = false;
    std::size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        bool quoted = false, escaped = false;
        std::size_t comment = std::string::npos;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (escaped) { escaped = false; continue; }
            if (quoted && line[i] == '\\') { escaped = true; continue; }
            if (line[i] == '"') quoted = !quoted;
            else if (line[i] == '#' && !quoted) { comment = i; break; }
        }
        if (comment != std::string::npos) line.erase(comment);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            in_commands = line == "[commands]";
            continue;
        }
        if (!in_commands) continue;
        const auto equal = line.find('=');
        if (equal == std::string::npos)
            throw std::runtime_error(manifest.string() + ":" + std::to_string(line_number) + ": expected key = \"path\"");
        std::string name = trim(line.substr(0, equal));
        if (name.empty() || !std::isalpha(static_cast<unsigned char>(name[0])))
            throw std::runtime_error(manifest.string() + ":" + std::to_string(line_number) + ": invalid command name");
        for (char c : name) {
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'))
                throw std::runtime_error(manifest.string() + ":" + std::to_string(line_number) + ": invalid command name");
        }
        const std::string path = unquote_toml_string(line.substr(equal + 1));
        if (path.empty()) throw std::runtime_error(manifest.string() + ":" + std::to_string(line_number) + ": command path cannot be empty");
        if (!commands.emplace(name, path).second)
            throw std::runtime_error(manifest.string() + ":" + std::to_string(line_number) + ": duplicate command '" + name + "'");
    }
    return commands;
}

fs::path find_project(fs::path start) {
    std::error_code ec;
    start = fs::absolute(start, ec);
    if (ec) start = fs::current_path();
    if (!fs::is_directory(start)) start = start.parent_path();
    while (!start.empty()) {
        if (fs::exists(start / "lucy.toml")) return start;
        const fs::path parent = start.parent_path();
        if (parent == start) break;
        start = parent;
    }
    throw std::runtime_error("no lucy.toml found in this directory or its parents");
}

int execute_project_command(const fs::path& project, const std::string& name,
                            const std::vector<std::string>& args) {
    const auto commands = load_commands(project / "lucy.toml");
    const auto found = commands.find(name);
    if (found == commands.end()) {
        std::string available;
        for (const auto& item : commands) {
            if (!available.empty()) available += ", ";
            available += item.first;
        }
        throw std::runtime_error("unknown project command '" + name + "'" +
            (available.empty() ? "" : "; available: " + available));
    }
    const fs::path relative_entry(found->second);
    if (relative_entry.is_absolute())
        throw std::runtime_error("command '" + name + "' must use a project-relative path");
    const fs::path project_root = fs::weakly_canonical(project);
    const fs::path script = fs::weakly_canonical(project_root / relative_entry);
    const fs::path relative_script = fs::relative(script, project_root);
    if (relative_script.empty() || *relative_script.begin() == "..")
        throw std::runtime_error("command '" + name + "' resolves outside the project directory");
    if (!fs::exists(script) || !fs::is_regular_file(script))
        throw std::runtime_error("command '" + name + "' points to a missing file: " + script.string());
    // Run project commands from a deterministic project-root working directory.
    fs::current_path(project_root);
    lucy::run_file(script.string(), args);
    return 0;
}

fs::path default_bin_directory() {
#ifdef _WIN32
    const char* profile = std::getenv("USERPROFILE");
    if (profile && *profile) return fs::path(profile) / ".lucy" / "bin";
    const char* drive = std::getenv("HOMEDRIVE");
    const char* path = std::getenv("HOMEPATH");
    if (drive && path) return fs::path(std::string(drive) + path) / ".lucy" / "bin";
    return fs::current_path() / ".lucy" / "bin";
#else
    const char* home = std::getenv("HOME");
    if (home && *home) return fs::path(home) / ".local" / "bin";
    return fs::current_path() / ".lucy" / "bin";
#endif
}

#ifndef _WIN32
std::string shell_quote(const std::string& value) {
    std::string out = "'";
    for (char c : value) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out + "'";
}
#endif

int install_binstubs(const fs::path& project, fs::path bin_dir, const std::string& executable) {
    const auto commands = load_commands(project / "lucy.toml");
    if (commands.empty()) {
        std::cout << "No [commands] entries found in " << (project / "lucy.toml").string() << "\n";
        return 0;
    }
    fs::create_directories(bin_dir);
    std::size_t installed = 0;
    for (const auto& item : commands) {
#ifdef _WIN32
        const fs::path stub = bin_dir / (item.first + ".cmd");
        std::ofstream out(stub, std::ios::binary);
        if (!out) throw std::runtime_error("cannot write binstub: " + stub.string());
        out << "@echo off\r\n"
            << "setlocal DisableDelayedExpansion\r\n"
            << "\"" << executable << "\" --project-command \"" << project.string()
            << "\" \"" << item.first << "\" %*\r\n"
            << "exit /b %errorlevel%\r\n";
#else
        const fs::path stub = bin_dir / item.first;
        std::ofstream out(stub);
        if (!out) throw std::runtime_error("cannot write binstub: " + stub.string());
        out << "#!/bin/sh\nexec " << shell_quote(executable)
            << " --project-command " << shell_quote(project.string())
            << " " << shell_quote(item.first) << " \"$@\"\n";
        out.close();
        fs::permissions(stub, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write |
                              fs::perms::group_exec | fs::perms::group_read |
                              fs::perms::others_exec | fs::perms::others_read,
                        fs::perm_options::replace);
#endif
        ++installed;
        std::cout << "  " << item.first << " -> " << stub.string() << "\n";
    }
    std::cout << "Installed " << installed << " Lucy binstub(s) in " << bin_dir.string() << "\n";
#ifndef _WIN32
    std::cout << "Ensure this directory is on PATH (for example: export PATH=\"$HOME/.local/bin:$PATH\").\n";
#endif
    return 0;
}


// argv[0] is only a name when started through PATH, so ask the OS instead.
fs::path self_path(const char* argv0) {
    std::error_code ec;
#if defined(_WIN32)
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length > 0 && length < buffer.size()) { buffer.resize(length); return fs::path(buffer); }
#elif defined(__APPLE__)
    char buffer[4096];
    std::uint32_t size = sizeof(buffer);
    if (_NSGetExecutablePath(buffer, &size) == 0) return fs::weakly_canonical(buffer, ec);
#else
    const fs::path link = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return link;
#endif
    return fs::absolute(argv0, ec);
}

struct ToolDescriptor {
    std::string command;
    std::string package_name;
    fs::path package_root;
    fs::path entry;
    std::string version = "0.0.0";
};

bool valid_command_name(const std::string& name) {
    const auto alpha = [](unsigned char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); };
    const auto digit = [](unsigned char c) { return c >= '0' && c <= '9'; };
    if (name.empty() || !alpha(static_cast<unsigned char>(name.front()))) return false;
    return std::all_of(name.begin(), name.end(), [&](unsigned char c) {
        return alpha(c) || digit(c) || c == '-' || c == '_';
    });
}

std::string manifest_value(const std::string& line, const fs::path& manifest,
                           std::size_t line_number) {
    const std::string value = trim(line);
    if (value.size() < 2 || value.front() != '"' || value.back() != '"')
        throw std::runtime_error(manifest.string() + ":" + std::to_string(line_number) +
                                 ": expected a quoted string");
    std::string result;
    for (std::size_t i = 1; i + 1 < value.size(); ++i) {
        if (value[i] == '\\') {
            if (i + 2 >= value.size()) throw std::runtime_error(manifest.string() + ": invalid escape");
            const char escaped = value[++i];
            if (escaped != '\\' && escaped != '"')
                throw std::runtime_error(manifest.string() + ": unsupported string escape");
            result += escaped;
        } else result += value[i];
    }
    return result;
}

// Read only the package kind before invoking tool-specific validation. Library
// packages share the global package directory with tools, but are resolved by
// the module loader and must not be diagnosed as malformed tools.
std::string read_package_type(const fs::path& package_root) {
    const fs::path manifest = package_root / "lucy.package";
    std::ifstream input(manifest);
    if (!input) throw std::runtime_error("cannot read package manifest: " + manifest.string());
    std::string section, type, line;
    std::size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        bool quoted = false, escaped = false;
        std::size_t comment = std::string::npos;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (escaped) { escaped = false; continue; }
            if (quoted && line[i] == '\\') { escaped = true; continue; }
            if (line[i] == '"') quoted = !quoted;
            else if (line[i] == '#' && !quoted) { comment = i; break; }
        }
        if (comment != std::string::npos) line.erase(comment);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        const auto equal = line.find('=');
        if (equal == std::string::npos || section != "package" || trim(line.substr(0, equal)) != "type") continue;
        type = manifest_value(line.substr(equal + 1), manifest, line_number);
    }
    return type;
}

ToolDescriptor read_tool_package(const fs::path& package_root) {
    const fs::path manifest = package_root / "lucy.package";
    std::ifstream input(manifest);
    if (!input) throw std::runtime_error("cannot read package manifest: " + manifest.string());
    std::string package_name, version = "0.0.0", type, entry, command;
    std::string section, line;
    std::size_t line_number = 0;
    while (std::getline(input, line)) {
        ++line_number;
        bool quoted = false, escaped = false;
        std::size_t comment = std::string::npos;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (escaped) { escaped = false; continue; }
            if (quoted && line[i] == '\\') { escaped = true; continue; }
            if (line[i] == '"') quoted = !quoted;
            else if (line[i] == '#' && !quoted) { comment = i; break; }
        }
        if (comment != std::string::npos) line.erase(comment);
        line = trim(line);
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            section = trim(line.substr(1, line.size() - 2));
            continue;
        }
        const auto equal = line.find('=');
        if (equal == std::string::npos) continue;
        const std::string key = trim(line.substr(0, equal));
        // Ignore metadata owned by other manifest sections/versions. Only parse
        // the string-valued fields that the core tool resolver consumes.
        const bool recognized = (section == "package" &&
            (key == "name" || key == "version" || key == "type")) ||
            (section == "tool" && (key == "entry" || key == "command"));
        if (!recognized) continue;
        const std::string value = manifest_value(line.substr(equal + 1), manifest, line_number);
        if (section == "package") {
            if (key == "name") package_name = value;
            else if (key == "version") version = value;
            else if (key == "type") type = value;
        } else if (section == "tool") {
            if (key == "entry") entry = value;
            else if (key == "command") command = value;
        }
    }
    if (type != "tool") throw std::runtime_error("package is not a tool: " + manifest.string());
    if (package_name.empty()) throw std::runtime_error("missing [package].name in " + manifest.string());
    if (command.empty()) command = package_name;
    if (!valid_command_name(command)) throw std::runtime_error("invalid tool command '" + command + "' in " + manifest.string());
    if (entry.empty()) throw std::runtime_error("missing [tool].entry in " + manifest.string());
    const fs::path relative_entry(entry);
    if (relative_entry.is_absolute()) throw std::runtime_error("tool entry must be package-relative: " + manifest.string());
    std::error_code ec;
    const fs::path canonical_root = fs::weakly_canonical(package_root, ec);
    if (ec) throw std::runtime_error("cannot resolve package directory: " + package_root.string());
    const fs::path canonical_entry = fs::weakly_canonical(canonical_root / relative_entry, ec);
    if (ec || !fs::is_regular_file(canonical_entry, ec) || ec)
        throw std::runtime_error("tool '" + command + "' entry file is missing: " + (canonical_root / relative_entry).string());
    const fs::path relative = fs::relative(canonical_entry, canonical_root, ec);
    if (ec || relative.empty() || *relative.begin() == "..")
        throw std::runtime_error("tool entry escapes package directory: " + manifest.string());
    return {command, package_name, canonical_root, canonical_entry, version};
}

std::vector<fs::path> tool_roots(const fs::path& executable) {
    std::vector<fs::path> roots;
    // Project scope is optional: tool execution must never require lucy.toml.
    try {
        const fs::path project = find_project(fs::current_path());
        roots.push_back(project / ".lucy" / "packages");
        roots.push_back(project / ".lucy" / "tools"); // legacy tools
    } catch (const std::exception&) {}
#ifdef _WIN32
    const char* user_home = std::getenv("USERPROFILE");
#else
    const char* user_home = std::getenv("HOME");
#endif
    if (user_home && *user_home) {
        const fs::path home(user_home);
        roots.push_back(home / ".lucy" / "packages");
        roots.push_back(home / ".lucy" / "tools");
    }
#ifdef _WIN32
    if ((!std::getenv("USERPROFILE") || !*std::getenv("USERPROFILE")) &&
        std::getenv("HOMEDRIVE") && std::getenv("HOMEPATH")) {
        const fs::path home(std::string(std::getenv("HOMEDRIVE")) + std::getenv("HOMEPATH"));
        roots.push_back(home / ".lucy" / "packages");
        roots.push_back(home / ".lucy" / "tools");
    }
#endif
    const fs::path dir = executable.parent_path();
    roots.push_back(dir / "packages");
    roots.push_back(dir / "tools");
    roots.push_back(dir / ".." / "share" / "lucy" / "packages");
    roots.push_back(dir / ".." / "share" / "lucy" / "tools");
#ifdef LUCY_SOURCE_DIR
    roots.emplace_back(fs::path(LUCY_SOURCE_DIR) / "packages");
    roots.emplace_back(fs::path(LUCY_SOURCE_DIR) / "tools");
#endif
    return roots;
}

std::vector<ToolDescriptor> discover_tool_descriptors(const fs::path& executable) {
    std::vector<ToolDescriptor> tools;
    std::map<std::string, std::size_t> selected;
    for (const auto& root : tool_roots(executable)) {
        std::error_code ec;
        if (!fs::is_directory(root, ec) || ec) continue;
        std::vector<fs::path> package_directories;
        for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
            std::error_code type_error;
            if (it->is_directory(type_error) && !type_error) package_directories.push_back(it->path());
        }
        std::sort(package_directories.begin(), package_directories.end());
        for (const auto& package_directory : package_directories) {
            ToolDescriptor descriptor;
            try {
                if (fs::is_regular_file(package_directory / "lucy.package")) {
                    const std::string package_type = read_package_type(package_directory);
                    if (package_type == "library") continue;
                    // Missing/unknown types are deliberately passed to the normal
                    // validator so they remain visible as invalid packages.
                    descriptor = read_tool_package(package_directory);
                } else {
                    // Backward-compatible legacy tool layout: <root>/<name>/main.lucy.
                    const fs::path legacy_entry = package_directory / "main.lucy";
                    if (!fs::is_regular_file(legacy_entry)) continue;
                    descriptor = {package_directory.filename().string(), package_directory.filename().string(), package_directory, fs::weakly_canonical(legacy_entry), "0.0.0"};
                    if (!valid_command_name(descriptor.command)) continue;
                }
            } catch (const std::exception& error) {
                std::cerr << "lucy: ignoring invalid tool package '" << package_directory.string() << "': " << error.what() << '\n';
                continue;
            }
            // First root wins: project > user > installation. Within one root,
            // lexical package-directory order makes duplicate resolution stable.
            if (selected.emplace(descriptor.command, tools.size()).second)
                tools.push_back(std::move(descriptor));
            else
                std::cerr << "lucy: duplicate tool command '" << descriptor.command
                          << "' shadowed by a higher-precedence package: " << package_directory.string() << '\n';
        }
    }
    return tools;
}

const ToolDescriptor* find_tool(const std::string& name, const fs::path& executable,
                                std::vector<ToolDescriptor>& storage) {
    if (!valid_command_name(name)) return nullptr;
    storage = discover_tool_descriptors(executable);
    const auto found = std::find_if(storage.begin(), storage.end(), [&](const ToolDescriptor& tool) {
        return tool.command == name;
    });
    return found == storage.end() ? nullptr : &*found;
}

std::vector<std::string> discover_tools(const fs::path& executable) {
    auto descriptors = discover_tool_descriptors(executable);
    std::vector<std::string> names;
    for (const auto& tool : descriptors) names.push_back(tool.command);
    std::sort(names.begin(), names.end());
    return names;
}

#ifndef _WIN32
std::string shell_quote(const std::string& value);
#endif

#ifdef _WIN32
void ensure_user_path_contains(const fs::path& directory) {
    // Integration tests use an isolated USERPROFILE but must not mutate the
    // real account registry of the machine running CTest.
    const char* disable_update = std::getenv("LUCY_NO_PATH_UPDATE");
    if (disable_update && *disable_update && std::string(disable_update) != "0") return;
    HKEY key = nullptr;
    const LONG opened = RegCreateKeyExW(HKEY_CURRENT_USER, L"Environment", 0, nullptr, 0,
        KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr);
    if (opened != ERROR_SUCCESS) throw std::runtime_error("cannot open the current-user Environment registry key");
    DWORD type = REG_EXPAND_SZ, bytes = 0;
    LONG queried = RegQueryValueExW(key, L"Path", nullptr, &type, nullptr, &bytes);
    std::wstring current;
    if (queried == ERROR_SUCCESS && bytes > 0) {
        std::vector<wchar_t> buffer(bytes / sizeof(wchar_t) + 1, L'\0');
        queried = RegQueryValueExW(key, L"Path", nullptr, &type,
            reinterpret_cast<LPBYTE>(buffer.data()), &bytes);
        if (queried == ERROR_SUCCESS) current.assign(buffer.data());
    } else if (queried != ERROR_FILE_NOT_FOUND && queried != ERROR_SUCCESS) {
        RegCloseKey(key);
        throw std::runtime_error("cannot read the current-user PATH registry value");
    }
    const std::wstring wanted = fs::absolute(directory).wstring();
    bool present = false;
    std::size_t begin = 0;
    while (begin <= current.size()) {
        const std::size_t end = current.find(L';', begin);
        std::wstring item = current.substr(begin, end == std::wstring::npos ? end : end - begin);
        while (!item.empty() && (item.front() == L' ' || item.front() == L'"')) item.erase(item.begin());
        while (!item.empty() && (item.back() == L' ' || item.back() == L'"')) item.pop_back();
        if (CompareStringOrdinal(item.c_str(), static_cast<int>(item.size()), wanted.c_str(),
                                 static_cast<int>(wanted.size()), TRUE) == CSTR_EQUAL) {
            present = true; break;
        }
        if (end == std::wstring::npos) break;
        begin = end + 1;
    }
    if (!present) {
        if (!current.empty() && current.back() != L';') current += L';';
        current += wanted;
        const LONG written = RegSetValueExW(key, L"Path", 0, REG_EXPAND_SZ,
            reinterpret_cast<const BYTE*>(current.c_str()),
            static_cast<DWORD>((current.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
        if (written != ERROR_SUCCESS) throw std::runtime_error("cannot update the current-user PATH registry value");
        DWORD_PTR result = 0;
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
            reinterpret_cast<LPARAM>(L"Environment"), SMTO_ABORTIFHUNG, 5000, &result);
    } else {
        RegCloseKey(key);
    }
}
#endif

int install_tool_shims(const fs::path& bin_dir, const fs::path& executable) {
    const auto tools = discover_tool_descriptors(executable);
    fs::create_directories(bin_dir);
    std::size_t count = 0;
    for (const auto& tool : tools) {
#ifdef _WIN32
        const fs::path shim = bin_dir / (tool.command + ".cmd");
        std::ofstream out(shim, std::ios::binary);
        if (!out) throw std::runtime_error("cannot write command shim: " + shim.string());
        std::string exe = executable.string();
        std::string command = tool.command;
        // The executable path is quoted; DisableDelayedExpansion preserves ! in args.
        out << "@echo off\r\nsetlocal DisableDelayedExpansion\r\n\"" << exe
            << "\" --tool-command \"" << command << "\" %*\r\nexit /b %errorlevel%\r\n";
#else
        const fs::path shim = bin_dir / tool.command;
        std::ofstream out(shim);
        if (!out) throw std::runtime_error("cannot write command shim: " + shim.string());
        out << "#!/bin/sh\nexec " << shell_quote(executable.string()) << " --tool-command "
            << shell_quote(tool.command) << " \"$@\"\n";
        out.close();
        fs::permissions(shim, fs::perms::owner_exec | fs::perms::owner_read | fs::perms::owner_write |
                        fs::perms::group_exec | fs::perms::group_read |
                        fs::perms::others_exec | fs::perms::others_read, fs::perm_options::replace);
#endif
        ++count;
    }
    std::cout << "Installed " << count << " tool command shim(s) in " << bin_dir.string() << "\n";
#ifdef _WIN32
    ensure_user_path_contains(bin_dir);
    std::cout << "Updated the current-user PATH. Open a new terminal to use the commands.\n";
#else
    std::cout << "Ensure this directory is on PATH.\n";
#endif
    return 0;
}

fs::path user_package_directory() {
#ifdef _WIN32
    const char* home = std::getenv("USERPROFILE");
    if (!home || !*home) {
        const char* drive = std::getenv("HOMEDRIVE");
        const char* path = std::getenv("HOMEPATH");
        if (drive && path) return fs::path(std::string(drive) + path) / ".lucy" / "packages";
    }
#else
    const char* home = std::getenv("HOME");
#endif
    if (!home || !*home) throw std::runtime_error("cannot determine the user home directory for Lucy packages");
    return fs::path(home) / ".lucy" / "packages";
}

int install_tool_package(const fs::path& source_directory, const fs::path& executable) {
    std::error_code ec;
    const fs::path source = fs::weakly_canonical(source_directory, ec);
    if (ec || !fs::is_directory(source)) throw std::runtime_error("tool package directory does not exist: " + source_directory.string());
    const ToolDescriptor source_tool = read_tool_package(source);
    if (!valid_command_name(source_tool.package_name))
        throw std::runtime_error("invalid package name '" + source_tool.package_name + "'");
    const fs::path package_root = user_package_directory();
    fs::create_directories(package_root);
    const fs::path destination = package_root / source_tool.package_name;
    if (fs::exists(destination)) throw std::runtime_error("package already installed: " + source_tool.package_name);
    fs::copy(source, destination, fs::copy_options::recursive, ec);
    if (ec) throw std::runtime_error("cannot install tool package: " + ec.message());
    try {
        const ToolDescriptor installed = read_tool_package(destination);
        std::cout << "Installed tool package '" << installed.package_name << "' (command: "
                  << installed.command << ") in " << destination.string() << "\n";
        return install_tool_shims(default_bin_directory(), executable);
    } catch (...) {
        std::error_code cleanup_error;
        fs::remove_all(destination, cleanup_error);
        throw;
    }
}

int uninstall_tool_package(const std::string& name, const fs::path& executable) {
    if (!valid_command_name(name)) throw std::runtime_error("invalid tool/package name: " + name);
    const fs::path root = user_package_directory();
    if (!fs::is_directory(root)) throw std::runtime_error("no user Lucy packages are installed");
    std::error_code ec;
    std::vector<fs::path> package_directories;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code type_error;
        if (it->is_directory(type_error) && !type_error) package_directories.push_back(it->path());
    }
    if (ec) throw std::runtime_error("cannot scan user package directory: " + ec.message());
    std::sort(package_directories.begin(), package_directories.end());
    // Prefer an exact package-name match over a command-name match so a duplicate
    // command cannot cause removal of a different package by accident.
    for (int pass = 0; pass < 2; ++pass) {
        for (const auto& directory : package_directories) {
            if (!fs::is_regular_file(directory / "lucy.package")) continue;
            ToolDescriptor tool;
            try { tool = read_tool_package(directory); }
            catch (const std::exception&) { continue; }
            const bool match = pass == 0 ? tool.package_name == name : tool.command == name;
            if (!match) continue;
            fs::remove_all(directory, ec);
            if (ec) throw std::runtime_error("cannot remove package directory: " + ec.message());
            std::cout << "Removed tool package '" << tool.package_name << "'.\n";
            return install_tool_shims(default_bin_directory(), executable);
        }
    }
    throw std::runtime_error("user tool package not found: " + name);
}

} // namespace

int lucy_main(int argc, char** argv) {
    try {
        if (argc == 1) {
            lucy::repl();
            return 0;
        }

        const std::string command = argv[1];
        if (command == "-i" || command == "--interactive" || command == "irb" || command == "repl") {
            lucy::repl();
            return 0;
        }
        if (command == "-h" || command == "--help") {
            print_usage();
            return 0;
        }
        if (command == "-v" || command == "--version") {
            std::cout << LUCY_VERSION << "\n";
            return 0;
        }

        if (command == "-e" || command == "--eval") {
            if (argc < 3) throw std::runtime_error("usage: lucy -e <code> [arguments...]");
            std::vector<std::string> script_arguments;
            for (int index = 3; index < argc; ++index) script_arguments.emplace_back(argv[index]);
            lucy::run_source(argv[2], "<eval>", script_arguments);
            return 0;
        }
        if (command == "--check") {
            if (argc < 3) throw std::runtime_error("usage: lucy --check <file.lucy>");
            for (int index = 2; index < argc; ++index) {
                std::ifstream file(argv[index], std::ios::binary);
                if (!file) throw std::runtime_error(std::string("cannot read '") + argv[index] + "'");
                std::ostringstream text;
                text << file.rdbuf();
                lucy::check_source(text.str(), argv[index]);
                std::cout << argv[index] << ": syntax OK\n";
            }
            return 0;
        }

        if (command == "--project-command") {
            if (argc < 4) throw std::runtime_error("usage: lucy --project-command <project-dir> <name> [arguments...]");
            std::vector<std::string> args;
            for (int i = 4; i < argc; ++i) args.emplace_back(argv[i]);
            return execute_project_command(argv[2], argv[3], args);
        }

        if (command == "--tool-command") {
            if (argc < 3) throw std::runtime_error("usage: lucy --tool-command <name> [arguments...]");
            const fs::path executable = self_path(argv[0]);
            std::vector<ToolDescriptor> discovered;
            const ToolDescriptor* tool = find_tool(argv[2], executable, discovered);
            if (!tool) throw std::runtime_error("unknown installed Lucy tool '" + std::string(argv[2]) + "'");
            std::vector<std::string> args = {executable.string(), tool->package_root.string()};
            for (int i = 3; i < argc; ++i) args.emplace_back(argv[i]);
            lucy::run_file(tool->entry.string(), args);
            return 0;
        }

        if (command == "tool") {
            if (argc < 3) throw std::runtime_error("usage: lucy tool <name> [arguments...]");
            const fs::path executable = self_path(argv[0]);
            std::vector<ToolDescriptor> discovered;
            const ToolDescriptor* tool = find_tool(argv[2], executable, discovered);
            if (!tool) throw std::runtime_error("unknown installed Lucy tool '" + std::string(argv[2]) + "'");
            std::vector<std::string> args = {executable.string(), tool->package_root.string()};
            for (int i = 3; i < argc; ++i) args.emplace_back(argv[i]);
            lucy::run_file(tool->entry.string(), args);
            return 0;
        }

        if (command == "install-tool") {
            if (argc < 3) throw std::runtime_error("usage: lucy install-tool <package-directory>");
            return install_tool_package(argv[2], self_path(argv[0]));
        }
        if (command == "uninstall-tool") {
            if (argc < 3) throw std::runtime_error("usage: lucy uninstall-tool <package-or-command>");
            return uninstall_tool_package(argv[2], self_path(argv[0]));
        }
        if (command == "install-tool-shims") {
            const fs::path executable = self_path(argv[0]);
            return install_tool_shims(argc > 2 ? fs::path(argv[2]) : default_bin_directory(), executable);
        }

        if (command == "tools") {
            const auto executable = self_path(argv[0]);
            const auto tools = discover_tools(executable);
            if (tools.empty()) std::cout << "No Lucy tools discovered.\n";
            else {
                std::cout << "Discovered Lucy tools:\n";
                for (const auto& name : tools) std::cout << "  " << name << "\n";
            }
            return 0;
        }

        if (command == "commands" || command == "run" || command == "install-binstubs") {
            const fs::path project = find_project(fs::current_path());
            const auto commands = load_commands(project / "lucy.toml");
            if (command == "commands") {
                if (commands.empty()) std::cout << "No project commands defined.\n";
                for (const auto& item : commands)
                    std::cout << item.first << "\t" << item.second << "\n";
                return 0;
            }
            if (command == "run") {
                if (argc < 3) throw std::runtime_error("usage: lucy run <command> [arguments...]");
                std::vector<std::string> args;
                for (int i = 3; i < argc; ++i) args.emplace_back(argv[i]);
                return execute_project_command(project, argv[2], args);
            }
            const fs::path bin_dir = argc > 2 ? fs::path(argv[2]) : default_bin_directory();
            const fs::path exe = self_path(argv[0]);
            return install_binstubs(project, bin_dir, exe.string());
        }

        // Generic tool dispatch: every tool is a Lucy entry script under tools/<name>/main.lucy.
        // No per-tool executable/launcher is required. ARGV[0] and ARGV[1]
        // expose the runtime executable and package root; user arguments follow at ARGV[2].
        const fs::path executable = self_path(argv[0]);
        std::vector<ToolDescriptor> discovered;
        const ToolDescriptor* tool = find_tool(command, executable, discovered);
        if (tool) {
            std::vector<std::string> tool_arguments = {
                executable.string(), tool->package_root.string()
            };
            for (int index = 2; index < argc; ++index) tool_arguments.emplace_back(argv[index]);
            lucy::run_file(tool->entry.string(), tool_arguments);
            return 0;
        }

        std::vector<std::string> script_arguments;
        for (int index = 2; index < argc; ++index) script_arguments.emplace_back(argv[index]);
        lucy::run_file(command, script_arguments);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "lucy: " << error.what() << '\n';
        return 1;
    }
}

// Run the interpreter on a thread with a large stack so that deep recursion
// works the same on every platform. Memory is only committed when used.
namespace {
struct MainCall { int argc; char** argv; int status; };
constexpr std::size_t kInterpreterStack = 256u * 1024 * 1024;
#ifdef _WIN32
unsigned __stdcall main_thread(void* data) {
#else
void* main_thread(void* data) {
#endif
    auto* call = static_cast<MainCall*>(data);
    call->status = lucy_main(call->argc, call->argv);
    return 0;
}
} // namespace

int main(int argc, char** argv) {
    MainCall call{argc, argv, 1};
#ifdef _WIN32
    // The interpreter uses the C++ CRT extensively (iostreams, strings,
    // filesystem, regex, and threads). _beginthreadex initializes and tears
    // down the CRT per-thread state; CreateThread does not, and can crash
    // during thread teardown after nested Process.exec calls on Windows.
    const std::uintptr_t thread = _beginthreadex(nullptr, static_cast<unsigned>(kInterpreterStack),
                                            main_thread, &call, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread == 0) return lucy_main(argc, argv);
    const HANDLE thread_handle = reinterpret_cast<HANDLE>(thread);
    const DWORD wait_result = WaitForSingleObject(thread_handle, INFINITE);
    CloseHandle(thread_handle);
    if (wait_result != WAIT_OBJECT_0) return 1;
#else
    pthread_attr_t attr;
    pthread_t thread;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, kInterpreterStack);
    const bool started = pthread_create(&thread, &attr, main_thread, &call) == 0;
    pthread_attr_destroy(&attr);
    if (!started) return lucy_main(argc, argv);
    pthread_join(thread, nullptr);
#endif
    return call.status;
}
