print(jit.version,jit.arch)
local root='moonloader'
function script_name() end
function script_version() end
function getWorkingDirectory() return root end
function isSampAvailable() return true end
function sampRegisterChatCommand(n,f) assert(n=='rsnow' or n=='piss');if n=='rsnow' then cmd=f else pisscmd=f end end
function sampSetSpecialAction(a) special=a end
function getOffsetFromCharInWorldCoords(p,x,y,z) return pos+x,10+y,1+z end
function clearCharTasksImmediately() end
local radius
function sampAddChatMessage(s) radius=tonumber(s:match('detailed tracks (%d+)')) or radius;if s:find('blade passes') then passes=tonumber(s:match('passes (%d+)'));actors=tonumber(s:match('NPC steps (%d+)')) elseif s:find('steps') then status=s end;print(s);assert(not s:find('Stopped')) end
function getGameTimer() return time end
function wait() coroutine.yield() end
function isPlayerPlaying() return true end
function isPauseMenuActive() return false end
function getActiveInterior() return 0 end
function getCharCoordinates() return 10,10,1 end
function getTimeOfDay() return 12,30 end
function isCharInAnyCar() return car end
function getActiveCameraCoordinates() return pos,10,4 end
function hasModelLoaded() return true end
function isCharOnFoot() return true end
function isCharInAir() return jump end
function isCharInWater() return false end
function sampIsChatInputActive() return true end
function sampIsCursorActive() return true end
function getCharCoordinates(p) if p==5 then return pos+1,8,1 end return pos,10,1 end
pos=10
carHandle=1;carModel=400
function storeCarCharIsInNoSave() return carHandle end
function getCarModel() return carModel end
function getModelDimensions() return -1,-2,-.6,1,2,1.5 end
function isCarInAirProper() return airborne end
function getOffsetFromCarInWorldCoords(c,x,y,z) return pos+x,10+y,1+z end
function processLineOfSight(x,y,z) return true,{pos={x,y,0},normal={0,0,1},surfaceType=1} end
function getD3DDevicePtr() return 0 end
PLAYER_PED=1
function getAllVehicles() return {7} end
function getAllChars() return {1,5} end
function doesVehicleExist() return true end
function doesCharExist() return true end
function getCarCoordinates() return pos+3,12,1 end
function getCarSpeed() return 5 end
function isThisModelABoat() return false end
function addEventHandler(n,f) _G[n]=f end
local net={}
package.preload['lib.samp.events']=function() return net end
function getDriverOfCar() return passenger and 99 or PLAYER_PED end
function getCarMass() return 1500 end
function getCharVelocity() return .1,0,0 end
function getObjectModel() return 19601 end
function doesObjectExist() return true end
function sampGetVehicleIdByCarHandle(c) return true,c end
function sampGetObjectHandleBySampId(i) return true,i end
function getOffsetFromObjectInWorldCoords(h,x,y,z) return pos+x,12+y,.4+z end
local testDepth,braking,velocity,strokes=0,0,0,0
function setCharVelocity(_,vx,vy,vz) velocity=vx;assert(vy==0 and vz==0) end
local firstForce,lastForce
function applyForceToCar(_,x,y,z) firstForce=firstForce or -x;lastForce=-x;assert(x<0 and math.abs(y)<.001 and z==0);braking=braking+1 end
-- No graphics device in the mock. Supply the published depth for the motion tests only.
local ffi=require 'ffi'
local runLead=0
local native;local load=ffi.load
ffi.load=function(path)
    local dll=load(path)
    native=dll
    return setmetatable({
        snow_wade=function(x0,y0,x,y,z,path)
            if y==10 then runLead=math.max(runLead,x-pos) end
            dll.snow_wade(x0,y0,x,y,z,path)
        end,
        snow_depth_at=function(...) return testDepth>0 and testDepth or dll.snow_depth_at(...) end,
        snow_ink=function(...) strokes=strokes+1;dll.snow_ink(...) end
    },{__index=function(_,key) return dll[key] end})
end
dofile(root..'/RodinaSnow.lua')
ffi.load=load
assert(native.snow_trees('embedded')>0 and native.snow_roads('embedded')==6144 and native.snow_load('embedded')>1000000)
time=0
local co=coroutine.create(main)
function tick(n) for i=1,n do time=time+100;assert(coroutine.resume(co)); end end
tick(2);cmd('tracks');assert(radius==30)
cmd('tracks 36');assert(radius==36)
cmd('tracks 37');assert(radius==36)
cmd('tracks 10');assert(radius==10)
cmd('tracks 30');assert(radius==30)
print('PASS track range commands')
cmd('start');tick(120);cmd('status')
for i=1,30 do pos=pos+.3;tick(1) end
local walkingLead=runLead
pos=pos+.8;tick(1)
assert(runLead>walkingLead and runLead>.4 and runLead<=.761)
print('PASS running lead',runLead)
cmd('status');local count=tonumber(status:match('steps (%d+)'));assert(count>=10)
jump=true;pos=pos+2;tick(2);jump=false;pos=pos+100;tick(2);cmd('status');assert(tonumber(status:match('steps (%d+)'))==count);car=true;cmd('70');for i=1,20 do pos=pos+.6;tick(1) end;airborne=true;tick(2);airborne=false;tick(5);cmd('status');local b=tonumber(status:match('bodies (%d+)'));assert(b>=10,'body records '..b)
carHandle,carModel=2,537;for i=1,20 do pos=pos+1.5;tick(1) end;cmd('status');local tb=tonumber(status:match('bodies (%d+)'));assert(tb>b,'train records')
-- The game reports a train always in the air: it must still sweep the track.
airborne=true;for i=1,20 do pos=pos+1.5;tick(1) end;airborne=false;cmd('status');assert(tonumber(status:match('bodies (%d+)'))>tb,'train in the air')
car=false;cmd('here');cmd('distance 140');cmd('distance 116');cmd('depth 250');cmd('depth');cmd('objects off');cmd('objects on');pisscmd();assert(special==68,'piss');tick(30);cmd('piss');assert(special==0,'piss off')
cmd('piss anton');tick(160);assert(special==0 and strokes>150)
for _,a in ipairs({'light','normal','heavy','blizzard','calm','physics off','physics on'}) do cmd(a);tick(2) end
testDepth=.8;tick(6);assert(velocity>0 and velocity<.08)
cmd('physics off');velocity=0;tick(2);assert(velocity==0);cmd('physics on')
net.onCreateActor(42,1,{x=pos,y=14,z=1});tick(3)
for i=1,15 do net.onSetActorPos(42,{x=pos+i*.25,y=14,z=1});tick(2) end
net.onDestroyActor(42)
car=true;carHandle=3;carModel=400
net.onCreateObject(55,{modelId=19601,attachToVehicleId=3})
for i=1,15 do pos=pos+.3;tick(1) end
cmd('status');assert(passes>0 and actors>0 and braking>0)
assert(lastForce>2*firstForce and lastForce<1500*.1*.9/50)
local brakes=braking
passenger=true;pos=pos+.3;tick(1)
passenger=false;airborne=true;pos=pos+.3;tick(1)
airborne=false;assert(braking==brakes)
testDepth=0
print('PASS driver, passenger, foot resistance, pen strokes',brakes,strokes)
net.onDestroyObject(55);car=false
cmd('hold');cmd('status');cmd('melt');tick(540);cmd('status');cmd('off')
print('PASS Lua mock')



