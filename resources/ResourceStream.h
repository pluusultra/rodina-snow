#pragma once
#include <cstdio>
#include <memory>

enum class Asset { Map, Roads, Trees };
const wchar_t* resourceModulePath();

// Both backends expose fread-style element counts. Only the ASI uses RSZ1.
class ResourceStream {
    FILE* file = nullptr;
#ifdef RODINA_ASI
    std::unique_ptr<unsigned char[]> compressed, decoded;
    const size_t* sizes = nullptr;
    size_t remaining = 0, available = 0, cursor = 0;
    bool refill();
#endif
public:
    ResourceStream(const ResourceStream&) = delete;
    ResourceStream& operator=(const ResourceStream&) = delete;
    ~ResourceStream() { if (file) fclose(file); }
    explicit operator bool() const { return file != nullptr; }
#ifdef RODINA_ASI
    ResourceStream(const char*, Asset asset);
    size_t read(void* dst, size_t width, size_t count);
    bool complete() const { return file && remaining == 0; }
#else
    ResourceStream(const char* path, Asset) { fopen_s(&file,path,"rb"); }
    size_t read(void* dst, size_t width, size_t count) { return fread(dst,width,count,file); }
    bool complete() const { return fgetc(file)==EOF && !ferror(file); }
#endif
    bool line(char* dst, size_t capacity) {
        size_t n=0;
        while (n+1<capacity && read(dst+n,1,1)==1) {
            if (dst[n++]=='\n') break;
        }
        dst[n]=0;
        return n!=0;
    }
};
