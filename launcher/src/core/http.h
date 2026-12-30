#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace ae::http {

// https anywhere, plain http only to this PC (the tests' server)
bool AllowedUrl(const std::string& url);
bool Loopback(const std::string& url);

struct Request {
    std::string url;
    uint64_t max_bytes = 0;
    // each block with what came so far and the expected total (0 when unknown); false stops
    std::function<bool(const char* data, size_t size, uint64_t done, uint64_t total)> sink;
};
// false with the reason. status is the HTTP status when an answer came; anything but 200 is a failure
bool Get(const Request& request, int& status, std::string& error);
bool GetText(const std::string& url, uint64_t max_bytes, std::string& text, int& status, std::string& error);

}  // namespace ae::http
