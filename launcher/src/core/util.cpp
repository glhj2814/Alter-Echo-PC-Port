#include "core/util.h"

#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winioctl.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>

namespace ae {

std::wstring Wide(std::string_view s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string Utf8(std::wstring_view w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string Utf8(const fs::path& p) { return Utf8(std::wstring_view(p.native())); }

fs::path ExeDir() {
    std::wstring p(32768, L'\0');
    p.resize(GetModuleFileNameW(nullptr, p.data(), DWORD(p.size())));
    return fs::path(p).parent_path();
}

bool ReadFile(const fs::path& path, std::string& out) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(f, &size) && size.QuadPart < (256ll << 20);
    if (ok) {
        out.resize(size_t(size.QuadPart));
        DWORD got = 0;
        ok = ::ReadFile(f, out.data(), DWORD(out.size()), &got, nullptr) && got == out.size();
    }
    CloseHandle(f);
    return ok;
}

bool WriteFileAtomic(const fs::path& path, std::string_view data, std::string& error) {
    fs::path tmp = path;
    tmp += L".launcher.tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD put = 0;
    bool ok = f != INVALID_HANDLE_VALUE;
    ok = ok && ::WriteFile(f, data.data(), DWORD(data.size()), &put, nullptr) && put == data.size() && FlushFileBuffers(f);
    DWORD code = GetLastError();
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (ok && !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        code = GetLastError();
        ok = false;
    }
    if (!ok) {
        DeleteFileW(tmp.c_str());
        error = "Could not write " + Utf8(path.filename()) + ": " + LastErrorText(code);
    }
    return ok;
}

namespace {

class Hash {
public:
    explicit Hash(const wchar_t* id) {
        if (BCryptOpenAlgorithmProvider(&alg_, id, nullptr, 0) == 0) BCryptCreateHash(alg_, &hash_, nullptr, 0, nullptr, 0, 0);
    }
    ~Hash() {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }
    void Add(const void* data, size_t size) {
        auto* p = static_cast<const uint8_t*>(data);
        while (size && hash_) {
            ULONG n = ULONG(std::min<size_t>(size, 1u << 30));
            BCryptHashData(hash_, const_cast<PUCHAR>(p), n, 0);
            p += n;
            size -= n;
        }
    }
    std::string Hex() {
        DWORD len = 0, got = 0;
        if (!hash_ || BCryptGetProperty(alg_, BCRYPT_HASH_LENGTH, PUCHAR(&len), sizeof(len), &got, 0) != 0) return {};
        std::vector<uint8_t> digest(len);
        if (BCryptFinishHash(hash_, digest.data(), len, 0) != 0) return {};
        std::string hex;
        for (uint8_t b : digest) {
            hex += "0123456789abcdef"[b >> 4];
            hex += "0123456789abcdef"[b & 15];
        }
        return hex;
    }

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
};

}  // namespace

std::string Sha256(const void* data, size_t size) {
    Hash h(BCRYPT_SHA256_ALGORITHM);
    h.Add(data, size);
    return h.Hex();
}

std::string Sha1(const void* data, size_t size) {
    Hash h(BCRYPT_SHA1_ALGORITHM);
    h.Add(data, size);
    return h.Hex();
}

std::string Sha256File(const fs::path& path, const std::function<bool(uint64_t)>& progress) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    Hash h(BCRYPT_SHA256_ALGORITHM);
    std::vector<uint8_t> buf(1 << 20);
    uint64_t done = 0;
    DWORD got = 0;
    bool ok;
    while ((ok = ::ReadFile(f, buf.data(), DWORD(buf.size()), &got, nullptr)) && got) {
        h.Add(buf.data(), got);
        done += got;
        if (progress && !progress(done)) {
            ok = false;
            break;
        }
    }
    CloseHandle(f);
    return ok ? h.Hex() : std::string();
}

std::string LastErrorText(uint32_t code) {
    wchar_t* text = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code, 0, reinterpret_cast<wchar_t*>(&text), 0, nullptr);
    std::string s = n ? Utf8(std::wstring_view(text, n)) : "error " + std::to_string(code);
    LocalFree(text);
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

std::string SizeText(uint64_t bytes) {
    char buf[32];
    if (bytes >= (1ull << 30)) snprintf(buf, sizeof(buf), "%.1f GB", double(bytes) / double(1ull << 30));
    else if (bytes >= (1ull << 20)) snprintf(buf, sizeof(buf), "%.0f MB", double(bytes) / double(1ull << 20));
    else snprintf(buf, sizeof(buf), "%.0f KB", double(bytes) / 1024.0);
    return buf;
}

uint64_t FreeSpace(const fs::path& dir) {
    ULARGE_INTEGER free{};
    return GetDiskFreeSpaceExW(dir.c_str(), &free, nullptr, nullptr) ? free.QuadPart : 0;
}

std::string Lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

bool FitsAnsi(const std::wstring& s) {
    if (s.empty() || GetACP() == CP_UTF8) return true;
    BOOL lost = FALSE;
    int n = WideCharToMultiByte(CP_ACP, WC_NO_BEST_FIT_CHARS, s.data(), int(s.size()), nullptr, 0, nullptr, &lost);
    return n > 0 && !lost;
}

std::wstring QuoteArg(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) return arg;
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : arg) {
        if (c == L'\\') {
            slashes++;
            continue;
        }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}

