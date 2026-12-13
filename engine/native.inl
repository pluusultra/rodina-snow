// Rodina URM x86. Called on the game thread immediately before renderEffects.
#include <unordered_map>
#include <cstdarg>
#include <cctype>
namespace winter {
struct Vec {
    float x,y,z;
    Vec operator+(Vec b)const{return {x+b.x,y+b.y,z+b.z};}
    Vec operator-(Vec b)const{return {x-b.x,y-b.y,z-b.z};}
    Vec operator*(float k)const{return {x*k,y*k,z*k};}
    float length()const{return hypotf(x,y);}
};
struct Matrix {
    Vec r; DWORD a; Vec f; DWORD b; Vec u; DWORD c; Vec p;
    Vec at(float x,float y,float z)const{return p+r*x+f*y+u*z;}
};
template<class T> T& field(BYTE* e,int off){return *reinterpret_cast<T*>(e+off);}
template<class T> T& global(uintptr_t a){return *reinterpret_cast<T*>(a);}
Matrix* matrix(BYTE* e){return field<Matrix*>(e,0x14);}
struct Trail {
    Vec p{},furrow{},wheels[4]{},body{},edge{},axis{};
    float left=.32f,path=0,drag=0;
    int side=1,seen=0,model=0;
    bool valid=false,cut=false;
};
unordered_map<BYTE*,Trail> trails;
BYTE* samp=nullptr;
bool enabled=false, loaded=false, physics=true;
int ticks=0,steps=0,hits=0;
float cover=0,fall=0,credit=0;
Vec playerPos{};
struct Resistance {bool vehicle=false,driver=false;float depth=0,decel=0,lead=0;};
Resistance resistance;
string climate="normal";
struct Jet {bool on=false,word=false; float time=0,next=.9f; Matrix start{}; int index=0; Vec outlet{0,.36f,-.055f}; bool posed=false;};
Jet jet;
void message(const char* fmt,...){
    char buf[144]="[RodinaSnow] ";
    va_list args; va_start(args,fmt);
    _vsnprintf_s(buf+13,sizeof(buf)-13,_TRUNCATE,fmt,args);va_end(args);
    if(!samp){OutputDebugStringA(buf);return;}
    if(auto chat=field<void*>(samp,0x26E8C8))
        reinterpret_cast<void(__thiscall*)(void*,DWORD,const char*)>(samp+0x679F0)(chat,0xFFA6E8FF,buf);
}
// Height the snow grid is built around. A jump or a knock-back must not
// move it: the choice between stacked map layers (ground under a ramp)
// and the roof test of the rays depend on it.
struct Footing {float z=NAN;Vec last{};};
Footing footing;
float steadyZ(BYTE* player,BYTE* car,Vec p){
    bool grounded=car||((field<BYTE>(player,0x46C)&1)&&!(field<BYTE>(player,0x46D)&1));
    float dx=p.x-footing.last.x,dy=p.y-footing.last.y;
    if(!isfinite(footing.z)||grounded||p.z<footing.z||p.z-footing.z>30||dx*dx+dy*dy>2500)footing.z=p.z;
    footing.last=p;
    return footing.z;
}
void pause(){
    footing={};trails.clear();jet={};snow_jet(nullptr);snow_wade_lead(0,0,0,0,0,0);credit=0;
}
void stop(){
    pause();enabled=false;cover=fall=0;climate="normal";ticks=steps=hits=0;
    snow_reset();snow_release();
}
bool mode(float target,float speed){
    if(!loaded){
        snow_reset();
        if(snow_load("embedded")<=0){message("Cannot load embedded map");return false;}
        if(snow_roads("embedded")<=0)message("Road mask unavailable");
        if(snow_trees("embedded")<=0)message("Tree list unavailable");
        snow_stream("rodina\\effectsPC.txd");
        loaded=true;
    }
    if(target>=0)cover=target;
    enabled=true;fall=speed;snow_mode(target,speed);return true;
}
bool number(const string& s,float& v){
    char* end=nullptr;v=strtof(s.c_str(),&end);
    return end!=s.c_str() && !*end && isfinite(v);
}
void __cdecl command(const char* arg){
    string s=arg?arg:"";
    s.erase(0,s.find_first_not_of(" \t"));s.erase(s.find_last_not_of(" \t")+1);
    for(char& c:s)c=char(tolower((unsigned char)c));
    if(s=="off"){stop();message("Off");return;}
    if(s=="status"){
        int calls,buffers,rebuilds,tinted=0,tris=0;float ms[8]{};
        snow_stats(&calls,&buffers,&rebuilds);snow_timing(ms);
        int trees=snow_trees_state(&tinted),objects=snow_objects_state(&tris);
        message("Native %s | %s | %.1f%% | rate %.2f | hits %d | steps %d",enabled?"on":"off",climate.c_str(),cover*100,fall,hits,steps);
        message("Drawn %d | calls %d | buffers %d | render %.2f ms | rebuild %.2f ms | tracks %.0f ms",lastResult,calls,buffers,ms[1],ms[0],snow_delay());
        if(resistance.vehicle)message("Driver %s | depth %.2f m | brake %.2f m/s^2 | lead %.2f m",resistance.driver?"yes":"no",resistance.depth,resistance.decel,resistance.lead);
        message("Trees %d/%d | server objects %d (%d tris) | physics %s",tinted,trees,objects,tris,physics?"on":"off");return;
    }
    if(s=="here"){
        auto p=playerPos;message("Position %.1f %.1f %.1f",p.x,p.y,p.z);
        float data[384];int n=snow_probe(p.x,p.y,p.z,data,64);
        for(int i=0;i<n;i++){auto q=data+6*i;message("model %.0f | loaded %.0f | present %.0f | z %.1f..%.1f",q[0],q[2],q[3],q[4],q[5]);}
        return;
    }
    if(s=="piss"||s=="piss anton"){
        if(!enabled){message("Snow is off");return;}
        bool start=!jet.on; jet={};snow_jet(nullptr);jet.on=start;jet.word=s=="piss anton";return;
    }
    if(s=="melt"||s=="hold"){if(mode(-1,s=="hold"?0.f:-1.f))message("%s",s.c_str());return;}
    if(s=="start"||s=="on")s="normal";
    for(auto option:{pair<const char*,float>{"light",.35f},{"normal",1.f},{"heavy",1.55f},{"blizzard",2.35f},{"calm",0.f}}){
        if(s==option.first){
            if(mode(-1,min(1.f,option.second))){climate=s;snow_weather(option.second);message("Weather %s",s.c_str());}
            return;
        }
    }
    float v;
    if(number(s,v)&&v>=0&&v<=100){if(mode(v*.01f,0))message("Cover %.1f%%",v);return;}
    auto sep=s.find(' ');string key=s.substr(0,sep),value=sep==string::npos?"":s.substr(sep+1);
    if(value=="on"||value=="off"){
        bool on=value=="on";
        if(key=="trees")snow_trees_enable(on);
        else if(key=="objects")snow_objects(on);
        else if(key=="physics"){physics=on;trails.clear();}
        else {message("Unknown switch");return;}
    }else if(key=="depth"||key=="distance"||key=="tracks"){
        if(number(value,v)){
            if(key=="depth"&&v>=0&&v<=300)snow_depth(v*.01f);
            if(key=="distance"&&v>=60&&v<=140)snow_distance(v);
            if(key=="tracks"&&v>=10&&v<=36)snow_track_distance(v);
        }
        message("Depth %.0f%% | distance %.0f m | tracks %.0f m",depthScale*100,driftDistance,trackDistance);return;
    }else {message("/rsnow start | 0-100 | hold | melt | off | status | here | depth | distance | tracks | trees | objects | physics");return;}
    message("%s",s.c_str());
}
void __cdecl pissCommand(const char* arg){command(arg && !_stricmp(arg,"anton")?"piss anton":"piss");}
}
#include "light.inl"
// /rfps: frame counter in the middle of the screen, to compare the game with
// the snow on and off. Seven-segment digits from plain quads: no fonts, no
// game addresses. Green while the snow runs, white while it is off.
namespace hud {
bool on=false;
IDirect3DStateBlock9* state=nullptr;
struct Meter {double last=0,start=0,sum=0,worst=0;int frames=0;float fps=0,avg=0,peak=0;} meter;
void lost(){if(state)state->Release();state=nullptr;}
void tick(){
    double now=clockMs();auto& m=meter;
    if(m.last>0){double d=now-m.last;if(d<1000){m.frames++;m.sum+=d;m.worst=max(m.worst,d);}}
    m.last=now;if(!m.start)m.start=now;
    if(now-m.start>=500&&m.frames&&m.sum>0){
        m.fps=float(m.frames*1000.0/m.sum);m.avg=float(m.sum/m.frames);m.peak=float(m.worst);
        m.frames=0;m.sum=m.worst=0;m.start=now;
    }
}
struct V {float x,y,z,w;DWORD c;};
void quad(vector<V>& v,float x0,float y0,float x1,float y1,DWORD c){
    v.insert(v.end(),{{x0,y0,0,1,c},{x1,y0,0,1,c},{x0,y1,0,1,c},{x1,y0,0,1,c},{x1,y1,0,1,c},{x0,y1,0,1,c}});
}
// Segments a..g in bits 0..6. Letters F, P, S for the label.
constexpr uint8_t DIGITS[10]={0x3F,0x06,0x5B,0x4F,0x66,0x6D,0x7D,0x07,0x7F,0x6F};
float glyph(vector<V>& v,float x,float y,float h,uint8_t mask,DWORD c){
    float w=h*.52f,t=max(2.f,h*.13f),m=y+h*.5f;
    if(mask&1)quad(v,x+t,y,x+w-t,y+t,c);
    if(mask&2)quad(v,x+w-t,y+t,x+w,m,c);
    if(mask&4)quad(v,x+w-t,m,x+w,y+h-t,c);
    if(mask&8)quad(v,x+t,y+h-t,x+w-t,y+h,c);
    if(mask&16)quad(v,x,m,x+t,y+h-t,c);
    if(mask&32)quad(v,x,y+t,x+t,m,c);
    if(mask&64)quad(v,x+t,m-t*.5f,x+w-t,m+t*.5f,c);
    return w+h*.2f;
}
// Glyph masks for a number with `decimals` digits after the point (dot = 0x80).
string masks(float value,int decimals){
    char buf[32];snprintf(buf,sizeof buf,"%.*f",decimals,max(0.f,min(value,9999.f)));
    string out;
    for(char* p=buf;*p;p++){
        if(*p=='.'){if(!out.empty())out.back()=char(out.back()|0x80);}
        else out+=char(DIGITS[*p-'0']);
    }
    return out;
}
float width(const string& g,float h){float w=0;for(char c:g){(void)c;w+=h*.72f;}return w-h*.2f;}
float text(vector<V>& v,float x,float y,float h,const string& g,DWORD c){
    for(char ch:g){
        uint8_t mask=uint8_t(ch);
        float step=glyph(v,x,y,h,mask&0x7F,c);
        if(mask&0x80){float t=max(2.f,h*.13f);quad(v,x+step-h*.17f,y+h-t,x+step-h*.17f+t,y+h,c);}
        x+=step;
    }
    return x;
}
void draw(){
    if(!on)return;
    tick();
    auto dev=winter::global<IDirect3DDevice9*>(0xC97C28);
    if(!dev||meter.fps<=0)return;
    D3DVIEWPORT9 vp{};if(FAILED(dev->GetViewport(&vp))||vp.Width<64)return;
    if(!state&&FAILED(dev->CreateStateBlock(D3DSBT_ALL,&state))){state=nullptr;return;}
    if(FAILED(state->Capture()))return;
    bool snow=winter::enabled;
    DWORD main=snow?0xff6dff7a:0xffffffff,dim=snow?0xffb6ffbd:0xffd8d8d8,warn=0xffffb040;
    float h=max(24.f,vp.Height*.055f),lh=h*.5f;
    static const string label={char(0x71),char(0x73),char(0x6D)};
    string big=masks(meter.fps,0),avg=masks(meter.avg,1),peak=masks(meter.peak,1);
    float w1=width(big,h)+h*.4f+width(label,lh),w2=width(avg,lh)+lh*1.2f+width(peak,lh);
    float wide=max(w1,w2),cx=vp.X+vp.Width*.5f,top=vp.Y+vp.Height*.5f-h-lh*.9f;
    vector<V> v;v.reserve(1200);
    quad(v,cx-wide*.5f-h*.35f,top-h*.3f,cx+wide*.5f+h*.35f,top+h+lh*1.6f+h*.3f,0x90000000);
    float x=cx-w1*.5f;
    x=text(v,x,top,h,big,main);
    text(v,x+h*.2f,top+h-lh,lh,label,main);
    x=cx-w2*.5f;float y=top+h+lh*.6f;
    x=text(v,x,y,lh,avg,dim);
    text(v,x+lh*1.0f,y,lh,peak,warn);
    dev->SetVertexShader(nullptr);dev->SetPixelShader(nullptr);dev->SetTexture(0,nullptr);
    dev->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
    dev->SetRenderState(D3DRS_ZENABLE,FALSE);dev->SetRenderState(D3DRS_ZWRITEENABLE,FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE,FALSE);dev->SetRenderState(D3DRS_SCISSORTESTENABLE,FALSE);
    dev->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);dev->SetRenderState(D3DRS_LIGHTING,FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE,FALSE);dev->SetRenderState(D3DRS_ALPHATESTENABLE,FALSE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
    dev->SetRenderState(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);dev->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE,15);dev->SetRenderState(D3DRS_SRGBWRITEENABLE,FALSE);
    dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);dev->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
    dev->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);dev->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);
    dev->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(v.size()/3),v.data(),sizeof(V));
    state->Apply();
}
void __cdecl command(const char*){
    on=!on;meter={};
    winter::message(on?"FPS counter on: big = FPS, small = average / worst frame ms (0.5 s). Green = snow on":"FPS counter off");
}
}
namespace winter {
void registerCommands(){
    BYTE* base=(BYTE*)GetModuleHandleW(L"samp.dll");
    if(!base){samp=nullptr;return;}
    auto nt=(IMAGE_NT_HEADERS32*)(base+((IMAGE_DOS_HEADER*)base)->e_lfanew);
    if(nt->OptionalHeader.AddressOfEntryPoint!=0xCC4D0 || nt->OptionalHeader.SizeOfImage<0x26E8F8)return;
    auto input=field<void*>(base,0x26E8CC);
    if(!input||!field<void*>(base,0x26E8C8))return;
    samp=base;
    using Cmd=void(__cdecl*)(const char*);
    auto get=reinterpret_cast<Cmd(__thiscall*)(void*,const char*)>(base+0x68FA0);
    auto add=reinterpret_cast<void(__thiscall*)(void*,const char*,Cmd)>(base+0x69000);
    if(!get(input,"rsnow"))add(input,"rsnow",command);
    if(!get(input,"piss"))add(input,"piss",pissCommand);
    if(!get(input,"rlight"))add(input,"rlight",glow::command);
    if(!get(input,"rfps"))add(input,"rfps",hud::command);
}
struct Hit {Vec p;float pad;Vec normal;float pad2;DWORD first;BYTE surface,part,light,pad3;float depth;};
static_assert(sizeof(Hit)==44);
bool ray(Vec from,Vec to,Hit& h,bool& foliage){
    void* entity=nullptr;
    using Cast=bool(__cdecl*)(const Vec&,const Vec&,Hit&,void*&,bool,bool,bool,bool,bool,bool,bool,bool);
    bool ok=reinterpret_cast<Cast>(0x56BA00)(from,to,h,entity,true,false,false,true,true,false,false,false);
    unsigned id=ok&&entity?field<unsigned short>((BYTE*)entity,0x22):0;
    foliage=hedgeModel[id];
    return ok&&!wheelRide(id);
}
void sample(Vec p){
    float xy[2];credit=min(2.7f,credit+.9f);
    for(int i=0;i<256&&credit>0;i++){
        bool fresh=snow_query(xy,0)!=0;
        if(!fresh&&!snow_query(xy,ticks%2?1:2))break;
        double before=clockMs();
        Hit h{},under{};float x=xy[0],y=xy[1];Vec low{x,y,p.z-12};
        bool foliage=false,below=false;
        if(ray({x,y,p.z+60},low,h,foliage)){
            bool roof=h.p.z>p.z+1.1f&&ray({x,y,p.z+1.1f},low,under,below);
            if(roof)h=under;
            int m=h.surface;
            snow_sample(x,y,h.p.z,h.normal.z,roof,(foliage||below)?3:m>=1&&m<=4?1:m>=9&&m<=20?2:0);hits++;
        }else snow_sample(x,y,0,0,0,0);
        credit-=float(clockMs()-before);
        if(!fresh)break;
    }
}

float density(Vec p){return .94f+.17f*sinf(p.x*.37f+p.y*.23f)+.12f*cosf(p.y*.51f-p.x*.14f);}
bool footEvents=false;
bool plant(Vec ankle,Vec tip,Vec pos,Vec forward){
    Vec axis=tip-ankle;
    if(axis.length()<.035f||axis.length()>.4f)axis=forward;
    float len=axis.length();
    if(!(len>.01f)||!isfinite(len)||!isfinite(ankle.z)||!((ankle-pos).length()<1.3f)||abs(ankle.z-pos.z)>1.65f)return false;
    Vec dir=axis*(1/len),center=ankle+dir*.065f;
    if(!playerStep(center.x,center.y,ankle.z-.09f,dir.x,dir.y))return false;
    ++steps;return true;
}
using Landed=void(__thiscall*)(BYTE*,bool,unsigned char);
void __fastcall landed(BYTE* ped,void*,bool left,unsigned char sound){
    reinterpret_cast<Landed>(0x5E5380)(ped,left,sound);
    if(!enabled||!footEvents||!cover||ped!=reinterpret_cast<BYTE*(__cdecl*)(int)>(0x56E210)(-1)
       ||!matrix(ped)||!field<void*>(ped,0x18)||global<int>(0xB72914))return;
    auto bone=reinterpret_cast<void(__thiscall*)(BYTE*,Vec&,unsigned,bool)>(0x5E4280);
    Vec ankle{},tip{};
    bone(ped,ankle,left?43:53,true);bone(ped,tip,left?44:54,false);
    plant(ankle,tip,matrix(ped)->p,matrix(ped)->f);
}
bool installFootEvents(){
    BYTE* sites[]={(BYTE*)0x5E5E64,(BYTE*)0x5E5EB5};
    for(auto site:sites)if(*site!=0xE8||site+5+field<int32_t>(site,1)!=(BYTE*)0x5E5380)return false;
    DWORD old;
    if(!VirtualProtect(sites[0],0x56,PAGE_EXECUTE_READWRITE,&old))return false;
    for(auto site:sites){
        DWORD rel=DWORD(uintptr_t(landed)-uintptr_t(site+5));
        memcpy(site+1,&rel,4);
    }
    VirtualProtect(sites[0],0x56,old,&old);
    FlushInstructionCache(GetCurrentProcess(),sites[0],0x56);
    return true;
}
void walk(BYTE* e,Vec p,bool own,float dt){
    if(!(field<BYTE>(e,0x46C)&1)||(field<BYTE>(e,0x46D)&1)){trails.erase(e);return;}
    auto& t=trails[e];t.seen=ticks;
    auto delta=p-t.p;float d=delta.length();
    if(!isfinite(d)||!isfinite(p.z))return;
    if(!t.valid||d>3||abs(delta.z)>1){
        t={};t.valid=true;t.seen=ticks;t.p=t.furrow=p;return;
    }
    if(own&&physics){
        auto& v=field<Vec>(e,0x44);float m=v.length();
        if(m>.001f){
            Vec a=p+v*(.36f/m);
            float h=(.76f*snow_depth_at(a.x,a.y,p.z-1)+.24f*snow_depth_at(p.x,p.y,p.z-1))*density(a);
            float target=.72f*(1-expf(-2.45f*max(0.f,h-.05f)));
            t.drag+=(target-t.drag)*(1-expf(-dt*9));
            float k=max(1-t.drag,min(1.f,.013f/m));v.x*=k;v.y*=k;
        }else t.drag=0;
    }
    if(d<.01f)return;
    Vec dir=delta*(1/d);
    while(t.left<=d){
        Vec a=t.p+dir*t.left+Vec{-dir.y,dir.x,0}*(t.side*.115f);
        if(!own)steps+=snow_step(a.x,a.y,p.z-1,dir.x,dir.y);
        else if(!footEvents)steps+=playerStep(a.x,a.y,p.z-1,dir.x,dir.y);
        t.side=-t.side;t.left+=.78f;
    }
    Vec f=p-t.furrow;float len=f.length();
    if(len>=(own?.045f:.12f)){
        float speed=own&&dt>0?min(11.f,max(d/dt,field<Vec>(e,0x44).length()*50)):0;
        // Cut ahead by the distance run while the drift is rebuilt; follow the
        // measured delay of this PC, so the snow gives way under the feet at once.
        float lead=own?min(1.2f,.12f+speed*clamp(.055f+snow_delay()*.001f,.08f,.15f)):0;
        Vec q=p+f*(lead/len);
        snow_wade(t.furrow.x,t.furrow.y,p.x,p.y,p.z-1,t.path);
        if(own)snow_wade_lead(p.x,p.y,q.x,q.y,p.z-1,t.path+len);
        t.path+=len;t.furrow=p;
    }else if(own&&d<.002f)snow_wade_lead(0,0,0,0,0,0);
    t.p=p;t.left-=d;
}
struct Pool {BYTE* data;BYTE* flags;int size;};
template<class Fn> void each(uintptr_t address,int stride,Fn fn){
    auto pool=global<Pool*>(address);
    if(!pool||!pool->data||!pool->flags||pool->size<=0||pool->size>100000)return;
    for(int i=0;i<pool->size;i++)if(!(pool->flags[i]&128))fn(pool->data+i*stride);
}
vector<Matrix> blades;
// Plough blade objects (model 19601) near the player, read under SEH.
int bladesAt(Matrix* out,int room){
    int n=0,stride=objectStride();if(!stride)return 0;
    __try{
        BYTE* pool=*(BYTE**)0xB7449C;if(!pool)return 0;
        BYTE* data=*(BYTE**)pool;BYTE* flags=*(BYTE**)(pool+4);int size=*(int*)(pool+8);
        if(!data||!flags||size<=0||size>100000)return 0;
        for(int i=0;i<size&&n<room;i++){
            if(flags[i]&128)continue;
            BYTE* e=data+size_t(i)*stride;
            Matrix* m=*(Matrix**)(e+0x14);
            if(*(unsigned short*)(e+0x22)!=19601||!m)continue;
            Matrix copy=*m;
            if((copy.p-playerPos).length()<85)out[n++]=copy;
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    return n;
}
void findBlades(){
    Matrix found[16];int n=bladesAt(found,16);
    blades.assign(found,found+n);
}
bool plough(Trail& t,const Matrix& car,float floor){
    const Matrix* blade=nullptr;float best=4;
    for(auto& m:blades){
        Vec d=m.p-car.at(0,2,0);float dist=hypotf(d.length(),d.z);
        if(dist<best){best=dist;blade=&m;}
    }
    if(!blade){t.cut=false;return false;}
    Vec p=blade->at(-.045f,-.19f,-.395f),r=blade->r;float l=r.length();
    if(l<.45f)return false;
    r=r*((r.x*car.f.y-r.y*car.f.x<0?-1.f:1.f)/l);
    float h=snow_depth_at(p.x,p.y,floor);
    if(p.z>floor+max(.09f,h)||p.z<floor-1){t.cut=false;return false;}
    if(!t.cut||(p-t.edge).length()>8||abs(p.z-t.edge.z)>2){t.edge=p;t.axis=r;}
    Vec move=p-t.edge,turn=r-t.axis;float d=move.length()+1.64f*turn.length();
    if(t.cut&&d<.105f&&abs(move.z)<.045f)return true;
    int n=max(1,int(ceilf(d/.17f)));
    for(int i=1;i<=n;i++){
        float f=float(i)/n;Vec a=t.edge+move*f,b=t.axis+turn*f;
        snow_blade(a.x,a.y,a.z,b.x,b.y,b.z,1.635f*l,clamp(-2.4f*(r.x*car.f.x+r.y*car.f.y),-1.f,1.f),
            h==0?.35f:sat((floor+h+.06f-p.z)*2.7f));
    }
    t.edge=p;t.axis=r;t.cut=true;return true;
}
static int exhaustSlot=1;
void drive(BYTE* e,const Matrix& m,BYTE* driver,float dt,const float* box=nullptr){
    if(driver){
        if(resistance.lead>0)++changes;
        resistance={true,field<BYTE*>(e,0x460)==driver};clearPreview();
    }
    int type=field<int>(e,0x590),id=field<unsigned short>(e,0x22);
    if(type==3||type==4||type==5||type==7||type==8||id<=0||id>=20000)return;
    bool rail=type==6,own=driver!=nullptr;
    if(!box){
        auto info=global<BYTE*>(0xA9B0C8+4*id);
        box=info?field<float*>(info,0x14):nullptr;
    }
    if(!box)return;
    float w=box[3]-box[0],len=box[4]-box[1];
    if(!(w>0&&w<40&&len>0&&len<100))return;
    auto& t=trails[e];
    if(t.model!=id||(m.p-t.p).length()>14||abs(m.p.z-t.p.z)>3)t={};
    t.model=id;t.seen=ticks;
    float bottom=clamp(box[2],rail?-3.f:-1.6f,-.15f);
    float half=rail?.72f:clamp(w*.405f,.18f,1.3f),axle=rail?len*.4f:min(2.8f,len*.27f);
    float width=rail?.09f:clamp(w*.08f,.115f,.205f);
    float floor=m.p.z+bottom;
    if(!rail&&m.u.z>.55f&&(own||exhaustSlot<11)){
        Vec rear=m.at((box[0]+box[3])*.5f,box[1],bottom);
        fx.exhaust[own?0:exhaustSlot++]={rear.x,rear.y,rear.z,m.f.x,m.f.y,min(w*.5f,2.f)};
    }
    bool cutting=!rail&&!blades.empty()&&plough(t,m,floor);
    float gap=rail?clamp(len*.25f,1.f,5.f):own?clamp(len*.025f,.10f,.35f):clamp(len*.1f,.45f,3.f);
    if(!cutting&&(!t.valid||(m.p-t.body).length()>=gap||abs(m.p.z-t.body.z)>.5f)){
        float xf[12];memcpy(xf,&m.p,12);memcpy(xf+3,&m.r,12);memcpy(xf+6,&m.f,12);memcpy(xf+9,&m.u,12);
        if(snow_body(id,box,xf,rail)>0&&own&&!rail)contact();
        t.body=m.p;
    }
    Vec delta=m.p-t.p;float d=delta.length();
    auto& velocity=field<Vec>(e,0x44);
    float speed=min(36.f,velocity.length()*50);
    if(own&&!rail&&t.valid&&d<9&&dt>0&&speed>.01f){
        Vec dir=velocity*(1/velocity.length());dir.z=0;
        // Keep the live cut within one fine mesh cell of the bumper.
        float lead=cutting?0.f:min(.06f,speed*dt*.5f);
        if(lead>.025f&&abs(velocity.z)<.15f&&m.u.z>.55f){
            int shape=makeShape(id,box,0);
            if(shape>=0){
                int count=clamp(int(ceilf(lead/.8f)),1,PREVIEW);
                for(int j=1;j<=count;j++){
                    float distance=lead*j/count;
                    Vec pos=m.p+dir*distance;
                    pos.z+=distance*clamp(velocity.z/velocity.length(),-.35f,.35f);
                    Body& b=bodies[BODIES+j-1];
                    memcpy(b.o,&pos,12);memcpy(b.r,&m.r,12);memcpy(b.f,&m.f,12);memcpy(b.u,&m.u,12);
                    b.shape=shape;b.strength=1;
                }
                resistance.lead=lead;contact();
            }
        }
        float reach=cutting?3.8f:max(axle+.68f,(dir.x*m.f.x+dir.y*m.f.y>=0?box[4]:-box[1])+.35f)+resistance.lead;
        float h=0;
        for(int i=-1;i<=1;i++){
            Vec q=m.p+dir*reach+Vec{dir.y,-dir.x,0}*(i*half);
            h+=snow_depth_at(q.x,q.y,floor)*density(q)/3;
        }
        resistance.depth=h;
        // t.drag: snow depth in front of the bumper, smoothed. A drag force
        // alone is cancelled by engine thrust (soft steering, same speed), so
        // the depth sets a speed limit and the brake holds the car to it.
        float load=physics&&resistance.driver?max(0.f,h-.06f)*(cutting?.75f:1.f):0;
        if(!physics||!resistance.driver)t.drag=0;
        t.drag+=(load-t.drag)*(1-expf(-dt/(load>t.drag?.10f:.35f)));
        float mass=max(350.f,field<float>(e,0x8C));
        float heavy=clamp(sqrtf(mass/1500),.8f,1.6f);
        float limit=2.8f+33*expf(-4.2f*t.drag/heavy);
        float now=velocity.length()*50;
        float accel=t.drag>.005f?min(14.f,(now>limit?(now-limit)*3.5f+3:0)+t.drag*(1.5f+.12f*now)/heavy):0;
        float k=now>.01f?max(.05f,1-dt*accel/now):1;
        float before=velocity.length();
        velocity.x*=k;velocity.y*=k;
        resistance.decel=(before-velocity.length())*50/dt;
    }else t.drag=0;
    float points[8];bool real=!rail&&snow_axles(unsigned(e),points);
    for(int i=0;i<4;i++){
        Vec q=m.at(real?points[i*2]:i<2?-half:half,real?points[i*2+1]:i%2?axle:-axle,bottom);
        Vec& a=t.wheels[i];Vec diff=q-a;float travel=diff.length();
        if(t.valid&&travel<(own?.02f:.15f))continue;
        if(t.valid&&travel<14&&abs(diff.z)<3){
            snow_wheel(own?i:-1);snow_track(a.x,a.y,a.z,q.x,q.y,q.z,width);
            if(!rail&&!(i%2)&&speed>2&&cover>.15f&&travel<4){
                float h=snow_depth_at(q.x,q.y,q.z);
                snow_spray(q.x,q.y,q.z+.055f+min(h,.28f),diff.x*speed/travel,diff.y*speed/travel,sat((h+.08f*cover)*speed*.27f));
            }
        }
        a=q;
    }
    snow_wheel(-1);t.valid=true;t.p=m.p;
}
void nearby(bool cars,BYTE* skip){
    vector<pair<float,BYTE*>> list;
    each(cars?0xB74494:0xB74490,cars?0xA18:0x7C4,[&](BYTE* e){
        if(e==skip||!matrix(e))return;
        Vec d=matrix(e)->p-playerPos;
        if(abs(d.z)<15&&d.length()<(cars?70:45))list.emplace_back(d.length(),e);
    });
    size_t n=min(list.size(),size_t(cars?10:32));
    partial_sort(list.begin(),list.begin()+n,list.end());
    for(size_t i=0;i<n;i++){
        auto e=list[i].second;
        if(cars)drive(e,*matrix(e),nullptr,0);else walk(e,matrix(e)->p,false,0);
    }
}

vector<Vec> makePen(){
    vector<vector<Vec>> strokes={
        {{0,0},{.13f,.43f},{.26f,0}},{{.055f,.165f},{.206f,.165f}},
        {{.36f,0},{.36f,.42f}},{{.36f,.21f},{.62f,.22f}},{{.62f,.43f},{.62f,0}},
        {{.72f,.42f},{1.02f,.42f}},{{.87f,.42f},{.87f,0}},
        {{1.23f,.43f},{1.14f,.39f},{1.10f,.26f},{1.11f,.10f},{1.19f,.01f},{1.28f,.01f},{1.36f,.10f},{1.37f,.30f},{1.32f,.40f},{1.23f,.43f}},
        {{1.48f,0},{1.48f,.42f}},{{1.48f,.205f},{1.74f,.21f}},{{1.74f,.43f},{1.74f,0}}};
    vector<Vec> pen;
    for(auto& stroke:strokes){
        pen.push_back({0,0,-1});
        for(size_t j=1;j<stroke.size();j++){
            Vec a=stroke[j-1],d=stroke[j]-a;int n=int(ceilf(d.length()/.024f));
            for(int i=0;i<=n;i++)pen.push_back(a+d*(float(i)/n)+Vec{-.87f,1.45f,0});
        }
    }
    return pen;
}
void animate(float old,float now){
    if(!samp)return;
    void* game=field<void*>(samp,0x26E8F4);if(!game)return;
    const char* lib="PAULNMAC";
    if(old==0)reinterpret_cast<void(__thiscall*)(void*,const char*)>(samp+0xA0540)(game,lib);
    // Short tasks expire naturally even if the player leaves the scene.
    if(int(old*1000/950)==int(now*1000/950)&&!(old<.2f&&now>=.2f))return;
    if(!reinterpret_cast<BOOL(__thiscall*)(void*,const char*)>(samp+0xA0560)(game,lib))return;
    void* ped=reinterpret_cast<void*(__thiscall*)(void*)>(samp+0x1010)(game);
    using Play=void(__thiscall*)(void*,const char*,const char*,float,int,int,int,int,int);
    if(ped)reinterpret_cast<Play>(samp+0xAC9A0)(ped,"PISS_LOOP",lib,4,1,0,0,0,1050);
}
// Capture the bent pose once in ped space. Loop restarts and pen motion
// must not pull the source back through the thighs.
void poseJet(Jet& j,const Matrix& m,Vec right,Vec left){
    if(j.posed)return;
    Vec hands=(right+left)*.5f-m.p;
    float f=hands.x*m.f.x+hands.y*m.f.y;
    float side=hands.x*m.r.x+hands.y*m.r.y;
    if(!(f>.12f && f<.62f && abs(side)<.22f && abs(hands.z)<.32f &&
         (right-left).length()<.4f && abs(right.z-left.z)<.26f))return;
    j.outlet={clamp(side,-.06f,.06f),max(.30f,f+.065f),clamp(hands.z-.035f,-.16f,.055f)};
    j.posed=true;
}
void updateJet(BYTE* player,const Matrix& m,float dt,bool car){
    if(!jet.on)return;
    if(jet.time<.9f)jet.start=m;
    jet.time+=dt;
    if(car||jet.time>25||(jet.start.p-m.p).length()>.18f||abs(jet.start.p.z-m.p.z)>.2f){jet={};snow_jet(nullptr);return;}
    animate(jet.time-dt,jet.time);
    if(jet.time<.9f)return;
    if(!jet.posed && field<void*>(player,0x18)){
        auto bone=reinterpret_cast<void(__thiscall*)(BYTE*,Vec&,unsigned,bool)>(0x5E4280);
        Vec right{},left{};
        bone(player,right,24,true);bone(player,left,34,false);
        poseJet(jet,m,right,left);
    }
    Vec end=jet.start.at(0,1.55f,0);
    if(jet.word){
        static const auto pen=makePen();
        int next=int((jet.time-.9f)*pen.size()/14);
        if(next>=int(pen.size())){jet={};snow_jet(nullptr);return;}
        while(jet.index<=next){
            auto v=pen[jet.index++];Vec p=jet.start.at(v.x,v.y,0);
            if(v.z>=0)snow_ink(p.x,p.y,m.p.z-1);
        }
        if(pen[next].z<0){snow_jet(nullptr);return;}
        end=jet.start.at(pen[next].x,pen[next].y,0);
    }else if(jet.time>=jet.next){
        snow_stain(end.x,end.y,m.p.z-1,.085f);jet.next=jet.time+.12f;
    }
    Vec start=m.at(jet.outlet.x,jet.outlet.y,jet.outlet.z);
    jetForwardX=m.f.x;jetForwardY=m.f.y;
    float coords[]={start.x,start.y,start.z,end.x,end.y,m.p.z-.945f+snow_depth_at(end.x,end.y,m.p.z-1)};
    snow_jet(coords);
}
bool residentModel(unsigned id){
    if(id>=20000)return true; // fallback for extended model tables
    BYTE* info=global<BYTE*>(0xA9B0C8+4*id);
    return info&&field<void*>(info,0x1C);
}
// GTA SA 1.0 CRenderer, regular entities and visible LODs. Extended clients
// can relocate the lists; ignore unavailable lists and fall back to streaming.
static void readSurfaceVisibility(){
    ++frameNumber;
    __try{
        unsigned counts[]={global<unsigned>(0xB76844),global<unsigned>(0xB76840)};
        BYTE** lists[]={reinterpret_cast<BYTE**>(0xB75898),reinterpret_cast<BYTE**>(0xB748F8)};
        if(counts[0]>1000||counts[1]>1000)return;
        for(int list=0;list<2;list++)for(unsigned i=0;i<counts[list];i++){
            BYTE* e=lists[list][i];
            if(!e)continue;
            unsigned id=field<unsigned short>(e,0x22);
            if(firstModel[id]<0)continue;
            auto m=matrix(e);Vec pos=m?m->p:field<Vec>(e,4);
            markVisible(id,pos.x,pos.y,pos.z);
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){++frameNumber;}
}
static unsigned nearbyIds[65536];
static int nearbyCount=0;
static void pollNewSurfaces(){
    // Pick up arrivals between the full scans without shortening the unload grace.
    for(int i=0;i<nearbyCount;i++){
        unsigned id=nearbyIds[i];
        if(!resident[id]&&residentModel(id)){
            resident[id]=1;modelGrace[id]=2;residentPending=true;
        }
    }
}
void refresh(IDirect3DDevice9* device){
    D3DMATRIX v{};Vec eye=playerPos;
    if(SUCCEEDED(device->GetTransform(D3DTS_VIEW,&v))){
        float c[3]{};
        for(int i=0;i<3;i++)for(int j=0;j<3;j++)c[i]-=v.m[3][j]*v.m[i][j];
        eye={c[0],c[1],c[2]};
    }
    auto mask=snow_models(eye.x,eye.y,eye.z,nearbyIds,&nearbyCount);
    for(int i=0;i<nearbyCount;i++){
        unsigned id=nearbyIds[i];
        mask[id]=streamVisible(modelGrace[id],residentModel(id));
    }
}
IDirect3DDevice9* update(){
    static unsigned check=0,previous=0;
    if(check++%60==0)registerCommands();
    auto now=global<unsigned>(0xB7CB84);
    float dt=min(.15f,(now-previous)*.001f);previous=now;
    auto player=reinterpret_cast<BYTE*(__cdecl*)(int)>(0x56E210)(-1);
    if(player&&matrix(player))playerPos=matrix(player)->p;
    if(!enabled)return nullptr;
    auto device=global<IDirect3DDevice9*>(0xC97C28);
    if(!device||!player||!matrix(player)||global<int>(0xB72914)){
        pause();return nullptr;
    }
    if(global<BYTE>(0xB7CB48)||global<BYTE>(0xB7CB49))return device;
    Vec p=playerPos;
    auto car=reinterpret_cast<BYTE*(__cdecl*)(int,bool)>(0x56E0D0)(-1,false);
    Vec anchor{p.x,p.y,steadyZ(player,car&&matrix(car)?car:nullptr,p)};
    float hour=global<BYTE>(0xB70153)+global<BYTE>(0xB70152)/60.f;
    cover=snow_tick(anchor.x,anchor.y,anchor.z,dt,.44f+.56f*sat(min(hour-5,21-hour)*.5f));
    if(fall<0&&cover<=0){stop();return nullptr;}
    ticks++;sample(anchor);snow_fade(dt);
    updateJet(player,*matrix(player),dt,car!=nullptr);
    if(ticks%2==1)findBlades();
    auto previousExhaust=fx.exhaust[0];
    fx.exhaust[0]={};
    if(car&&matrix(car)){trails.erase(player);snow_wade_lead(0,0,0,0,0,0);drive(car,*matrix(car),player,dt);}
    else {if(resistance.vehicle){clearPreview();resistance={};++changes;}walk(player,p,true,dt);}
    if(previousExhaust.half!=fx.exhaust[0].half)++changes;
    if(!(ticks%2)){
        int oldCount=exhaustSlot;
        exhaustSlot=1;
        nearby(true,car);nearby(false,player);
        if(oldCount!=exhaustSlot)++changes;
        for(int i=exhaustSlot;i<oldCount;i++)fx.exhaust[i]={};
    }
    if(ticks%4==1&&dynOn&&dynState>=0)scanObjects(p.x,p.y,p.z,true);
    readSurfaceVisibility();
    if(ticks%3==1&&ticks%15!=1)pollNewSurfaces();
    if(ticks%15==1){
        refresh(device);
        for(auto it=trails.begin();it!=trails.end();)
            if(ticks-it->second.seen>10)it=trails.erase(it);else ++it;
    }
    return device;
}
// Preserve each previously installed callback independently.
constexpr uintptr_t lostSites[]={0x7F795B,0x7F7A77,0x7F817D,0x7F831D,0x7F8688,0x7F87AA,
    0x7F8B4A,0x7F8C60,0x7F9213,0x7F932F,0x7F9706,0x7F9A0C,0x7F9B39};
template<size_t I> struct Lost {
    inline static Effects previous=nullptr;
    static void __cdecl callback(){activeDevice=nullptr;lostDevice();glow::lost();hud::lost();previous();}
    static bool attach(){
        BYTE* site=(BYTE*)lostSites[I];
        if(*site!=0xE8)return false;
        auto target=site+5+field<int32_t>(site,1);
        if(target==(BYTE*)callback)return true;
        DWORD old;
        if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return false;
        previous=reinterpret_cast<Effects>(target);
        DWORD delta=DWORD(uintptr_t(callback)-uintptr_t(site+5));
        memcpy(site+1,&delta,4);VirtualProtect(site,5,old,&old);
        FlushInstructionCache(GetCurrentProcess(),site,5);return true;
    }
};
template<size_t... I> bool installLost(index_sequence<I...>){return (Lost<I>::attach()&&...);}
}
namespace {
IDirect3DDevice9* nativeFrame(){
    static const bool ready=winter::installLost(make_index_sequence<size(winter::lostSites)>{});
    if(!ready)return nullptr;
    static const bool hooked=winter::installFootEvents();
    winter::footEvents=hooked;
    return winter::update();
}
}
void nativeLight(){glow::frame();}
void nativeHud(){hud::draw();}
void attachSnow(){
    BYTE* base=(BYTE*)GetModuleHandleW(nullptr);
    if(uintptr_t(base)!=0x400000)return;
    auto nt=(IMAGE_NT_HEADERS32*)(base+((IMAGE_DOS_HEADER*)base)->e_lfanew);
    if(nt->OptionalHeader.AddressOfEntryPoint!=0x424570||nt->OptionalHeader.SizeOfImage!=0x1177000)return;
    if(installScene()<0)OutputDebugStringA("RodinaSnow: incompatible scene callback");
}
// Exported for the test host (tests/host.cpp).
extern "C" __declspec(dllexport) void rs_command(const char* s){winter::command(s);}
extern "C" __declspec(dllexport) float rs_cover(){return winter::enabled?winter::cover:-1.f;}
