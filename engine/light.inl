// Night lighting for Rodina URM, GTA SA 1.0, Direct3D 9: headlights, street
// lamps, light shafts and screen-space shadows. Runs on the game thread right
// after the snow pass, before the effects, coronas and HUD.
//
// The scene depth comes from an INTZ texture that replaces the game depth
// buffer: SetDepthStencilSurface substitutes it, Present binds it for the next
// frame. Lights add gain into a float target, one scissored draw per light,
// and one pass multiplies the copied frame by it.
#pragma comment(lib,"user32.lib")
#include "lightScreenVS.h"
#include "lightLitPS.h"
#include "lightComposePS.h"
#include "lightShaftVS.h"
#include "lightShaftPS.h"
namespace glow {
using winter::Vec;using winter::Matrix;using winter::field;using winter::global;

struct Settings {
    bool on=true,lamps=true,shafts=true,shadows=true,cars=true,high=false;
    float power=1,fog=1;
    int key=VK_RBUTTON; // right mouse button, as the server's own high beam switch
};
Settings cfg;

// Live state for /rlight status.
enum {DepthIdle,DepthReady,DepthNoIntz,DepthMultisample,DepthFailed,DepthStolen};
int depthState=DepthIdle;
// Why the depth is not ready yet, for /rlight status; frame size; hook counters.
char why[160]="waiting for frame";
UINT rtW=0,rtH=0;int presentCalls=0,depthSwaps=0,selfBinds=0;
int shownCars=0,shownLamps=0,shownShadows=0,shownShafts=0,knownLamps=0;
float frameMs=0,nightNow=0;

// ---- headlights reported by the game ------------------------------------
// CVehicle::DoHeadLightReflection(CMatrix&,uint32 flags,uint8 left,uint8 right)
// is called for every vehicle whose headlights the game draws. While the
// lighting is active it only records the vehicle: the flat white patch it
// would draw is replaced by the real light.
constexpr uintptr_t REFLECTION=0x6E1720;
const BYTE reflectionCode[5]={0xF6,0x44,0x24,0x08,0x01};
struct Report {BYTE* car;bool left,right;};
Report reports[64];int reportCount=0;
bool reflectionHooked=false;
void __fastcall onReflection(BYTE* car,int,void*,DWORD flags,DWORD left,DWORD right){
    if(reportCount<64)reports[reportCount++]={car,!(flags&1)||(left&255)!=0,!(flags&1)||(right&255)!=0};
}
bool hookReflection(bool on){
    if(on==reflectionHooked)return true;
    BYTE* site=(BYTE*)REFLECTION;
    BYTE code[5];
    if(on){
        if(memcmp(site,reflectionCode,5))return false;
        code[0]=0xE9;DWORD rel=DWORD(uintptr_t(onReflection)-uintptr_t(site+5));memcpy(code+1,&rel,4);
    }else memcpy(code,reflectionCode,5);
    DWORD old;
    if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
    memcpy(site,code,5);VirtualProtect(site,5,old,&old);
    FlushInstructionCache(GetCurrentProcess(),site,5);
    reflectionHooked=on;reportCount=0;return true;
}

// ---- Direct3D resources ---------------------------------------------------
constexpr D3DFORMAT INTZ=(D3DFORMAT)MAKEFOURCC('I','N','T','Z');
IDirect3DDevice9* device=nullptr;
IDirect3DSurface9* mainDepth=nullptr; // the game's own depth surface, no reference held
IDirect3DTexture9 *depthTex=nullptr,*colorTex=nullptr,*gainTex=nullptr;
IDirect3DSurface9 *depthSurf=nullptr,*colorSurf=nullptr,*gainSurf=nullptr;
IDirect3DVertexShader9 *screenVS=nullptr,*shaftVS=nullptr;
IDirect3DPixelShader9 *litPS=nullptr,*composePS=nullptr,*shaftPS=nullptr;
IDirect3DStateBlock9* saved=nullptr;
UINT width=0,height=0;D3DFORMAT colorFormat=D3DFMT_UNKNOWN;
float gainScale=1;

using SetDepth=HRESULT(__stdcall*)(IDirect3DDevice9*,IDirect3DSurface9*);
using Present=HRESULT(__stdcall*)(IDirect3DDevice9*,const RECT*,const RECT*,HWND,const RGNDATA*);
SetDepth realSetDepth=nullptr;Present realPresent=nullptr;
// A fault inside the SetDepthStencilSurface chain (other mods hook it too) turns the light off
// instead of closing the game.
bool depthFault=false;
bool setDepth(IDirect3DDevice9* d,IDirect3DSurface9* s){
    if(depthFault||!realSetDepth)return false;
    __try{return SUCCEEDED(realSetDepth(d,s));}
    __except(EXCEPTION_EXECUTE_HANDLER){depthFault=true;return false;}
}
HRESULT __stdcall hookSetDepth(IDirect3DDevice9* d,IDirect3DSurface9* s){
    if(s&&s==mainDepth&&depthSurf&&d==device){s=depthSurf;depthSwaps++;}
    return realSetDepth(d,s);
}
// Binds the INTZ texture between frames, so the next frame clears and fills it.
void bindDepth(IDirect3DDevice9* d){
    if(!depthSurf||!mainDepth||d!=device)return;
    IDirect3DSurface9* now=nullptr;
    if(FAILED(d->GetDepthStencilSurface(&now))||!now)return;
    if(now==mainDepth)setDepth(d,depthSurf);
    now->Release();
}
HRESULT __stdcall hookPresent(IDirect3DDevice9* d,const RECT* a,const RECT* b,HWND w,const RGNDATA* r){
    presentCalls++;
    if(cfg.on)bindDepth(d);
    return realPresent(d,a,b,w,r);
}
template<class T> void release(T*& p){if(p)p->Release();p=nullptr;}
void unbindDepth(){
    if(!device||!depthSurf||!realSetDepth||!mainDepth)return;
    IDirect3DSurface9* now=nullptr;
    if(SUCCEEDED(device->GetDepthStencilSurface(&now))&&now){
        if(now==depthSurf)setDepth(device,mainDepth);
        now->Release();
    }
}
// Default-pool resources go before a device Reset. The managed shaders stay.
void lost(){
    unbindDepth();
    release(depthSurf);release(depthTex);release(colorSurf);release(colorTex);
    release(gainSurf);release(gainTex);release(saved);
    mainDepth=nullptr;width=height=0;
    if(depthState==DepthReady||depthState==DepthFailed)depthState=DepthIdle;
}
void releaseAll(){
    lost();
    release(screenVS);release(shaftVS);release(litPS);release(composePS);release(shaftPS);
}
bool patchSlot(void** table,int index,void* hook,void** previous){
    if(table[index]==hook)return true;
    DWORD old;
    if(!VirtualProtect(&table[index],4,PAGE_READWRITE,&old))return false;
    *previous=table[index];table[index]=hook;
    VirtualProtect(&table[index],4,old,&old);return true;
}
bool attach(IDirect3DDevice9* d){
    if(d==device)return realSetDepth&&realPresent;
    releaseAll();device=d;depthState=DepthIdle;
    void** table=*(void***)d;
    // IDirect3DDevice9: Present 17, SetDepthStencilSurface 39.
    if(!realSetDepth&&!patchSlot(table,39,(void*)hookSetDepth,(void**)&realSetDepth))return false;
    if(!realPresent&&!patchSlot(table,17,(void*)hookPresent,(void**)&realPresent))return false;
    if(FAILED(d->CreateVertexShader((const DWORD*)lightScreenVS,&screenVS))||
       FAILED(d->CreateVertexShader((const DWORD*)lightShaftVS,&shaftVS))||
       FAILED(d->CreatePixelShader((const DWORD*)lightLitPS,&litPS))||
       FAILED(d->CreatePixelShader((const DWORD*)lightComposePS,&composePS))||
       FAILED(d->CreatePixelShader((const DWORD*)lightShaftPS,&shaftPS))){depthState=DepthFailed;return false;}
    return true;
}
bool supported(IDirect3DDevice9* d,DWORD usage,D3DFORMAT format){
    IDirect3D9* api=nullptr;D3DDEVICE_CREATION_PARAMETERS cp{};D3DDISPLAYMODE mode{};
    if(FAILED(d->GetDirect3D(&api))||!api)return false;
    bool ok=SUCCEEDED(d->GetCreationParameters(&cp))&&SUCCEEDED(api->GetAdapterDisplayMode(cp.AdapterOrdinal,&mode))&&
        SUCCEEDED(api->CheckDeviceFormat(cp.AdapterOrdinal,cp.DeviceType,mode.Format,usage,D3DRTYPE_TEXTURE,format));
    api->Release();return ok;
}
// True when this frame's depth is in the INTZ texture and can be read.
int playFrames=0; // night frames in play; the depth is set up after 3 s, not on the loading screen
bool prepare(IDirect3DDevice9* d,IDirect3DSurface9* target){
    if(depthFault){depthState=DepthFailed;return false;}
    if(playFrames<180){sprintf_s(why,"starting (%d)",playFrames);return false;}
    if(!attach(d))return false;
    if(depthState==DepthNoIntz||depthState==DepthMultisample||depthState==DepthFailed||depthState==DepthStolen)return false;
    D3DSURFACE_DESC rt{};target->GetDesc(&rt);
    IDirect3DSurface9* now=nullptr;
    if(FAILED(d->GetDepthStencilSurface(&now))||!now){strcpy_s(why,"no depth buffer bound");return false;}
    bool ready=now==depthSurf&&depthSurf;
    if(!ready){
        D3DSURFACE_DESC z{};now->GetDesc(&z);
        sprintf_s(why,"frame %ux%u, depth %ux%u fmt %X, present %d, binds %d",rt.Width,rt.Height,z.Width,z.Height,unsigned(z.Format),presentCalls,selfBinds);
        if(z.Width>=rt.Width&&z.Height>=rt.Height){
            if(z.MultiSampleType!=D3DMULTISAMPLE_NONE||rt.MultiSampleType!=D3DMULTISAMPLE_NONE)depthState=DepthMultisample;
            else if(!supported(d,D3DUSAGE_DEPTHSTENCIL,INTZ))depthState=DepthNoIntz;
            else{
                if(depthSurf&&(width!=z.Width||height!=z.Height)){unbindDepth();release(depthSurf);release(depthTex);release(colorSurf);release(colorTex);release(gainSurf);release(gainTex);}
                if(!depthTex){
                    if(FAILED(d->CreateTexture(z.Width,z.Height,1,D3DUSAGE_DEPTHSTENCIL,INTZ,D3DPOOL_DEFAULT,&depthTex,nullptr))||
                       FAILED(depthTex->GetSurfaceLevel(0,&depthSurf))){release(depthTex);depthState=DepthFailed;}
                }
                mainDepth=now;width=z.Width;height=z.Height;
                // Present binds it between frames; if the game keeps its own depth after many
                // frames, another mod puts it back.
                if(depthSurf&&++selfBinds>600)depthState=DepthStolen;
            }
        }
    }
    now->Release();
    if(!ready||depthState==DepthFailed||depthState==DepthStolen)return false;
    rtW=rt.Width;rtH=rt.Height;
    if(!colorTex||colorFormat!=rt.Format){
        release(colorSurf);release(colorTex);colorFormat=rt.Format;
        if(FAILED(d->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,rt.Format,D3DPOOL_DEFAULT,&colorTex,nullptr))||
           FAILED(colorTex->GetSurfaceLevel(0,&colorSurf))){release(colorTex);return false;}
    }
    if(!gainTex){
        bool half=supported(d,D3DUSAGE_RENDERTARGET|D3DUSAGE_QUERY_POSTPIXELSHADER_BLENDING,D3DFMT_A16B16G16R16F);
        gainScale=half?1.f:.125f;
        if(FAILED(d->CreateTexture(width,height,1,D3DUSAGE_RENDERTARGET,half?D3DFMT_A16B16G16R16F:D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&gainTex,nullptr))||
           FAILED(gainTex->GetSurfaceLevel(0,&gainSurf))){release(gainTex);return false;}
    }
    if(!saved&&FAILED(d->CreateStateBlock(D3DSBT_ALL,&saved)))return false;
    depthState=DepthReady;return true;
}