bool Run(const fs::path& exe, const std::wstring& args, const fs::path& dir, RunResult& result, uint32_t timeout_ms,
         const std::function<bool()>& stop) {
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    if (!CreatePipe(&read, &write, &inherit, 0)) return false;
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = write;
    si.hStdError = write;
    PROCESS_INFORMATION pi{};
    std::wstring line = L"\"" + exe.wstring() + L"\" " + args;
    BOOL started = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr,
                                  dir.empty() ? nullptr : dir.c_str(), &si, &pi);
    CloseHandle(write);
    if (!started) {
        CloseHandle(read);
        return false;
    }
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));
    AssignProcessToJobObject(job, pi.hProcess);
    std::thread reader([&] {
        char buf[4096];
        DWORD got = 0;
        while (::ReadFile(read, buf, sizeof(buf), &got, nullptr) && got)
            if (result.output.size() < (256u << 10)) result.output.append(buf, got);
    });
    for (uint64_t start = GetTickCount64(); WaitForSingleObject(pi.hProcess, 100) == WAIT_TIMEOUT;)
        if (GetTickCount64() - start >= timeout_ms || (stop && stop())) TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, INFINITE);
    reader.join();
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    result.code = code;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(job);
    CloseHandle(read);
    return true;
}

bool IsLink(const fs::path& path) {
    // a cloud folder's files are reparse points too, so the tag decides
    WIN32_FIND_DATAW d;
    HANDLE f = FindFirstFileW(path.c_str(), &d);
    if (f == INVALID_HANDLE_VALUE) return false;
    FindClose(f);
    return (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
           (d.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || d.dwReserved0 == IO_REPARSE_TAG_SYMLINK);
}

bool MakeJunction(const fs::path& link, const fs::path& target, std::string& error) {
    std::error_code ec;
    std::wstring shown = fs::absolute(target, ec).lexically_normal().wstring();
    if (shown.size() < 2 || shown[1] != L':') {  // junctions reach local drives only
        error = "Windows can only link to a folder on a drive of this PC.";
        return false;
    }
    if (shown.size() > 3 && shown.back() == L'\\') shown.pop_back();
    std::wstring real = L"\\??\\" + shown;
    struct Header {
        DWORD tag;
        WORD length, reserved;
        WORD real_at, real_len, shown_at, shown_len;
    };
    size_t text = (real.size() + 1 + shown.size() + 1) * 2;
    std::vector<uint8_t> buf(sizeof(Header) + text);
    Header h{IO_REPARSE_TAG_MOUNT_POINT, WORD(8 + text), 0, 0, WORD(real.size() * 2), WORD((real.size() + 1) * 2), WORD(shown.size() * 2)};
    std::memcpy(buf.data(), &h, sizeof(h));
    std::memcpy(buf.data() + sizeof(h), real.c_str(), (real.size() + 1) * 2);
    std::memcpy(buf.data() + sizeof(h) + h.shown_at, shown.c_str(), (shown.size() + 1) * 2);
    if (!CreateDirectoryW(link.c_str(), nullptr)) {
        error = LastErrorText(GetLastError());
        return false;
    }
    HANDLE f = CreateFileW(link.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    DWORD got = 0;
    bool ok = f != INVALID_HANDLE_VALUE &&
              DeviceIoControl(f, FSCTL_SET_REPARSE_POINT, buf.data(), DWORD(buf.size()), nullptr, 0, &got, nullptr);
    if (!ok) error = LastErrorText(GetLastError());
    if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    if (!ok) RemoveDirectoryW(link.c_str());
    return ok;
}

void OpenInShell(const std::wstring& target) { ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }

}  // namespace ae
