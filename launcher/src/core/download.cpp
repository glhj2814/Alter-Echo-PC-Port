#include "core/download.h"

#include <windows.h>

#include "core/http.h"

namespace ae {

bool ValidSha256(const std::string& hex) {
    return hex.size() == 64 && hex.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
}

bool DownloadVerified(const VerifiedDownload& what, Work& work, std::string& error) {
    if (!ValidSha256(what.sha256)) {
        error = "There is no valid SHA-256 for this file, so it is not downloaded.";
        return false;
    }
    std::error_code ec;
    fs::create_directories(what.to.parent_path(), ec);
    fs::path part = what.to;
    part += L".part";
    DeleteFileW(what.to.c_str());
    HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) {
        error = "Could not write " + Utf8(part) + ": " + LastErrorText(GetLastError());
        return false;
    }
    bool disk = true;
    int status = 0;
    bool ok = http::Get({what.url, what.max_bytes, [&](const char* d, size_t n, uint64_t done, uint64_t total) {
                             DWORD put = 0;
                             disk = WriteFile(f, d, DWORD(n), &put, nullptr) && put == n;
                             work.Report(done, total);
                             return disk && !work.Cancelled();
                         }},
                        status, error);
    if (!disk) error = "Writing the download failed. Is the drive full?";
    ok = ok && FlushFileBuffers(f);
    CloseHandle(f);
    if (ok) {
        std::string got = Sha256File(part, [&](uint64_t) { return !work.Cancelled(); });
        if (work.Cancelled()) {
            error = "Stopped.";
            ok = false;
        } else if (got != Lower(what.sha256)) {
            error = "The downloaded file does not match its published SHA-256. It was deleted and nothing was changed.";
            ok = false;
        }
    }
    if (ok && !MoveFileExW(part.c_str(), what.to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        error = "Could not keep the download: " + LastErrorText(GetLastError());
        ok = false;
    }
    if (!ok) DeleteFileW(part.c_str());
    return ok;
}

}  // namespace ae
