#pragma once
#include <filesystem>
#include <string>

// Readable crash reports in <dir>\CrashLogs, written before the SDK's own minidump handler runs.
namespace crashlog {

// after the SDK installed its handlers: keeps them and calls them once the report is written
void Install(const std::filesystem::path& dir, const std::string& log_file);
// starts tools\push_crash_logs.ps1 in the background, only when the player opted in (crash_upload.json exists)
void PushPending(const std::filesystem::path& dir);

}  // namespace crashlog