// ---- lights ------------------------------------------------------------------
// kind: 0 low beam, 1 high beam, 2 lamp shining down, 3 small lamp
// twin: half the distance between the two headlights of one car, independent visibility in a single draw.
struct Light {Vec p,dir,right,up,color;float range,intensity,cosOuter,kind;bool shadow,shaft;float dist,twin;float shaftFade=1,shadowFade=1;};
Vec cross(Vec a,Vec b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float dot(Vec a,Vec b){return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec unit(Vec a){float l=sqrtf(dot(a,a));return l>1e-6f?a*(1/l):Vec{0,0,1};}

// Lamps from the 2DFX lights of streamed buildings and objects, rescanned in the background of play.
struct Lamp {Vec p,color;float range,intensity;bool high;double firstSeen=0;};
constexpr float lampScan=900.f,lampReach=360.f;
struct LocalLamp {Vec p,color;float range,intensity;bool high;};
vector<Lamp> lamps;
unordered_map<int,vector<LocalLamp>> modelLamps;
BYTE modelState[20000]; // 0 unknown, 1 none, 2 has lamps
using Get2dEffect=BYTE*(__thiscall*)(BYTE*,int);
BYTE* effectAt(BYTE* info,int i){
    __try{return reinterpret_cast<Get2dEffect>(0x4C4C70)(info,i);}
    __except(EXCEPTION_EXECUTE_HANDLER){return nullptr;}
}
bool readEffect(BYTE* fx,BYTE out[0x24]){
    __try{memcpy(out,fx,0x24);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// C2dEffect: pos +0, type +0xC (0 light), RwRGBA +0x10, corona far clip +0x14,
// point light range +0x18, corona size +0x1C.
// Loaded model and its 2DFX count (+0xD), -1 when not loaded or unreadable.
int effectCount(BYTE* info){
    __try{return *(void**)(info+0x1C)?info[0xD]:-1;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
// Lamp parameters from a 2DFX light: colour, range, corona size, height above the model origin.
bool makeLamp(Vec p,int r,int g,int b,float range,float size,float height,LocalLamp& l){
    Vec c{r/255.f,g/255.f,b/255.f};
    float m=max(c.x,max(c.y,c.z));if(m<.05f)return false;
    c=c*(1/m);c=c*.72f+Vec{1,.84f,.62f}*.28f;
    bool high=height>=2.6f;
    l={p,c,0,0,high};
    l.range=high?clamp(range>0?range*1.15f:size*6,9.f,24.f):clamp(range>0?range*.6f:size*4,4.f,10.f);
    l.intensity=(high?13.f:5.f)*clamp(.55f+.25f*size+.02f*range,.6f,1.3f);
    return true;
}
// Map lamps baked from the IPL files by tools/lights.cjs.
const float bakedLamps[][9]={
#include "../assets/RodinaSnow.lamps.inc"
};
bool poleFill(int id,Vec p,float size){
    return id==1290 && hypotf(p.x,p.y)<.5f && size==0;
}
void learnModel(int id,BYTE* info){
    int n=effectCount(info); // geometry effects count only while the model is loaded
    if(n<0)return;
    if(!n){modelState[id]=1;return;}
    vector<LocalLamp> found;
    for(int i=0;i<n&&i<32;i++){
        BYTE* fx=effectAt(info,i);BYTE e[0x24];
        if(!fx||!readEffect(fx,e)||e[0xC]!=0)continue;
        Vec p;memcpy(&p,e,12);float range,size;memcpy(&range,e+0x18,4);memcpy(&size,e+0x1C,4);
        if(!isfinite(p.x)||!isfinite(p.y)||!isfinite(p.z)||abs(p.x)>60||abs(p.y)>60||p.z<.5f||p.z>40)continue;
        if(poleFill(id,p,size)||!(range>=3||size>=.75f))continue;
        LocalLamp l;
        if(!makeLamp(p,e[0x10],e[0x11],e[0x12],range,size,p.z,l))continue;
        bool twin=false;
        for(auto& o:found)if(hypotf(hypotf(o.p.x-p.x,o.p.y-p.y),o.p.z-p.z)<1.3f){twin=true;if(l.range>o.range)o=l;break;}
        if(!twin)found.push_back(l);
    }
    modelState[id]=found.empty()?1:2;
    if(!found.empty())modelLamps[id]=move(found);
}
// One streamed entity of the building or object pool, copied under SEH: on this
// client some pool slots hold matrix pointers into freed memory.
struct Entity {int model;bool hasMatrix;Matrix m;Vec at;float heading;};
int badEntities=0;
bool readEntity(BYTE* e,Entity& out){
    __try{
        // Area code +0x2F: 0 outside, 13 seen in every area (server objects use it).
        if(!*(void**)(e+0x18)||!(e[0x1C]&128)||(e[0x2F]&&e[0x2F]!=13))return false;
        out.model=*(unsigned short*)(e+0x22);
        Matrix* m=*(Matrix**)(e+0x14);
        out.hasMatrix=m!=nullptr;
        if(m){out.m=*m;out.at=out.m.p;out.heading=0;}
        else{out.at=*(Vec*)(e+4);out.heading=*(float*)(e+0x10);}
        return isfinite(out.at.x)&&isfinite(out.at.y)&&isfinite(out.at.z);
    }__except(EXCEPTION_EXECUTE_HANDLER){badEntities++;return false;}
}
struct PoolView {BYTE* data;BYTE* flags;int size;};
bool readPool(uintptr_t address,PoolView& out){
    __try{
        BYTE* pool=*(BYTE**)address;
        if(!pool)return false;
        out={*(BYTE**)pool,*(BYTE**)(pool+4),*(int*)(pool+8)};
        return out.data&&out.flags&&out.size>0&&out.size<=200000;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool freeSlot(const PoolView& p,int i){
    __try{return (p.flags[i]&128)!=0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return true;}
}
// Map lamps: baked from the IPL files listed in gta.dat, plus the streamed buildings
// (other map parts load their IPL another way). Server objects: the object pool, whose
// slot size on this client is found by objectStride().
void scanLamps(Vec eye){
    unordered_map<long long,int> seen;
    auto keyOf=[](Vec p){return (long long(floorf(p.x*1.5f))&0xFFFFF)|((long long(floorf(p.y*1.5f))&0xFFFFF)<<20)|((long long(floorf(p.z*1.5f))&0xFFFFF)<<40);};
    // Keep arrival times across scans, including offscreen lamps.
    unordered_map<long long,double> previous;
    for(const auto& l:lamps)previous.emplace(keyOf(l.p),l.firstSeen);
    lamps.clear();
    const double now=clockMs();
    auto arrival=[&](long long key){
        auto it=previous.find(key);return it==previous.end()?now:it->second;
    };
    for(auto& b:bakedLamps){
        Vec p{b[0],b[1],b[2]};float dx=p.x-eye.x,dy=p.y-eye.y;
        if(dx*dx+dy*dy>lampScan*lampScan||abs(p.z-eye.z)>80)continue;
        LocalLamp l;
        if(!makeLamp(p,int(b[3]),int(b[4]),int(b[5]),b[6],b[7],b[8],l))continue;
        auto key=keyOf(p);
        if(seen.count(key))continue;
        seen[key]=1;lamps.push_back({p,l.color,l.range,l.intensity,l.high,arrival(key)});
    }
    const pair<uintptr_t,int> pools[2]={{0xB74498,0x38},{0xB7449C,objectStride()}};
    for(auto [address,stride]:pools){
        PoolView pool;
        if(!stride||!readPool(address,pool))continue;
        for(int i=0;i<pool.size;i++){
            if(freeSlot(pool,i))continue;
            Entity e;
            if(!readEntity(pool.data+size_t(i)*stride,e))continue;
            float dx=e.at.x-eye.x,dy=e.at.y-eye.y;
            if(dx*dx+dy*dy>lampScan*lampScan||abs(e.at.z-eye.z)>80)continue;
            int id=e.model;
            if(id<=0||id>=20000||modelState[id]==1)continue;
            BYTE* info=global<BYTE*>(0xA9B0C8+4*id);
            if(!info)continue;
            if(!modelState[id])learnModel(id,info);
            if(modelState[id]!=2)continue;
            if(e.hasMatrix&&e.m.u.z<.8f)continue; // knocked-down post
            float cs=cosf(e.heading),sn=sinf(e.heading);
            for(auto& l:modelLamps[id]){
                Vec p=e.hasMatrix?e.m.at(l.p.x,l.p.y,l.p.z):Vec{e.at.x+l.p.x*cs-l.p.y*sn,e.at.y+l.p.x*sn+l.p.y*cs,e.at.z+l.p.z};
                if(!isfinite(p.x)||!isfinite(p.y)||!isfinite(p.z))continue;
                long long key=keyOf(p);
                if(seen.count(key))continue;
                seen[key]=1;
                lamps.push_back({p,l.color,l.range,l.intensity,l.high,arrival(key)});
                if(lamps.size()>=4096)return;
            }
        }
    }
}

// Headlight mounting points: the light_front dummy of the vehicle structure.
bool headlampsRaw(BYTE* car,Vec& local){
    int id=field<unsigned short>(car,0x22);
    if(id<=0||id>=20000)return false;
    BYTE* info=global<BYTE*>(0xA9B0C8+4*id);
    if(!info)return false;
    BYTE* structure=field<BYTE*>(info,0x5C);
    if(structure){
        local=field<Vec>(structure,0);
        if(isfinite(local.x)&&isfinite(local.y)&&isfinite(local.z)&&abs(local.x)<1.6f&&local.y>.2f&&local.y<9&&abs(local.z)<2.5f)return true;
    }
    float* box=field<float*>(info,0x14);
    if(!box)return false;
    float w=box[3]-box[0],len=box[4]-box[1];
    if(!(w>.3f&&w<6&&len>.5f&&len<20))return false;
    local={w*.32f,box[4]-.3f,box[2]+(box[5]-box[2])*.38f};
    return true;
}
bool headlamps(BYTE* car,Vec& local){
    __try{return headlampsRaw(car,local);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool lightsOn(BYTE* car){return (field<BYTE>(car,0x428)&64)!=0;}

// ---- frame ---------------------------------------------------------------------
float smooth(float a,float b,float x){float t=clamp((x-a)/(b-a),0.f,1.f);return t*t*(3-2*t);}
float nightAmount(){
    float h=global<BYTE>(0xB70153)+global<BYTE>(0xB70152)/60.f;
    return max(smooth(19.4f,21.f,h),1-smooth(5.f,6.6f,h));
}
float weatherFog(){
    if(!winter::enabled)return 1;
    auto& c=winter::climate;
    return c=="blizzard"?2.4f:c=="heavy"?1.8f:c=="light"?1.2f:c=="calm"?1.f:1.45f;
}
bool focused(){
    DWORD pid=0;HWND w=GetForegroundWindow();
    return w&&GetWindowThreadProcessId(w,&pid)&&pid==GetCurrentProcessId();
}
D3DMATRIX view{},proj{};
Vec toView(Vec p){return {p.x*view._11+p.y*view._21+p.z*view._31+view._41,p.x*view._12+p.y*view._22+p.z*view._32+view._42,p.x*view._13+p.y*view._23+p.z*view._33+view._43};}
Vec dirView(Vec p){return {p.x*view._11+p.y*view._21+p.z*view._31,p.x*view._12+p.y*view._22+p.z*view._32,p.x*view._13+p.y*view._23+p.z*view._33};}
// Screen rectangle of a world box, false when it is off screen.
bool scissor(Vec lo,Vec hi,RECT& out,UINT w=0,UINT h=0){
    float x0=1e9f,y0=1e9f,x1=-1e9f,y1=-1e9f;
    for(int i=0;i<8;i++){
        Vec q=toView({i&1?hi.x:lo.x,i&2?hi.y:lo.y,i&4?hi.z:lo.z});
        float w=q.z*proj._34;
        if(w<.05f){x0=y0=-1;x1=y1=1;break;}
        float nx=(q.x*proj._11+q.z*proj._31)/w,ny=(q.y*proj._22+q.z*proj._32)/w;
        x0=min(x0,nx);x1=max(x1,nx);y0=min(y0,ny);y1=max(y1,ny);
    }
    if(x1<-1||x0>1||y1<-1||y0>1)return false;
    if(!w)return true;
    out.left=LONG(max(0.f,(x0*.5f+.5f)*w-1));out.right=LONG(min(float(w),(x1*.5f+.5f)*w+2));
    out.top=LONG(max(0.f,(.5f-y1*.5f)*h-1));out.bottom=LONG(min(float(h),(.5f-y0*.5f)*h+2));
    return out.right>out.left&&out.bottom>out.top;
}
vector<Light> list;
BYTE* ownCar=nullptr;
// The car the player last drove keeps the look of the own car (shadows, shaft, range)
// after the player gets out; it is only compared with cars the game reports.
BYTE* lastCar=nullptr;
void addCar(BYTE* car,bool leftOn,bool rightOn,Vec eye){
    auto m=winter::matrix(car);
    if(!m)return;
    for(auto& l:list)if(l.kind<2&&(l.p-m->p).length()<.01f)return;
    Vec local;
    if(!headlamps(car,local))return;
    bool own=car==ownCar||car==lastCar;
    float d=hypotf((m->p-eye).length(),m->p.z-eye.z);
    if(!own&&d>110)return;
    // GTA matrices: right x forward = up.
    Vec dir=unit(m->f),right=unit(cross(dir,m->u)),up=unit(cross(right,dir));
    bool single=abs(local.x)<.12f;
    if(!leftOn&&!rightOn)return;
    Light l{};
    float x=single||(leftOn&&rightOn)?0:leftOn?-abs(local.x):abs(local.x);
    l.p=m->at(x,local.y,local.z);
    l.twin=!single&&leftOn&&rightOn?abs(local.x):0;
    l.dir=dir;l.right=right;l.up=up;l.color={1,.97f,.9f};
    l.kind=own&&cfg.high?1.f:0.f;
    l.range=l.kind>0?110.f:own?62.f:48.f;
    l.intensity=(own?6.f:5.f)/(single?.8f:1.f);
    l.shadow=own&&cfg.shadows;l.shaft=own;l.dist=own?-1:d;
    list.push_back(l);
}
// Lit volume of a light as a world box: lamps shine down, beams anywhere in range.
void bounds(const Light& l,Vec& lo,Vec& hi){
    float r=l.range;
    lo=l.p-Vec{r,r,r};hi=l.p+Vec{r,r,l.kind==2?.6f:r};
}
float settled=0;
float lampFade(float distance,double ageMs,bool high){
    return smooth(0,650,float(ageMs))*(1-smooth(high?205.f:65.f,high?lampReach:115.f,distance));
}
// Rank and fade distant lamps in camera space, preserving near-field distances.
float lampScore(Vec delta,float d,float speed){
    if(d<=130)return d;
    float ahead=smooth(.65f,.96f,dirView(delta).z*proj._34/d);
    float reach=lampReach+ahead*(240.f+180.f*clamp(speed/45.f,0.f,1.f));
    return 130+(d-130)*(lampReach-130)/(reach-130);
}
void gather(Vec eye,BYTE* player,float speed=0){
    list.clear();
    ownCar=player?reinterpret_cast<BYTE*(__cdecl*)(int,bool)>(0x56E0D0)(-1,false):nullptr;
    if(cfg.cars){
        if(ownCar&&lightsOn(ownCar)){
            bool l=true,r=true;
            for(int i=0;i<reportCount;i++)if(reports[i].car==ownCar){l=reports[i].left;r=reports[i].right;}
            addCar(ownCar,l,r,eye);
        }
        if(ownCar)lastCar=ownCar;
        vector<pair<float,int>> order;
        for(int i=0;i<reportCount;i++)if(reports[i].car!=ownCar&&winter::matrix(reports[i].car))
            order.push_back({(winter::matrix(reports[i].car)->p-eye).length(),i});
        sort(order.begin(),order.end());
        for(size_t k=0;k<order.size()&&k<6;k++){auto& r=reports[order[k].second];addCar(r.car,r.left,r.right,eye);}
    }
    reportCount=0;
    shownCars=int(list.size());
    if(!cfg.lamps)return;
    if(ownCar)speed=field<Vec>(ownCar,0x44).length()*50;
    vector<pair<float,int>> order;
    for(int i=0;i<int(lamps.size());i++){
        auto& l=lamps[i];
        RECT r;Light probe{};probe.p=l.p;probe.range=l.range;probe.kind=l.high?2.f:3.f;
        float d=hypotf((l.p-eye).length(),l.p.z-eye.z);
        Vec lo,hi;bounds(probe,lo,hi);
        if(l.high)d=lampScore(l.p-eye,d,speed);
        if(d>=(l.high?lampReach:115.f)||!scissor(lo,hi,r))continue;
        order.push_back({l.high?d:d*1.85f,i});
    }
    constexpr size_t limit=96;
    constexpr int shaftLimit=48;
    size_t n=min(order.size(),limit);
    partial_sort(order.begin(),order.begin()+min(n+1,order.size()),order.end());
    // Feather at the local budget boundary as well as the draw distance.
    float edge=order.size()>n?order[n].first:1e5f;
    float shaftEdge=lampReach,shadowEdge=32.f;
    int tall=0;
    for(size_t k=0;k<n;k++)if(lamps[order[k].second].high){
        if(++tall==3)shadowEdge=min(shadowEdge,order[k].first);
        if(tall==shaftLimit+1){shaftEdge=min(shaftEdge,order[k].first);break;}
    }
    const double now=clockMs();
    int shadows=0,shafts=0;
    for(size_t k=0;k<n;k++){
        auto& s=lamps[order[k].second];
        Light l{};l.p=s.p;l.color=s.color;l.range=s.range;l.intensity=s.intensity;
        l.kind=s.high?2.f:3.f;l.dir={0,0,-1};l.right={1,0,0};l.up={0,1,0};l.cosOuter=.42f;l.dist=hypotf((s.p-eye).length(),s.p.z-eye.z);
        float fade=lampFade(s.high?order[k].first:l.dist,now-s.firstSeen,s.high)*(1-smooth(.82f*edge,edge,order[k].first));
        if(fade<.001f)continue;
        l.intensity*=fade;
        // Use the same camera-weighted distance for selection and fading.
        l.shaftFade=1-smooth(.68f*shaftEdge,shaftEdge,order[k].first);
        l.shadowFade=1-smooth(.80f*shadowEdge,shadowEdge,l.dist);
        l.shadow=cfg.shadows&&s.high&&shadows<2&&l.shadowFade>0;shadows+=l.shadow;
        l.shaft=s.high&&shafts<shaftLimit&&l.shaftFade>0;shafts+=l.shaft;
        list.push_back(l);
    }
    shownLamps=int(list.size())-shownCars;
}
struct V3 {float x,y,z;};
void quad(IDirect3DDevice9* d){
    V3 q[4]={{-1,-1,0},{1,-1,0},{-1,1,0},{1,1,0}};
    d->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,q,sizeof(V3));
}
void constants(IDirect3DDevice9* d,float a,float b,float c,float e){
    float k[24]={float(rtW),float(rtH),1.f/rtW,1.f/rtH,proj._11,proj._22,proj._31,proj._32,proj._33,proj._43,proj._34,0,a,b,c,e,16,1.3f,.05f,1,float(rtW)/width,float(rtH)/height,1,1};
    d->SetPixelShaderConstantF(0,k,6);d->SetVertexShaderConstantF(0,k,6);
}
void put(float* k,Vec v,float w){k[0]=v.x;k[1]=v.y;k[2]=v.z;k[3]=w;}
// Far faces of a pyramid around the light cone: every view ray through the
// cone crosses one of them once, the pixel shader finds the segment itself.
int shaftBox(Vec o,Vec dir,Vec right,Vec up,float len,float r,V3* out){
    Vec c[5]={o};
    for(int i=0;i<4;i++)c[i+1]=o+dir*len+right*(i==0||i==3?-r:r)+up*(i<2?-r:r);
    static const int faces[6][3]={{0,1,2},{0,2,3},{0,3,4},{0,4,1},{1,3,2},{1,4,3}};
    Vec center=o+dir*(len*.75f);
    int n=0;
    for(auto& f:faces){
        Vec mid=(c[f[0]]+c[f[1]]+c[f[2]])*(1.f/3),normal=cross(c[f[1]]-c[f[0]],c[f[2]]-c[f[0]]);
        if(dot(normal,mid-center)<0)normal=normal*-1.f;
        if(dot(normal,mid)<=0)continue;
        for(int i:f)out[n++]={c[i].x,c[i].y,c[i].z};
    }
    return n/3;
}
// Read the published deformation grid only, never the worker's live mesh.
void snowBarrier(const Light& l,float* out){
    for(int i=0;i<4;i++){
        out[i]=-100;
        if(!depthReady||amount<=0||l.kind>=2)continue;
        Vec p=l.p+l.dir*(.5f*(1<<i));
        float height=0;
        for(int side:{-1,1}){
            Vec q=p+l.right*(l.twin*side);
            int x=int(roundf((q.x-sampleX*step)*5))+PRESSURE_SIZE/2;
            int y=int(roundf((q.y-sampleY*step)*5))+PRESSURE_SIZE/2;
            if(x<0||y<0||x>=PRESSURE_SIZE||y>=PRESSURE_SIZE){height=-200;break;}
            auto cell=published[y*PRESSURE_SIZE+x];
            if(cell.depth<.03f||abs(cell.floor-l.p.z)>3){height=-200;break;}
            height+=cell.floor+.052f+cell.depth-l.p.z;
        }
        out[i]=height*.5f;
    }
}
void cacheFlakeLights(){
    flakeCount=0;
    if(rate<=0||!cfg.on||nightNow<=0)return;
    int cars=0;
    for(const auto& l:list){
        if(l.kind>2||l.dist>32)continue;
        if(l.kind<2&&cars++>=2)continue;
        float power=nightNow*cfg.power*(l.kind==2?1.6f*sat(l.intensity/10.f):1.35f);
        flakeLights[flakeCount++]={l.p.x,l.p.y,l.p.z,l.dir.x,l.dir.y,l.dir.z,power,l.kind==2};
        if(flakeCount==4)break;
    }
}
void draw(IDirect3DDevice9* d){
    IDirect3DSurface9* target=nullptr;
    if(FAILED(d->GetRenderTarget(0,&target))||!target)return;
    if(!prepare(d,target)){target->Release();return;}
    if(FAILED(saved->Capture())){target->Release();return;}
    float night=nightNow*cfg.power;
    RECT frameRect{0,0,LONG(rtW),LONG(rtH)};
    d->StretchRect(target,nullptr,colorSurf,&frameRect,D3DTEXF_NONE);
    setDepth(d,mainDepth);
    d->SetRenderTarget(0,gainSurf);
    D3DVIEWPORT9 vp{0,0,rtW,rtH,0,1};d->SetViewport(&vp);
    d->Clear(0,nullptr,D3DCLEAR_TARGET,0,1,0);
    d->SetVertexShader(screenVS);d->SetPixelShader(litPS);d->SetFVF(D3DFVF_XYZ);
    for(auto s:{D3DRS_ZENABLE,D3DRS_ZWRITEENABLE,D3DRS_ALPHATESTENABLE,D3DRS_FOGENABLE,D3DRS_STENCILENABLE,D3DRS_SRGBWRITEENABLE})d->SetRenderState(s,FALSE);
    d->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);d->SetRenderState(D3DRS_COLORWRITEENABLE,15);
    d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);d->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
    d->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_ONE);d->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_ONE);
    d->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,FALSE);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE,TRUE);
    IDirect3DBaseTexture9* textures[3]={depthTex,colorTex,gainTex};
    for(DWORD s=0;s<3;s++){
        d->SetTexture(s,nullptr);
        d->SetSamplerState(s,D3DSAMP_MINFILTER,D3DTEXF_POINT);d->SetSamplerState(s,D3DSAMP_MAGFILTER,D3DTEXF_POINT);
        d->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE);d->SetSamplerState(s,D3DSAMP_SRGBTEXTURE,0);
        d->SetSamplerState(s,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);d->SetSamplerState(s,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
    }
    d->SetTexture(0,depthTex);
    constants(d,night,gainScale,1/gainScale,.03f);
    float upWorld[4];put(upWorld,unit(dirView({0,0,1})),0);
    d->SetPixelShaderConstantF(6,upWorld,1);
    int lit=0,shadows=0;
    for(auto& l:list){
        Vec p=toView(l.p),lo,hi;RECT r;bounds(l,lo,hi);
        if(!scissor(lo,hi,r,rtW,rtH))continue;
        float k[24]={};
        put(k,p,l.range);put(k+4,unit(dirView(l.dir)),l.kind);put(k+8,unit(dirView(l.right)),l.shadow?1.f:0.f);
        put(k+12,unit(dirView(l.up)),l.cosOuter);put(k+16,l.color,l.intensity);k[20]=l.twin;k[21]=l.shadowFade;
        d->SetPixelShaderConstantF(8,k,6);
        float barrier[4];snowBarrier(l,barrier);
        d->SetPixelShaderConstantF(14,barrier,1);
        float tune[4]={l.twin>0?18.f:l.kind<2?32.f:20.f,l.kind<2?22.f:12.f,l.kind<2?12.f:0.f,.06f/max(.05f,night)};
        d->SetPixelShaderConstantF(4,tune,1);
        d->SetScissorRect(&r);quad(d);lit++;shadows+=l.shadow;
    }
    // Multiply the copied frame by the accumulated gain.
    d->SetRenderTarget(0,target);
    d->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);d->SetRenderState(D3DRS_ALPHABLENDENABLE,FALSE);
    d->SetTexture(1,colorTex);d->SetTexture(2,gainTex);
    d->SetSamplerState(2,D3DSAMP_MINFILTER,D3DTEXF_LINEAR);d->SetSamplerState(2,D3DSAMP_MAGFILTER,D3DTEXF_LINEAR);
    d->SetPixelShader(composePS);
    if(lit)quad(d);
    // Shafts: scattered light in the air, added on top.
    int shafts=0;
    float density=.055f*cfg.fog*weatherFog()*nightNow;
    if(cfg.shafts&&density>0){
        d->SetTexture(1,nullptr);d->SetTexture(2,nullptr);
        d->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
        d->SetVertexShader(shaftVS);d->SetPixelShader(shaftPS);
        for(auto& l:list){
            if(!l.shaft)continue;
            bool head=l.kind<2;
            // Enclose the whole lamp cone; cutting it at r=8.5 exposes pyramid edges.
            constexpr float outer=.62f;
            // Model 1290 has 11.34 m between bulb and foot. Leave room for
            // sloping roads and let scene depth terminate the visible shaft.
            float len=head?(l.kind>0?45.f:28.f):clamp(l.range,9.5f,14.5f);
            float r=head?len*.55f:len*sqrtf(1-outer*outer)/outer+.02f;
            Vec o=toView(l.p),dir=unit(dirView(l.dir)),right=unit(dirView(l.right)),up=unit(dirView(l.up));
            float k[20];
            put(k,o,len);put(k+4,dir,head?0:outer);put(k+8,right,l.kind);put(k+12,up,r);
            float fade=head?1.f:l.shaftFade;
            put(k+16,l.color*(head?(l.twin>0?.9f:.55f):1.f)*(l.intensity/12)*fade,density);
            d->SetPixelShaderConstantF(10,k,5);
            V3 tris[18];int n=shaftBox(o,dir,right,up,len,r,tris);
            if(n)d->DrawPrimitiveUP(D3DPT_TRIANGLELIST,n,tris,sizeof(V3));
            shafts++;
        }
    }
    setDepth(d,depthSurf);
    d->SetRenderTarget(0,target);
    saved->Apply();
    target->Release();
    shownShadows=shadows;shownShafts=shafts;
}
unsigned frames=0;bool keyDown=false;Vec lastEye{};
void frame(){
    double t0=clockMs();
    auto d=global<IDirect3DDevice9*>(0xC97C28);
    BYTE* player=reinterpret_cast<BYTE*(__cdecl*)(int)>(0x56E210)(-1);
    nightNow=nightAmount();
    bool active=cfg.on&&d&&player&&winter::matrix(player)&&!global<int>(0xB72914)&&nightNow>0;
    if(!cfg.on&&device&&depthSurf)unbindDepth();
    if(!hookReflection(active&&cfg.cars&&depthState==DepthReady))reflectionHooked=false;
    if(!active){
        flakeCount=0;
        shownCars=shownLamps=shownShadows=shownShafts=0;reportCount=0;
        if(depthState==DepthIdle)strcpy_s(why,!d?"no device":!player?"no player":nightNow<=0?"daytime":global<int>(0xB72914)?"interior":"waiting for frame");
        return;
    }
    if(global<BYTE>(0xB7CB48)||global<BYTE>(0xB7CB49))return;
    playFrames++;
    if(FAILED(d->GetTransform(D3DTS_VIEW,&view))||FAILED(d->GetTransform(D3DTS_PROJECTION,&proj))||
       fabsf(proj._34)<.5f||fabsf(proj._44)>.01f){
        if(depthState==DepthIdle)sprintf_s(why,"no camera transform (proj34 %.2f proj44 %.2f)",proj._34,proj._44);
        return;
    }
    Vec eye{};float c[3]{};
    for(int i=0;i<3;i++)for(int j=0;j<3;j++)c[i]-=view.m[3][j]*view.m[i][j];
    eye={c[0],c[1],c[2]};
    // High beam on the player's car.
    bool down=(GetAsyncKeyState(cfg.key)&0x8000)!=0;
    if(down&&!keyDown&&focused()&&ownCar){cfg.high=!cfg.high;winter::message("High beam %s",cfg.high?"on":"off");}
    keyDown=down;
    if(cfg.lamps&&frames++%10==0){scanLamps(eye);knownLamps=int(lamps.size());}
    gather(eye,player);
    cacheFlakeLights();
    if(!list.empty())draw(d);
    else{
        // Bind the INTZ depth now, so the first light of the night is drawn at once.
        IDirect3DSurface9* t=nullptr;
        if(SUCCEEDED(d->GetRenderTarget(0,&t))&&t){prepare(d,t);t->Release();}
    }
    lastEye=eye;
    float ms=float(clockMs()-t0);frameMs=frameMs*.95f+ms*.05f;
}
const char* depthName();
// ---- /rlight probe: pool layout of this client, written next to the ASI -------------
bool safeCopy(void* dst,const void* src,size_t n){
    __try{memcpy(dst,src,n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void probe(){
    char path[MAX_PATH]{};GetModuleFileNameA(nullptr,path,MAX_PATH);
    if(char* slash=strrchr(path,0x5C))strcpy_s(slash+1,path+MAX_PATH-slash-1,"RodinaSnow-probe.txt");
    FILE* f=nullptr;
    if(fopen_s(&f,path,"w")||!f){winter::message("Cannot write %s",path);return;}
    Vec p=winter::playerPos;
    fprintf(f,"player %.2f %.2f %.2f eye %.2f %.2f %.2f\n",p.x,p.y,p.z,lastEye.x,lastEye.y,lastEye.z);
    float best=1e9f;int near160=0;
    for(auto& b:bakedLamps){float d=hypotf(b[0]-p.x,b[1]-p.y);best=min(best,d);near160+=d<160;}
    fprintf(f,"baked lamps %d, within 160 m %d, nearest %.1f m\n",int(size(bakedLamps)),near160,best);
    fprintf(f,"depth %s, bad slots %d, lamps %d known %d shown\n",depthName(),badEntities,knownLamps,shownLamps);
    struct Spec {const char* name;uintptr_t at;int stride;};
    const Spec pools[]={{"building",0xB74498,0x38},{"object",0xB7449C,0x19C},{"dummy",0xB744A0,0x38},{"vehicle",0xB74494,0xA18},{"ped",0xB74490,0x7C4}};
    for(auto& sp:pools){
        BYTE* pool=nullptr;BYTE* head[5]{};
        if(!safeCopy(&pool,(void*)sp.at,4)||!pool||!safeCopy(head,pool,20)){fprintf(f,"\n%s: no pool\n",sp.name);continue;}
        BYTE* data=head[0];BYTE* flags=head[1];int n=int(uintptr_t(head[2]));
        fprintf(f,"\n%s pool %p: data %p flags %p size %d first free %d locked %d\n",sp.name,pool,data,flags,n,int(uintptr_t(head[3])),int(uintptr_t(head[4])));
        if(n<=0||n>500000)continue;
        vector<BYTE> map(n);
        if(!safeCopy(map.data(),flags,n)){fprintf(f,"  flags unreadable\n");continue;}
        int used=0;for(BYTE b:map)used+=!(b&128);
        fprintf(f,"  used %d\n",used);
        // Entity size guess: share of used slots whose vtable lies in gta_sa.exe.
        for(int stride:{sp.stride,0x38,0x3C,0x40,0x44,0x48,0x17C,0x180,0x184,0x188,0x18C,0x190,0x1A0,0x1A8,0x1B0,0x1C0,0x200}){
            int ok=0,all=0;
            for(int i=0;i<n&&all<400;i++){
                if(map[i]&128)continue;all++;
                DWORD vt=0;if(safeCopy(&vt,data+size_t(i)*stride,4)&&vt>=0x800000&&vt<0x900000)ok++;
            }
            fprintf(f,"  stride 0x%X: vtable in exe %d/%d\n",stride,ok,all);
        }
        int shown=0,goodMatrix=0,badMatrix=0,nullMatrix=0;
        for(int i=0;i<n;i++){
            if(map[i]&128)continue;
            BYTE* e=data+size_t(i)*sp.stride;BYTE raw[0x40];
            if(!safeCopy(raw,e,0x40))continue;
            BYTE* m=*(BYTE**)(raw+0x14);float mat[16];
            bool readable=m&&safeCopy(mat,m,64);
            if(!m)nullMatrix++;else if(readable)goodMatrix++;else badMatrix++;
            if(shown<8&&(shown<4||(m&&!readable))){
                shown++;
                fprintf(f,"  slot %d at %p model %d:",i,e,*(unsigned short*)(raw+0x22));
                for(int k=0;k<0x40;k+=4)fprintf(f," %08X",*(DWORD*)(raw+k));
                MEMORY_BASIC_INFORMATION mi{};
                if(m&&VirtualQuery(m,&mi,sizeof mi))fprintf(f,"\n    +0x14 %p state %lX protect %lX type %lX",m,mi.State,mi.Protect,mi.Type);
                if(readable)fprintf(f," pos %.2f %.2f %.2f up.z %.2f",mat[12],mat[13],mat[14],mat[10]);
                fprintf(f,"\n");
            }
        }
        fprintf(f,"  +0x14 matrix: null %d, readable %d, unreadable %d\n",nullMatrix,goodMatrix,badMatrix);
    }
    // Direct3D: who owns Present and SetDepthStencilSurface, what is bound.
    if(auto d=global<IDirect3DDevice9*>(0xC97C28)){
        void** table=*(void***)d;
        IDirect3DSurface9* now=nullptr;d->GetDepthStencilSurface(&now);
        D3DSURFACE_DESC z{};if(now)now->GetDesc(&z);
        IDirect3DSurface9* rt=nullptr;d->GetRenderTarget(0,&rt);
        D3DSURFACE_DESC r{};if(rt)rt->GetDesc(&r);
        fprintf(f,"\ndevice %p ours %p | Present %s | SetDepth %s | calls present %d swaps %d self binds %d\n",d,device,
            table[17]==(void*)hookPresent?"hooked":"NOT hooked",table[39]==(void*)hookSetDepth?"hooked":"NOT hooked",presentCalls,depthSwaps,selfBinds);
        fprintf(f,"bound depth %p (main %p, intz %p) %ux%u fmt %X ms %d | target %ux%u fmt %X ms %d\n",now,mainDepth,depthSurf,
            z.Width,z.Height,unsigned(z.Format),int(z.MultiSampleType),r.Width,r.Height,unsigned(r.Format),int(r.MultiSampleType));
        if(now)now->Release();if(rt)rt->Release();
    }
    // Buildings and objects within 50 m with 2DFX effects.
    fprintf(f,"\nobject stride 0x%X\nnear entities with effects:\n",objectStride());
    for(auto [address,stride]:{pair<uintptr_t,int>{0xB74498,0x38},{0xB7449C,objectStride()}}){
        PoolView pool;
        if(!stride||!readPool(address,pool))continue;
        int listed=0;
        for(int i=0;i<pool.size&&listed<40;i++){
            if(freeSlot(pool,i))continue;
            BYTE raw[0x30];BYTE* e=pool.data+size_t(i)*stride;
            if(!safeCopy(raw,e,0x30))continue;
            Matrix* mp=*(Matrix**)(raw+0x14);Matrix m;Vec at=*(Vec*)(raw+4);
            if(mp&&safeCopy(&m,mp,sizeof m))at=m.p;
            if(hypotf(at.x-p.x,at.y-p.y)>50)continue;
            int id=*(unsigned short*)(raw+0x22);
            if(id<=0||id>=20000)continue;
            BYTE* info=global<BYTE*>(0xA9B0C8+4*id);
            if(!info)continue;
            BYTE head[0x20];if(!safeCopy(head,info,0x20))continue;
            if(!head[0xD])continue;
            listed++;
            fprintf(f,"  %s %d at %.1f %.1f %.1f rw %p flags %02X area %d | info rw %p effects %d state %d:",address==0xB74498?"building":"object",
                id,at.x,at.y,at.z,*(void**)(raw+0x18),raw[0x1C],raw[0x2F],*(void**)(head+0x1C),head[0xD],modelState[id]);
            for(int k=0;k<head[0xD]&&k<8;k++){
                BYTE* fx=effectAt(info,k);BYTE ev[0x24];
                if(!fx||!readEffect(fx,ev)){fprintf(f," [%d unreadable]",k);continue;}
                float* v=(float*)ev;
                fprintf(f," [type %d pos %.2f %.2f %.2f rgb %d %d %d range %.1f size %.2f]",ev[0xC],v[0],v[1],v[2],ev[0x10],ev[0x11],ev[0x12],v[6],v[7]);
            }
            fprintf(f,"\n");
        }
    }
    fclose(f);
    winter::message("Probe written: %s",path);
}
bool number(const string& s,float& v){char* end=nullptr;v=strtof(s.c_str(),&end);return end!=s.c_str()&&!*end&&isfinite(v);}
const char* depthName(){
    switch(depthState){
        case DepthReady:return "INTZ ok";case DepthNoIntz:return "no INTZ in driver";
        case DepthMultisample:return "MSAA on, turn antialiasing off";case DepthFailed:return depthFault?"failed inside SetDepthStencilSurface (another mod)":"failed";
        case DepthStolen:return "another mod resets the depth buffer";
    }
    return cfg.on?why:"off";
}
void __cdecl command(const char* arg){
    string s=arg?arg:"";
    s.erase(0,s.find_first_not_of(" \t"));s.erase(s.find_last_not_of(" \t")+1);
    for(char& c:s)c=char(tolower((unsigned char)c));
    auto sep=s.find(' ');string key=s.substr(0,sep),value=sep==string::npos?"":s.substr(sep+1);
    float v;
    if(s=="on"||s=="off"){
        cfg.on=s=="on";
        if(!cfg.on){hookReflection(false);unbindDepth();}
        else if(depthState!=DepthReady)depthState=DepthIdle;
        winter::message("Light %s",s.c_str());return;
    }
    if(s=="probe"){probe();return;}
    if(s=="high"){cfg.high=!cfg.high;winter::message("High beam %s",cfg.high?"on":"off");return;}
    if(s==""||s=="status"){
        char keyName[8];if(cfg.key==VK_RBUTTON)strcpy_s(keyName,"RMB");else sprintf_s(keyName,"%c",cfg.key);
        winter::message("Light %s | depth %s | night %.0f%% | high beam %s (key %s)",cfg.on?"on":"off",depthName(),nightNow*100,cfg.high?"on":"off",keyName);
        winter::message("Cars %d | lamps %d of %d | shadows %d | shafts %d | %.2f ms | bad slots %d",shownCars,shownLamps,knownLamps,shownShadows,shownShafts,frameMs,badEntities);
        winter::message("Power %.0f%% | fog %.0f%% | lamps %s | cars %s | shadows %s | shafts %s",cfg.power*100,cfg.fog*100,
            cfg.lamps?"on":"off",cfg.cars?"on":"off",cfg.shadows?"on":"off",cfg.shafts?"on":"off");
        return;
    }
    if(value=="on"||value=="off"){
        bool on=value=="on";
        if(key=="lamps")cfg.lamps=on;else if(key=="cars")cfg.cars=on;
        else if(key=="shadows")cfg.shadows=on;else if(key=="shafts")cfg.shafts=on;
        else{winter::message("Unknown switch");return;}
        winter::message("%s %s",key.c_str(),value.c_str());return;
    }
    if((key=="power"||key=="fog")&&number(value,v)&&v>=0&&v<=300){
        (key=="power"?cfg.power:cfg.fog)=v*.01f;winter::message("%s %.0f%%",key.c_str(),v);return;
    }
    if(key=="key"&&value=="rmb"){cfg.key=VK_RBUTTON;winter::message("High beam key RMB");return;}
    if(key=="key"&&value.size()==1&&isalnum((unsigned char)value[0])){
        cfg.key=toupper((unsigned char)value[0]);winter::message("High beam key %c",cfg.key);return;
    }
    winter::message("/rlight on | off | status | probe | high | key RMB|letter | power 0-300 | fog 0-300 | lamps|cars|shadows|shafts on/off");
}
}
