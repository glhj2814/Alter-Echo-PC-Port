#pragma once
#include <string>
#include <vector>

#include "core/util.h"

// Crash reports in CrashLogs, and the opt-in upload tools\push_crash_logs.ps1 does. The launcher itself sends nothing:
// it only asks the script to turn the upload on or off, or to show what it would send.
namespace ae::crash {

struct State {
    std::vector<std::string> reports;  // file names, newest first
    bool script = false;
    bool on = false;
    std::string repo;
};
State Read(const fs::path& exe_dir);
bool Enable(const fs::path& exe_dir, const std::string& repo, std::string& message);  // message: what the script said
bool Disable(const fs::path& exe_dir, std::string& message);
bool Preview(const fs::path& exe_dir, std::string& text);

}  // namespace ae::crash
