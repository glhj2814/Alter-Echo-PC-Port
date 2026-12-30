#include "gpu/shader_store.h"

#include <d3dcompiler.h>
#include <share.h>

#include <cstring>
#include <system_error>

#include "gpu/shaders.h"

using Microsoft::WRL::ComPtr;

namespace gpu {

namespace {

// to be raised when the arguments given to a compiler change
constexpr uint32_t kFormat = 1;
constexpr size_t kLargest = 64 << 20;  // a file grown beyond it starts again

struct Header {
    char magic[4] = {'X', 'S', 'H', 'D'};
    uint32_t format = kFormat;
    uint64_t compiler = 0;
};

struct Record {
    uint64_t hash;
    uint32_t source_size;
    uint32_t size;
    uint64_t check;  // of the code that follows
};

std::vector<uint8_t> ReadAll(const std::filesystem::path& path) {
    std::vector<uint8_t> data;
    FILE* f = _wfsopen(path.c_str(), L"rb", _SH_DENYNO);
    if (!f) return data;
    std::error_code ec;
    uintmax_t size = std::filesystem::file_size(path, ec);
    if (!ec && size <= kLargest) data.resize(size_t(size));
    data.resize(std::fread(data.data(), 1, data.size(), f));
    std::fclose(f);
    return data;
}

}  // namespace

ShaderStore::~ShaderStore() {
    if (file_) std::fclose(file_);
}

void ShaderStore::Open(const std::filesystem::path& path, uint64_t compiler) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    data_ = ReadAll(path);
    Header want;
    want.compiler = compiler;
    size_t at = 0;
    if (data_.size() >= sizeof(want) && std::memcmp(data_.data(), &want, sizeof(want)) == 0) at = sizeof(want);
    while (at && data_.size() - at >= sizeof(Record)) {
        Record r;
        std::memcpy(&r, data_.data() + at, sizeof(r));
        size_t code = at + sizeof(r);
        // a run killed while writing leaves the last one short
        if (!r.size || r.size > data_.size() - code || Hash(data_.data() + code, r.size) != r.check) break;
        found_[r.hash] = {code, r.size, r.source_size};
        at = code + r.size;
    }
    if (at == data_.size() && at) {
        file_ = _wfsopen(path.c_str(), L"ab", _SH_DENYWR);
        return;
    }
    // new, another compiler's or damaged: written again with what is good in it
    file_ = _wfsopen(path.c_str(), L"wb", _SH_DENYWR);
    if (!file_) return;
    if (at) std::fwrite(data_.data(), 1, at, file_);
    else std::fwrite(&want, 1, sizeof(want), file_);
    std::fflush(file_);
}

ComPtr<ID3DBlob> ShaderStore::Find(uint64_t hash, uint32_t source_size) const {
    ComPtr<ID3DBlob> code;
    auto it = found_.find(hash);
    if (it == found_.end() || it->second.source_size != source_size) return code;
    if (FAILED(D3DCreateBlob(it->second.size, &code))) return nullptr;
    std::memcpy(code->GetBufferPointer(), data_.data() + it->second.at, it->second.size);
    return code;
}

void ShaderStore::Add(uint64_t hash, uint32_t source_size, ID3DBlob* code) {
    if (!file_) return;
    Record r{hash, source_size, uint32_t(code->GetBufferSize()), Hash(code->GetBufferPointer(), code->GetBufferSize())};
    std::fwrite(&r, 1, sizeof(r), file_);
    std::fwrite(code->GetBufferPointer(), 1, r.size, file_);
    std::fflush(file_);
}

uint64_t DllStamp(const wchar_t* dll) {
    wchar_t path[1024] = {};
    HMODULE m = GetModuleHandleW(dll);
    if (!m || !GetModuleFileNameW(m, path, 1024)) return 0;
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return 0;
    uint32_t v[4] = {a.nFileSizeLow, a.nFileSizeHigh, a.ftLastWriteTime.dwLowDateTime, a.ftLastWriteTime.dwHighDateTime};
    return Hash(v, sizeof(v));
}

}  // namespace gpu
