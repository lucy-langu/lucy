#include "lucy/lucy.hpp"

#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

#ifndef LUCY_VERSION_STRING
#define LUCY_VERSION_STRING "2.1.0"
#endif
#ifndef PAW_VERSION_STRING
#define PAW_VERSION_STRING "0.4.0"
#endif

static fs::path executable_path(const char* argv0) {
    std::error_code ec;
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (length > 0 && length < buffer.size()) { buffer.resize(length); return fs::path(buffer); }
#elif defined(__linux__)
    auto path = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return path;
#endif
    return fs::absolute(argv0, ec);
}

int main(int argc, char** argv) {
    try {
        const fs::path exe = executable_path(argv[0]);
        const fs::path dir = exe.parent_path();
        fs::path runtime = dir / "lucy";
#ifdef _WIN32
        runtime += ".exe";
#endif
        if (!fs::exists(runtime)) throw std::runtime_error("Paw cannot locate the Lucy runtime beside itself");

        std::vector<fs::path> candidates = {
            dir / "external" / "paw" / "main.lucy",
            dir / ".." / "share" / "paw" / "main.lucy"
        };
#ifdef LUCY_SOURCE_DIR
        candidates.emplace_back(fs::path(LUCY_SOURCE_DIR) / "external" / "paw" / "main.lucy");
#endif
        fs::path entry;
        for (const auto& candidate : candidates) {
            std::error_code ec;
            if (fs::is_regular_file(candidate, ec) && !ec) { entry = fs::weakly_canonical(candidate); break; }
        }
        if (entry.empty()) throw std::runtime_error("Paw cannot locate external/paw/main.lucy; verify the Paw installation");

        const fs::path command_dir = entry.parent_path() / "commands";
        std::vector<std::string> user_args;
        for (int i = 1; i < argc; ++i) user_args.emplace_back(argv[i]);
        const std::string command = user_args.empty() ? std::string{} : user_args.front();
        std::vector<std::string> script_args;
        std::string script_name;
        const auto append_tail = [&](std::size_t begin) {
            for (std::size_t i = begin; i < user_args.size(); ++i) script_args.push_back(user_args[i]);
        };
        const auto add_bootstrap = [&]() {
            script_args.push_back(fs::weakly_canonical(runtime).string());
            script_args.push_back(entry.parent_path().string());
        };

        // Dispatch directly to the Lucy command module. The old launcher first
        // ran main.lucy, which then spawned a second Lucy process for the actual
        // command. Running the command module in this interpreter removes that
        // extra startup and process-creation cost from every Paw invocation.
        if (command == "new") {
            script_name = "new.lucy"; add_bootstrap(); append_tail(1);
        } else if (command == "check") {
            script_name = "check.lucy";
            script_args.push_back(fs::weakly_canonical(runtime).string()); append_tail(1);
        } else if (command == "package" || command == "uninstall" || command == "info") {
            script_name = "global.lucy"; script_args = user_args;
        } else if (command == "install" && user_args.size() > 1 && user_args[1].size() >= 4 &&
                   user_args[1].substr(user_args[1].size() - 4) == ".paw") {
            script_name = "global.lucy"; script_args = user_args;
        } else if (command == "install" || command == "remove" ||
                   (command == "add" && user_args.size() == 2)) {
            script_name = "dependencies.lucy"; add_bootstrap(); script_args.push_back(command); append_tail(1);
        } else if (command == "list" && user_args.size() > 1 && user_args[1] == "--local") {
            script_name = "package.lucy"; script_args = user_args;
        } else if (command == "list") {
            script_name = "global.lucy"; script_args = {"list"};
        } else if (command == "add" || command == "update" || command == "verify" ||
                   command == "pack" || command == "init") {
            script_name = "package.lucy"; script_args = user_args;
        } else if (command == "build" || command == "clean" || command == "extension" || command == "stdlib") {
            script_name = command + ".lucy"; append_tail(1);
        } else if (command == "test") {
            script_name = "test.lucy"; add_bootstrap(); append_tail(1);
        } else if (command == "run" && user_args.size() == 1) {
            script_name = "run.lucy";
            script_args.push_back(fs::weakly_canonical(runtime).string());
        } else {
            // Help/version, project-command forwarding (`paw run <name>`), and
            // unknown-command diagnostics stay in the small top-level dispatcher.
            std::vector<std::string> bootstrap = {
                fs::weakly_canonical(runtime).string(), entry.parent_path().string(),
                LUCY_VERSION_STRING, PAW_VERSION_STRING
            };
            bootstrap.insert(bootstrap.end(), user_args.begin(), user_args.end());
            lucy::run_file(entry.string(), bootstrap);
            return 0;
        }

        const fs::path script = command_dir / script_name;
        if (!fs::is_regular_file(script)) throw std::runtime_error("Paw command module is missing: " + script.string());
        lucy::run_file(script.string(), script_args);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "paw: " << error.what() << '\n';
        return 1;
    }
}
