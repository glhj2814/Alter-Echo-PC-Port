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
    Microsoft::WRL::ComPtr<ID3DBlob> Find(uint64_t hash, uint32_t source_size) const;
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

// changes when a DLL loaded in this process is replaced by another build of it
uint64_t DllStamp(const wchar_t* dll);

}  // namespace gpu
