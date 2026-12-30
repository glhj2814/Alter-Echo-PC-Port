#include "core/http.h"

#include <windows.h>
#include <winhttp.h>

#include <vector>

#include "core/util.h"

namespace ae::http {

namespace {

struct Handle {
    HINTERNET h = nullptr;
    Handle(HINTERNET handle) : h(handle) {}
    ~Handle() {
        if (h) WinHttpCloseHandle(h);
    }
    operator HINTERNET() const { return h; }
};

struct Parts {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    bool https = false;
};

bool Split(const std::string& url, Parts& p) {
    std::wstring w = Wide(url);
    wchar_t host[256], path[4096], user[8], extra[4096];
    URL_COMPONENTS c{sizeof(c)};
    c.lpszHostName = host;
    c.dwHostNameLength = 256;
    c.lpszUrlPath = path;
    c.dwUrlPathLength = 4096;
    c.lpszExtraInfo = extra;
    c.dwExtraInfoLength = 4096;
    c.lpszUserName = user;
    c.dwUserNameLength = 8;
    if (!WinHttpCrackUrl(w.c_str(), 0, 0, &c) || c.dwUserNameLength) return false;
    p.host = host;
    p.path = std::wstring(path) + extra;
    if (p.path.empty()) p.path = L"/";
    p.port = c.nPort;
    p.https = c.nScheme == INTERNET_SCHEME_HTTPS;
    return p.https || c.nScheme == INTERNET_SCHEME_HTTP;
}

std::string NetError(DWORD code) {
    switch (code) {
        case ERROR_WINHTTP_TIMEOUT: return "The server did not answer in time.";
        case ERROR_WINHTTP_NAME_NOT_RESOLVED: return "The server was not found. Is this PC online?";
        case ERROR_WINHTTP_CANNOT_CONNECT: return "No connection to the server.";
        case ERROR_WINHTTP_CONNECTION_ERROR: return "The connection was lost.";
        case ERROR_WINHTTP_SECURE_FAILURE: return "The server's security certificate was not accepted.";
        default: return "The connection failed (" + std::to_string(code) + ").";
    }
}

}  // namespace

bool Loopback(const std::string& url) {
    Parts p;
    return Split(url, p) && (p.host == L"127.0.0.1" || p.host == L"localhost");
}

bool AllowedUrl(const std::string& url) {
    Parts p;
    return Split(url, p) && (p.https || Loopback(url));
}

bool Get(const Request& request, int& status, std::string& error) {
    status = 0;
    Parts p;
    if (!AllowedUrl(request.url) || !Split(request.url, p)) {
        error = "The address is not a secure (https) one.";
        return false;
    }
    bool local = Loopback(request.url);
    Handle session = WinHttpOpen(L"AlterEchoLauncher/" LAUNCHER_VERSION, local ? WINHTTP_ACCESS_TYPE_NO_PROXY : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 nullptr, nullptr, 0);
    if (session) WinHttpSetTimeouts(session, 10000, 10000, 15000, 20000);
    Handle connection = session ? WinHttpConnect(session, p.host.c_str(), p.port, 0) : nullptr;
    Handle r = connection ? WinHttpOpenRequest(connection, L"GET", p.path.c_str(), nullptr, nullptr, nullptr, p.https ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    // Windows' default follows redirects, but never from https to http
    if (!r || !WinHttpSendRequest(r, L"Accept: application/vnd.github+json, application/octet-stream, */*", DWORD(-1), nullptr, 0, 0, 0) ||
        !WinHttpReceiveResponse(r, nullptr)) {
        error = NetError(GetLastError());
        return false;
    }
    DWORD code = 0, size = sizeof(code);
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &size, nullptr);
    status = int(code);
    wchar_t final_url[8192];
    size = sizeof(final_url);
    if (!WinHttpQueryOption(r, WINHTTP_OPTION_URL, final_url, &size) || !AllowedUrl(Utf8(std::wstring_view(final_url)))) {
        error = "The server sent the request on to an address that is not secure.";
        return false;
    }
    if (status != 200) {
        error = "The server answered with status " + std::to_string(status) + ".";
        return false;
    }
    wchar_t length[32] = L"";
    size = sizeof(length);
    uint64_t total = WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, length, &size, nullptr) ? _wcstoui64(length, nullptr, 10) : 0;
    if (total > request.max_bytes) {
        error = "The file is larger than expected.";
        return false;
    }
    std::vector<char> buf(256 << 10);
    uint64_t done = 0;
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(r, buf.data(), DWORD(buf.size()), &got)) {
            error = NetError(GetLastError());
            return false;
        }
        if (!got) break;
        done += got;
        if (done > request.max_bytes) {
            error = "The file is larger than expected.";
            return false;
        }
        if (!request.sink(buf.data(), got, done, total)) {
            error = "Stopped.";
            return false;
        }
    }
    if (total && done != total) {
        error = "The connection was lost.";
        return false;
    }
    return true;
}

bool GetText(const std::string& url, uint64_t max_bytes, std::string& text, int& status, std::string& error) {
    text.clear();
    return Get({url, max_bytes, [&](const char* d, size_t n, uint64_t, uint64_t) {
                    text.append(d, n);
                    return true;
                }},
               status, error);
}

}  // namespace ae::http
