-- RodinaSnow ASI bridge v1. Generated on first load.
local ffi = require 'ffi'
ffi.cdef[[
void* __stdcall GetModuleHandleA(const char*);
const char* rs_controller_v1(void);
]]
if ffi.C.GetModuleHandleA('RodinaSnow.asi') == nil then return end
local plugin = ffi.load(getWorkingDirectory()..'\\..\\RodinaSnow.asi')
local run = assert(loadstring(ffi.string(plugin.rs_controller_v1()), '@RodinaSnow.asi/controller.lua'))
run(plugin)
