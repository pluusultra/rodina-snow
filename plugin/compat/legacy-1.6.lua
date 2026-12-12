script_name('RodinaSnow')
script_version('1.6')
local ffi = require 'ffi'
ffi.cdef[[
unsigned char* snow_models(float x,float y,float z,unsigned* ids,int* count);
int snow_load(const char* path);
int snow_stream(const char* path);
int snow_roads(const char* path);
void snow_reset(void);
void snow_release(void);
void snow_mode(float level,float fall);
float snow_tick(float x,float y,float z,float dt,float brightness);
int snow_query(float* xy,int background);
void snow_sample(float x,float y,float z,float up,int roof,int road);
void snow_track(float x0,float y0,float z0,float x1,float y1,float z1,float width);
void snow_fade(float dt);
int snow_scene(void* device);
int snow_step(float x,float y,float z,float dx,float dy);
int snow_stats(int* calls,int* buffers,int* rebuilds);
void snow_wade(float x0,float y0,float x1,float y1,float z,float s0);
void snow_timing(float* out);
int snow_body(int model,const float* dims,const float* xf,int rail);
int snow_probe(float x,float y,float z,float* out,int room);
int snow_presence(int* missing);
int snow_trees(const char* path);
void snow_trees_enable(int on);
int snow_trees_state(int* tinted);
void snow_trees_diag(int* out);
void snow_stain(float x,float y,float z,float add);
void snow_depth(float k);
void snow_distance(float metres);
void snow_track_distance(float metres);
float snow_depth_at(float x,float y,float z);
float snow_delay(void);
void snow_weather(float strength);
int snow_axles(unsigned int car,float* points);
void snow_wheel(int index);
void snow_jet(const float* coords);
void snow_ink(float x,float y,float z);
void snow_spray(float x,float y,float z,float vx,float vy,float strength);
void snow_blade(float x,float y,float z,float rx,float ry,float rz,float half,float bias,float power);
void snow_objects(int on);
int snow_objects_state(int* tris);
int QueryPerformanceCounter(int64_t* count);
int QueryPerformanceFrequency(int64_t* freq);
]]
local snow=ffi.load(getWorkingDirectory()..'\\lib\\RodinaSnow.dll')
local ids,count=ffi.new('unsigned[30000]'),ffi.new('int[1]')
local stat=ffi.new('int[3]')
local timing=ffi.new('float[8]')
local xf=ffi.new('float[12]')
local probe=ffi.new('float[384]')
local missing=ffi.new('int[1]')
local tinted=ffi.new('int[1]')
local tdiag=ffi.new('int[11]')
local otris=ffi.new('int[1]')
local depth,treesLogged,distance,trackDistance=2,0,140,30
local qpc=ffi.new('int64_t[1]')
ffi.C.QueryPerformanceFrequency(qpc)
local tick=1000/tonumber(qpc[0])
local function clock() ffi.C.QueryPerformanceCounter(qpc);return tonumber(qpc[0])*tick end
-- Collision rays are the expensive part: on maps with large custom objects one ray costs
-- several milliseconds. Rays are paid from a time budget instead of a fixed count per frame.
local RAY_BUDGET=.9         -- ms of ray time per frame, on average
local credit,rayMs,rays,luaMs,luaPeak,modelsPeak=0,.05,0,0,0,0
local loaded,roadsLoaded=false,false
local point=ffi.new('float[2]')
local enabled,visible,level,rate,lastDraw,samples=false,false,0,0,0,0
local cars,peds={},{}       -- per vehicle / per ped track state
local steps,frames,bodies=0,0,0
local OTHER_CARS,OTHER_PEDS=10,32
local climates={light=.35,normal=1,heavy=1.55,blizzard=2.35,calm=0}
local climate,physics,drag,slow,bladeCount,npcSteps='normal',true,0,0,0,0
local jet=ffi.new('float[6]')
-- Pen strokes in metres, left to right as seen by the player. Lift between strokes.
local letters={
 {{0,0},{.13,.43},{.26,0}},{{.055,.165},{.206,.165}},
 {{.36,0},{.36,.42}},{{.36,.21},{.62,.22}},{{.62,.43},{.62,0}},
 {{.72,.42},{1.02,.42}},{{.87,.42},{.87,0}},
 {{1.23,.43},{1.14,.39},{1.10,.26},{1.11,.10},{1.19,.01},{1.28,.01},{1.36,.10},{1.37,.30},{1.32,.40},{1.23,.43}},
 {{1.48,0},{1.48,.42}},{{1.48,.205},{1.74,.21}},{{1.74,.43},{1.74,0}}
}
local pen={}
for _,stroke in ipairs(letters) do
    pen[#pen+1]=false
    for k=2,#stroke do
        local a,b=stroke[k-1],stroke[k]
        local n=math.ceil(math.sqrt((a[1]-b[1])^2+(a[2]-b[2])^2)/.024)
        for j=0,n do
            local t=j/n
            pen[#pen+1]={a[1]+(b[1]-a[1])*t-.87,.62+a[2]+(b[2]-a[2])*t+.003*math.sin(#pen*1.24)}
        end
    end
end
local function msg(s) sampAddChatMessage('[RodinaSnow] '..s,0xA6E8FF) end
local function treesLine()
    snow.snow_trees_diag(tdiag)
    return ('Trees check: models %d, txd %d, textures %d, names %d, d3d %d, format %d, tinted %d, note %d | offset 0x%X, target %d%%, vtable %d')
        :format(tdiag[0],tdiag[1],tdiag[2],tdiag[3],tdiag[4],tdiag[5],tdiag[6],tdiag[7],tdiag[8],tdiag[9],tdiag[10])
end
-- Prefer the animation alone so the native white stream does not overlap the yellow one.
local piss=nil
local function pissStop()
    snow.snow_jet(nil)
    if not piss then return end
    if piss.samp then pcall(sampSetSpecialAction,0)
    else pcall(clearCharTasksImmediately,PLAYER_PED) end
    piss=nil
end
local function pissStart(anton)
    if piss then pissStop();return end
    if not isCharOnFoot(PLAYER_PED) then msg('On foot only');return end
    local x,y,z=getCharCoordinates(PLAYER_PED)
    local rx,ry=getOffsetFromCharInWorldCoords(PLAYER_PED,1,0,0)
    local fx,fy=getOffsetFromCharInWorldCoords(PLAYER_PED,0,1,0)
    piss={x=x,y=y,t=0,next=.9,samp=false,anton=anton==true,i=0,rx=rx-x,ry=ry-y,fx=fx-x,fy=fy-y}
    local current=piss
    if not (requestAnimation and taskPlayAnim and lua_thread) and sampSetSpecialAction and pcall(sampSetSpecialAction,68) then piss.samp=true
    else
        -- Without SAMPFUNCS: the animation only (waits for the anim file in its own thread).
        local function play()
            requestAnimation('PAULNMAC')
            local w=0;while not hasAnimationLoaded('PAULNMAC') and w<50 do wait(10);w=w+1 end
            if piss~=current or not hasAnimationLoaded('PAULNMAC') then return end
            taskPlayAnim(PLAYER_PED,'PISS_LOOP','PAULNMAC',4.0,true,false,false,false,-1)
        end
        if lua_thread then lua_thread.create(function() pcall(play) end) end
    end
end
local function pissUpdate(dt)
    if not piss then return end
    piss.t=piss.t+dt
    local x,y,z=getCharCoordinates(PLAYER_PED)
    if piss.t>25 or not isCharOnFoot(PLAYER_PED) or (x-piss.x)^2+(y-piss.y)^2>1 then pissStop();return end
    if piss.t<.9 then return end
    local px,py
    if piss.anton then
        local target=math.floor((piss.t-.9)*#pen/14)+1
        for k=piss.i+1,math.min(target,#pen) do
            local v=pen[k]
            if v then
                px=piss.x+piss.rx*v[1]+piss.fx*v[2]
                py=piss.y+piss.ry*v[1]+piss.fy*v[2]
                snow.snow_ink(px,py,z-1)
            else px,py=nil,nil end
            piss.px,piss.py=px,py
        end
        piss.i=target
        if target>#pen then pissStop();return end
        px,py=piss.px,piss.py
        if not px then snow.snow_jet(nil);return end
    else
        px,py=getOffsetFromCharInWorldCoords(PLAYER_PED,.09*math.sin(piss.t*2.3),.78+.08*math.sin(piss.t*1.7),0)
        if piss.t>=piss.next then
            piss.next=piss.t+.12
            snow.snow_stain(px,py,z-1,.085)
        end
    end
    jet[0],jet[1],jet[2]=getOffsetFromCharInWorldCoords(PLAYER_PED,0,.19,-.02)
    jet[3],jet[4],jet[5]=px,py,z-.945+snow.snow_depth_at(px,py,z-1)
    snow.snow_jet(jet)
end
local function stop()
    pissStop()
    drag,slow,bladeCount,npcSteps,climate=0,0,0,0,"normal"
    enabled,visible,level,rate,lastDraw,samples=false,false,0,0,0,0
    snow.snow_scene(nil)
    cars,peds,steps,bodies={},{},0,0
    snow.snow_release()
    snow.snow_reset()
end
local function mode(target,speed)
    if not loaded then
        local n=snow.snow_load(getWorkingDirectory()..'\\lib\\RodinaSnow.bin')
        if n<=0 then msg('Cannot load RodinaSnow.bin: '..n);return end
        print('World triangles: '..n)
        loaded=true
        print('Native wjet2: '..snow.snow_stream(getWorkingDirectory()..'\\..\\rodina\\effectsPC.txd'))
        local t=snow.snow_trees(getWorkingDirectory()..'\\lib\\RodinaSnow.trees')
        print(t>0 and ('Snowy trees: '..t..' models') or 'RodinaSnow.trees not loaded, trees stay green')
    end
    if not roadsLoaded then
        local n=snow.snow_roads(getWorkingDirectory()..'\\lib\\RodinaSnow.roads')
        if n<=0 then print('Road map not loaded ('..n..'), roads get drifts')
        else print('Road map '..n..'x'..n) end
        roadsLoaded=true
    end
    if target>=0 then level=target end
    enabled,rate=true,speed
    snow.snow_mode(target,speed)
end
local function command(arg)
    local a=(arg or ''):lower():match('^%s*(.-)%s*$')
    if a=='off' then stop();msg('Off. Local snow cleared.')
    elseif climates[a] then
        climate=a;snow.snow_weather(climates[a]);mode(-1,math.min(1,climates[a]));msg('Weather: '..a)
    elseif a=='physics off' or a=='physics on' then
        physics=a=='physics on';slow,drag=0,0;msg('Snow resistance '..(physics and 'on' or 'off'))
    elseif a=='start' or a=='on' then climate='normal';snow.snow_weather(1);mode(-1,1);msg('Snowfall on. Full cover in up to 120 s.')
    elseif a=='melt' then mode(-1,-1);msg('Melting.')
    elseif a=='hold' then mode(-1,0);msg('Snowfall paused.')
    elseif a=='status' then
        msg(('Weather %s | tracks %d m (%.0f ms) | NPC steps %d | blade passes %d | drag %.2f | walk -%.0f%%'):format(climate,trackDistance,snow.snow_delay(),npcSteps,bladeCount,drag,slow*100))
        local tris=snow.snow_stats(stat,stat+1,stat+2)
        snow.snow_timing(timing)
        msg(('cover %.1f%% | rate %.2f | hits %d | drawn %d | calls %d | buffers %d | drift %d tris, %d rebuilds | steps %d | bodies %d')
            :format(level*100,rate,samples,lastDraw,stat[0],stat[1],tris,stat[2],steps,bodies))
        msg(('CPU: script %.2f ms, render %.2f ms, rebuild %.2f ms (peak %.1f) | ray %.2f ms, %d rays')
            :format(luaMs,timing[1],timing[0],timing[2],rayMs,rays))
        msg(('Worst frame, 2 s: script %.1f (models %.1f) | render %.1f: cover buffers %.1f, upload %.1f, copy %.1f ms')
            :format(luaPeak,modelsPeak,timing[3],timing[4],timing[5],timing[6]))
        local p=snow.snow_presence(missing)
        msg(('Map objects check: %s, removed nearby %d'):format(p>0 and 'on' or p<0 and 'off (pools unreadable)' or 'waiting',missing[0]))
        local tr=snow.snow_trees_state(tinted)
        msg(tr<0 and 'Trees: off (TXD pool unreadable)' or ('Trees: %d foliage textures loaded, %d snowy'):format(tr,tinted[0]))
        local line=treesLine();msg(line);print(line)
        local o=snow.snow_objects_state(otris)
        msg(o<0 and 'Server objects: off (pool unreadable)' or ('Server objects: %d with snow, %d triangles | drift height %d%%'):format(o,otris[0],depth*100))
    elseif a=='tracks' or a:match('^tracks%s') then
        local v=tonumber(a:match('^tracks%s+(%d+)$'))
        if v and v>=10 and v<=36 then
            trackDistance=v
            snow.snow_track_distance(v)
        end
        msg(('/rsnow tracks 10-36 | detailed tracks %d m'):format(trackDistance))
    elseif a:match('^distance') then
        local v=tonumber(a:match('^distance%s+(%d+)$'))
        if v and v>=60 and v<=140 then distance=v;snow.snow_distance(v) end
        msg(('/rsnow distance 60-140 | drift radius %d m'):format(distance))
    elseif a:match('^depth') then
        local v=tonumber(a:match('^depth%s+(%d+)'))
        if v and v>=0 and v<=300 then depth=v/100;snow.snow_depth(depth);msg(('Drift height %d%%'):format(v))
        else msg(('/rsnow depth 0-300 (now %d%%): drift height, 100 = normal'):format(depth*100)) end
    elseif a=='objects on' or a=='objects off' then
        snow.snow_objects(a=='objects on' and 1 or 0);msg('Snow on server objects '..(a=='objects on' and 'on' or 'off'))
    elseif a=='piss' or a=='piss anton' then
        if enabled then pissStart(a=='piss anton') else msg('Snow is off: /rsnow start') end
    elseif a=='trees on' or a=='trees off' then
        snow.snow_trees_enable(a=='trees on' and 1 or 0);msg('Snowy trees '..(a=='trees on' and 'on' or 'off'))
    elseif a=='here' then
        -- Which baked map pieces lie under the player: for reports of snow in the wrong place.
        local x,y,z=getCharCoordinates(PLAYER_PED)
        msg(('Position %.1f %.1f %.1f'):format(x,y,z))
        if not loaded then msg('Snow is off: no map loaded');return end
        local n=snow.snow_probe(x,y,z,probe,64)
        for i=0,n-1 do
            local o=probe+i*6
            msg(('model %d%s: z %.1f..%.1f, loaded %s, in world %s'):format(o[0],o[1]>0 and (' (LOD of '..o[1]..')') or '',
                o[4],o[5],o[2]==1 and 'yes' or 'no',o[3]==1 and 'yes' or 'NO'))
        end
        if n==0 then msg('No baked snow surface here') end
    elseif tonumber(a) and tonumber(a)>=0 and tonumber(a)<=100 then
        mode(tonumber(a)/100,0);msg('Cover '..a..'%')
    else msg('/rsnow start | 0-100 | hold | melt | off | status | here | distance 60-140 | tracks 10-36 | depth 0-300 | trees on/off | objects on/off | piss [anton] | light/normal/heavy/blizzard/calm | physics on/off') end
end
local function zcoord(v)
    if not v then return nil end
    if type(v)=='table' then return v.z or v[v[0]~=nil and 2 or 3] end
    return v.z
end
local function ray(x,y,top,bottom)
    return processLineOfSight(x,y,top,x,y,bottom,true,false,false,true,true,false,false,false)
end
local function timedRay(x,y,top,bottom)
    local t=clock()
    local ok,c=ray(x,y,top,bottom)
    local ms=clock()-t
    rayMs=rayMs*.95+ms*.05;credit=credit-ms;rays=rays+1
    return ok,c
end
local function sample(x,y,z)
    -- The top surface first: in the open this single ray is enough.
    local ok,c=timedRay(x,y,z+60,z-12)
    if not ok or not c then snow.snow_sample(x,y,0,0,0,0);return end
    local ground=zcoord(c.pos)
    if not ground then error('Missing collision height') end
    local roof=false
    -- z is the ped origin, about 1 m above the feet: a roof is anything 2.1 m above the feet.
    if ground>z+1.1 then
        -- Something above head height: a roof over the ground, or the slope of a hill.
        local under,d=timedRay(x,y,z+1.1,z-12)
        local low=under and d and zcoord(d.pos)
        if low then roof,c,ground=true,d,low end
    end
    local material=c.surfaceType
    if type(material)=='table' then material=material[2] or material[1] end
    local road=(material==1 or material==2 or material==3 or material==4)
    snow.snow_sample(x,y,ground,zcoord(c.normal) or 1,roof and 1 or 0,road and 1 or ((type(material)=='number' and material>=9 and material<=20) and 2 or 0))
    samples=samples+1
end
-- One wheel: emit a track segment at 2 cm for the driver, 15 cm for traffic.
local function track(w,width,x,y,z)
    local p=w.last
    if p then
        local dx,dy=x-p[1],y-p[2]
        local d2=dx*dx+dy*dy
        if d2<(w.localCar and .0004 or .0225) then return end
        if d2>196 then w.last=nil;p=nil end
    end
    -- The wheel bottom from the model box is the contact point; the DLL checks it against the ground.
    if p and math.abs(z-p[3])<3 then snow.snow_track(p[1],p[2],p[3],x,y,z,width) end
    w.last={x,y,z}
end
-- Locomotives, carriages and trams of GTA SA; other train models are found by vehicle type.
local TRAINS={[449]=true,[537]=true,[538]=true,[569]=true,[570]=true,[590]=true}
local function isTrain(car,model)
    if TRAINS[model] then return true end
    if isThisModelATrain then local ok,r=pcall(isThisModelATrain,model);if ok and r then return true end end
    if getCarPointer and readMemory then
        -- CVehicle::m_vehicleType, 6 = train
        local ok,t=pcall(function() return readMemory(getCarPointer(car)+0x590,4,false) end)
        if ok and t==6 then return true end
    end
    return false
end
local own=nil              -- the player's vehicle
-- Track SA-MP objects by their live transform. Also scan streamed objects when
-- the script starts after the attachment RPC, or a local script creates the plough.
local blades,actors={},{}
local okEvents,events=pcall(require,'lib.samp.events')
if not okEvents then okEvents,events=pcall(require,'samp.events') end
if okEvents and type(events)=='table' then
    function events.onCreateObject(id,d)
        blades[id]=nil
        if d.modelId==19601 and d.attachToVehicleId and d.attachToVehicleId~=65535 then
            blades[id]=d.attachToVehicleId
        end
    end
    function events.onDestroyObject(id) blades[id]=nil end
    function events.onCreateActor(id,skin,pos)
        actors[id]={skin=skin,x=pos.x,y=pos.y,z=pos.z}
    end
    function events.onSetActorPos(id,pos)
        local a=actors[id]
        if a then a.x,a.y,a.z=pos.x,pos.y,pos.z end
    end
    function events.onDestroyActor(id) actors[id]=nil end
end
local function bladeFor(car)
    if not (getOffsetFromObjectInWorldCoords and doesObjectExist and getObjectModel) then return end
    if sampGetVehicleIdByCarHandle and sampGetObjectHandleBySampId then
        local found,vid=sampGetVehicleIdByCarHandle(car)
        if found then for id,v in pairs(blades) do
            if v==vid then
                local ok,h=sampGetObjectHandleBySampId(id)
                if ok and doesObjectExist(h) and getObjectModel(h)==19601 then return h end
            end
        end end
    end
    if car~=own or not getAllObjects then return end
    local x,y,z=getOffsetFromCarInWorldCoords(car,0,2,0)
    local best,dist=nil,16
    for _,h in ipairs(getAllObjects()) do
        if doesObjectExist(h) and getObjectModel(h)==19601 and (not isObjectAttached or isObjectAttached(h)) then
            local a,b,c=getObjectCoordinates(h)
            local d=(x-a)^2+(y-b)^2+(z-c)^2
            if d<dist then best,dist=h,d end
        end
    end
    return best
end
local function bladePass(car,s)
    if not s.check or frames>=s.check then
        s.check=frames+(car==own and 15 or 45)
        local h=bladeFor(car)
        if h~=s.blade then s.blade=h;s.edge=nil end
    end
    local h=s.blade
    if not h or not doesObjectExist(h) or getObjectModel(h)~=19601 then s.edge=nil;s.cutting=false;return false end
    -- SnowPlow1.dff bottom lip in object coordinates. Includes pitch and roll.
    local offset=getOffsetFromObjectInWorldCoords
    local x,y,z=offset(h,-.045,-.19,-.395)
    local r,t,u=offset(h,.955,-.19,-.395)
    r,t,u=r-x,t-y,u-z
    local l=math.sqrt(r*r+t*t)
    if l<.45 then return false end
    r,t,u=r/l,t/l,u/l
    local a,b,c=getOffsetFromCarInWorldCoords(car,0,0,0)
    local f,g=getOffsetFromCarInWorldCoords(car,0,1,0)
    f,g=f-a,g-b
    if (x-a)^2+(y-b)^2>100 then return false end
    if r*g-t*f<0 then r,t,u=-r,-t,-u end
    local prev=s.edge
    local d=prev and math.sqrt((x-prev.x)^2+(y-prev.y)^2) or 0
    local turn=prev and 1.64*math.sqrt((r-prev.r)^2+(t-prev.t)^2) or 0
    if prev and d+turn<.105 and math.abs(z-prev.z)<.045 then return s.cutting end
    s.edge={x=x,y=y,z=z,r=r,t=t,u=u}
    if not prev or d>8 or math.abs(z-prev.z)>2 then prev=s.edge;d,turn=0,0 end
    local n=math.max(1,math.ceil((d+turn)/.17))
    local bias=math.max(-1,math.min(1,-2.4*(r*f+t*g)))
    local floor=c+s.bottom
    local depth=snow.snow_depth_at(x,y,floor)
    s.cutting=z<floor+math.max(.09,depth) and z>floor-1
    local power=math.min(1,math.max(0,(floor+depth+.06-z)*2.7))
    if depth==0 and z<=floor+.15 then power=.35 end
    if power<=0 then s.cutting=false;return false end
    for j=1,n do
        local k=j/n
        local function lerp(v,w) return v+(w-v)*k end
        snow.snow_blade(lerp(prev.x,x),lerp(prev.y,y),lerp(prev.z,z),lerp(prev.r,r),
            lerp(prev.t,t),lerp(prev.u,u),1.635*l,bias,power)
    end
    bladeCount=bladeCount+n
    return s.cutting
end
-- Surface resistance is sampled ahead of the fresh cut so the first pass is harder.
local function density(x,y)
    return .94+.17*math.sin(x*.37+y*.23)+.12*math.cos(y*.51-x*.14)
end
-- Some MoonLoader builds expose only the CPed pointer (CPhysical::m_vecMoveSpeed).
local function footDrag(dt)
    if not physics or not isCharOnFoot(PLAYER_PED)
        or isCharInAir(PLAYER_PED) or isCharInWater(PLAYER_PED) then slow=0;return end
    local vx,vy,vz,move
    if getCharVelocity and setCharVelocity then
        vx,vy,vz=getCharVelocity(PLAYER_PED)
    elseif getCharPointer then
        local ptr=getCharPointer(PLAYER_PED)
        if not ptr or ptr==0 then slow=0;return end
        move=ffi.cast('float*',ptr+0x44)
        vx,vy,vz=move[0],move[1],move[2]
    else slow=0;return end
    local m=math.sqrt(vx*vx+vy*vy)
    if m<.001 then slow=0;return end
    local x,y,z=getCharCoordinates(PLAYER_PED)
    local a,b=x+.36*vx/m,y+.36*vy/m
    local h=(.76*snow.snow_depth_at(a,b,z-1)+.24*snow.snow_depth_at(x,y,z-1))*density(a,b)
    local target=.72*(1-math.exp(-2.45*math.max(0,h-.05)))
    slow=slow+(target-slow)*(1-math.exp(-dt*9))
    if slow>.009 then
        -- Preserve a crawl even when the engine carries velocity across frames.
        local k=math.max(1-slow,math.min(1,.013/m))
        if move then move[0],move[1]=vx*k,vy*k
        else setCharVelocity(PLAYER_PED,vx*k,vy*k,vz) end
    end
end
local function carDrag(car,s,dt)
    if not physics or not getDriverOfCar or getDriverOfCar(car)~=PLAYER_PED
        or s.skip or s.train or (isCarInAirProper and isCarInAirProper(car)) then drag=0;return end
    local x,y,z=getOffsetFromCarInWorldCoords(car,0,0,0)
    local old=s.lastMotion
    s.lastMotion={x,y}
    if not old or dt<=0 then return end
    local dx,dy=x-old[1],y-old[2]
    local d=math.sqrt(dx*dx+dy*dy)
    if d<.003 or d>9 then drag=0;return end
    local speed=math.min(d/dt,65)
    dx,dy=dx/d,dy/d
    local mass=math.max(350,getCarMass and getCarMass(car) or 1500)
    local reach=s.cutting and 3.8 or s.axle+.68
    local h=0
    for side=-1,1 do
        local a,b=x+dx*reach+dy*side*s.half,y+dy*reach-dx*side*s.half
        h=h+snow.snow_depth_at(a,b,z+s.bottom)*density(a,b)/3
    end
    local load=1-math.exp(-math.max(0,h-.14)*s.half*(s.cutting and 1.35 or 1.05))
    local tau=load>drag and 1.65 or .24
    drag=drag+(load-drag)*(1-math.exp(-dt/tau))
    if drag<.005 then return end
    local accel=drag*(.32+.033*speed)*math.min(1.4,1500/mass)
    local dv=dt*math.min(.9,accel)*speed/(speed+3)
    if applyForceToCar then
        local f=-mass*dv/50
        applyForceToCar(car,f*dx,f*dy,0,0,0,0)
    end
end
local function shape(car)
    local model=getCarModel(car)
    local s={half=.82,axle=1.2,bottom=-.45,width=.16,skip=false,model=model,gap=.45}
    for _,f in ipairs({isThisModelABoat,isThisModelAPlane,isThisModelAHeli}) do
        if f then local ok,r=pcall(f,model);if ok and r then s.skip=true end end
    end
    s.train=not s.skip and isTrain(car,model)
    if getModelDimensions then
        local ok,x,y,z,X,Y,Z=pcall(getModelDimensions,model)
        if ok and type(X)=='number' and X>x and Y>y then
            s.half=math.max(.18,math.min(1.3,(X-x)*.405))
            s.width=math.max(.115,math.min(.205,(X-x)*.08))
            s.axle=math.min(2.8,(Y-y)*.27)
            s.bottom=math.max(-1.6,math.min(-.15,z))
            s.dims=ffi.new('float[6]',x,y,z,X,Y,Z)
            -- A body record every 10% of the length: the copies overlap into one swept trail.
            s.gap=math.max(.45,math.min(3,(Y-y)*.1))
            -- The player's own car: denser records, so the bumper dents a drift right away.
            if car==own then s.gap=math.max(.25,math.min(1,(Y-y)*.05)) end
            if s.train then
                -- Two rails, 1.435 m gauge; wheels near both ends of the carriage.
                s.half,s.width,s.axle=.72,.09,(Y-y)*.4
                s.gap=math.max(1,math.min(5,(Y-y)*.25))
                s.bottom=math.max(-3,math.min(-.15,z))
            end
        end
    end
    s.wheels={{},{},{},{}}
    if not s.train and not s.skip and getCarPointer then
        local points=ffi.new('float[8]')
        local ptr=getCarPointer(car)
        if ptr and snow.snow_axles(ptr,points)==1 then s.points=points end
    end
    return s
end
-- The vehicle body (floor, sills, bumpers; a train's plough) cuts the drift below it.
local function body(car,s)
    if s.nobody then return end
    local x,y,z=getOffsetFromCarInWorldCoords(car,0,0,0)
    local p=s.at
    if p and (x-p[1])^2+(y-p[2])^2<s.gap*s.gap and math.abs(z-p[3])<.5 then return end
    s.at={x,y,z}
    local rx,ry,rz=getOffsetFromCarInWorldCoords(car,1,0,0)
    local fx,fy,fz=getOffsetFromCarInWorldCoords(car,0,1,0)
    local ux,uy,uz=getOffsetFromCarInWorldCoords(car,0,0,1)
    xf[0],xf[1],xf[2]=x,y,z
    xf[3],xf[4],xf[5]=rx-x,ry-y,rz-z
    xf[6],xf[7],xf[8]=fx-x,fy-y,fz-z
    xf[9],xf[10],xf[11]=ux-x,uy-y,uz-z
    local r=snow.snow_body(s.model,s.dims,xf,s.train and 1 or 0)
    if r<0 then s.nobody=true elseif r>0 then bodies=bodies+1 end
end
local function wheels(car)
    local s=cars[car]
    if not s then s=shape(car);cars[car]=s end
    s.seen=frames
    if s.skip then return end
    -- Trains have no wheel contacts of their own: the game always reports them in the air.
    if not s.train and isCarInAirProper and isCarInAirProper(car) then
        for i=1,4 do s.wheels[i].last=nil end;s.at=nil;return
    end
    if s.train or not bladePass(car,s) then body(car,s) else s.at=nil end
    local i=0
    for side=-1,1,2 do
        for axle=-1,1,2 do
            i=i+1
            local ox,oy=side*s.half,axle*s.axle
            if s.points then ox,oy=s.points[i*2-2],s.points[i*2-1] end
            local x,y,z=getOffsetFromCarInWorldCoords(car,ox,oy,s.bottom)
            local w=s.wheels[i]
            w.localCar=car==own
            local last=w.last
            snow.snow_wheel(car==own and i-1 or -1)
            track(w,s.width,x,y,z)
            if last and w.last~=last and not s.train and axle==-1 then
                local h=snow.snow_depth_at(x,y,z)
                local speed=math.min(36,math.abs(getCarSpeed(car) or 0))
                local dx,dy=x-last[1],y-last[2]
                local d=math.sqrt(dx*dx+dy*dy)
                if d>.01 and d<4 and speed>2 and level>.15 then
                    local strength=math.min(1,(h+.08*level)*speed*.27)
                    snow.snow_spray(x,y,z+.055+math.min(h,.28),dx*speed/d,dy*speed/d,strength)
                end
            end
        end
    end
end
local function walkAt(ped,x,y,z,dt)
    local w=peds[ped]
    if not w then peds[ped]={x=x,y=y,z=z,left=.32,side=1,seen=frames,fx=x,fy=y,path=0};return end
    w.seen=frames
    local dx,dy=x-w.x,y-w.y
    local d=math.sqrt(dx*dx+dy*dy)
    if d>3 or math.abs(z-w.z)>1 then peds[ped]=nil;return end
    if d<.01 then return end
    dx,dy=dx/d,dy/d
    -- A standing ped's origin is about 1 m above the ground under the feet.
    local ground=z-1
    while w.left<=d do
        local a=w.x+dx*w.left-dy*w.side*.115
        local b=w.y+dy*w.left+dx*w.side*.115
        local n=snow.snow_step(a,b,ground,dx,dy)
        if ped==PLAYER_PED then steps=steps+n else npcSteps=npcSteps+n end
        w.side=-w.side
        w.left=w.left+.78
    end
    -- Furrow through deep drifts: short segments follow the player between steps.
    local fx,fy=x-w.fx,y-w.fy
    local f=math.sqrt(fx*fx+fy*fy)
    if f>=(ped==PLAYER_PED and .045 or .12) then
        -- Cover the distance run while the next drift mesh is being prepared.
        local lead=0
        if ped==PLAYER_PED and dt and dt>0 then
            local speed=math.min(10,d/dt)
            local latency=math.min(.105,.054+snow.snow_delay()*.001)
            lead=math.min(.76,math.max(0,speed-1.6)*latency+.12,math.max(0,1.98-f))
        end
        snow.snow_wade(w.fx,w.fy,x+fx*lead/f,y+fy*lead/f,ground,w.path)
        w.path=w.path+f;w.fx,w.fy=x,y
    end
    w.left=w.left-d
    w.x,w.y,w.z=x,y,z
end
local function walk(ped,dt)
    if not isCharOnFoot(ped) or isCharInAir(ped) or isCharInWater(ped) then peds[ped]=nil;return end
    local x,y,z=getCharCoordinates(ped)
    walkAt(ped,x,y,z,dt)
end
-- Nearest streamed vehicles and peds leave tracks too.
local function nearest(list,exists,limit,radius,ax,ay,az,getpos,skip)
    local found={}
    for _,h in ipairs(list) do
        if h~=skip and exists(h) then
            local x,y,z=getpos(h)
            local d=(x-ax)^2+(y-ay)^2+(z-az)^2
            if d<radius*radius then found[#found+1]={h,d} end
        end
    end
    table.sort(found,function(a,b) return a[2]<b[2] end)
    for i=limit+1,#found do found[i]=nil end
    return found
end
local function others(ax,ay,az,own)
    if getAllVehicles then
        for _,v in ipairs(nearest(getAllVehicles(),doesVehicleExist,OTHER_CARS,70,ax,ay,az,getCarCoordinates,own)) do
            local car=v[1]
            if (getCarSpeed(car) or 0)>.25 then wheels(car)
            elseif cars[car] then cars[car].seen=frames end
        end
    end
    local seen={}
    if getAllChars then
        for _,v in ipairs(nearest(getAllChars(),doesCharExist,OTHER_PEDS,55,ax,ay,az,getCharCoordinates,PLAYER_PED)) do
            local h=v[1]
            walk(h)
            local x,y,z=getCharCoordinates(h)
            seen[#seen+1]={x,y,z}
        end
    end
    -- Streamed actors normally have a GTA ped. Use server positions only for
    -- actors absent from the local list, avoiding a second track on the same path.
    for id,a in pairs(actors) do
        if (a.x-ax)^2+(a.y-ay)^2+(a.z-az)^2<45^2 then
            local key='actor'..id
            local duplicate=false
            for _,v in ipairs(seen) do
                if (v[1]-a.x)^2+(v[2]-a.y)^2+(v[3]-a.z)^2<.64 then duplicate=true;break end
            end
            if duplicate then peds[key]=nil else walkAt(key,a.x,a.y,a.z) end
        end
    end
    for h,s in pairs(cars) do if frames-s.seen>120 then cars[h]=nil end end
    for h,s in pairs(peds) do if h~=PLAYER_PED and frames-s.seen>120 then peds[h]=nil end end
end
local function update(dt)
    local began=clock()
    visible=false
    if not enabled or isPauseMenuActive() or not isPlayerPlaying(PLAYER_HANDLE) or getActiveInterior()~=0 then
        if piss then pissStop() end
        drag,slow=0,0
        cars,peds={},{};snow.snow_scene(nil);return
    end
    frames=frames+1
    local x,y,z=getCharCoordinates(PLAYER_PED)
    local hour,minute=getTimeOfDay()
    local day=math.min(1,math.max(0,math.min(hour+minute/60-5,21-hour-minute/60)/2))
    level=snow.snow_tick(x,y,z,dt,.44+.56*day)
    if rate<0 and level<=0 then stop();return end
    -- New cells near the player first, then a slow refresh for streamed and moved objects.
    -- The baked map covers the ground until the rays get there.
    credit=math.min(credit+RAY_BUDGET,RAY_BUDGET*3)
    local fresh=true
    while credit>0 do
        if snow.snow_query(point,0)==0 then fresh=false;break end
        sample(point[0],point[1],z)
    end
    if not fresh and credit>0 then
        if frames%2==0 then snow.snow_query(point,2);sample(point[0],point[1],z)
        elseif snow.snow_query(point,1)~=0 then sample(point[0],point[1],z) end
    end
    snow.snow_fade(dt)
    pissUpdate(dt)
    -- Tree tinting goes through game memory: its diagnostics go to moonloader.log once.
    if treesLogged==0 and level>.6 then treesLogged=frames+300 end
    if treesLogged>1 and frames>=treesLogged then treesLogged=1;print(treesLine()) end
    own=nil
    if isCharInAnyCar(PLAYER_PED) then
        peds[PLAYER_PED]=nil
        own=storeCarCharIsInNoSave(PLAYER_PED)
        if cars[own] and not cars[own].own then cars[own]=nil end
        wheels(own)
        slow=0
        carDrag(own,cars[own],dt)
        if cars[own] then cars[own].own=true end
    else drag=0;footDrag(dt);walk(PLAYER_PED,dt) end
    local ax,ay,az=getActiveCameraCoordinates()
    if frames%2==0 then others(x,y,z,own) end
    -- Streaming state changes slowly: refresh it a few times per second.
    if frames%15==1 then
        local m0=clock()
        local resident=snow.snow_models(ax,ay,az,ids,count)
        for i=0,count[0]-1 do
            local id=ids[i]
            resident[id]=hasModelLoaded(id) and 1 or 0
        end
        modelsPeak=math.max(modelsPeak*.985^15,clock()-m0)
    end
    local ptr=getD3DDevicePtr()
    if not ptr or ptr==0 then snow.snow_scene(nil);return end
    lastDraw=snow.snow_scene(ffi.cast('void*',ptr))
    if lastDraw<=-10 then error('Incompatible render callback '..lastDraw) end
    visible=true
    local spent=clock()-began
    luaMs=luaMs*.95+spent*.05;luaPeak=math.max(luaPeak*.985,spent)
end
addEventHandler('onD3DDeviceLost', function() visible=false;snow.snow_scene(nil);snow.snow_release() end)
addEventHandler('onScriptTerminate',function(s) if s==thisScript() then pissStop();snow.snow_scene(nil);snow.snow_release() end end)
function main()
    stop()
    repeat wait(200) until isSampAvailable()
    sampRegisterChatCommand('rsnow',command)
    sampRegisterChatCommand('piss',function() if enabled then pissStart() else msg('Snow is off: /rsnow start') end end)
    print('Ready. /rsnow start | 0-100 | hold | melt | off | status | here | distance | tracks | depth | objects | piss [anton] | light/normal/heavy/blizzard/calm | physics on/off; /piss')
    local timer=getGameTimer()
    while true do
        wait(0)
        local now=getGameTimer()
        if enabled then
            local ok,err=pcall(update,math.min(.15,math.max(0,(now-timer)/1000)))
            if not ok then stop();print(tostring(err));msg('Stopped. See moonloader.log') end
        end
        timer=now
    end
end
