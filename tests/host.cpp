#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cmath>
#include <initializer_list>
int main(){
    auto mod=LoadLibraryW(L".\\RodinaSnow.asi");assert(mod);
    assert(!GetProcAddress(mod,"rs_controller_v1"));
    auto command=(void(__cdecl*)(const char*))GetProcAddress(mod,"rs_command");
    auto cover=(float(__cdecl*)())GetProcAddress(mod,"rs_cover");
    assert(command&&cover&&cover()<0);
    command("start");assert(cover()==0);
    command(" 100 ");assert(cover()==1);
    command("150");assert(cover()==1);
    command("50");assert(fabs(cover()-.5f)<.001);
    for(auto s:{"blizzard","physics off","objects off","trees off","tracks 20","depth 200","distance 80","status","here","melt","hold","piss anton","off"})
        command(s);
    assert(cover()<0);
    command("75");assert(cover()==.75f);command("off");
    assert(!GetModuleHandleW(L"lua51.dll")&&!GetModuleHandleW(L"MoonLoader.asi"));
    assert(GetFileAttributesW(L"moonloader")==INVALID_FILE_ATTRIBUTES);
    puts("PASS native ASI commands, embedded data, no Lua or MoonLoader");
}
