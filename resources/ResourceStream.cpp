#include "ResourceStream.h"
#include "zstd.h"
#include <algorithm>
#include <cstring>
#include <new>

namespace {
struct Entry { long offset; size_t raw; const size_t* sizes; };
#include "layout.h"
}

ResourceStream::ResourceStream(const char*, Asset asset) {
    const Entry& entry = directory[static_cast<size_t>(asset)];
    FILE* source = nullptr;
    if (_wfopen_s(&source,resourceModulePath(),L"rb")) return;
    char version[4];
    if (fseek(source,-4,SEEK_END) || fread(version,1,4,source)!=4 ||
        memcmp(version,"RSZ1",4) || fseek(source,entry.offset,SEEK_END)) {
        fclose(source);
        return;
    }
    size_t capacity = std::min(entry.raw,blockSize);
    compressed.reset(new(std::nothrow) unsigned char[ZSTD_COMPRESSBOUND(capacity)]);
    decoded.reset(new(std::nothrow) unsigned char[capacity]);
    if (!compressed || !decoded) {
        fclose(source);
        return;
    }
    file = source;
    remaining = entry.raw;
    sizes = entry.sizes;
}

bool ResourceStream::refill() {
    const size_t raw = std::min(remaining,blockSize);
    const size_t bytes = *sizes;
    if (bytes < 9 || bytes > ZSTD_COMPRESSBOUND(raw) ||
        fread(compressed.get(),1,bytes,file)!=bytes || !(compressed[4]&4)) return false;
    // The generated directory fixes output size. Never allocate from frame metadata.
    if (ZSTD_decompress(decoded.get(),raw,compressed.get(),bytes)!=raw) return false;
    ++sizes;
    available = raw;
    cursor = 0;
    return true;
}

size_t ResourceStream::read(void* dst, size_t width, size_t count) {
    if (!width || count > remaining/width) return 0;
    auto out = static_cast<unsigned char*>(dst);
    size_t needed = width*count;
    while (needed) {
        if (!available && !refill()) return 0;
        const size_t n = std::min(needed,available);
        memcpy(out,decoded.get()+cursor,n);
        cursor += n;
        available -= n;
        remaining -= n;
        needed -= n;
        out += n;
    }
    return count;
}

