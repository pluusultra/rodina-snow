#include "ResourceStream.h"
#include <cassert>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <vector>

static const wchar_t* module = L"../../dist/RodinaSnow.asi";
const wchar_t* resourceModulePath() { return module; }

int main() {
    using Clock = std::chrono::steady_clock;
    const char* paths[] = {"../../assets/RodinaSnow.bin","../../assets/RodinaSnow.roads",
                           "../../assets/RodinaSnow.trees"};
    // Odd read lengths exercise reads spanning two independent frames.
    std::vector<unsigned char> expected(65521), actual(expected.size());
    double ms = 0;
    for (int i=0;i<3;++i) {
        FILE* raw=nullptr;
        assert(!fopen_s(&raw,paths[i],"rb"));
        ResourceStream stream(nullptr,static_cast<Asset>(i));
        assert(stream);
        while (const size_t n=fread(expected.data(),1,expected.size(),raw)) {
            auto start=Clock::now();
            assert(stream.read(actual.data(),1,n)==n);
            ms+=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            assert(!memcmp(expected.data(),actual.data(),n));
        }
        assert(!ferror(raw) && stream.complete() && !stream.read(actual.data(),1,1));
        fclose(raw);
    }
    printf("PASS RSZ1 exact native read %.1f ms (x86, includes file IO)\n",ms);
    // Only mutate a disposable archive in this test's unique staging directory.
    std::filesystem::copy_file("../../build/resources.rsz","bad.rsz");
    module=L"bad.rsz";
    FILE* bad=nullptr;
    assert(!fopen_s(&bad,"bad.rsz","r+b"));
    assert(!fseek(bad,-5,SEEK_END));
    int byte=fgetc(bad);
    assert(byte!=EOF && !fseek(bad,-5,SEEK_END));
    assert(fputc(byte^1,bad)!=EOF);
    fclose(bad);
    {
        ResourceStream stream(nullptr,Asset::Trees);
        assert(stream && !stream.read(actual.data(),1,1) && !stream.complete());
    }
    std::filesystem::resize_file("bad.rsz",100);
    ResourceStream truncated(nullptr,Asset::Map);
    assert(!truncated);
    puts("PASS checksum rejection and truncated archive");
}
