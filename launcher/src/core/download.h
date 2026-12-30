#pragma once
#include <string>

#include "core/util.h"
#include "core/work.h"

namespace ae {

bool ValidSha256(const std::string& hex);

// The one way the launcher fetches a file: only ever called for something the player clicked. The file appears at `to`
// only when its SHA-256 is the expected one; an empty or malformed one is refused before anything is asked. On any
// failure, a stop included, nothing is left behind.
struct VerifiedDownload {
    std::string url;     // https
    std::string sha256;  // 64 hex digits
    uint64_t max_bytes = 0;
    fs::path to;
};
bool DownloadVerified(const VerifiedDownload& what, Work& work, std::string& error);

}  // namespace ae
