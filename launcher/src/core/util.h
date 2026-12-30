#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace ae {

namespace fs = std::filesystem;

std::wstring Wide(std::string_view utf8);
std::string Utf8(std::wstring_view wide);
std::string Utf8(const fs::path& p);

fs::path ExeDir();
bool ReadFile(const fs::path& path, std::string& out);
// written beside the file and renamed over it, so a crash mid write keeps the old one
bool WriteFileAtomic(const fs::path& path, std::string_view data, std::string& error);

std::string Sha256(const void* data, size_t size);  // lower case hex
std::string Sha1(const void* data, size_t size);
std::string Sha256File(const fs::path& path, const std::function<bool(uint64_t)>& progress = {});  // empty on failure

std::string LastErrorText(uint32_t code);
std::string SizeText(uint64_t bytes);
uint64_t FreeSpace(const fs::path& dir);
std::string Lower(std::string s);
// the game turns file names into the system's own code page and stops at one it cannot write in it
bool FitsAnsi(const std::wstring& s);

// runs a console program without a window; false when it did not start. Output is capped at 256 KB. It is ended after
// timeout_ms, when stop, asked ten times a second, says so, and when this program ends
struct RunResult {
    uint32_t code = 0;
    std::string output;
};
bool Run(const fs::path& exe, const std::wstring& args, const fs::path& dir, RunResult& result, uint32_t timeout_ms,
         const std::function<bool()>& stop = {});
std::wstring QuoteArg(const std::wstring& arg);

bool IsLink(const fs::path& path);  // a junction or symbolic link, without following it
bool MakeJunction(const fs::path& link, const fs::path& target, std::string& error);

void OpenInShell(const std::wstring& target);  // a folder, file or web page

}  // namespace ae
