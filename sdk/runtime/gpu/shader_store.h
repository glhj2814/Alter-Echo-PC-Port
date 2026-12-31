// Compiled shaders kept between runs: shadercache\<exe>_<renderer>.shaders beside the exe. Deleting it is always safe.
#pragma once
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3dcommon.h>
#include <wrl/client.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gpu {

// Not for several threads at once, its owner locks
class ShaderStore {
public:
    ShaderStore() = default;
    ShaderStore(const ShaderStore&) = delete;
    ShaderStore& operator=(const ShaderStore&) = delete;
    ~ShaderStore();
    // reads the file; one of another compiler, given by any number that changes with it, starts again empty
    void Open(const std::filesystem::path& file, uint64_t compiler);
    // null when it holds none for this source
    Microsoft::WRL::ComPtr<ID3DBlob> Find(uint64_t hash, uint32_t source_size = 0) const;  // 0: whatever its size
    void Add(uint64_t hash, uint32_t source_size, ID3DBlob* code);
    size_t Count() const { return found_.size(); }

private:
    struct Place {
        size_t at;
        uint32_t size;
        uint32_t source_size;
    };
    std::vector<uint8_t> data_;  // the file as it was opened
    std::unordered_map<uint64_t, Place> found_;
    FILE* file_ = nullptr;  // for adding; null in a second game started from the same folder
};

// Records of one size kept between runs beside the compiled shaders, such as the pipelines a game has drawn with, so the
// next run can make them ahead. Deleting the file is always safe. One thread at a time
class KeyStore {
public:
    KeyStore() = default;
    KeyStore(const KeyStore&) = delete;
    KeyStore& operator=(const KeyStore&) = delete;
    ~KeyStore();
    void Open(const std::filesystem::path& file, uint32_t record_size);
    size_t Count() const { return size_ ? records_.size() / size_ : 0; }
    const uint8_t* At(size_t i) const { return records_.data() + i * size_; }
    void Add(const void* record);  // one it has is left as it is

private:
    std::vector<uint8_t> records_;  // read by Open, those added since are only in the file
    std::unordered_set<uint64_t> have_;
    uint32_t size_ = 0;
    FILE* file_ = nullptr;
};

// changes when a DLL loaded in this process is replaced by another build of it
uint64_t DllStamp(const wchar_t* dll);

}  // namespace gpu
