#include <windows.h>
#include <cstdio>
#include <cassert>
struct lua_State;
int main(int argc, char**) {
    HMODULE plugin = LoadLibraryW(L".\\RodinaSnow.asi");
    assert(plugin && GetProcAddress(plugin,"rs_controller_v1"));
    if (argc > 1) return 0;
    HMODULE lua = LoadLibraryW(L".\\lua51.dll");
    assert(lua);
#define LUA(name,ret,...) auto name = reinterpret_cast<ret(__cdecl*)(__VA_ARGS__)>(GetProcAddress(lua,#name)); assert(name)
    LUA(luaL_newstate,lua_State*);
    LUA(luaL_openlibs,void,lua_State*);
    LUA(luaL_loadfile,int,lua_State*,const char*);
    LUA(lua_pcall,int,lua_State*,int,int,int);
    LUA(lua_tolstring,const char*,lua_State*,int,size_t*);
    LUA(lua_close,void,lua_State*);
    auto state=luaL_newstate();
    assert(state);
    luaL_openlibs(state);
    if(luaL_loadfile(state,"../../tests/mock.lua") || lua_pcall(state,0,0,0)){
        fprintf(stderr,"%s\n",lua_tolstring(state,-1,nullptr));
        return 1;
    }
    lua_close(state);
}

