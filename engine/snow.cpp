#define NOMINMAX
#include <windows.h>
#include <d3d9.h>
#include <algorithm>
#include <vector>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <climits>
#include <string>
#include "ResourceStream.h"
#define API extern "C" __declspec(dllexport)
using namespace std;
static double clockMs();
namespace {
constexpr int R=176,N=2*R+1;
constexpr float step=.8f;
constexpr float MOUNTAIN_RANGE=2000.f;
constexpr float FAR_RANGE=1500.f;     // static snow cover draw distance (clamped by the game far plane)
constexpr float ROAD_REACH=700.f;     // radar road classes are applied up to this distance
struct Print {float x,y,z,dx,dy,strength;};
struct Stain {float x,y,z,amount;};      // yellow snow spot (/piss)
constexpr int STAINS=64;
Stain stains[STAINS]{};
unsigned nextStain;
constexpr int PRINTS=1024;
Print prints[PRINTS]{};
thread_local Print* printView=prints;
unsigned nextPrint;
struct FreshStep {Print print; unsigned serial;};
FreshStep freshSteps[4]{};
unsigned freshCount=0,bakedPrint=0;
// Wheel tracks are short capsules from one frame's wheel position to the next.
struct Seg {float x0,y0,z0,x1,y1,z1,radius,strength;};
constexpr int SEGS=16384;
Seg segs[SEGS]{};
thread_local Seg* segView=segs;
unsigned nextSeg;

static double oldestContact=0,queuedContact=0;
static float trackDelay=0;
static void contact(){if(!oldestContact)oldestContact=clockMs();}
// Spatial bins keep only the latest of near-identical passes. Ring indices are
// validated against their current contents, including altitude, after wrap.
static int wheelBins[32768],bodyBins[8192];
static unsigned binKey(int x,int y,int a){
 return (unsigned(x)*73856093u)^(unsigned(y)*19349663u)^(unsigned(a)*83492791u);
}
// Trench left by a ped wading through a deep drift: a continuous furrow with banks.
struct Wade {float x0,y0,x1,y1,z,s0,strength,born;};
constexpr int WADES=4096;
// The last slot is the live cut ahead of the running player: rewritten every
// frame, never kept in the ring (thousands of overlapping copies made every rebuild slow).
Wade wades[WADES+1]{};
thread_local Wade* wadeView=wades;
unsigned nextWade;
// Vehicle underside: a height map of the lowest collision surface in model space, one value
// per 10 cm. A body record is the vehicle transform at one moment: under it the drift is cut
// down to the underside (sills, bumpers, the floor, a train's plough).
constexpr float SHAPE_CELL=.1f;
struct Shape {int model=-1,rail=0,source=0;float x0=0,y0=0,bottom=0,minZ=0,meanZ=0;int w=0,h=0;vector<float> z;};
constexpr int SHAPES=128;
Shape shapeTable[SHAPES];               // filled once per model, never changed afterwards
int shapeCount=0;
struct Body {float o[3],r[3],f[3],u[3];int shape;float strength;};
constexpr int BODIES=1024;
constexpr int PREVIEW=3;
Body bodies[BODIES+PREVIEW]{};
static void clearPreview(){
 for(int i=0;i<PREVIEW;i++)bodies[BODIES+i].strength=0;
}
thread_local Body* bodyView=bodies;
unsigned nextBody;
struct Blade {float x,y,z,rx,ry,rz,half,bias,power,life;};
struct Stroke {float x,y,z,power;};
struct ExhaustZone {float x,y,z,fx,fy,half;};
struct LocalEffects {
 ExhaustZone exhaust[11]{}; // player and the ten nearest vehicles
 Blade blades[768]{};
 Stroke ink[640]{};
 Stain heat[STAINS]{};
};
static LocalEffects fx,fxSnap;
static thread_local LocalEffects* effects=&fx;
static unsigned bladeCursor,inkCursor;
struct Pressure {float floor,depth;};
constexpr int PRESSURE_SIZE=129;
static Pressure sampling[PRESSURE_SIZE*PRESSURE_SIZE],published[PRESSURE_SIZE*PRESSURE_SIZE];
static int sampleX,sampleY;
static bool depthReady=false;
static float weather=1,windTravel=0;
static float liveWheel[4][4]{},wheelTime[4]{},wheelZ[4]{};
static int wheelIndex=-1;
// A generation separates uninterrupted tyre contact from a new car or a teleport.
static unsigned wheelRun[4]{};
int cacheX=1000000,cacheY=1000000;
float cacheZ;
// Footprint window: one texel per 5 cm, 76.8 m wide, centred on the player cell.
constexpr int S=1536; // 38.4 m per side from the centre, at 5 cm/texel
constexpr float TRACK_DEFAULT=30.f,TRACK_MAX=36.f;
static_assert(TRACK_MAX*20+16<=S/2);
thread_local float trackDistance=TRACK_DEFAULT;
float builtTrackDistance=TRACK_DEFAULT;
uint16_t soles[S*S];                  // low byte tyre, high byte foot
uint16_t ploughs[S*S];                // low byte trench depth, high byte bank
// up: surface normal z (1 = flat). clear: snow swept off by a train, 0..1.
// roof: the ray found a roof above this ground. baked: the surface comes from RodinaSnow.bin (build only).
// field: open ground (grass, soil) 1, rough terrain .8, paved 0, unknown (rays) .5: deep drifts grow on open ground.
struct Cell {int x=0,y=0; float z=0,cover=0,track=0; unsigned stamp=0; bool hit=false; float up=1,clear=0; bool roof=false,baked=false; float field=.5f; bool foliage=false;};
Cell grid[N*N];
struct Offset {int x,y;};
vector<Offset> order;
struct V {float x,y,z; DWORD color;};
vector<V> mesh,flakes;
// The drift mesh is rebuilt on a worker thread from a snapshot of the state below.
// Values the build reads are thread-local: the worker gets its own copy per job.
thread_local float px,py,pz,amount=0;
float rate=0,light=1,seconds=0;
thread_local float depthScale=2,driftDistance=140;                    // drift height scale (/rsnow depth): 1 = normal, up to 3
thread_local int cx,cy;
int cursor,refresh,valid; unsigned nearby;
thread_local unsigned frame;
thread_local Cell* gridView=grid;
unsigned changes=1,builtChanges=0,builtFrame=0,builds=0;
int builtCx,builtCy;float builtPz;
float builtAmount=-1;
float sat(float v){return clamp(v,0.f,1.f);}
float smooth(float v){v=sat(v);return v*v*(3-2*v);}
float noise(int x,int y){
 unsigned h=unsigned(x)*0x9e3779b9u+unsigned(y)*0x831e92adu;
 h^=h>>16;h*=0x7feb352du;h^=h>>15;return (h&65535)/65535.f;
}
Cell& at(int x,int y){return gridView[((y%N+N)%N)*N+(x%N+N)%N];}
bool known(const Cell& c,int x,int y){return c.stamp&&c.x==x&&c.y==y;}
void prepare(){
 for(int i=-R;i<=R;i++)for(int j=-R;j<=R;j++)if(i*i+j*j<=30*30)order.push_back({i,j});
 sort(order.begin(),order.end(),[](Offset a,Offset b){return a.x*a.x+a.y*a.y<b.x*b.x+b.y*b.y;});
 mesh.reserve(N*N*6+2400);
}
}
// ---------------------------------------------------------------- road mask (radar)
namespace {

int roadSize=0;
vector<uint8_t> roadAll;              // the whole radar mask, read once
float roadWest=-3000,roadNorth=3000,roadScale=1;
constexpr int RW=2048;
uint8_t roadWin[RW*RW];
int roadX0=INT_MIN,roadY0=INT_MIN;
unsigned roadVersion=0;
struct RoadView {const uint8_t* win;int x0,y0;float west,north,scale;};
uint8_t roadSnap[RW*RW];
RoadView roadSnapView{roadSnap,INT_MIN,INT_MIN,0,0,1};
unsigned roadSnapVersion=~0u;
thread_local bool useRoadSnap=false;
void roadWindow(float x,float y){
 if(roadAll.empty())return;
 float tx=(x-roadWest)*roadScale,ty=(roadNorth-y)*roadScale;
 float keep=RW/2-ROAD_REACH*roadScale-48;
 if(roadX0!=INT_MIN&&abs(tx-(roadX0+RW/2))<keep&&abs(ty-(roadY0+RW/2))<keep)return;
 roadX0=int(floorf(tx/128))*128-RW/2;roadY0=int(floorf(ty/128))*128-RW/2;
 memset(roadWin,0,sizeof roadWin);
 int c0=max(0,roadX0),c1=min(roadSize,roadX0+RW);
 if(c1>c0)for(int r=0;r<RW;r++){
   int row=roadY0+r;if(row<0||row>=roadSize)continue;
   memcpy(roadWin+r*RW+(c0-roadX0),roadAll.data()+size_t(row)*roadSize+c0,c1-c0);
 }
 ++roadVersion;++changes;
}
// 0 = open ground, ~.4 = sidewalk or yard, 1 = asphalt road (by the game radar).
float roadAt(float x,float y){
 RoadView v=useRoadSnap?roadSnapView:RoadView{roadWin,roadX0,roadY0,roadWest,roadNorth,roadScale};
 if(v.x0==INT_MIN)return 0;
 float tx=(x-v.west)*v.scale-.5f-v.x0,ty=(v.north-y)*v.scale-.5f-v.y0;
 int ix=int(floorf(tx)),iy=int(floorf(ty));
 if(ix<0||iy<0||ix>=RW-1||iy>=RW-1)return 0;
 float fx=tx-ix,fy=ty-iy;const uint8_t* p=v.win+iy*RW+ix;
 return ((p[0]*(1-fx)+p[1]*fx)*(1-fy)+(p[RW]*(1-fx)+p[RW+1]*fx)*fy)/255.f;
}
// Drift build-up allowed on a cell. Roads stay white but flat: the packed layer is the
// shader cover; cover below .46 gives no drift relief.
float roadKeep(float x,float y){
 float v=roadAt(x,y);
 float asphalt=smooth((v-.62f)/.26f),walk=smooth((v-.16f)/.24f)*(1-asphalt);
 return (1-.72f*asphalt)*(1-.3f*walk);
}
}
API int snow_roads(const char* path){
 roadAll.clear();roadAll.shrink_to_fit();roadX0=roadY0=INT_MIN;++roadVersion;++changes;
 if(!path||!*path)return 0;
 ResourceStream roadFile(path,Asset::Roads);if(!roadFile)return -1;
 char tag[4];uint32_t size=0;float west=0,north=0,span=0;
 if(roadFile.read(tag,1,4)!=4||memcmp(tag,"RSR1",4)||roadFile.read(&size,4,1)!=1||
    roadFile.read(&west,4,1)!=1||roadFile.read(&north,4,1)!=1||roadFile.read(&span,4,1)!=1||
    size<256||size>16384||!(span>100)){return -2;}
 try{roadAll.resize(size_t(size)*size);}catch(...){return -3;}
 if(roadFile.read(roadAll.data(),1,roadAll.size())!=roadAll.size()||!roadFile.complete()){roadAll.clear();return -2;}
 roadSize=int(size);roadWest=west;roadNorth=north;roadScale=size/span;
 return roadSize;
}
API float snow_road(float x,float y){roadWindow(x,y);return roadAt(x,y);}
static void finishJob();
static void resetParticles();
API float snow_delay(){return trackDelay;}
// Eased drift state per world cell (see ease()).
struct Ease {int x=INT_MIN,y=0;float z=0,a=0,m=1;bool on=false;float floor=0;};
static Ease easeRing[N*N];
static bool stillEasing=false;
API void snow_reset(){
 finishJob();
 for(auto &c:grid)c=Cell{};
 oldestContact=queuedContact=trackDelay=0;
 resetParticles();depthReady=false;fx=LocalEffects{};bladeCursor=inkCursor=0;
 memset(liveWheel,0,sizeof liveWheel);memset(wheelTime,0,sizeof wheelTime);for(auto& run:wheelRun)++run;wheelIndex=-1;weather=1;windTravel=0;for(auto& s:stains)s={};nextStain=0;
 cacheX=1000000;for(auto& t:segs)t={};nextSeg=0;for(auto& w:wades)w={};nextWade=0;for(auto& b:bodies)b={};nextBody=0;for(auto& p:prints)p={};nextPrint=freshCount=bakedPrint=0;amount=rate=seconds=0;for(auto& e:easeRing)e=Ease{};stillEasing=false;cursor=refresh=valid=frame=0;
 builtFrame=builds=0;++changes;builtAmount=-1;
 if(order.empty())prepare();
}
API void snow_mode(float level,float fall){
 if(level>=0)amount=sat(level);
 rate=clamp(fall,-1.f,1.f);++changes;
}
API float snow_tick(float x,float y,float z,float dt,float brightness){
 if(order.empty())prepare();
 dt=clamp(dt,0.f,.15f); seconds+=dt;
 windTravel+=dt*(.32f+1.22f*weather)*(.94f+.06f*sinf(seconds*.85f));
 amount=sat(amount+dt*rate/(rate<0?75.f:120.f));light=sat(brightness);
 int i=int(round(x/step)),j=int(round(y/step));
 if(i!=cx||j!=cy){cursor=0;++changes;}
 if(abs(z-pz)>6.f){for(auto& c:grid)c=Cell{};cursor=0;++changes;}
 px=x;py=y;pz=z;cx=i;cy=j;++frame;
 roadWindow(x,y);
 return amount;
}
// Query missing cells near the player first. Refresh a few older cells for streamed objects.
API int snow_query(float* xy,int background){
 if(background==2){
   auto d=order[nearby++%128];xy[0]=(cx+d.x)*step;xy[1]=(cy+d.y)*step;return 1;
 }
 for(size_t k=0;k<order.size();k++){
   if(!background && cursor>=int(order.size()))return 0;
   auto d=order[background?refresh++%order.size():cursor++];
   int x=cx+d.x,y=cy+d.y;auto& c=at(x,y);
   if(known(c,x,y)&&(!background||frame-c.stamp<(c.hit?180u:40u)))continue;
   xy[0]=x*step;xy[1]=y*step;return 1;
 }
 return 0;
}
API void snow_sample(float x,float y,float z,float up,int roof,int road){
 int i=int(round(x/step)),j=int(round(y/step));auto& c=at(i,j);
 bool was=known(c,i,j);
 bool same=was&&abs(c.z-z)<.25f;
 float old=same?c.track:0;
 bool ok=up>.48f&&isfinite(z);
 Cell next{i,j,z,ok&&!roof?smooth((up-.48f)*2.6f)*(road?.64f:1.f):0.f,old,frame,ok};
 if(road==2){next.field=1;next.cover=ok&&!roof?smooth((up-.48f)*2.6f):0;}
 next.foliage=road==3;next.up=ok?min(1.f,up):1.f;next.clear=same?c.clear:0.f;next.roof=ok&&roof;
 if(!was||c.foliage!=next.foliage||c.field!=next.field||c.hit!=next.hit||c.roof!=next.roof||abs(c.z-next.z)>.02f||abs(c.cover-next.cover)>.01f)++changes;
 c=next;
}
static void trackCell(float x,float y,float z,float width){
 int a=int(round(x/step)),b=int(round(y/step));
 for(int i=a-1;i<=a+1;i++)for(int j=b-1;j<=b+1;j++){
   auto &c=at(i,j);if(!known(c,i,j)||!c.hit||abs(c.z-z)>2.2f)continue;
   c.track=max(c.track,sat(1.f-hypotf(x-i*step,y-j*step)/max(.5f,width*3)));
 }
}
static bool onSnow(float x,float y,float z){
 int a=int(round(x/step)),b=int(round(y/step));auto &c=at(a,b);
 return !(known(c,a,b)&&c.hit&&(abs(c.z-z)>.65f||c.cover<=0));
}
// CAutomobile wheel frames, local modelling matrix translation.
// Transform each offset with the current vehicle pose, avoiding a stale world matrix.
API int snow_axles(unsigned car,float* points){
 if(!car||!points)return 0;
 __try{
   auto vehicle=(BYTE*)car;
   if(*(int*)(vehicle+0x590)!=0)return 0;
   const int nodes[4]={7,5,4,2}; // LB, LF, RB, RF
   for(int i=0;i<4;i++){
     auto frame=((BYTE**)(vehicle+0x648))[nodes[i]];
     if(!frame)return 0;
     auto pos=(float*)(frame+0x40);
     float x=pos[0],y=pos[1];
     if(!(x*(i<2?-1:1)>.14f&&abs(x)<2.5f&&abs(y)<6.f))return 0;
     points[2*i]=x;points[2*i+1]=y;
   }
   return points[3]>points[1]+.6f&&points[7]>points[5]+.6f;
 }__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
API void snow_wheel(int index){wheelIndex=index;}
API void snow_weather(float speed){weather=clamp(speed,0.f,2.5f);}
API float snow_depth_at(float x,float y,float z){
 if(!depthReady||!amount)return 0;
 int i=int(roundf((x-sampleX*step)*5))+PRESSURE_SIZE/2,j=int(roundf((y-sampleY*step)*5))+PRESSURE_SIZE/2;
 if(i<0||j<0||i>=PRESSURE_SIZE||j>=PRESSURE_SIZE)return 0;
 auto v=published[j*PRESSURE_SIZE+i];return abs(v.floor-z)<.85f?v.depth:0;
}
API void snow_blade(float x,float y,float z,float rx,float ry,float rz,float half,float bias,float power){
 if(!amount||power<=0||half<.25f||half>5)return;
 fx.blades[bladeCursor++%768]={x,y,z,rx,ry,rz,half,clamp(bias,-1.f,1.f),sat(power),1};
 ++changes;contact();
}
API void snow_ink(float x,float y,float z){
 if(amount<=0)return;
 fx.ink[inkCursor++%640]={x,y,z,1};++changes;
}
// Wheel track from the previous wheel contact to the current one.
API void snow_track(float x0,float y0,float z0,float x1,float y1,float z1,float width){
 if(amount<=0)return;
 float len=hypotf(x1-x0,y1-y0);
 if(len>14.f||abs(z1-z0)>=3.f)return;
 // Bound the raster area and check intermediate contact on slopes even at low FPS.
 if(len>1.5f){
   int n=int(ceilf(len/1.5f));
   float a=x0,b=y0,c=z0;
   for(int j=1;j<=n;j++){
     float t=float(j)/n,x=x0+(x1-x0)*t,y=y0+(y1-y0)*t,z=z0+(z1-z0)*t;
     snow_track(a,b,c,x,y,z,width);
     a=x;b=y;c=z;
   }
   return;
 }
 if(!onSnow(x1,y1,z1))return;
 if(wheelIndex>=0&&wheelIndex<4){
   int i=wheelIndex;auto& w=liveWheel[i];
   if(wheelTime[i]<=0||seconds-wheelTime[i]>.22f||hypotf(w[2]-x0,w[3]-y0)>.12f){
     ++wheelRun[i];w[0]=x0;w[1]=y0;
   }
   w[2]=x1;w[3]=y1;wheelTime[i]=seconds;wheelZ[i]=z1;
 }
 int& slot=wheelBins[binKey(int(round(x1*8)),int(round(y1*8)),int(round(atan2f(y1-y0,x1-x0)*4)))&32767];
 auto& prev=segs[slot];
 if(prev.strength>0&&abs(prev.x1-x1)<.075f&&abs(prev.y1-y1)<.075f&&abs(prev.z1-z1)<.08f&&
    abs(prev.x0-x0)<.08f&&abs(prev.y0-y0)<.08f&&abs(prev.radius-width)<.02f)prev.strength=0;
 slot=nextSeg++%SEGS;contact();
 segs[slot]={x0,y0,z0,x1,y1,z1,clamp(width,.08f,.24f),1.f};
 int n=max(1,int(len/.4f));
 for(int k=0;k<=n;k++){float t=float(k)/n;trackCell(x0+(x1-x0)*t,y0+(y1-y0)*t,z0+(z1-z0)*t,width);}
 ++changes;
}
// Compatibility: a single wheel contact point, or a wide wear mark (width >= .5).
API void snow_mark(float x,float y,float z,float width){
 if(width<.5f){snow_track(x,y,z,x,y,z,width);return;}
 trackCell(x,y,z,width);++changes;
}
// A walking ped ploughs a furrow: (x0,y0)-(x1,y1) on ground z, s0 = path length at the start.
// The furrow depth follows the drift height, so it only shows in deep snow.
API void snow_wade(float x0,float y0,float x1,float y1,float z,float s0){
 if(amount<=0||(!onSnow(x1,y1,z)&&!onSnow(x0,y0,z)))return;
 if(hypotf(x1-x0,y1-y0)>2.f){x0=x1;y0=y1;}
 if(abs(x1-px)<1.5f&&abs(y1-py)<1.5f)contact();
 // Continue the last segment while the path stays straight: each furrow texel is then
 // drawn by a couple of segments instead of a dozen 10 cm pieces (the rebuild cost).
 if(nextWade){
   Wade& w=wades[(nextWade-1)%WADES];
   float ax=w.x1-w.x0,ay=w.y1-w.y0,bx=x1-x0,by=y1-y0,la=hypotf(ax,ay),lb=hypotf(bx,by);
   if(w.strength>.99f&&w.x1==x0&&w.y1==y0&&abs(w.z-z)<.1f&&seconds-w.born<1.f&&
     la>1e-3f&&la+lb<.6f&&ax*bx+ay*by>.985f*la*lb){w.x1=x1;w.y1=y1;++changes;return;}
 }
 wades[nextWade++%WADES]={x0,y0,x1,y1,z,s0,1.f,seconds};++changes;
}
// The cut ahead of the running player; a zero-length segment removes it.
API void snow_wade_lead(float x0,float y0,float x1,float y1,float z,float s0){
 Wade& w=wades[WADES];
 if(amount<=0||(x0==x1&&y0==y1)||hypotf(x1-x0,y1-y0)>2.f||(!onSnow(x1,y1,z)&&!onSnow(x0,y0,z))){
   if(w.strength>0){w.strength=0;++changes;}
   return;
 }
 if(abs(x1-px)<1.5f&&abs(y1-py)<1.5f)contact();
 w={x0,y0,x1,y1,z,s0,1.f,seconds};++changes;
}
// Yellow snow: where a ped relieves himself (/piss). A small list of spots, drawn by the shader.
API void snow_stain(float x,float y,float z,float add){
 if(amount<=0)return;
 ++changes;
 for(auto& s:stains)if(s.amount>0&&abs(s.z-z)<1.f&&hypotf(s.x-x,s.y-y)<.22f){
   // The spot grows towards the newest hit.
   float k=add/max(.05f,s.amount+add);s.x+=(x-s.x)*k*.5f;s.y+=(y-s.y)*k*.5f;
   s.amount=min(1.f,s.amount+add);return;
 }
 stains[nextStain++%STAINS]={x,y,z,min(1.f,add)};
}
API void snow_track_distance(float m){trackDistance=clamp(m,10.f,TRACK_MAX);++changes;}
API void snow_distance(float m){driftDistance=clamp(m,60.f,140.f);++changes;}
API void snow_depth(float k){depthScale=clamp(k,0.f,3.f);++changes;}
// ---------------------------------------------------------------- vehicle bodies
// GTA SA 1.0: CModelInfo::ms_modelInfoPtrs, CBaseModelInfo::m_pColModel (+0x14),
// CColModel::m_boundBox (+0), m_pColData (+0x2C). The copy is made under SEH: any bad pointer
// gives up and the caller falls back to the model box.
// out: kind (0 sphere, 1 box, 2 triangle) followed by 4, 6 or 9 floats.
static int readCollision(int model,float* box,float* out,int room){
 auto base=(BYTE*)GetModuleHandleW(nullptr);
 if(uintptr_t(base)!=0x400000||model<=0||model>=20000)return -1;
 int used=0;
 __try{
   auto dos=(IMAGE_DOS_HEADER*)base;
   auto nt=(IMAGE_NT_HEADERS32*)(base+dos->e_lfanew);
   if(dos->e_magic!=IMAGE_DOS_SIGNATURE||nt->Signature!=IMAGE_NT_SIGNATURE||nt->OptionalHeader.SizeOfImage<0xA9B0C8-0x400000+80000)return -1;
   BYTE* info=((BYTE**)0xA9B0C8)[model];
   if(!info)return -2;
   BYTE* col=*(BYTE**)(info+0x14);
   if(!col)return -2;
   for(int i=0;i<6;i++)box[i]=((float*)col)[i];
   BYTE* data=*(BYTE**)(col+0x2C);
   if(!data)return -3;
   unsigned spheres=*(uint16_t*)data,boxes=*(uint16_t*)(data+2),tris=*(uint16_t*)(data+4);
   BYTE *sp=*(BYTE**)(data+8),*bx=*(BYTE**)(data+12),*vx=*(BYTE**)(data+0x14),*tr=*(BYTE**)(data+0x18);
   if(spheres&&sp)for(unsigned i=0;i<spheres&&used+5<=room;i++){
     float* s=(float*)(sp+i*20);out[used++]=0;for(int k=0;k<4;k++)out[used++]=s[k];
   }
   if(boxes&&bx)for(unsigned i=0;i<boxes&&used+7<=room;i++){
     float* b=(float*)(bx+i*28);out[used++]=1;for(int k=0;k<6;k++)out[used++]=b[k];
   }
   if(tris&&tr&&vx)for(unsigned i=0;i<tris&&used+10<=room;i++){
     uint16_t* t=(uint16_t*)(tr+i*8);out[used++]=2;
     for(int k=0;k<3;k++){int16_t* p=(int16_t*)(vx+t[k]*6);for(int a=0;a<3;a++)out[used++]=p[a]/128.f;}
   }
 }__except(EXCEPTION_EXECUTE_HANDLER){return -4;}
 return used;
}
static void shapeMin(Shape& s,int i,int j,float z){
 if(i<0||j<0||i>=s.w||j>=s.h||!(z>-50&&z<50))return;
 float& v=s.z[j*s.w+i];v=min(v,z);
}
static void shapeTriangle(Shape& s,const float* p){
 const float *a=p,*b=p+3,*c=p+6;
 for(int k=0;k<3;k++)shapeMin(s,int((p[k*3]-s.x0)/SHAPE_CELL),int((p[k*3+1]-s.y0)/SHAPE_CELL),p[k*3+2]);
 float bx=b[0]-a[0],by=b[1]-a[1],dx=c[0]-a[0],dy=c[1]-a[1],det=bx*dy-by*dx;
 if(abs(det)<1e-6f)return;
 int i0=max(0,int((min({a[0],b[0],c[0]})-s.x0)/SHAPE_CELL)),i1=min(s.w-1,int((max({a[0],b[0],c[0]})-s.x0)/SHAPE_CELL));
 int j0=max(0,int((min({a[1],b[1],c[1]})-s.y0)/SHAPE_CELL)),j1=min(s.h-1,int((max({a[1],b[1],c[1]})-s.y0)/SHAPE_CELL));
 for(int j=j0;j<=j1;j++)for(int i=i0;i<=i1;i++){
   float u=s.x0+(i+.5f)*SHAPE_CELL-a[0],v=s.y0+(j+.5f)*SHAPE_CELL-a[1];
   float q=(u*dy-v*dx)/det,r=(v*bx-u*by)/det;
   if(q<-.02f||r<-.02f||q+r>1.02f)continue;
   shapeMin(s,i,j,a[2]+q*(b[2]-a[2])+r*(c[2]-a[2]));
 }
}
// dims: model box min xyz, max xyz from the script (getModelDimensions), used to check the
// collision we read and as the fallback shape.
static int makeShape(int model,const float* dims,int rail){
 for(int i=0;i<shapeCount;i++)if(shapeTable[i].model==model&&shapeTable[i].rail==rail)return i;
 if(shapeCount>=SHAPES)return -1;
 bool dimsOk=dims&&dims[3]>dims[0]+.2f&&dims[4]>dims[1]+.2f&&dims[5]>dims[2]&&dims[3]-dims[0]<12&&dims[4]-dims[1]<40;
 static float prims[60000];float box[6]={};
 int n=readCollision(model,box,prims,60000);
 bool fromCol=n>0;
 if(fromCol&&dimsOk)for(int k=0;k<6;k++)if(abs(box[k]-dims[k])>.05f)fromCol=false;
 if(fromCol&&!dimsOk){
   dimsOk=box[3]>box[0]+.2f&&box[4]>box[1]+.2f&&box[3]-box[0]<12&&box[4]-box[1]<40;
   dims=box;
 }
 if(!dimsOk)return -1;
 Shape s;s.model=model;s.rail=rail;s.source=fromCol?1:2;
 s.x0=dims[0];s.y0=dims[1];s.bottom=dims[2];
 s.w=max(1,int(ceilf((dims[3]-dims[0])/SHAPE_CELL)));s.h=max(1,int(ceilf((dims[4]-dims[1])/SHAPE_CELL)));
 s.z.assign(size_t(s.w)*s.h,1e9f);
 if(fromCol){
   for(int k=0;k<n;){
     int kind=int(prims[k++]);
     if(kind==0){
       float x=prims[k],y=prims[k+1],z=prims[k+2],r=prims[k+3];k+=4;
       if(!(r>0&&r<20))continue;
       int i0=int((x-r-s.x0)/SHAPE_CELL),i1=int((x+r-s.x0)/SHAPE_CELL),j0=int((y-r-s.y0)/SHAPE_CELL),j1=int((y+r-s.y0)/SHAPE_CELL);
       for(int j=j0;j<=j1;j++)for(int i=i0;i<=i1;i++){
         float dx=s.x0+(i+.5f)*SHAPE_CELL-x,dy=s.y0+(j+.5f)*SHAPE_CELL-y,d2=r*r-dx*dx-dy*dy;
         if(d2>0)shapeMin(s,i,j,z-sqrtf(d2));
       }
     }else if(kind==1){
       const float* b=prims+k;k+=6;
       for(int j=int((b[1]-s.y0)/SHAPE_CELL);j<=int((b[4]-s.y0)/SHAPE_CELL);j++)
       for(int i=int((b[0]-s.x0)/SHAPE_CELL);i<=int((b[3]-s.x0)/SHAPE_CELL);i++)shapeMin(s,i,j,b[2]);
     }else{shapeTriangle(s,prims+k);k+=9;}
   }
 }else{
   // No collision: a flat floor 20 cm above the box bottom, rising towards the bumpers.
   float cxm=(dims[0]+dims[3])*.5f,cym=(dims[1]+dims[4])*.5f,hw=(dims[3]-dims[0])*.5f,hl=(dims[4]-dims[1])*.5f;
   for(int j=0;j<s.h;j++)for(int i=0;i<s.w;i++){
     float x=s.x0+(i+.5f)*SHAPE_CELL-cxm,y=s.y0+(j+.5f)*SHAPE_CELL-cym;
     if(abs(x)>hw*.9f)continue;
     float end=smooth((abs(y)/hl-.72f)/.28f);
     s.z[j*s.w+i]=dims[2]+.2f+.14f*end;
   }
 }
 if(rail){
   // A train sweeps the track bed between and just outside the rails down to the ballast.
   for(int j=0;j<s.h;j++)for(int i=0;i<s.w;i++){
     float x=s.x0+(i+.5f)*SHAPE_CELL;
     if(abs(x)<.95f)s.z[j*s.w+i]=-100.f;
   }
 }
 double sum=0;int cnt=0;s.minZ=1e9f;
 for(float z:s.z)if(z<1e8f){s.minZ=min(s.minZ,max(z,s.bottom));sum+=max(z,s.bottom);cnt++;}
 if(!cnt)return -1;
 s.meanZ=float(sum/cnt);
 shapeTable[shapeCount]=std::move(s);
 MemoryBarrier();   // the worker reads entries below shapeCount
 return shapeCount++;
}
// xf: origin, right, forward, up (world, 12 floats). rail: 1 for trains.
// Returns 1 (shape from collision) or 2 (box shape) when recorded, 0 when not on snow, -1 without a shape.
API int snow_body(int model,const float* dims,const float* xf,int rail){
 if(amount<=0||!xf)return 0;
 int id=makeShape(model,dims,rail?1:0);
 if(id<0)return -1;
 const Shape& s=shapeTable[id];
 float ground=xf[2]+xf[11]*s.bottom;
 if(!onSnow(xf[0],xf[1],ground))return 0;
 Body b{};
 for(int k=0;k<3;k++){b.o[k]=xf[k];b.r[k]=xf[3+k];b.f[k]=xf[6+k];b.u[k]=xf[9+k];}
 b.shape=id;b.strength=1;
 int& slot=bodyBins[binKey(int(round(xf[0]*2)),int(round(xf[1]*2)),id)&8191];
 auto& prev=bodies[slot];
 if(prev.strength>0&&prev.shape==id&&abs(prev.o[0]-xf[0])<.32f&&abs(prev.o[1]-xf[1])<.32f&&
    abs(prev.o[2]-xf[2])<.06f&&abs(prev.f[0]-b.f[0])<.06f&&abs(prev.f[1]-b.f[1])<.06f&&
    abs(prev.f[2]-b.f[2])<.03f&&abs(prev.r[2]-b.r[2])<.03f)prev.strength=0;
 if(nextBody>96&&!rail){
   for(int n=0;n<BODIES;n++){
     auto& old=bodies[n];
     if(old.strength<=0||old.shape!=id||abs(old.o[0]-xf[0])>.65f||abs(old.o[1]-xf[1])>.65f)continue;
     float dx=old.o[0]-xf[0],dy=old.o[1]-xf[1];
     if(abs(dx*b.r[0]+dy*b.r[1])<.09f&&abs(old.o[2]-xf[2])<.04f&&
        abs(old.f[0]-b.f[0])+abs(old.f[1]-b.f[1])<.055f&&
        abs(old.r[2]-b.r[2])+abs(old.f[2]-b.f[2])<.03f&&
        dx*dx+dy*dy<.025f)old.strength=0;
   }
 }
 slot=nextBody++%BODIES; bodies[slot]=b;++changes;
 if(rail){
   // The track bed loses its cover too, cell by cell along the whole train.
   float rl=hypotf(b.r[0],b.r[1]),fl=hypotf(b.f[0],b.f[1]);
   if(rl>.2f&&fl>.2f){
     float rx=b.r[0]/rl,ry=b.r[1]/rl,fx=b.f[0]/fl,fy=b.f[1]/fl;
     float y1=s.y0+s.h*SHAPE_CELL;
     for(float ly=s.y0;ly<=y1;ly+=.4f){
       float x=b.o[0]+b.f[0]*ly+b.u[0]*s.bottom,y=b.o[1]+b.f[1]*ly+b.u[1]*s.bottom,z=b.o[2]+b.f[2]*ly+b.u[2]*s.bottom;
       int a=int(round(x/step)),c=int(round(y/step));
       for(int j=c-2;j<=c+2;j++)for(int i=a-2;i<=a+2;i++){
         auto& cell=at(i,j);
         if(!known(cell,i,j)||!cell.hit||abs(cell.z-z)>1.5f)continue;
         float dx=i*step-x,dy=j*step-y;
         if(abs(dx*fx+dy*fy)>.45f)continue;
         float w=sat((1.5f-abs(dx*rx+dy*ry))/.6f);
         if(w>cell.clear){cell.clear=w;}
       }
     }
   }
 }
 return s.source;
}
namespace {
V verts[N*N];bool good[N*N];
float groundZ[N*N],slopeTan[N*N];
bool roadside[N*N],mappedOpen[N*N];
// Height difference two cells may have and still be one continuous surface: a little noise
// plus what their own slope explains over a (diagonal) cell. More than that is a step, a curb
// or a stair riser: the drift sheet must not be stretched across it.
float stepLimit(int a,int b){
 float limit=max((roadside[a]||roadside[b])?.29f:.12f,.12f+1.14f*max(slopeTan[a],slopeTan[b]));
 float rise=abs(groundZ[a]-groundZ[b]);
 if(rise<=limit||rise>.30f)return limit;
 if(mappedOpen[a]&&mappedOpen[b])return .30f;
 // A single curb has a flat landing on both sides. Never extend this
 // allowance along a staircase, or over an unknown part of the map.
 int d=b-a,l=a-d,r=b+d;
 if(l<0||r<0||l>=N*N||r>=N*N||abs(l%N-a%N)>1||abs(r%N-b%N)>1)return limit;
 if(good[l]&&good[r]&&abs(groundZ[l]-groundZ[a])<.075f&&abs(groundZ[r]-groundZ[b])<.075f)return .30f;
 return limit;
}
bool broken(int a,int b){return abs(groundZ[a]-groundZ[b])>stepLimit(a,b);}
bool usable(int i,int j,int k){
 if(!good[i]||!good[j]||!good[k])return false;
 auto &a=verts[i],&b=verts[j],&c=verts[k];
 if(!((a.color|b.color|c.color)>>24))return false;
 if(broken(i,j)||broken(j,k)||broken(i,k))return false;
 float g0=groundZ[i],g1=groundZ[j],g2=groundZ[k];
 return max({g0,g1,g2})-min({g0,g1,g2})<=.65f&&max({a.z,b.z,c.z})-min({a.z,b.z,c.z})<=1.3f*max(1.f,depthScale);
}
void triangle(vector<V>& mesh,int i,int j,int k){mesh.push_back(verts[i]);mesh.push_back(verts[j]);mesh.push_back(verts[k]);}
}
#include "snowVS.h"
#include "snowPS.h"
#include "snowMist.h"
struct Tile {vector<V> v;float x,y,z,r,hx,hy,hz;unsigned id,parent,first;float ox=0,oy=0,oz=0;bool origin=false,mountain=false;int partner=-1,nextModel=-1;unsigned lastVisible=0;mutable int preferred=0;};
struct Chunk {bool mountain=false;int first=0,count=0;float x=0,y=0,z=0,hx=0,hy=0,hz=0,r=0;UINT verts=0;IDirect3DVertexBuffer9* vb=nullptr;unsigned used=0;};
static unsigned char resident[65536],residentSeen[65536];
// Require consecutive misses before removing a previously loaded surface.
static bool streamVisible(unsigned char& grace,bool found){
 if(found){grace=2;return true;}
 if(!grace)return false;
 --grace;return true;
}
static unsigned char modelGrace[65536];
static thread_local unsigned char* residentView=resident;
static bool residentPending=false;
static float boxDist2(float x0,float y0,float z0,float hx,float hy,float hz,float x,float y,float z){
 float a=max(0.f,abs(x0-x)-hx),b=max(0.f,abs(y0-y)-hy),c=max(0.f,abs(z0-z)-hz);
 return a*a+b*b+c*c;
}
static bool inRange(const Tile& t,float x,float y,float z,float range=MOUNTAIN_RANGE){
 if(!t.mountain)range=min(range,FAR_RANGE);
 return boxDist2(t.x,t.y,t.z,t.hx,t.hy,t.hz,x,y,z)<=range*range;
}
static vector<Tile> tiles;
static vector<Chunk> chunks;
// Match the rendered instance, not all copies of the same model across the map.
static int firstModel[65536];
static unsigned frameNumber=1;
static void markVisible(unsigned id,float x,float y,float z){
 if(tiles.empty())return;
 for(int i=firstModel[id];i>=0;i=tiles[i].nextModel){
   Tile& t=tiles[i];
   if(abs(x-t.ox)<1.5f&&abs(y-t.oy)<1.5f&&abs(z-t.oz)<3.f)t.lastVisible=frameNumber;
 }
}
static bool showSurface(const Tile& t,float x,float y,float z){

 if(t.partner<0)return (t.lastVisible&&frameNumber-t.lastVisible<=6)||(resident[t.id]==1&&!(t.parent&&resident[t.parent]==1));
 const auto& other=tiles[t.partner];
 const auto& nearTile=t.parent?other:t;
 const auto& farTile=t.parent?t:other;
 // A missing render list during fast movement must not undo the last observed
 // switch. An explicit new selection wins immediately, even before refresh().
 auto age=[](const Tile& a){return a.lastVisible?frameNumber-a.lastVisible:UINT_MAX;};
 unsigned n=age(nearTile),f=age(farTile);
 if(min(n,f)<=6){
   if(n!=f)nearTile.preferred=n<f?1:-1;
   return t.parent?f<=n:n<=f;
 }
 bool detail=resident[nearTile.id]==1,lod=resident[farTile.id]==1;
 if(!detail&&!lod)return false;
 if(detail&&lod&&nearTile.mountain){
   // Keep the last selection inside the transition band if the client's
   // render list is unavailable. A real visibility event always wins.
   float radius=300.f+20.f*nearTile.preferred;
   detail=boxDist2(nearTile.ox,nearTile.oy,nearTile.oz,0,0,0,x,y,z)<=radius*radius;
   nearTile.preferred=detail?1:-1;
 }
 return t.parent?!detail:detail;
}
// Is the map instance of each tile still in the game world? The server may remove buildings
// (RemoveBuildingForPlayer) and put its own objects there: the snow of a removed building would
// hang in the air. Indexed like tiles; 1 = present (also when the check is not possible).
static vector<unsigned char> present,presentSnap,instanceGrace;
static thread_local const unsigned char* presentView=nullptr;
static thread_local size_t presentCount=0;
static bool tilePresent(int k){return !presentView||k<0||size_t(k)>=presentCount||presentView[k];}
static int presenceState=0;            // 0 not checked yet, 1 working, -1 disabled (pools unreadable)
static int presentMissing=0;
struct Inst {int model;float x,y,z;};
// CObject is 0x17C bytes in GTA SA 1.0 but larger on this client (0x19C, a mod adds fields).
// The size is found once from the pool: the slot size at which used slots start with the
// CObject vtable (0x866F60). 0 while the pool is empty or unreadable.
static int objectStride(){
 static int known=0;
 if(known)return known;
 __try{
   BYTE* pool=*(BYTE**)0xB7449C;if(!pool)return 0;
   BYTE* data=*(BYTE**)pool;BYTE* flags=*(BYTE**)(pool+4);int size=*(int*)(pool+8);
   if(!data||!flags||size<=0||size>100000)return 0;
   int best=0,bestHits=0,used=0;
   for(int stride=0x17C;stride<=0x240;stride+=4){
     int hits=0;used=0;
     for(int i=0;i<size&&used<48;i++){
       if(flags[i]&0x80)continue;used++;
       if(*(DWORD*)(data+size_t(i)*stride)==0x866F60)hits++;
     }
     if(hits>bestHits){bestHits=hits;best=stride;}
   }
   if(used>=4&&bestHits*10>=used*9)known=best;
 }__except(EXCEPTION_EXECUTE_HANDLER){}
 return known;
}
// GTA SA 1.0: CPools building (0xB74498), object (0xB7449C), dummy (0xB744A0). CPool: objects,
// flags (0x80 = free slot), size. CEntity: CMatrix* at +0x14 (position at +0x30) else the simple
// transform at +4; model index (int16) at +0x22. Read under SEH, as the collision.
static int readEntities(vector<Inst>& out,const unsigned char* wanted){
 auto base=(BYTE*)GetModuleHandleW(nullptr);
 if(uintptr_t(base)!=0x400000)return -1;
 struct Pool {uintptr_t at;unsigned size;};
 int objects=objectStride();if(!objects)return 0;
 const Pool pools[3]={{0xB74498,0x38},{0xB7449C,unsigned(objects)},{0xB744A0,0x38}};
 int seen=0;
 __try{
   auto nt=(IMAGE_NT_HEADERS32*)(base+((IMAGE_DOS_HEADER*)base)->e_lfanew);
   if(nt->OptionalHeader.SizeOfImage<0xB744A0-0x400000+4)return -1;
   for(auto& p:pools){
     BYTE* pool=*(BYTE**)p.at;
     if(!pool)continue;
     BYTE* objects=*(BYTE**)pool;BYTE* flags=*(BYTE**)(pool+4);int size=*(int*)(pool+8);
     if(!objects||!flags||size<=0||size>500000)return -2;
     for(int i=0;i<size;i++){
       if(flags[i]&0x80)continue;
       BYTE* e=objects+size_t(i)*p.size;
       int model=*(int16_t*)(e+0x22);
       seen++;
       if(model<=0||model>=65536||!wanted[model])continue;
       BYTE* m=*(BYTE**)(e+0x14);
       float* pos=m?(float*)(m+0x30):(float*)(e+4);
       out.push_back({model,pos[0],pos[1],pos[2]});
     }
   }
 }__except(EXCEPTION_EXECUTE_HANDLER){return -3;}
 return seen;
}
static void checkPresence(float x,float y,float z){
 if(presenceState<0||tiles.empty())return;
 static vector<Inst> found;found.clear();
 static unsigned char wanted[65536];memset(wanted,0,sizeof wanted);
 bool any=false;
 for(auto& t:tiles)if(t.origin&&inRange(t,x,y,z)){wanted[t.id]=1;any=true;}
 if(!any)return;
 int seen=readEntities(found,wanted);
 if(seen<=0){presenceState=-1;fill(present.begin(),present.end(),1);++changes;return;}
 sort(found.begin(),found.end(),[](const Inst& a,const Inst& b){return a.model<b.model;});
 int checked=0,missing=0;bool changed=false;
 for(size_t k=0;k<tiles.size();k++){
   auto& t=tiles[k];
   if(!t.origin||!inRange(t,x,y,z))continue;
   auto it=lower_bound(found.begin(),found.end(),Inst{int(t.id),0,0,0},[](const Inst& a,const Inst& b){return a.model<b.model;});
   bool here=false;
   for(;it!=found.end()&&it->model==int(t.id)&&!here;++it)
     here=abs(it->x-t.ox)<1.5f&&abs(it->y-t.oy)<1.5f&&abs(it->z-t.oz)<3.f;
   checked++;if(!here)missing++;
   here=streamVisible(instanceGrace[k],here);
   if(present[k]!=(here?1:0)){present[k]=here?1:0;changed=true;}
 }
 // Most instances must be found, or the pool layout is not the one we know: keep everything.
 if(checked>40&&missing*2>checked){presenceState=-1;fill(present.begin(),present.end(),1);++changes;return;}
 presenceState=1;presentMissing=missing;
 if(changed)++changes;
}
namespace {void scanObjects(float x,float y,float z,bool quick=false);}
// The controller fills 1/0 for the returned ids. The drift mesh is rebuilt only if the loaded set changed.
API unsigned char* snow_models(float x,float y,float z,unsigned* ids,int* count){
 memset(resident,0,sizeof(resident));*count=0;
 for(auto &t:tiles)if(!resident[t.id]&&inRange(t,x,y,z)){
   resident[t.id]=2;ids[(*count)++]=t.id;
 }
 residentPending=true;
 static unsigned calls=0;
 if(calls%4==0)checkPresence(x,y,z);
 if(calls%4==2)scanObjects(x,y,z);
 calls++;
 return resident;
}
// Diagnostics for /rsnow here: tiles with a triangle over (x,y) within 40 m of height.
// out: per tile id, parent, resident, present, min z, max z. Returns the count.
API int snow_probe(float x,float y,float z,float* out,int room){
 int n=0;
 for(size_t k=0;k<tiles.size()&&n<room;k++){
   auto& t=tiles[k];
   if(abs(t.x-x)>t.hx||abs(t.y-y)>t.hy)continue;
   float lo=1e9f,hi=-1e9f;
   for(size_t i=0;i<t.v.size();i+=3){
     const V &a=t.v[i],&b=t.v[i+1],&c=t.v[i+2];
     float bx=b.x-a.x,by=b.y-a.y,dx=c.x-a.x,dy=c.y-a.y,det=bx*dy-by*dx;
     if(abs(det)<1e-6f)continue;
     float u=x-a.x,v=y-a.y,q=(u*dy-v*dx)/det,r=(v*bx-u*by)/det;
     if(q<0||r<0||q+r>1)continue;
     float h=a.z+q*(b.z-a.z)+r*(c.z-a.z);
     if(abs(h-z)>40)continue;
     lo=min(lo,h);hi=max(hi,h);
   }
   if(lo>hi)continue;
   float* o=out+n*6;o[0]=float(t.id);o[1]=float(t.parent);o[2]=resident[t.id];o[3]=tilePresent(int(k))?1.f:0.f;o[4]=lo;o[5]=hi;n++;
 }
 return n;
}
API int snow_presence(int* missing){if(missing)*missing=presentMissing;return presenceState;}
// ---------------------------------------------------------------- server objects
// Objects created by the server (CreateObject: event mappings, slopes, grass plates, floors) are
// not in the map files, so RodinaSnow.bin has no snow for them and only the rays (24 m) saw them.
// Their surface is taken from the collision model the game keeps in memory (GTA SA 1.0, the same
// layout as the vehicle bodies): once a second the object pool is read, every resting object
// with a collision mesh gives its upward faces as snow cover, and the drift build uses them as
// ground. Faces under another face of these objects (a floor under a roof) stay bare.
namespace {
// These moving rims have a solid collision envelope, not a walkable deck.
static bool wheelRide(int id){
 switch(id){
 case 17415:case 17488:case 15707:case 6132:case 6133:
 case 10187:case 10188:case 18877:case 18878:case 18879:case 19316:return true;
 default:return false;
 }
}
struct DynModel {int model=-1;bool ok=false;float size=0;vector<float> tri;vector<uint8_t> surf;};
vector<DynModel> dynModels;
struct DynObj {int model;float m[12];};          // right, forward, up, position
vector<DynObj> dynSeen,dynLast;
vector<V> dynVerts;                               // world triangles, as the .bin tiles
vector<V> dynSnap;
thread_local const vector<V>* dynView=&dynVerts;
unsigned dynVersion=1,dynSnapVersion=0;
thread_local unsigned dynBuiltVersion=0;
bool dynOn=true;int dynState=0,dynObjects=0;     // 1 working, -1 pool unreadable
struct BakedInst {int model;float x,y,z;};
vector<BakedInst> bakedInst;
// Collision of one model: triangles (9 floats) and boxes as 12 triangles, with the surface type.
float colBuf[9*30000];uint8_t colSurf[30000];
int readColTris(int model,float* box){
 auto base=(BYTE*)GetModuleHandleW(nullptr);
 if(uintptr_t(base)!=0x400000||model<=0||model>=20000)return -1;
 int n=0;
 __try{
   BYTE* info=((BYTE**)0xA9B0C8)[model];if(!info)return -2;
   BYTE* col=*(BYTE**)(info+0x14);if(!col)return -2;
   for(int i=0;i<6;i++)box[i]=((float*)col)[i];
   BYTE* data=*(BYTE**)(col+0x2C);if(!data)return -3;
   unsigned boxes=*(uint16_t*)(data+2),tris=*(uint16_t*)(data+4);
   BYTE *bx=*(BYTE**)(data+12),*vx=*(BYTE**)(data+0x14),*tr=*(BYTE**)(data+0x18);
   if(tris&&tr&&vx)for(unsigned i=0;i<tris&&n<30000;i++){
     uint16_t* t=(uint16_t*)(tr+i*8);
     for(int k=0;k<3;k++){int16_t* p=(int16_t*)(vx+t[k]*6);for(int a=0;a<3;a++)colBuf[n*9+k*3+a]=p[a]/128.f;}
     colSurf[n++]=*(uint8_t*)(tr+i*8+6);
   }
   if(boxes&&bx)for(unsigned i=0;i<boxes&&n+12<=30000;i++){
     float* b=(float*)(bx+i*28);uint8_t s=*(uint8_t*)(bx+i*28+24);
     float x[2]={b[0],b[3]},y[2]={b[1],b[4]},z[2]={b[2],b[5]};
     // Top and bottom faces only: the sides never carry snow, the bottom shelters what is below.
     for(int f=0;f<2;f++){
       float h=z[f];
       float q[4][3]={{x[0],y[0],h},{x[1],y[0],h},{x[1],y[1],h},{x[0],y[1],h}};
       int o[2][3]={{0,1,2},{0,2,3}};
       for(auto& tt:o){
         for(int k=0;k<3;k++){int c=f?tt[k]:tt[2-k];for(int a=0;a<3;a++)colBuf[n*9+k*3+a]=q[c][a];}
         colSurf[n++]=s;
       }
     }
   }
 }__except(EXCEPTION_EXECUTE_HANDLER){return -4;}
 return n;
}
// GTA SA surface types: road 65, open ground 255, rock/terrain 205, hard surfaces 120, 0 = no snow.
int surfaceKind(int s){
 if(s>=1&&s<=5)return 65;
 if((s>=9&&s<=33)||s==40||(s>=74&&s<=88))return 255;
 if(s>=35&&s<=37)return 205;
 if(s==38||s==39||s==41||(s>=45&&s<=47)||(s>=52&&s<=57)||(s>=59&&s<=66)||s==69)return 0;
 return 120;
}
constexpr int serverRoad=5923;
DynModel* dynModel(int model){
 for(auto& d:dynModels)if(d.model==model)return &d;
 if(dynModels.size()>2000)dynModels.clear();
 dynModels.push_back({});DynModel& d=dynModels.back();d.model=model;
 float box[6]={};int n=readColTris(model,box);
 if(n>0){
   d.ok=true;d.size=max(box[3]-box[0],box[4]-box[1]);
   d.tri.assign(colBuf,colBuf+n*9);d.surf.assign(colSurf,colSurf+n);
 }else if(n==-3||n==-2||model==serverRoad){dynModels.pop_back();return nullptr;}   // collision not streamed in yet: ask again later
 return &d;
}
// The object pool (0xB7449C), CObject objectStride() bytes; matrix at +0x14 (right +0, forward +0x10,
// up +0x20, position +0x30), else the simple transform (+4 position, +0x10 heading).
int readObjects(vector<DynObj>& out,float x,float y,float range,bool quick){
 auto base=(BYTE*)GetModuleHandleW(nullptr);
 if(uintptr_t(base)!=0x400000)return -1;
 int seen=0;
 __try{
   BYTE* pool=*(BYTE**)0xB7449C;if(!pool)return 0;
   BYTE* objects=*(BYTE**)pool;BYTE* flags=*(BYTE**)(pool+4);int size=*(int*)(pool+8);
   if(!objects||!flags||size<=0||size>100000)return -2;
   int stride=objectStride();if(!stride)return 0;
   for(int i=0;i<size;i++){
     if(flags[i]&0x80)continue;
     BYTE* e=objects+size_t(i)*stride;
     int model=*(int16_t*)(e+0x22);if(model<=0||model>=20000)continue;
     if(quick&&model!=serverRoad)continue;
     seen++;
     DynObj o{model,{}};
     BYTE* m=*(BYTE**)(e+0x14);
     if(m){
       float* f=(float*)m;
       for(int k=0;k<3;k++){o.m[k]=f[k];o.m[3+k]=f[4+k];o.m[6+k]=f[8+k];o.m[9+k]=f[12+k];}
     }else{
       float* p=(float*)(e+4);float h=*(float*)(e+0x10),c=cosf(h),s=sinf(h);
       float r[12]={c,s,0,-s,c,0,0,0,1,p[0],p[1],p[2]};memcpy(o.m,r,sizeof r);
     }
     if(!(abs(o.m[9]-x)<range&&abs(o.m[10]-y)<range&&abs(o.m[11])<3000))continue;
     out.push_back(o);
   }
 }__except(EXCEPTION_EXECUTE_HANDLER){return -3;}
 return seen;
}
bool sameObj(const DynObj& a,const DynObj& b){
 if(a.model!=b.model)return false;
 for(int k=0;k<12;k++)if(abs(a.m[k]-b.m[k])>.02f)return false;
 return true;
}
void rebuildDyn(const vector<DynObj>& list){
 dynVerts.clear();
 struct Col {float down=-1e9f,up=-1e9f;};
 vector<pair<int64_t,Col>> cols;                 // 1 m columns: highest downward / upward face
 auto colKey=[](float x,float y){return (int64_t(floorf(y))<<32)+int64_t(int(floorf(x))+1000000);};
 vector<V> up;vector<float> occ;vector<uint8_t> occDown;
 for(auto& o:list){
   if(wheelRide(o.model))continue;
   DynModel* d=dynModel(o.model);if(!d||!d->ok)continue;
   const float* m=o.m;
   for(size_t t=0;t<d->surf.size();t++){
     float w[9];
     for(int k=0;k<3;k++){
       const float* p=&d->tri[t*9+k*3];
       for(int a=0;a<3;a++)w[k*3+a]=m[9+a]+m[a]*p[0]+m[3+a]*p[1]+m[6+a]*p[2];
     }
     float ax=w[3]-w[0],ay=w[4]-w[1],az=w[5]-w[2],bx=w[6]-w[0],by=w[7]-w[1],bz=w[8]-w[2];
     float nx=ay*bz-az*by,ny=az*bx-ax*bz,nz=ax*by-ay*bx,l=sqrtf(nx*nx+ny*ny+nz*nz);
     if(!(l>1e-5f))continue;
     float c=nz/l;
     if(abs(c)>.25f){occ.insert(occ.end(),w,w+9);occDown.push_back(c<0);}
     int kind=surfaceKind(d->surf[t]);
     if(c<=.34f||!kind||d->size<2.5f)continue;
     int shade=clamp(int(lroundf(128+100*(-nx*.53f+ny*.52f+nz*.23f)/l)),0,255);
     DWORD col=DWORD(kind<<16)|DWORD(shade<<8)|DWORD(lroundf(255*c));
     for(int k=0;k<3;k++)up.push_back({w[k*3],w[k*3+1],w[k*3+2]+.042f,col});
     if(up.size()>600000)break;
   }
   if(up.size()>600000)break;
 }
 // Highest downward and upward face per column.
 for(size_t t=0;t<occDown.size();t++){
   const float* w=&occ[t*9];
   float bx=w[3]-w[0],by=w[4]-w[1],dx=w[6]-w[0],dy=w[7]-w[1],det=bx*dy-by*dx;
   if(abs(det)<1e-6f)continue;
   int x0=int(floorf(min({w[0],w[3],w[6]}))),x1=int(floorf(max({w[0],w[3],w[6]})));
   int y0=int(floorf(min({w[1],w[4],w[7]}))),y1=int(floorf(max({w[1],w[4],w[7]})));
   if((x1-x0+1)*(y1-y0+1)>40000)continue;
   for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
     float u=x+.5f-w[0],v=y+.5f-w[1],s=(u*dy-v*dx)/det,r=(v*bx-u*by)/det;
     if(s<-.05f||r<-.05f||s+r>1.05f)continue;
     float h=w[2]+s*(w[5]-w[2])+r*(w[8]-w[2]);
     Col c;if(occDown[t])c.down=h;else c.up=h;
     cols.push_back({colKey(x+.5f,y+.5f),c});
   }
 }
 sort(cols.begin(),cols.end(),[](const pair<int64_t,Col>& a,const pair<int64_t,Col>& b){return a.first<b.first;});
 size_t o=0;
 for(size_t i=0;i<cols.size();){
   size_t j=i;Col c;
   for(;j<cols.size()&&cols[j].first==cols[i].first;j++){c.down=max(c.down,cols[j].second.down);c.up=max(c.up,cols[j].second.up);}
   cols[o++]={cols[i].first,c};i=j;
 }
 cols.resize(o);
 auto find=[&](float x,float y)->const Col*{
   int64_t k=colKey(x,y);
   auto it=lower_bound(cols.begin(),cols.end(),k,[](const pair<int64_t,Col>& a,int64_t b){return a.first<b;});
   return it!=cols.end()&&it->first==k?&it->second:nullptr;
 };
 // Open to the sky: nothing of these objects above the point (a floor under a roof, the deck
 // under a bridge). The rising side of the same slope is not a roof: upward faces count only
 // well above the point. 3x3 m average, like the baked map.
 for(auto& p:up){
   float open=0,all=0;
   for(int dy=-1;dy<=1;dy++)for(int dx=-1;dx<=1;dx++){
     const Col* c=find(p.x+dx,p.y+dy);float w=dx||dy?1.f:2.f;all+=w;
     float z=p.z-.042f,reach=dx||dy?.6f+1.f:.6f;
     if(!c||(c->down<=z+reach&&c->up<=z+3.f))open+=w;
   }
   float e=smooth((open/all-.35f)/.5f);
   p.color=(p.color&0x00ffffff)|(DWORD(lroundf(255*e))<<24);
 }
 dynVerts.swap(up);
 ++dynVersion;++changes;
}
void updateServerObjects(bool quick);
void scanObjects(float x,float y,float z,bool quick){
 if(!dynOn||dynState<0){if(!dynVerts.empty()){dynVerts.clear();++dynVersion;++changes;}return;}
 dynSeen.clear();
 int n=readObjects(dynSeen,x,y,450.f,quick);
 if(n<0){dynState=-1;dynVerts.clear();++dynVersion;++changes;return;}
 dynState=1;
 updateServerObjects(quick);
}
void updateServerObjects(bool quick){
 static vector<DynObj> built;
 if(quick&&dynSeen.empty()&&(built.empty()||built.back().model!=serverRoad))return;
 // Only resting objects: moving and attached ones (doors, held items) change between two scans.
 // Map objects already baked from the IPL at the same place are skipped.
 vector<DynObj> keep;
 if(quick)for(auto& o:built)if(o.model!=serverRoad)keep.push_back(o);
 for(auto& o:dynSeen){
   if(o.model==serverRoad)continue;
   if(wheelRide(o.model))continue;
   bool still=false;
   for(auto& p:dynLast)if(sameObj(o,p)){still=true;break;}
   if(!still)continue;
   auto it=lower_bound(bakedInst.begin(),bakedInst.end(),o.model,[](const BakedInst& a,int m){return a.model<m;});
   bool baked=false;
   for(;it!=bakedInst.end()&&it->model==o.model&&!baked;++it)
     baked=abs(it->x-o.m[9])<1.5f&&abs(it->y-o.m[10])<1.5f&&abs(it->z-o.m[11])<3.f;
   if(!baked)keep.push_back(o);
 }
 // Server road is static mapping. Include it on first sight, always last
 // so full and incremental scans produce the same order.
 for(auto& o:dynSeen)if(o.model==serverRoad)keep.push_back(o);
 if(!quick)dynLast.swap(dynSeen);
 // Rebuild only when the resting set changed.
 static size_t builtModels=0;
 bool same=keep.size()==built.size();
 for(size_t i=0;same&&i<keep.size();i++)same=sameObj(keep[i],built[i]);
 // Collision streamed in later for an object already listed: try again.
 for(auto& o:keep)dynModel(o.model);
 size_t models=0;for(auto& d:dynModels)if(d.ok)models++;
 if(same&&models==builtModels&&!dynVerts.empty())return;
 if(same&&keep.empty())return;
 built=keep;rebuildDyn(keep);builtModels=0;for(auto& d:dynModels)if(d.ok)builtModels++;
 dynObjects=int(keep.size());
}
}
API void snow_objects(int on){dynOn=on!=0;if(!dynOn){dynVerts.clear();++dynVersion;++changes;}else dynState=0;}
API int snow_objects_state(int* tris){if(tris)*tris=int(dynVerts.size()/3);return dynState<0?-1:dynObjects;}
// Average the slope and light of ground vertices shared by neighbouring triangles,
// so that cover and shading change smoothly instead of per triangle.
static void smoothTile(Tile& t){
 size_t n=t.v.size();
 struct Key {uint64_t k;uint32_t i;};
 vector<Key> keys;keys.reserve(n);
 auto q=[](float v){return uint64_t(uint32_t(int32_t(lroundf(v*40.f))))&0x1fffff;};
 for(uint32_t i=0;i<n;i++){
   unsigned kind=(t.v[i].color>>16)&255;
   if(kind==140||kind==145||kind==120)continue;
   keys.push_back({(q(t.v[i].x)<<42)|(q(t.v[i].y)<<21)|q(t.v[i].z),i});
 }
 sort(keys.begin(),keys.end(),[](const Key&a,const Key&b){return a.k<b.k;});
 for(size_t a=0;a<keys.size();){
   size_t b=a;unsigned g=0,bl=0;
   while(b<keys.size()&&keys[b].k==keys[a].k){DWORD c=t.v[keys[b].i].color;g+=(c>>8)&255;bl+=c&255;b++;}
   unsigned cnt=unsigned(b-a);
   if(cnt>1){
     DWORD gg=(g+cnt/2)/cnt,bb=(bl+cnt/2)/cnt;
     for(size_t k=a;k<b;k++){DWORD &c=t.v[keys[k].i].color;c=(c&0xffff0000)|(gg<<8)|bb;}
   }
   a=b;
 }
}
// Widen the ground edges by up to 3 cm in the plane of the triangle. Flat road corners are
// pushed out 14 cm more to close gaps to the neighbouring pieces, but not where that would
// hang the corner over a lower surface of the same model: a stair tread pushed over the step
// below is a white slab floating in the air.
static void widen(Tile& t){
 auto flatRoad=[](const V& p){return ((p.color>>16)&255)==65&&(p.color&255)>235;};
 bool any=false;
 for(auto& p:t.v)if(flatRoad(p)){any=true;break;}
 vector<V> orig;
 vector<pair<uint32_t,uint32_t>> cells;   // (1 m cell key, first vertex of a triangle)
 float gx=0,gy=0;
 auto key=[&](int x,int y){return uint32_t(y)*65536u+uint32_t(x);};
 if(any){
   orig=t.v;gx=1e9f;gy=1e9f;cells.reserve(orig.size()*2);
   for(auto& p:orig){gx=min(gx,p.x);gy=min(gy,p.y);}
   gx=floorf(gx)-1;gy=floorf(gy)-1;
   for(uint32_t i=0;i<orig.size();i+=3){
     const V* v=orig.data()+i;unsigned kind=(v[0].color>>16)&255;
     if(kind==140)continue;
     // 5 cm margin: a probe exactly on the model edge may round into the next cell.
     int x0=int(floorf(min({v[0].x,v[1].x,v[2].x})-gx-.05f)),x1=int(floorf(max({v[0].x,v[1].x,v[2].x})-gx+.05f));
     int y0=int(floorf(min({v[0].y,v[1].y,v[2].y})-gy-.05f)),y1=int(floorf(max({v[0].y,v[1].y,v[2].y})-gy+.05f));
     if(x1-x0>3||y1-y0>3||x1>65535||y1>65535)continue;     // stair treads are small; big road pieces are not
     for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++)cells.push_back({key(x,y),i});
   }
   sort(cells.begin(),cells.end());
 }
 // Is there a surface of this model under (x,y) more than 4 cm below z?
 auto dropAt=[&](float x,float y,float z){
   int cx=int(floorf(x-gx)),cy=int(floorf(y-gy));
   if(cx<0||cy<0||cx>65535||cy>65535)return false;
   auto it=lower_bound(cells.begin(),cells.end(),make_pair(key(cx,cy),0u));
   for(;it!=cells.end()&&it->first==key(cx,cy);++it){
     const V* v=orig.data()+it->second;
     float bx=v[1].x-v[0].x,by=v[1].y-v[0].y,dx=v[2].x-v[0].x,dy=v[2].y-v[0].y,det=bx*dy-by*dx;
     if(abs(det)<1e-5f)continue;
     float u=x-v[0].x,w=y-v[0].y,s=(u*dy-w*dx)/det,r=(w*bx-u*by)/det;
     if(s<-.001f||r<-.001f||s+r>1.001f)continue;
     float h=v[0].z+s*(v[1].z-v[0].z)+r*(v[2].z-v[0].z);
     if(h<z-.04f&&h>z-4.f)return true;
   }
   return false;
 };
 for(size_t i=0;i<t.v.size();i+=3){
   V *v=t.v.data()+i;
   unsigned kind=(v[0].color>>16)&255;
   if(kind==140||kind==145||kind==120)continue; // preserve roof silhouettes
   float x=(v[0].x+v[1].x+v[2].x)/3,y=(v[0].y+v[1].y+v[2].y)/3,z=(v[0].z+v[1].z+v[2].z)/3;
   for(int j=0;j<3;j++){
    float dx=v[j].x-x,dy=v[j].y-y,dz=v[j].z-z;
    float k=min(.04f,.03f/max(.001f,sqrtf(dx*dx+dy*dy+dz*dz)));
    if(flatRoad(v[j])){
     float ox=0,oy=0,nx[2],ny[2];
     for(int e=1;e<=2;e++){
      V &b=v[(j+e)%3];float ax=b.x-v[j].x,ay=b.y-v[j].y;
      float inv=1.f/max(.01f,hypotf(ax,ay));
      float side=(ax*dy-ay*dx)>0?1.f:-1.f;
      nx[e-1]=-side*ay*inv;ny[e-1]=side*ax*inv;
      ox+=nx[e-1];oy+=ny[e-1];
     }
     float len=hypotf(ox,oy);
     if(len>.001f){
       // Heights are compared with this triangle's own plane, so sloped roads still close their gaps.
       const V* o=orig.data()+i;
       float bx=o[1].x-o[0].x,by=o[1].y-o[0].y,ex=o[2].x-o[0].x,ey=o[2].y-o[0].y,det=bx*ey-by*ex;
       auto plane=[&](float qx,float qy){
         if(abs(det)<1e-6f)return o[j].z;
         float u=qx-o[0].x,w=qy-o[0].y,s=(u*ey-w*ex)/det,r=(w*bx-u*by)/det;
         return o[0].z+s*(o[1].z-o[0].z)+r*(o[2].z-o[0].z);
       };
       float px=v[j].x+ox*.14f+ox/len*.06f,py=v[j].y+oy*.14f+oy/len*.06f;
       float mx=v[j].x+ox*.07f,my=v[j].y+oy*.07f;
       // Probe the diagonal and both edge normals: a stair corner overhangs along either edge.
       bool drop=dropAt(px,py,plane(px,py))||dropAt(mx,my,plane(mx,my));
       for(int e=0;e<2&&!drop;e++){
         float qx=v[j].x+nx[e]*.2f,qy=v[j].y+ny[e]*.2f;
         drop=dropAt(qx,qy,plane(qx,qy));
       }
       if(!drop){v[j].x+=ox*.14f;v[j].y+=oy*.14f;}
     }
    }
    v[j].x+=dx*k;v[j].y+=dy*k;v[j].z+=dz*k;
   }
 }
}
static void releaseChunks(){for(auto& c:chunks){if(c.vb)c.vb->Release();c.vb=nullptr;}}
// Group tiles into 160 m cells: one static vertex buffer per cell, consecutive tiles drawn in one call.
static void regroup(){
 auto cell=[](const Tile& t){return (int64_t(floorf(t.y/160.f))<<32)+int64_t(int(floorf(t.x/160.f))+100000);};
 stable_sort(tiles.begin(),tiles.end(),[&](const Tile&a,const Tile&b){return cell(a)<cell(b);});
 releaseChunks();
 fill_n(firstModel,65536,-1);
 for(int i=0;i<int(tiles.size());++i){
   auto& t=tiles[i];t.partner=-1;t.lastVisible=0;t.preferred=0;
   t.nextModel=firstModel[t.id];firstModel[t.id]=i;
 }
 // Same 50 m limit as the IPL links in bake.cjs. Never pair across instances.
 for(int i=0;i<int(tiles.size());++i){
   auto& t=tiles[i];if(!t.origin||!t.parent)continue;
   int match=-1;float best=50.f*50.f;
   for(int j=firstModel[t.parent];j>=0;j=tiles[j].nextModel){
     auto& a=tiles[j];if(!a.origin||a.parent)continue;
     float d=boxDist2(a.ox,a.oy,a.oz,0,0,0,t.ox,t.oy,t.oz);
     if(d<best){best=d;match=j;}
     else if(d==best)match=-1;
   }
   if(match>=0&&tiles[match].partner<0){t.partner=match;tiles[match].partner=i;}
 }
 vector<Chunk> groups;
 for(int i=0;i<int(tiles.size());){
   Chunk c;c.first=i;int64_t key=cell(tiles[i]);
   float lx=1e9f,ly=lx,lz=lx,hx=-lx,hy=hx,hz=hx;
   while(i<int(tiles.size())&&cell(tiles[i])==key){
     auto& t=tiles[i];c.mountain|=t.mountain;t.first=c.verts;c.verts+=UINT(t.v.size());
     lx=min(lx,t.x-t.hx);hx=max(hx,t.x+t.hx);ly=min(ly,t.y-t.hy);hy=max(hy,t.y+t.hy);lz=min(lz,t.z-t.hz);hz=max(hz,t.z+t.hz);
     i++;
   }
   c.count=i-c.first;
   c.x=(lx+hx)*.5f;c.y=(ly+hy)*.5f;c.z=(lz+hz)*.5f;c.hx=(hx-lx)*.5f;c.hy=(hy-ly)*.5f;c.hz=(hz-lz)*.5f;
   c.r=sqrtf(c.hx*c.hx+c.hy*c.hy+c.hz*c.hz);
   groups.push_back(c);
 }
 chunks.swap(groups);++changes;
}
API int snow_load(const char* path){
 finishJob();
 ResourceStream f(path,Asset::Map);if(!f)return -1;
 unsigned hdr[2]={};vector<Tile> tmp;int total=0;

 if(f.read(hdr,4,2)!=2||(memcmp(hdr,"RS04",4)&&memcmp(hdr,"RS05",4)&&memcmp(hdr,"RS06",4))||hdr[1]>30000)return -2;
 // RS05: instance origin per tile. RS06: also sky exposure per vertex in the colour alpha
 // (0 under a bridge or in a tunnel, 255 in the open).
 bool origins=memcmp(hdr,"RS04",4)!=0,exposure=!memcmp(hdr,"RS06",4);
 try{
 tmp.resize(hdr[1]);
 for(auto& t:tmp){
 unsigned n=0;if(f.read(&n,4,1)!=1||n>200000||!n||(total+=n)>3000000)return -2;
 if(f.read(&t.id,4,1)!=1||!t.id||t.id>=65536)return -2;
 if(f.read(&t.parent,4,1)!=1||t.parent>=65536)return -2;
 if(origins){float o[3];if(f.read(o,4,3)!=3)return -2;t.ox=o[0];t.oy=o[1];t.oz=o[2];t.origin=isfinite(o[0])&&isfinite(o[1])&&isfinite(o[2]);}
 t.v.resize(3*n);if(f.read(t.v.data(),sizeof(V),n*3)!=n*3)return -2;
 float lx=1e6f,ly=lx,lz=lx,hx=-lx,hy=hx,hz=hx;
 for(auto& p:t.v){
 if(!(abs(p.x)<50000&&abs(p.y)<50000&&abs(p.z)<5000))return -2;
 if(((p.color>>16)&255)==254)t.mountain=true;
 p.z+=.042f;if(!exposure)p.color|=0xff000000;
 lx=min(lx,p.x);hx=max(hx,p.x);ly=min(ly,p.y);hy=max(hy,p.y);lz=min(lz,p.z);hz=max(hz,p.z);
 }
 smoothTile(t);widen(t);
 t.x=(lx+hx)*.5f;t.y=(ly+hy)*.5f;t.z=(lz+hz)*.5f;
 t.hx=(hx-lx)*.5f+.2f;t.hy=(hy-ly)*.5f+.2f;t.hz=(hz-lz)*.5f+.2f;
 t.r=.5f*sqrtf((hx-lx)*(hx-lx)+(hy-ly)*(hy-ly)+(hz-lz)*(hz-lz));
 }
 }catch(...){return -2;}
 if(!f.complete())return -2;
 cacheX=1000000;
 tiles.swap(tmp);regroup();
 bakedInst.clear();
 for(auto& t:tiles)if(t.origin)bakedInst.push_back({int(t.id),t.ox,t.oy,t.oz});
 sort(bakedInst.begin(),bakedInst.end(),[](const BakedInst& a,const BakedInst& b){return a.model<b.model;});
 memset(modelGrace,0,sizeof modelGrace);instanceGrace.assign(tiles.size(),0);
 present.assign(tiles.size(),1);presentSnap.assign(tiles.size(),1);presenceState=0;presentMissing=0;presentView=present.data();presentCount=present.size();
 return total;
}
static float wind(float x,float y){
 float u=.86f*x+.51f*y,v=.86f*y-.51f*x;
 float ridge=sinf(.43f*v+.74f*sinf(.31f*u))*.52f+.31f*sinf(.63f*v+.29f*u)+.17f*cosf(1.37f*v-.16f*u);
 return smooth((ridge+.23f)*1.22f);
}
// Wind shape is fixed per world cell: computed once per cell, not per rebuild.
struct WindCell {int x=INT_MIN,y=0;float w=0;};
static WindCell windRing[N*N];
static float windAt(int x,int y){
 auto& c=windRing[((y%N+N)%N)*N+(x%N+N)%N];
 if(c.x!=x||c.y!=y)c={x,y,wind(x*step,y*step)};
 return c.w;
}
// Snowplough bank along the roads: the asphalt is cleared, the snow is piled at its edge
// (pavements, verges). Height factor 0..1 per world cell from the radar road mask; fixed per cell.
struct BermCell {int x=INT_MIN,y=0;unsigned version=0;float h=0;};
static BermCell bermRing[N*N];
static float asphaltAt(float x,float y){return smooth((roadAt(x,y)-.62f)/.26f);}
static float bermAt(int x,int y){
 auto& c=bermRing[((y%N+N)%N)*N+(x%N+N)%N];
 unsigned version=useRoadSnap?roadSnapVersion:roadVersion;
 if(c.x==x&&c.y==y&&c.version==version)return c.h;
 float wx=x*step,wy=y*step,h=0;
 if(asphaltAt(wx,wy)<.35f){
   // Distance to the nearest asphalt, in 0.4 m rings up to 3.6 m.
   float d=99;
   for(int r=1;r<=9&&d>90;r++)for(int a=0;a<12;a++){
     float ang=a*.5236f,rr=r*.4f;
     if(asphaltAt(wx+cosf(ang)*rr,wy+sinf(ang)*rr)>.5f){d=rr;break;}
   }
   // Profile of a plough bank: steep towards the road, a long soft tail behind.
   if(d<90)h=smooth((d-.25f)/.7f)*smooth((4.f-d)/2.4f)*(.75f+.5f*noise(x>>1,y>>1));
 }
 c={x,y,version,h};return h;
}
static float relief[N*N],raw[N*N];
static bool rim[N*N];
static DWORD mask[N*N];
static float maxDepth;
API int snow_step(float x,float y,float z,float dx,float dy){
 // Cells the rays have not reached yet are checked by the build against the baked ground.
 if(amount<=0||!onSnow(x,y,z))return 0;
 int i=int(round(x/step)),j=int(round(y/step));auto &c=at(i,j);
 if(known(c,i,j)&&c.hit&&abs(c.z-z)>.5f)return 0;
 prints[nextPrint++%PRINTS]={x,y,z,dx,dy,1};++changes;
 return 1;
}
static bool playerStep(float x,float y,float z,float dx,float dy){
 if(!snow_step(x,y,z,dx,dy))return false;
 freshSteps[freshCount++%4]={prints[(nextPrint-1)%PRINTS],nextPrint};
 contact();return true;
}
static bool refine[N*N],bodyRefine[N*N];
// Only these texels are written by footprints and tyre marks. Keep a zero
// border for bilinear filtering after a DISCARD lock invalidates the rest.
struct TrackRect {
 int x0=S,y0=S,x1=0,y1=0;
 bool empty()const{return x0>=x1||y0>=y1;}
 void include(float l,float t,float r,float b){
   x0=min(x0,max(0,int(l)-2));y0=min(y0,max(0,int(t)-2));
   x1=max(x1,min(S,int(r)+4));y1=max(y1,min(S,int(b)+4));
 }
};
static TrackRect trackRect,uploadedRect;
// Lowest vehicle underside over each footprint texel, 1 cm steps relative to the build's pz-30.
static uint16_t ceilings[S*S];
static bool ceilUsed=true;
static float quadCeil[N*N],quadTop[N*N];
static float ceilingAt(int x,int y){
 if(x<0||y<0||x>=S||y>=S)return 1e9f;
 uint16_t q=ceilings[y*S+x];return q==0xffff?1e9f:q*.01f+pz-30.f;
}
// Footprint texel of a world position. The window follows the player cell.
static float texU(float x){return (x/step-cx)*16+S/2;}
static float texV(float y){return (y/step-cy)*16+S/2;}
static void markRefine(float u0,float v0,float u1,float v1){
 int i0=max(0,int(floorf((u0-S/2)/16))+R),i1=min(N-2,int(floorf((u1-S/2)/16))+R);
 int j0=max(0,int(floorf((v0-S/2)/16))+R),j1=min(N-2,int(floorf((v1-S/2)/16))+R);
 for(int j=j0;j<=j1;j++)for(int i=i0;i<=i1;i++)refine[j*N+i]=true;
}
// The original triangle plane is retained at subdivision boundaries.
// div 16: one vertex per 5 cm texel; div 8: every second texel, for tracks further from the player.
// coarseRow / coarseCol: the neighbour across the j=0 row / i=0 column edge has half the vertices.
// Its odd vertices are put on the coarse edge so that no crack opens between the two meshes.
// Blend across the waist threshold to avoid a vertical ledge on sloping snow.
static float waist(float h){return smooth((h-.80f)/.14f);}
static float footCut(float h){
 float packed=.54f*h;
 return smooth(h/.1f)*(packed+waist(h)*(.94f*h-packed));
}
static float footBank(float h){return waist(h)*min(.245f,.215f*h);}
static uint8_t pigment[S*S],meltDepth[S*S];
static int16_t shove[S*S]; // signed height change, millimetres
static bool hasInk=false,hasBlade=false;
static void stampTriangle(vector<V>& mesh,int a,int b,int c,int x0,int y0,int sign,int div,bool coarseRow=false,bool coarseCol=false){
 if(!usable(a,b,c))return;
 auto A=verts[a],B=verts[b],C=verts[c];
 auto ink=[](int x,int y){
   if(x<0||x>=S||y<0||y>=S)return 0.f;
   return float(soles[y*S+x]>>8)/255.f;
 };
 auto tyre=[](int x,int y){
   if(x<0||x>=S||y<0||y>=S)return 0.f;
   return float(soles[y*S+x]&255)/255.f;
 };
 auto furrow=[](int x,int y){
   if(x<0||x>=S||y<0||y>=S)return 0.f;
   return float(ploughs[y*S+x]&255)/255.f;
 };
 auto bank=[](int x,int y){
   if(x<0||x>=S||y<0||y>=S)return 0.f;
   return float(ploughs[y*S+x]>>8)/255.f;
 };
 V patch[17][17];
 const int k=16/div;
 for(int j=0;j<=div;j++)for(int i=0;i<=div-j;i++){
   float u=float(i)/div,v=float(j)/div,t=1-u-v;
   int x=x0+i*k*sign,y=y0+j*k*sign;
   float h=relief[a]*t+relief[b]*u+relief[c]*v;
   float f=ink(x,y),l=ink(x-k,y),r=ink(x+k,y),d=ink(x,y-k),q=ink(x,y+k);
   float w=tyre(x,y),wl=tyre(x-k,y),wr=tyre(x+k,y),wd=tyre(x,y-k),wq=tyre(x,y+k);
   float fd=min(.145f,h*.82f),td=min(.235f,h*.91f);
   float depth=max(f*fd,w*td);
   float lip=min(.018f,h*.16f)*max(0.f,max({l,r,d,q})-f)+min(.035f,h*.16f)*max(0.f,max({wl,wr,wd,wq})-w);
   // Deep drift: the legs plough a furrow almost to the ground, the snow piles up on both sides.
   float deep=waist(h);
   float pd=footCut(h),pb=footBank(h);
   float p=furrow(x,y),pl=furrow(x-k,y),pr=furrow(x+k,y),pq=furrow(x,y+k),pdn=furrow(x,y-k);
   float e=bank(x,y),el=bank(x-k,y),er=bank(x+k,y),eq=bank(x,y+k),edn=bank(x,y-k);
   depth=min(.98f*h,max(depth,p*pd+f*p*min(.06f,h*.2f)));
   float pile=e*(1-p)*pb;
   float z=A.z*t+B.z*u+C.z*v-depth+lip+pile;
   int idx=(x>=0&&x<S&&y>=0&&y<S)?y*S+x:-1;
   int wet=hasInk&&idx>=0?pigment[idx]:0;
   if(hasBlade&&idx>=0)z+=shove[idx]*.001f;
   if(wet)z-=min(max(0.f,h-depth)*.87f,meltDepth[idx]*.001f);
   auto channel=[&](int shift){return ((A.color>>shift)&255)*t+((B.color>>shift)&255)*u+((C.color>>shift)&255)*v;};
   float gx=(l-r)*fd+(wl-wr)*td+(pl-pr)*pd-(el-er)*pb,gy=(q-d)*fd+(wq-wd)*td+(pq-pdn)*pd-(eq-edn)*pb;
   // A vehicle body went over: the snow is cut down to its underside, not below the ground.
   float base=A.z*t+B.z*u+C.z*v-h+.004f;
   auto cutAt=[&](int cx_,int cy_){float c=ceilingAt(cx_,cy_);return c<z?z-max(c,base):0.f;};
   float cut=cutAt(x,y);
   if(ceilUsed && idx>=0){
     // Feather the exterior only. Preserve clearance under the vehicle.
     float left=cutAt(x-2,y),right=cutAt(x+2,y),up=cutAt(x,y+2),down=cutAt(x,y-2);
     float corner=cutAt(x-2,y-2)+cutAt(x+2,y-2)+cutAt(x-2,y+2)+cutAt(x+2,y+2);
     float nearCut=(4*cut+2*(left+right+up+down)+corner)/16;
     // Let deep cuts taper over 30 cm without adding snow under the chassis.
     if(h>.18f && cut<.98f*h){
       auto ring=[&](int r){
         return max({cutAt(x-r,y),cutAt(x+r,y),cutAt(x,y-r),cutAt(x,y+r)});
       };
       float slope=max({.84f*ring(2),.49f*ring(4),.14f*ring(6)});
       nearCut=max(nearCut,slope*smooth((h-.18f)/.32f));
     }
     cut=max(cut,nearCut);
     gx+=(left-right)*.45f;gy+=(up-down)*.45f;
     z-=cut;
   }
   // Walls of a furrow are steep: soften the gradient so the light does not burn out.
   int shade=clamp(int(channel(8)+315*clamp(gx+gy,-.22f,.22f)-150*depth-120*min(cut,.25f)-40*p*deep),40,238);
   patch[j][i]={A.x+sign*i*k*.05f,A.y+sign*j*k*.05f,z,D3DCOLOR_ARGB(max(int(channel(24)),wet),230,shade,255-wet)};
 }
 if(coarseRow)for(int i=1;i<div;i+=2)patch[0][i].z=(patch[0][i-1].z+patch[0][i+1].z)*.5f;
 if(coarseCol)for(int j=1;j<div;j+=2)patch[j][0].z=(patch[j-1][0].z+patch[j+1][0].z)*.5f;
 for(int j=0;j<div;j++)for(int i=0;i<div-j;i++){
   mesh.push_back(patch[j][i]);mesh.push_back(patch[j][i+1]);mesh.push_back(patch[j+1][i]);
   if(i+j<div-1){mesh.push_back(patch[j][i+1]);mesh.push_back(patch[j+1][i+1]);mesh.push_back(patch[j+1][i]);}
 }
}
static float windowFade(float u,float v){return 1-smooth((max(abs(u-S/2),abs(v-S/2))-(trackDistance*20.f-48.f))/48.f);}
// The build's surface (rays + baked map) at a world cell, or null outside the window / unknown.
static Cell surface[N*N];
static const Cell* surf(int x,int y){
 int i=x-cx+R,j=y-cy+R;
 if(i<0||j<0||i>=N||j>=N)return nullptr;
 const Cell& c=surface[j*N+i];
 return known(c,x,y)&&c.hit?&c:nullptr;
}
static void tireMarks(){
 for(int n=0;n<SEGS;n++){
   auto& p=segView[n];
   if(p.strength<=0)continue;
   float u0=texU(p.x0),v0=texV(p.y0),u1=texU(p.x1),v1=texV(p.y1);
   float rad=(p.radius+.06f)*20;
   float lu=min(u0,u1)-rad,hu=max(u0,u1)+rad,lv=min(v0,v1)-rad,hv=max(v0,v1)+rad;
   if(hu<0||hv<0||lu>=S||lv>=S)continue;
   float fade=windowFade((u0+u1)*.5f,(v0+v1)*.5f);
   if(fade<=0)continue;
   // Checked against the surface of this build: tracks do not wait for the rays.
   const Cell* c=surf(int(round(p.x1/step)),int(round(p.y1/step)));
   if(!c||abs(c->z-p.z1)>.65f||c->cover<=0)continue;
   markRefine(lu,lv,hu,hv);trackRect.include(lu,lv,hu,hv);
   float du=u1-u0,dv=v1-v0,len2=max(1e-4f,du*du+dv*dv);
   for(int y=max(0,int(lv));y<=min(S-1,int(hv)+1);y++)for(int x=max(0,int(lu));x<=min(S-1,int(hu)+1);x++){
     float t=clamp(((x-u0)*du+(y-v0)*dv)/len2,0.f,1.f);
     float dx=x-u0-du*t,dy=y-v0-dv*t;
     float dist=sqrtf(dx*dx+dy*dy)*.05f;
     uint16_t k=uint16_t(255*p.strength*fade*smooth((p.radius+.055f-dist)/.115f));
     uint16_t &s=soles[y*S+x];if((s&255)<k)s=uint16_t((s&0xff00)|k);
   }
 }
}
static bool ploughUsed=true;
// Smooth world-stable noise over a lattice of `cell` metres, sampled at a footprint texel.
static float lumpy(int x,int y,float cell){
 float wx=((x-S/2)/16.f+cx)*step/cell,wy=((y-S/2)/16.f+cy)*step/cell;
 int ix=int(floorf(wx)),iy=int(floorf(wy));float fx=wx-ix,fy=wy-iy;
 fx=fx*fx*(3-2*fx);fy=fy*fy*(3-2*fy);
 float a=noise(ix,iy),b=noise(ix+1,iy),c=noise(ix,iy+1),d=noise(ix+1,iy+1);
 return (a*(1-fx)+b*fx)*(1-fy)+(c*(1-fx)+d*fx)*fy;
}
static thread_local float buildSeconds=0;

// A walking ped leaves a chain of short wades (the player one every few cm).
// Each texel is drawn by the segment whose slab holds it; joints draw only
// the outer wedge. Overlapping caps made every texel cost up to 30 evaluations.
static int wadeNext[WADES+1];
static bool wadeLive[WADES+1],wadePrev[WADES+1];
static uint64_t wadeKey(float x,float y){uint32_t a,b;memcpy(&a,&x,4);memcpy(&b,&y,4);return (uint64_t(a)<<32)|b;}
static void furrows(){

 if(ploughUsed)memset(ploughs,0,sizeof(ploughs));
 ploughUsed=false;
 constexpr float REACH=.79f; // furrow radius + bank width, m
 static constexpr int HASH=8192;
 static int starts[HASH];
 fill_n(starts,HASH,-1);
 auto slot=[](uint64_t k){return int(((k*0x9E3779B97F4A7C15ull)>>51)&(HASH-1));};
 for(int n=0;n<=WADES;n++){
   auto& p=wadeView[n];
   wadeLive[n]=false;wadePrev[n]=false;wadeNext[n]=-1;
   if(p.strength<=0)continue;
   float u0=texU(p.x0),v0=texV(p.y0),u1=texU(p.x1),v1=texV(p.y1);
   float rad=REACH*20;
   float lu=min(u0,u1)-rad,hu=max(u0,u1)+rad,lv=min(v0,v1)-rad,hv=max(v0,v1)+rad;
   if(hu<0||hv<0||lu>=S||lv>=S)continue;
   if(windowFade((u0+u1)*.5f,(v0+v1)*.5f)<=0)continue;
   const Cell* c=surf(int(round(p.x1/step)),int(round(p.y1/step)));
   if(!c||abs(c->z-p.z)>.65f||c->cover<=0){
     c=surf(int(round(p.x0/step)),int(round(p.y0/step)));
     if(!c||abs(c->z-p.z)>.65f||c->cover<=0)continue;
   }
   wadeLive[n]=true;
   uint64_t k=wadeKey(p.x0,p.y0);
   for(int h=slot(k),probe=0;probe<HASH;h=(h+1)&(HASH-1),probe++){
     if(starts[h]<0){starts[h]=n;break;}
     const auto& o=wadeView[starts[h]];
     if(o.x0==p.x0&&o.y0==p.y0)break; // two starts at one point: keep the first
   }
 }
 // Link each live wade to the live one that starts at its end (same path).
 for(int n=0;n<=WADES;n++){
   if(!wadeLive[n])continue;
   auto& p=wadeView[n];
   if(p.x0==p.x1&&p.y0==p.y1)continue;
   uint64_t k=wadeKey(p.x1,p.y1);
   for(int h=slot(k),probe=0;probe<HASH&&starts[h]>=0;h=(h+1)&(HASH-1),probe++){
     int m=starts[h];const auto& o=wadeView[m];
     if(o.x0!=p.x1||o.y0!=p.y1)continue;
     if(m!=n&&abs(o.z-p.z)<.3f&&abs(o.strength-p.strength)<.02f&&(o.x0!=o.x1||o.y0!=o.y1)){wadeNext[n]=m;wadePrev[m]=true;}
     break;
   }
 }
 for(int n=0;n<=WADES;n++){
   if(!wadeLive[n])continue;
   auto& p=wadeView[n];
   ploughUsed=true;
   float u0=texU(p.x0),v0=texV(p.y0),u1=texU(p.x1),v1=texV(p.y1);
   float rad=REACH*20;
   float du=u1-u0,dv=v1-v0,len2=max(1e-4f,du*du+dv*dv),len=sqrtf(len2)*.05f;
   float il=1/sqrtf(len2),nx=-dv*il,ny=du*il;
   bool pred=wadePrev[n];int next=wadeNext[n];
   float su=0,sv=0,sdu=0,sdv=0,slen2=1;
   float lu=1e9f,hu=-1e9f,lv=1e9f,hv=-1e9f;
   auto add=[&](float u,float v){lu=min(lu,u);hu=max(hu,u);lv=min(lv,v);hv=max(hv,v);};
   // The slab itself.
   add(u0+nx*rad,v0+ny*rad);add(u0-nx*rad,v0-ny*rad);add(u1+nx*rad,v1+ny*rad);add(u1-nx*rad,v1-ny*rad);
   if(!pred){add(u0-rad,v0-rad);add(u0+rad,v0+rad);}
   if(next>=0){
     auto& o=wadeView[next];
     su=texU(o.x0);sv=texV(o.y0);sdu=texU(o.x1)-su;sdv=texV(o.y1)-sv;slen2=max(1e-4f,sdu*sdu+sdv*sdv);
     float ol=1/sqrtf(slen2),mx=-sdv*ol,my=sdu*ol;
     if((du*sdu+dv*sdv)*il*ol<.5f){add(u1-rad,v1-rad);add(u1+rad,v1+rad);}
     else{
       float bx=nx+mx,by=ny+my,bl=max(1e-4f,hypotf(bx,by));bx*=rad/bl;by*=rad/bl;
       add(u1+mx*rad,v1+my*rad);add(u1-mx*rad,v1-my*rad);add(u1+bx,v1+by);add(u1-bx,v1-by);
     }
   }else{add(u1-rad,v1-rad);add(u1+rad,v1+rad);}
   if(hu<0||hv<0||lu>=S||lv>=S)continue;
   markRefine(lu,lv,hu,hv);
   float fade=windowFade((u0+u1)*.5f,(v0+v1)*.5f);
   float k=p.strength*fade;
   for(int y=max(0,int(lv));y<=min(S-1,int(hv)+1);y++)for(int x=max(0,int(lu));x<=min(S-1,int(hu)+1);x++){
     float raw=((x-u0)*du+(y-v0)*dv)/len2;
     if(raw<0&&pred)continue;
     if(raw>1&&next>=0&&((x-su)*sdu+(y-sv)*sdv)>=0)continue;
     float t=clamp(raw,0.f,1.f);
     float ex=x-u0-du*t,ey=y-v0-dv*t,d2=ex*ex+ey*ey;
     // r stays within .272-.318 m: beyond .71 m both depth and bank are zero.
     if(d2>14.2f*14.2f)continue;
     float dist=sqrtf(d2)*.05f;
     float groove=smooth(1-abs(dist-.1f)/.1f);
     float depth,pile=0;
     if(dist<.09f)depth=.94f+.06f*groove; // inside every wall, no bank: r is not needed
     else{
       float s=p.s0+t*len;
       // Uneven wall: a bulge per stride plus soft lumps, no sharp edges.
       float r=.295f+.012f*sinf(s*8.1f)+.022f*(lumpy(x,y,.45f)-.5f);
       float inside=smooth((r-dist)/.36f+.5f);
       depth=inside*(.94f+.06f*groove);
       float bankEdge=smooth((dist-r+.055f)/.19f)*smooth((r+.39f-dist)/.23f);
       if(bankEdge>0)pile=bankEdge*(.6f+.4f*lumpy(x,y,.6f));
     }
     uint16_t& o=ploughs[y*S+x];
     unsigned dp=unsigned(255*k*depth),bk=unsigned(255*k*pile);
     o=uint16_t(max(o&255u,dp)|(max(unsigned(o>>8),bk)<<8));
   }
 }
}
static void footprints(){
 memset(refine,0,sizeof(refine));
 for(int y=trackRect.y0;y<trackRect.y1;y++)
   memset(soles+y*S+trackRect.x0,0,(trackRect.x1-trackRect.x0)*sizeof(*soles));
 trackRect={};tireMarks();furrows();
 for(int n=0;n<PRINTS;n++){
   auto& p=printView[n];
   if(p.strength<=0)continue;
   const Cell* c=surf(int(round(p.x/step)),int(round(p.y/step)));
   if(!c||abs(c->z-p.z)>.5f||c->cover<=0)continue;
   float u=texU(p.x),v=texV(p.y);
   if(u<0||u>=S||v<0||v>=S)continue;
   float fade=windowFade(u,v);
   if(fade<=0)continue;
   markRefine(u-7,v-7,u+7,v+7);trackRect.include(u-7,v-7,u+7,v+7);
   for(int y=max(0,int(v)-5);y<=min(S-1,int(v)+5);y++)
   for(int x=max(0,int(u)-5);x<=min(S-1,int(u)+5);x++){
     float a=x-u,b=y-v,l=a*p.dx+b*p.dy,w=a*p.dy-b*p.dx;
     float toe=hypotf((l-1.15f)/2.35f,w/1.68f),heel=hypotf((l+2.1f)/1.42f,w/1.45f);
     uint16_t k=uint16_t(255*fade*p.strength*smooth((1.45f-min(toe,heel))*1.35f));
     uint16_t &s=soles[y*S+x];if((s>>8)<k)s=uint16_t((s&255)|(k<<8));
   }
 }
}
// Rasterise nearby static terrain once per 6.4 m of travel. Extra cells
// cover movement between cache rebuilds. Ray samples handle local objects.
constexpr int P=R+10,W=P*2+1;
struct Ground {float z,cover;unsigned model;float up;int tile;float field;bool raised=false;};
static Ground land[W*W],lower[W*W];
static unsigned char stacked[W*W],core[W*W];
// Rasterize curb edges by distance, including caps narrower than a single cell.
// Coordinates are tied to the world lattice, never to the current camera pose.
struct Curb {float z,dist;int tile;};
static Curb curbs[W*W];
static float curbBlend[N*N],curbMin[N*N];
static void curbEdge(V a,V b,int ti){
 float dx=b.x-a.x,dy=b.y-a.y,len2=dx*dx+dy*dy;
 if(len2<.0001f)return;
 constexpr float reach=1.65f;
 int x0=max(0,int(ceilf((min(a.x,b.x)-reach)/step))-cacheX+P);
 int x1=min(W-1,int(floorf((max(a.x,b.x)+reach)/step))-cacheX+P);
 int y0=max(0,int(ceilf((min(a.y,b.y)-reach)/step))-cacheY+P);
 int y1=min(W-1,int(floorf((max(a.y,b.y)+reach)/step))-cacheY+P);
 for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
   float u=(x+cacheX-P)*step-a.x,v=(y+cacheY-P)*step-a.y;
   float t=sat((u*dx+v*dy)/len2),ex=u-t*dx,ey=v-t*dy,d2=ex*ex+ey*ey;
   auto& q=curbs[y*W+x];
   if(d2>=reach*reach||d2>=q.dist*q.dist)continue;
   q={a.z+t*(b.z-a.z)-.042f,sqrtf(d2),ti};
 }
}
// Pick one layer per cell from the map alone, never from the player's height:
// a jump or standing on a crate must not swap them. A wide top (a platform,
// a bridge, a ramp, a deck) wins over the ground beneath it; a narrow top
// (a barrier, a crate, a low wall, under 3 cells across) and a building roof
// a person fits under (a canopy, an overhang) yield to the ground.
static void settleLayers(){
 for(int k=0;k<W*W;k++){
   auto &g=land[k],&l=lower[k];
   float gap=g.model&&l.model?g.z-l.z:0;
   stacked[k]=gap>=.32f&&!(g.raised&&gap>=2.5f);
   if(gap>=2.5f&&g.raised)g=l;
 }
 memset(core,0,sizeof core);
 for(int y=1;y<W-1;y++)for(int x=1;x<W-1;x++){
   int k=y*W+x;bool all=stacked[k];
   for(int j=-1;j<=1&&all;j++)for(int i=-1;i<=1&&all;i++)all=stacked[k+j*W+i]!=0;
   core[k]=all;
 }
 for(int y=0;y<W;y++)for(int x=0;x<W;x++){
   int k=y*W+x;if(!stacked[k])continue;
   bool wide=false;
   for(int j=-1;j<=1&&!wide;j++)for(int i=-1;i<=1&&!wide;i++){
     int a=x+i,b=y+j;wide=a>=0&&b>=0&&a<W&&b<W&&core[b*W+a];
   }
   if(!wide)land[k]=lower[k];
 }
}
static void preload(){
 unsigned want=dynView==&dynSnap?dynSnapVersion:dynVersion;
 if(abs(cx-cacheX)<9&&abs(cy-cacheY)<9&&abs(pz-cacheZ)<8.f&&dynBuiltVersion==want)return;
 cacheX=cx;cacheY=cy;cacheZ=pz;dynBuiltVersion=want;
 memset(land,0,sizeof(land));memset(lower,0,sizeof(lower));
 fill_n(curbs,W*W,Curb{0,2,-1});
 const float ox=(cx-P)*step,oy=(cy-P)*step;
 auto raster=[&](const V& a,const V& b,const V& c,unsigned model,int ti){
     int kind=(a.color>>16)&255;
     if(kind==254)kind=255;
     if(kind==200&&ti>=0){
       curbEdge(a,b,ti);curbEdge(b,c,ti);curbEdge(c,a,ti);
       return;
     }
     bool raised=kind==140||kind==145||kind==120;
     if((!raised&&kind!=65&&kind!=205&&kind!=255)||(a.color&255)<(raised?200:165))return;
     int x0=max(0,int(ceilf((min({a.x,b.x,c.x})-ox)/step)));
     int x1=min(W-1,int(floorf((max({a.x,b.x,c.x})-ox)/step)));
     int y0=max(0,int(ceilf((min({a.y,b.y,c.y})-oy)/step)));
     int y1=min(W-1,int(floorf((max({a.y,b.y,c.y})-oy)/step)));
     if(x1<x0||y1<y0)return;
     float bx=b.x-a.x,by=b.y-a.y,dx=c.x-a.x,dy=c.y-a.y,det=bx*dy-by*dx;
     if(abs(det)<.0001f)return;
     for(int y=y0;y<=y1;y++)for(int x=x0;x<=x1;x++){
       float u=(cx-P+x)*step-a.x,v=(cy-P+y)*step-a.y;
       float s=(u*dy-v*dx)/det,t=(v*bx-u*by)/det;
       if(s<-.0001f||t<-.0001f||s+t>1.0001f)continue;
       float z=a.z+s*(b.z-a.z)+t*(c.z-a.z)-.042f;
       auto &g=land[y*W+x];
       if(abs(z-pz)>38.f)continue;
       float open=((a.color>>24)+s*(float(b.color>>24)-(a.color>>24))+t*(float(c.color>>24)-(a.color>>24)))/255.f;
       // Outdoor soil accumulates powder under foliage before collision rays arrive.
       if(kind==255&&ti>=0)open=max(open,.77f);
       Ground n{z,(kind==65?.70f:1.f)*smooth((open-.15f)/.7f),model,max(.3f,(a.color&255)/255.f),ti,kind==255?1.f:kind==205?.8f:raised?.55f:0.f,raised};
       // Keep the top and the bottom skin; settleLayers() picks one per cell.
       if(!g.model||z>g.z)g=n;
       auto& l=lower[y*W+x];
       if(!l.model||z<l.z)l=n;
     }
 };
 for(int ti=0;ti<int(tiles.size());ti++){
   auto& tile=tiles[ti];
   if(tile.parent||abs(tile.x-cx*step)>tile.hx+P*step||abs(tile.y-cy*step)>tile.hy+P*step)continue;
   for(size_t k=0;k<tile.v.size();k+=3)raster(tile.v[k],tile.v[k+1],tile.v[k+2],tile.id,ti);
 }
 // Server objects (collision faces): always present while listed.
 const vector<V>& dyn=*dynView;
 float reach=(P+2)*step;
 for(size_t k=0;k+2<dyn.size();k+=3){
   const V &a=dyn[k];
   if(abs(a.x-cx*step)>reach+60||abs(a.y-cy*step)>reach+60)continue;
   raster(a,dyn[k+1],dyn[k+2],1,-2);
 }
 settleLayers();
}
// Estimate the base beneath a thin raised cap from opposite sides, without
// inventing a floor across missing geometry or a change of storey.
static Ground curbBase(int index,const Curb& q){
 for(int d:{1,W,W+1,W-1}){
   auto a=land[index-d],b=land[index+d];
   if(!a.model||!b.model||abs(a.z-b.z)>.29f)continue;
   if(abs(a.z-q.z)>.32f||abs(b.z-q.z)>.32f)continue;
   a.z=(a.z+b.z)*.5f;a.cover=(a.cover+b.cover)*.5f;a.field=(a.field+b.field)*.5f;
   a.tile=q.tile;a.model=tiles[q.tile].id;
   return a;
 }
 return {};
}
static void prepareSurface(){
 preload();
 for(int j=0;j<N;j++)for(int i=0;i<N;i++){
   int x=cx+i-R,y=cy+j-R;
   int index=(y-cacheY+P)*W+x-cacheX+P,id=j*N+i;
   auto g=land[index];auto& q=curbs[index];
   bool rim=q.tile>=0&&tilePresent(q.tile)&&residentView[tiles[q.tile].id]==1;
   if(rim&&!g.model&&q.dist<.42f)g=curbBase(index,q);
   curbMin[id]=curbBlend[id]=0;
   auto &hit=at(x,y);auto &s=surface[j*N+i];
   bool local=known(hit,x,y)&&hit.hit;
   // Keep the mapped outdoor floor beneath fences, shrubs and low props.
   // A ray hitting a different walkable storey still wins.
   float rise=hit.z-g.z;
   bool prop=local&&g.tile>=0&&g.cover>.46f&&(hit.foliage||(rise>=.35f&&rise<2.6f));
   // A ray that dropped under a roof finds the floor below a mapped deck:
   // keep the deck, which a ray from above the player would have found.
   bool under=local&&hit.roof&&rise<-.35f;
   if(g.model&&(g.tile==-2||(residentView[g.model]==1&&tilePresent(g.tile)))&&(!local||prop||under||abs(rise)<.35f)){
     // A late ray through a crown, pole or awning must not cut a
     // moving hole in a mapped yard. Retain shelter on enclosed surfaces.
     bool sheltered=local&&hit.roof&&g.cover<.46f;
     s={x,y,g.z,sheltered?0.f:g.cover,local?hit.track:0.f,frame,true};
     s.up=g.up;s.clear=local?hit.clear:0.f;s.roof=sheltered;s.baked=true;s.field=g.field;
   }else{s=local?hit:Cell{};s.baked=false;}
   // Live grass may fill an unmapped exposure gap, but must not move a mapped curb.
   if(local&&!prop&&!hit.roof&&hit.field>.9f&&s.baked&&!g.raised&&g.cover<.46f&&hit.up>.85f){
     s.field=1;s.cover=max(s.cover,hit.cover);s.z=max(s.z,hit.z);
   }
   if(rim&&s.hit&&!s.roof&&abs(q.z-s.z)<.32f){
     curbBlend[id]=smooth((1.65f-q.dist)/1.15f);
     curbMin[id]=max(0.f,q.z-s.z+.038f)*smooth((1.65f-q.dist)/.72f);
   }
   if(s.cover>0&&!(s.baked&&g.raised))s.cover*=roadKeep(x*step,y*step);
 }
}
// Fill a single missing sample only when surrounded on all four sides.
static void closePinholes(){
 for(int j=1;j<N-1;j++)for(int i=1;i<N-1;i++){
   int k=j*N+i;
   if(surface[k].hit)continue;
   auto& a=surface[k-1];auto& b=surface[k+1];auto& c=surface[k-N];auto& d=surface[k+N];
   if(!a.hit||!b.hit||!c.hit||!d.hit||a.roof||b.roof||c.roof||d.roof)continue;
   if(max({a.z,b.z,c.z,d.z})-min({a.z,b.z,c.z,d.z})>.24f)continue;
   auto& s=surface[k];s={cx+i-R,cy+j-R,(a.z+b.z+c.z+d.z)*.25f,
     (a.cover+b.cover+c.cover+d.cover)*.25f,0,frame,true};
   s.field=(a.field+b.field+c.field+d.field)*.25f;
 }
}
// Rasterise the vehicle bodies into the ceiling map; refine the quads where a body cuts the drift.
// Needs the drift vertices (snow top) of this build.
static void bodyCuts(){
 if(ceilUsed)memset(ceilings,0xff,sizeof ceilings);
 ceilUsed=false;
 for(auto& q:quadCeil)q=1e9f;
 for(auto& q:quadTop)q=-1e9f;
 memset(bodyRefine,0,sizeof bodyRefine);
 for(int n=0;n<BODIES+PREVIEW;n++){
   const Body& b=bodyView[n];
   if(b.strength<=0||b.shape<0||b.shape>=shapeCount)continue;
   const Shape& s=shapeTable[b.shape];
   float x1=s.x0+s.w*SHAPE_CELL,y1=s.y0+s.h*SHAPE_CELL;
   // Snow pushed aside by the body piles up in a bank this wide around it (bumpers, sides).
   constexpr float BANK=.5f;
   float lu=1e9f,lv=1e9f,hu=-1e9f,hv=-1e9f,low=1e9f;
   for(float lx:{s.x0-BANK,x1+BANK})for(float ly:{s.y0-BANK,y1+BANK}){
     float wx=b.o[0]+b.r[0]*lx+b.f[0]*ly+b.u[0]*s.meanZ,wy=b.o[1]+b.r[1]*lx+b.f[1]*ly+b.u[1]*s.meanZ;
     float u=texU(wx),v=texV(wy);
     lu=min(lu,u);hu=max(hu,u);lv=min(lv,v);hv=max(hv,v);
     low=min(low,b.o[2]+b.r[2]*lx+b.f[2]*ly+b.u[2]*s.minZ);
   }
   if(hu<0||hv<0||lu>=S||lv>=S)continue;
   float fade=windowFade((lu+hu)*.5f,(lv+hv)*.5f);
   if(fade<=0)continue;
   // As fresh snow falls the cut fills up again.
   float lift=(1-b.strength*fade)*.6f;
   // Skip a body that clears the snow top everywhere below it.
   int i0=max(0,int(floorf((lu-S/2)/16))+R),i1=min(N-1,int(floorf((hu-S/2)/16))+R+1);
   int j0=max(0,int(floorf((lv-S/2)/16))+R),j1=min(N-1,int(floorf((hv-S/2)/16))+R+1);
   float top=-1e9f;
   for(int j=j0;j<=j1;j++)for(int i=i0;i<=i1;i++){int id=j*N+i;if(good[id])top=max(top,verts[id].z);}
   if(low+lift>=top)continue;
   float plough=b.strength*fade*sat((top-low-lift)/.12f);
   float det=b.r[0]*b.f[1]-b.r[1]*b.f[0];
   if(abs(det)<.2f)continue;              // on its side or upside down
   // Local coordinates are affine in the texel position: step along a row by adding, and
   // walk only the part of the row inside the rotated body rectangle.
   float inv=1.f/det,texel=step/16.f;
   float lxx=texel*b.f[1]*inv,lyx=-texel*b.r[1]*inv;     // d(local)/d(texel x)
   float lxy=-texel*b.f[0]*inv,lyy=texel*b.r[0]*inv;     // d(local)/d(texel y)
   float wx0=(-S/2/16.f+cx)*step-b.o[0]-b.u[0]*s.meanZ,wy0=(-S/2/16.f+cy)*step-b.o[1]-b.u[1]*s.meanZ;
   float lx00=(wx0*b.f[1]-wy0*b.f[0])*inv,ly00=(b.r[0]*wy0-b.r[1]*wx0)*inv;   // at texel (0,0)
   float zr=b.r[2],zf=b.f[2],zu=b.u[2],zo=b.o[2]+lift,scale=1.f/SHAPE_CELL;
   int xa=max(0,int(lu)),xb=min(S-1,int(hu)+1);
   for(int y=max(0,int(lv));y<=min(S-1,int(hv)+1);y++){
     bool farRow=abs(y-S/2)>152;
     if(farRow&&(y&1))continue;
     float lx0=lx00+lxy*y,ly0=ly00+lyy*y;
     // Row interval where s.x0 <= lx < x1 and s.y0 <= ly < y1.
     float lo=float(xa),hi=float(xb);
     auto clip=[&](float v0,float dv,float a,float c){
       if(abs(dv)<1e-7f){if(v0<a||v0>=c)hi=-1;return;}
       float t0=(a-v0)/dv,t1=(c-v0)/dv;if(t0>t1)swap(t0,t1);
       lo=max(lo,t0);hi=min(hi,t1);
     };
     clip(lx0,lxx,s.x0-BANK,x1+BANK);clip(ly0,lyx,s.y0-BANK,y1+BANK);
     if(hi<lo)continue;
     int x=max(xa,int(ceilf(lo-.001f))),xe=min(xb,int(floorf(hi+.001f)));
     int stride=(farRow||xe<S/2-152||x>S/2+152)?2:1;
     if(stride==2)x+=(x&1);
     float lx=lx0+lxx*x,ly=ly0+lyx*x;
     for(;x<=xe;x+=stride,lx+=lxx*stride,ly+=lyx*stride){
       if(lx<s.x0||lx>=x1||ly<s.y0||ly>=y1){
         // Outside the body: the bank. Larger in front of and behind the body (the bumper
         // pushes a heap), lower along the sides. A later record cuts the bank it drives over.
         float ex=max({s.x0-lx,lx-x1,0.f}),ey=max({s.y0-ly,ly-y1,0.f}),d=sqrtf(ex*ex+ey*ey);
         float rim=.68f+.32f*ey/max(.001f,d);
         float w=plough*rim*smooth(d/.12f)*smooth((BANK-d)/.28f);
         if(w<.04f)continue;
         uint16_t& o=ploughs[y*S+x];
         unsigned bk=unsigned(255*w);
         if(bk>(o>>8u)){o=uint16_t((o&255u)|(bk<<8));ploughUsed=true;}
         // A bank is smooth: the 10 cm mesh is enough for it.
         int a=((y-S/2)>>4)+R,qi=((x-S/2)>>4)+R;
         if(bk>40&&a>=0&&qi>=0&&a<N-1&&qi<N-1)bodyRefine[a*N+qi]=true;
         continue;
       }
       int ci=int((lx-s.x0)*scale),cj=int((ly-s.y0)*scale);
       if(ci<0||cj<0||ci>=s.w||cj>=s.h)continue;
       float lz=s.z[cj*s.w+ci];
       if(lz>1e8f)continue;
       // Round the corners of the underside instead of cutting a rectangle.
       float dx=max(0.f,.22f-min(lx-s.x0,x1-lx)),dy=max(0.f,.22f-min(ly-s.y0,y1-ly));
       float z=zo+zr*lx+zf*ly+zu*lz+smooth((sqrtf(dx*dx+dy*dy)-.22f)/.09f)*.30f;
       uint16_t q=uint16_t(clamp((z-pz+30.f)*100.f,0.f,65534.f));
       uint16_t& c=ceilings[y*S+x];
       if(q<c){c=q;ceilUsed=true;}
       int a=((y-S/2)>>4)+R,qi=((x-S/2)>>4)+R;
       if(a>=0&&qi>=0&&a<N&&qi<N){int k=a*N+qi;quadCeil[k]=min(quadCeil[k],z);quadTop[k]=max(quadTop[k],z);}
     }
   }
 }
 if(!ceilUsed)return;
 // Ceiling at each drift vertex.
 static float atVertex[N*N];
 for(int j=0;j<N;j++)for(int i=0;i<N;i++)atVertex[j*N+i]=ceilingAt((i-R)*16+S/2,(j-R)*16+S/2);
 // A quad under an even part of the body (floor, track bed) only needs its corners lowered.
 // Where the cut has an edge or a step inside the quad, a 10 cm mesh follows it.
 for(int j=0;j<N-1;j++)for(int i=0;i<N-1;i++){
   int a=j*N+i;if(quadCeil[a]>1e8f)continue;
   float top=-1e9f;bool covered=true;
   for(int k:{a,a+1,a+N,a+N+1}){if(good[k])top=max(top,verts[k].z);if(atVertex[k]>1e8f)covered=false;}
   if(quadCeil[a]>=top-.005f)continue;
   if(covered&&quadTop[a]-quadCeil[a]<.06f)continue;
   bodyRefine[a]=true;
 }
 for(int id=0;id<N*N;id++){
   if(!good[id]||atVertex[id]>=verts[id].z)continue;
   float floor0=groundZ[id]+.052f,d=max(0.f,atVertex[id]-floor0);
   relief[id]=min(relief[id],d);verts[id].z=floor0+relief[id];
 }
}
#include "interaction.inl"
static size_t terrainSize,exhaustStart;
// Keep the original road/car depth under exhaust sprites. Only divert nearby
// cells on this level, never the entire trail left by a moving vehicle.
static bool exhaustCell[N*N];
static vector<V> exhaustMesh;
static void markExhaust(){
 memset(exhaustCell,0,sizeof exhaustCell);
 for(auto z:effects->exhaust){
   if(z.half<=0)continue;
   int ii=int(roundf(z.x/step))-cx+R,jj=int(roundf(z.y/step))-cy+R;
   int radius=int(ceilf((z.half+4)/step));
   for(int j=max(0,jj-radius);j<=min(N-2,jj+radius);j++)
   for(int i=max(0,ii-radius);i<=min(N-2,ii+radius);i++){
     int k=j*N+i;
     float x=(cx+i-R+.5f)*step-z.x,y=(cy+j-R+.5f)*step-z.y;
     float back=-x*z.fx-y*z.fy;
     if(back<-.8f||back>3.6f||abs(x*z.fy-y*z.fx)>z.half+.55f)continue;
     if(good[k]&&abs(groundZ[k]-z.z)<1.4f)exhaustCell[k]=true;
   }
 }
}
// New ray results and streamed models change the drift a little at a time instead of in one
// frame: heights and alpha move towards the new values over about half a second. A cell seen for
// the first time (teleport, the far edge) takes its values at once; a new surface fades in.
float easeSeconds=.45f;

static void ease(){
 static float last=-1;
 float dt=last<0?1e3f:max(0.f,buildSeconds-last);last=buildSeconds;
 float k=easeSeconds>0?1-expf(-dt/easeSeconds):1.f;
 bool moving=false;
 for(int j=0;j<N;j++)for(int i=0;i<N;i++){
   int x=cx+i-R,y=cy+j-R,id=j*N+i;
   auto& e=easeRing[((y%N+N)%N)*N+(x%N+N)%N];
   float mt=((mask[id]>>16)&255)/255.f;
   if(!good[id]){
     if(e.x==x&&e.y==y)e.on=false;else e={x,y,0,0,mt,false};
     e.m+=(mt-e.m)*k;
     mask[id]=(mask[id]&0xff00ffff)|(DWORD(clamp(int(e.m*255+.5f),0,255))<<16);
     continue;
   }
   V& v=verts[id];
   float zt=v.z,at=(v.color>>24)/255.f;
   if(e.x!=x||e.y!=y)e={x,y,zt,at,mt,true,groundZ[id]};
   else{
     if(!e.on||abs(groundZ[id]-e.floor)>.5f){e.z=zt;e.a=0;}
     else e.z+=(zt-e.z)*k;
     e.a+=(at-e.a)*k;e.m+=(mt-e.m)*k;e.on=true;e.floor=groundZ[id];
   }
   if(abs(zt-e.z)<.002f&&abs(at-e.a)<.008f&&abs(mt-e.m)<.008f){e.z=zt;e.a=at;e.m=mt;}
   else moving=true;
   v.z=e.z;v.color=(v.color&0x00ffffff)|(DWORD(clamp(int(e.a*255+.5f),0,255))<<24);
   mask[id]=(mask[id]&0xff00ffff)|(DWORD(clamp(int(e.m*255+.5f),0,255))<<16);
   relief[id]=max(0.f,e.z-groundZ[id]-.052f);
 }
 stillEasing=moving;
}
static float bankHeight(float h){return h<1?h:1+.72f*(1-expf(-(h-1)/.72f));}
static void drifts(){
 prepareSurface();closePinholes();footprints();
 mesh.clear();valid=0;maxDepth=0;
 // Depth grows once the ground is white: a thin layer first, drifts from about 40%.
 float snow=smooth((amount-.38f)/.62f);
 for(int j=0;j<N;j++)for(int i=0;i<N;i++){
   int x=cx+i-R,y=cy+j-R,id=j*N+i;auto& c=surface[id];
   float dx=(i-R)*step,dy=(j-R)*step;
   good[id]=dx*dx+dy*dy<(driftDistance+2)*(driftDistance+2)&&known(c,x,y)&&c.hit;
   groundZ[id]=c.z;
   mappedOpen[id]=good[id]&&c.baked&&!c.roof&&c.cover>0;
   roadside[id]=good[id]&&!c.roof&&roadAt(x*step,y*step)>.52f;
   {float up=clamp(c.up,.3f,1.f);slopeTan[id]=sqrtf(max(0.f,1-up*up))/up;}
   raw[id]=0;mask[id]=D3DCOLOR_XRGB(255,128,0);
   if(!good[id])continue;
   valid++;
   float wx=x*step,wy=y*step;
   float dist=sqrtf((wx-px)*(wx-px)+(wy-py)*(wy-py));
   float fade=smooth((driftDistance-dist)/min(38.f,driftDistance*.32f));
   float bank=0;
   for(auto d:{Offset{1,0},Offset{-1,0},Offset{0,1},Offset{0,-1}}){
     if(i+d.x<0||i+d.x>=N||j+d.y<0||j+d.y>=N)continue;
     auto& b=surface[id+d.x+d.y*N];
     if(known(b,x+d.x,y+d.y)&&b.hit&&(b.z>c.z+.33f||b.cover<c.cover-.22f))bank+=.24f;
   }
   // Raised landings and stair treads can share the pavement material.
   // Carry the upper lip across one grid cell, without bridging a tall drop.
   if(!c.roof&&c.cover>0&&i&&j&&i<N-1&&j<N-1){
     for(int off:{-N-1,-N,-N+1,-1,1,N-1,N,N+1}){
       const auto& b=surface[id+off];
       float dz=b.z-c.z;
       if(!b.hit||b.roof||b.cover<=0||abs(dz)<.075f||abs(dz)>.30f||min(c.up,b.up)<.72f)continue;
       curbBlend[id]=1;
       curbMin[id]=max(curbMin[id],max(0.f,dz)+.038f);
     }
   }
   // Under a roof the wind blows snow in from the open side: a thin layer under a bus stop or
   // a canopy, bare floor deep under a large roof or a bridge.
   float shelter=0;
   if(c.roof){
     int roofed=0,all=0;
     for(int dj=-2;dj<=2;dj++)for(int di=-2;di<=2;di++){
       if(i+di<0||i+di>=N||j+dj<0||j+dj>=N)continue;
       auto& b=surface[id+di+dj*N];all++;
       if(!known(b,x+di,y+dj)||(b.hit&&b.roof))roofed++;
     }
     shelter=.3f+.7f*smooth((float(roofed)/max(1,all)-.42f)/.5f);
   }
   int value=int(255*(1-fade*shelter));int elevation=clamp(int(round((c.z-pz)*8))+128,0,255);
   // Snow swept off between the rails by a passing train.
   value=int(value*(1-.75f*sat(c.clear)));
   mask[id]=D3DCOLOR_XRGB(value,elevation,int(255*sat(c.track)));
   // Open fields drift up to the waist, banks pile at walls and along the roads.
   float h=(.055f+.40f*windAt(x,y)+.28f*bank)*(1+.55f*c.field)+.85f*bermAt(x,y);
   raw[id]=snow*fade*max(curbMin[id]*sat(depthScale),bankHeight(min(1.05f,h)*depthScale)*smooth((c.cover-.46f)*1.96f));
 }
 // Smooth the drift height over neighbours on the same level to remove the 0.8 m staircase.
 for(int j=0;j<N;j++)for(int i=0;i<N;i++){
   int id=j*N+i;relief[id]=raw[id];
   if(!good[id]||i==0||j==0||i==N-1||j==N-1)continue;
   float sum=raw[id]*4,wsum=4;float z=surface[id].z;
   for(int dj=-1;dj<=1;dj++)for(int di=-1;di<=1;di++){
     if(!di&&!dj)continue;int k=id+di+dj*N;
     if(!good[k]||abs(surface[k].z-z)>min(.4f,stepLimit(k,id)))continue;
     float w=(di&&dj)?1.f:2.f;sum+=raw[k]*w;wsum+=w;
   }
   relief[id]=sum/wsum;
 }
 for(int j=0;j<N;j++)for(int i=0;i<N;i++){
   int id=j*N+i;if(!good[id])continue;
   auto& c=surface[id];
   float wx=(cx+i-R)*step,wy=(cy+j-R)*step;
   float dist=sqrtf((wx-px)*(wx-px)+(wy-py)*(wy-py)),fade=smooth((driftDistance-dist)/min(38.f,driftDistance*.32f));
   float depth=relief[id];
   if(curbBlend[id]>0&&i>0&&j>0&&i<N-1&&j<N-1){
     float sum=0,weight=0;
     for(int dj=-1;dj<=1;dj++)for(int di=-1;di<=1;di++){
       int k=id+di+dj*N;
       if(!good[k]||abs(groundZ[k]-groundZ[id])>.31f||broken(id,k))continue;
       float w=(di?1.f:2.f)*(dj?1.f:2.f);
       sum+=w*(groundZ[k]+relief[k]);weight+=w;
     }
     raw[id]=max(curbMin[id]*snow*fade*sat(depthScale),depth+curbBlend[id]*(sum/weight-groundZ[id]-depth));
   }else raw[id]=depth;
 }
 // Limit snow gradients on the same floor. At drop-offs roll the lip down
 // before the last vertex, so a diagonal retaining wall cannot create teeth.
 for(int j=1;j<N-1;j++)for(int i=1;i<N-1;i++){
   int k=j*N+i;
   if(!good[k]||raw[k]<.06f)continue;
   for(int off:{-N-1,-N,-N+1,-1,1,N-1,N,N+1}){
     int b=k+off;
     if(!good[b]||(groundZ[k]-groundZ[b]>.32f&&broken(k,b))){
       raw[k]=min(raw[k],.06f);break;
     }
   }
 }
 // Holes and steps: the mesh stops at the last vertex before them, so it rolls
 // down there. Do it before the gradient limit, which then turns a deep bank
 // next to a wall or a ramp into a slope instead of a cliff one cell away.
 for(int j=0;j<N;j++)for(int i=0;i<N;i++){
   int id=j*N+i;rim[id]=false;if(!good[id])continue;
   bool edge=i==0||j==0||i==N-1||j==N-1;
   for(int dj=-1;dj<=1&&!edge;dj++)for(int di=-1;di<=1;di++){
     int k=id+di+dj*N;if(!good[k]||abs(surface[k].z-surface[id].z)>.65f||broken(k,id)){edge=true;break;}
   }
   rim[id]=edge;
   if(edge)raw[id]=min(raw[id]*.35f,.075f);
 }
 for(int pass:{1,-1}){
   for(int y=1;y<N-1;y++)for(int x=1;x<N-1;x++){
     int k=pass>0?y*N+x:N*N-1-y*N-x;
     if(!good[k]||raw[k]<.26f)continue;
     for(int off:{1,N,N+1,N-1}){
       int b=k-pass*off;
       if(!good[b]||abs(groundZ[b]-groundZ[k])>.31f)continue;
       float cap=raw[b]+(off==1||off==N?.30f:.42f);
       raw[k]=min(raw[k],cap);
     }
   }
 }
 for(int j=0;j<N;j++)for(int i=0;i<N;i++){
   int id=j*N+i;if(!good[id])continue;
   auto& c=surface[id];
   float wx=(cx+i-R)*step,wy=(cy+j-R)*step;
   float dist=hypotf(wx-px,wy-py),fade=smooth((driftDistance-dist)/min(38.f,driftDistance*.32f));
   float depth=raw[id];

   // Fade out at holes and steps so the drift edge blends into the flat cover.
   bool edge=rim[id];
   float wear=1-((mask[id]>>16)&255)/255.f;
   // Surfaces only the rays know (server objects, platforms, floors under a canopy) have no flat
   // cover below the drift: keep a thin layer there instead of fading it out at the edges.
   float thin=!c.baked&&(c.cover>0||c.roof)?.92f*smooth(amount*8):0.f;
   float alpha=fade*max(edge?0.f:smooth(depth/.025f),thin)*(1-wear);
   if(edge)alpha=fade*max(thin,smooth(depth/.025f))*(1-wear);
   if(!c.roof&&c.field>.9f)alpha=max(alpha,fade*smooth(amount*2));
   if(curbBlend[id]>0){
     depth=max(depth,curbMin[id]*snow*fade*sat(depthScale));
     alpha=max(alpha,fade*snow*curbBlend[id]*sat(depthScale));
   }
   if(thin>0)depth=max(depth,.012f);
   relief[id]=depth;
   verts[id]={wx,wy,c.z+.052f+depth,D3DCOLOR_ARGB(int(alpha*255),230,150,255)};
 }
 ease();
 for(int id=0;id<N*N;id++)if(good[id])maxDepth=max(maxDepth,relief[id]);
 for(int j=1;j<N-1;j++)for(int i=1;i<N-1;i++){
   int k=j*N+i;if(!good[k])continue;
   float dx=relief[k+1]-relief[k-1],dy=relief[k+N]-relief[k-N];
   int shade=clamp(int(150+(dx-dy)*132-32*max(0.f,.18f-relief[k])),65,225);
   verts[k].color=(verts[k].color&0xffff00ff)|(shade<<8);
 }
 bodyCuts();
 localEffects();
 markExhaust();exhaustMesh.clear();
 for(int j=0;j<N-1;j++)for(int i=0;i<N-1;i++){
   int a=j*N+i,b=a+1,c=a+N,d=a+N+1;
   if(!good[a]&&!good[b]&&!good[c]&&!good[d])continue;
   auto& batch=exhaustCell[a]?exhaustMesh:mesh;
   // Close exposed edges down to their own ground, never span a step.
   auto skirt=[&](int u,int v,int off){
     if(!good[u]||!good[v]||broken(u,v)||max(relief[u],relief[v])<.022f)return;
     if(good[u+off]&&good[v+off]&&!broken(u,u+off)&&!broken(v,v+off))return;
     V A=verts[u],B=verts[v],C=A,D=B;
     C.z=groundZ[u]+.01f;D.z=groundZ[v]+.01f;
     // Opaque base closes the vertical lip where the ground has no baked layer.
     batch.insert(batch.end(),{A,B,C,C,B,D});
   };
   if(good[a]&&good[b]&&good[c]&&good[d]&&!broken(a,b)&&!broken(a,c)&&!broken(b,d)&&!broken(c,d)&&max({relief[a],relief[b],relief[c],relief[d]})>.022f){
     if(i>0)skirt(a,c,-1);
     if(j>0)skirt(a,b,-N);
     if(i<N-2)skirt(b,d,1);
     if(j<N-2)skirt(c,d,N);
   }
   // Select a complete alternate diagonal before subdividing a partial quad.
   bool t1=usable(a,b,c),t2=usable(b,d,c);
   if(!(t1&&t2)){
     bool alt1=usable(a,b,d),alt2=usable(a,d,c);
     if(int(alt1)+int(alt2)>int(t1)+int(t2)){
       if(alt1)triangle(batch,a,b,d);
       if(alt2)triangle(batch,a,d,c);
       continue;
     }
   }
   if((refine[a]||bodyRefine[a])&&(hasInk||hasBlade||max({relief[a],relief[b],relief[c],relief[d]})>.003f)){
     int x=(i-R)*16+S/2,y=(j-R)*16+S/2;
     // Fine mesh near the player; a neighbour with the coarse one gets a matching edge.
     auto divOf=[&](int ii,int jj){
       if(ii<0||jj<0||ii>=N-1||jj>=N-1)return 0;
       int q=jj*N+ii;
       if(!refine[q]&&!bodyRefine[q])return 0;
       return (ii-R)*(ii-R)+(jj-R)*(jj-R)<8*8?16:8;
     };
     int div=divOf(i,j);
     auto coarse=[&](int ii,int jj){return div==16&&divOf(ii,jj)==8;};
     stampTriangle(batch,a,b,c,x,y,1,div,coarse(i,j-1),coarse(i-1,j));
     stampTriangle(batch,d,c,b,x+16,y+16,-1,div,coarse(i,j+1),coarse(i+1,j));
     continue;
   }
   if(t1)triangle(batch,a,b,c);
   if(t2)triangle(batch,b,d,c);
 }
 exhaustStart=mesh.size();
 mesh.insert(mesh.end(),exhaustMesh.begin(),exhaustMesh.end());
}
static double clockMs(){
 static LARGE_INTEGER f{};if(!f.QuadPart)QueryPerformanceFrequency(&f);
 LARGE_INTEGER c;QueryPerformanceCounter(&c);return double(c.QuadPart)*1000.0/double(f.QuadPart);
}
static float buildMs=0,renderMs=0,peakBuildMs=0,renderPeak=0,chunkPeak=0,uploadPeak=0,snapPeak=0;
// ---------------------------------------------------------------- background rebuild
// The game thread copies the inputs (about 2 MB), the worker builds the mesh, the footprint
// and mask textures; the game thread uploads them on a later frame. The game never waits.
struct Job {unsigned printEnd=0;unsigned run[4]{};float tips[4][2]{};float scale=2,distance=140,tracks=TRACK_DEFAULT;int cx=0,cy=0;float px=0,py=0,pz=0,amount=0,seconds=0;unsigned frame=0,changes=0;};
static Cell gridSnap[N*N];
static Print printSnap[PRINTS];
static Seg segSnap[SEGS];
static Wade wadeSnap[WADES+1];
static Body bodySnap[BODIES+PREVIEW];
static unsigned char residentSnap[65536];
static Job job;
static volatile LONG jobState=0;      // 0 idle, 1 building, 2 ready to upload
static HANDLE jobEvent=nullptr;
static double lastJobStart=-1e9;
static size_t drawnSize=0,drawnExhaustStart=0;            // vertices of the published drift mesh
static bool asyncBuild=true;
static void timeBuild(double t0){
 float ms=float(clockMs()-t0);buildMs=buildMs*.9f+ms*.1f;peakBuildMs=max(peakBuildMs*.995f,ms);
}
static DWORD WINAPI workerMain(void*){
 effects=&fxSnap;gridView=gridSnap;dynView=&dynSnap;presentView=nullptr;printView=printSnap;segView=segSnap;wadeView=wadeSnap;bodyView=bodySnap;residentView=residentSnap;useRoadSnap=true;
 for(;;){
   WaitForSingleObject(jobEvent,INFINITE);
   presentView=presentSnap.empty()?nullptr:presentSnap.data();presentCount=presentSnap.size();
   depthScale=job.scale;driftDistance=job.distance;trackDistance=job.tracks;cx=job.cx;cy=job.cy;px=job.px;py=job.py;pz=job.pz;amount=job.amount;frame=job.frame;buildSeconds=job.seconds;
   double t0=clockMs();
   drifts();terrainSize=mesh.size();
   timeBuild(t0);
   MemoryBarrier();InterlockedExchange(&jobState,2);
 }
}
static Job liveJob(){
 Job j;
 for(int i=0;i<4;i++){
   j.run[i]=wheelRun[i];j.tips[i][0]=liveWheel[i][2];j.tips[i][1]=liveWheel[i][3];
 }
 j.printEnd=nextPrint;j.scale=depthScale;j.distance=driftDistance;j.tracks=trackDistance;j.cx=cx;j.cy=cy;j.px=px;j.py=py;j.pz=pz;j.amount=amount;j.seconds=seconds;j.frame=frame;j.changes=changes;return j;}
static void publish(){
 // Bridge all motion since this exact snapshot, including movement during the build.
 for(int i=0;i<4;i++)if(job.run[i]==wheelRun[i]){
   liveWheel[i][0]=job.tips[i][0];liveWheel[i][1]=job.tips[i][1];
 }
 memcpy(published,sampling,sizeof sampling);sampleX=job.cx;sampleY=job.cy;depthReady=true;
 if(queuedContact){trackDelay=float(clockMs()-queuedContact);queuedContact=0;}
 bakedPrint=job.printEnd;++builds;builtChanges=job.changes;builtFrame=job.frame;builtAmount=job.amount;
 builtTrackDistance=job.tracks;builtCx=job.cx;builtCy=job.cy;builtPz=job.pz;drawnSize=terrainSize;drawnExhaustStart=exhaustStart;
}
static bool startJob(){
 if(!jobEvent){
   jobEvent=CreateEventW(nullptr,FALSE,FALSE,nullptr);
   HANDLE t=jobEvent?CreateThread(nullptr,0,workerMain,nullptr,0,nullptr):nullptr;
   if(!t){if(jobEvent)CloseHandle(jobEvent);jobEvent=nullptr;return false;}
   SetThreadPriority(t,THREAD_PRIORITY_BELOW_NORMAL);CloseHandle(t);
 }
 double s0=clockMs();
 memcpy(fx.heat,stains,sizeof stains);fxSnap=fx;
 memcpy(gridSnap,grid,sizeof grid);memcpy(printSnap,prints,sizeof prints);
 memcpy(segSnap,segs,sizeof segs);memcpy(wadeSnap,wades,sizeof wades);memcpy(bodySnap,bodies,sizeof bodies);
 memcpy(residentSnap,resident,sizeof resident);
 if(presentSnap.size()!=present.size())presentSnap.resize(present.size());
 if(!present.empty())memcpy(presentSnap.data(),present.data(),present.size());
 if(roadSnapVersion!=roadVersion){
   memcpy(roadSnap,roadWin,sizeof roadSnap);
   roadSnapView={roadSnap,roadX0,roadY0,roadWest,roadNorth,roadScale};roadSnapVersion=roadVersion;
 }
 if(dynSnapVersion!=dynVersion){dynSnap=dynVerts;dynSnapVersion=dynVersion;}
 queuedContact=oldestContact;oldestContact=0;job=liveJob();lastJobStart=clockMs();
 snapPeak=max(snapPeak*.985f,float(lastJobStart-s0));
 MemoryBarrier();InterlockedExchange(&jobState,1);SetEvent(jobEvent);
 return true;
}
// Wait for a running build and drop or publish it. Called before the shared state is reset.
static void finishJob(){
 while(jobState==1)Sleep(0);
 if(jobState==2){InterlockedExchange(&jobState,0);publish();}
}
namespace {
// Synchronous rebuild from the live state (tests, and when the worker cannot start).
void build(){
 finishJob();
 double t0=clockMs();
 memcpy(fx.heat,stains,sizeof stains);buildSeconds=seconds;
 drifts();terrainSize=mesh.size();
 timeBuild(t0);
 job=liveJob();publish();
}
bool stale(){
 if(!builds)return true;
 if(residentPending){
   residentPending=false;
   if(memcmp(residentSeen,resident,sizeof residentSeen)){memcpy(residentSeen,resident,sizeof residentSeen);++changes;}
 }
 if((changes!=builtChanges||stillEasing)&&frame-builtFrame>=3)return true;
 return abs(amount-builtAmount)>.004f&&frame-builtFrame>=12;
}
// Local world-space snow, wind and stream. Time is simulation time, not frame count.
struct Spray {float x,y,z,vx,vy,vz,t,size;};
static Spray spray[512];
static unsigned sprayHead;
static float jet[6],jetUntil=-1,jetForwardX=0,jetForwardY=1;
static D3DMATRIX billboard{};
// Small world-space cache from the preceding light pass. No extra draws.
struct FlakeLight {float x,y,z,dx,dy,dz,power;bool lamp;};
static FlakeLight flakeLights[4];
static int flakeCount=0;
static int flakeCode(float x,float y,float z){
 float best=0;bool warm=false;
 for(int i=0;i<flakeCount;i++){
   const auto& l=flakeLights[i];
   float a=x-l.x,b=y-l.y,c=z-l.z;
   float f=a*l.dx+b*l.dy+c*l.dz;
   if(f<=0)continue;
   float d2=a*a+b*b+c*c;
   float width=l.lamp?.12f+.70f*f*f:.65f+.12f*f*f;
   float off=max(0.f,d2-f*f)+(l.lamp?0.f:5*c*c);
   if(off>=width)continue;
   float v=l.power*smooth(1-off/width)/(1+d2*(l.lamp?.035f:.012f));
   if(v>best){best=v;warm=l.lamp;}
 }
 return best>.008f?(warm?128:2)+int(125*sat(best)):0;
}
static void mote(float x,float y,float z,float r,float tilt,int alpha){
 int code=flakeCount?flakeCode(x,y,z):0;
 auto point=[&](float a,float b){
   float u=a*r+tilt*b,v=b*r;
   return V{x+u*billboard._11+v*billboard._12,y+u*billboard._21+v*billboard._22,z+u*billboard._31+v*billboard._32,
     D3DCOLOR_ARGB(clamp(alpha,0,255),code,a>0?255:0,b>0?255:0)};
 };
 V a=point(-1,-1),b=point(1,-1),c=point(1,1),d=point(-1,1);
 flakes.insert(flakes.end(),{a,b,c,a,c,d});
}
static float wrapNear(float x,float centre,float width){
 return x-width*floorf((x-centre)/width+.5f);
}
static void buildFlakes(){
 flakes.clear();
 float gust=weather*(.92f+.08f*sinf(seconds*.85f));
 float snowfall=.18f+.82f*smooth(amount/.25f);
 if(rate>0)for(int i=0;i<int(790*weather*snowfall);i++){
   float x=wrapNear(noise(i,1)*34+windTravel,px,34);
   float y=wrapNear(noise(i,2)*34+windTravel*.19f+.075f*sinf(seconds*1.3f+i),py,34);
   float z=wrapNear(noise(i,3)*15-seconds*(1.12f+noise(i,5)*1.05f),pz+3.5f,15);
   int a=int(round(x/step)),b=int(round(y/step));auto& c=at(a,b);
   if(!known(c,a,b)||!c.hit||c.cover<=0||z<c.z)continue;
   float fade=sat((17-max(abs(x-px),abs(y-py)))*.33f)*sat(7.5f-abs(z-pz-3.5f));
   float r=.009f+.018f*noise(i,4);
   mote(x,y,z,r,-r*.13f*gust,int(fade*(115+105*noise(i,8))));
 }
 if(rate>0&&amount>.22f)for(int i=0;i<int(135*weather);i++){
   float x=wrapNear(noise(i,11)*24+windTravel*1.16f,px,24);
   float y=wrapNear(noise(i/9,12)*24+noise(i,7)*.58f+windTravel*.22f,py,24);
   int a=int(round(x/step)),b=int(round(y/step));auto& c=at(a,b);
   if(!known(c,a,b)||!c.hit||c.roof||c.cover<.35f)continue;
   float z=c.z+.09f+snow_depth_at(x,y,c.z)+noise(i,9)*.17f;
   mote(x,y,z,.014f+.02f*noise(i,8),-.012f*gust,int(39*gust*smooth((amount-.22f)/.18f)));
 }
 for(auto& s:spray){
   float t=seconds-s.t;
   bool dust=s.size>.035f;
   float life=dust?.85f:.58f;
   if(!s.size||t<0||t>life)continue;
   float travel=(1-expf(-(dust?4.f:1.6f)*t))/(dust?4.f:1.6f);
   float z=s.z+(dust?s.vz*travel-.48f*t*t:t*(s.vz-4.9f*t));
   float wind=dust?weather*t*t*.68f:0;
   if(z<s.z-.08f)continue;
   mote(s.x+s.vx*travel+wind,s.y+s.vy*travel+.45f*wind,z,s.size*(dust?1+4*t:1),0,
        int((dust?49:195)*smooth(1-t/life)*smooth((z-s.z+.08f)/.11f)));
 }
 if(jetUntil>=seconds){
   float fx=.8f*jetForwardX,fy=.8f*jetForwardY;
   float dx=jet[3]-jet[0]-fx,dy=jet[4]-jet[1]-fy,dz=jet[5]-jet[2];
   auto edge=[&](float t,float side){
     float r=side*(.0065f+.004f*t);
     // Keep the first 10 cm aligned with the player. Bend continuously
     // toward the pen and orient the ribbon across the local tangent.
     float u=max(0.f,(t-.125f)/.875f),bend=u*u*(2-u);
     float slope=u*(4-3*u)/.875f;
     float tx=fx+dx*slope,ty=fy+dy*slope,len=max(.01f,hypotf(tx,ty));
     return V{jet[0]+t*fx+dx*bend-r*ty/len,jet[1]+t*fy+dy*bend+r*tx/len,
       jet[2]-.04f*t+(dz+.04f)*u*u,
       D3DCOLOR_ARGB(203,1,side>0?255:0,int(t*255))};
   };
   for(int i=0;i<32;i++){
     float t=i/32.f,u=(i+1)/32.f;
     V a=edge(t,-1),b=edge(t,1),c=edge(u,1),d=edge(u,-1);
     flakes.insert(flakes.end(),{a,b,c,a,c,d});
   }
 }
}
}
static void resetParticles(){for(auto& q:spray)q={};jetUntil=-1;}
API void snow_jet(const float* coords){
 if(!coords){jetUntil=-1;return;}
 memcpy(jet,coords,sizeof jet);jetUntil=seconds+.22f;
}
API void snow_spray(float x,float y,float z,float vx,float vy,float strength){
 float speed=hypotf(vx,vy);if(speed<.1f)return;
 float energy=sat(strength)*sat(speed/12.f);
 for(int i=0;i<int(2+6*energy);i++){
   unsigned k=sprayHead++;bool dust=i%3==0;
   float lateral=(noise(k,12)-.5f)*(1.2f+3.6f*energy);
   float back=(.08f+.16f*noise(k,10))*min(24.f,speed);
   float lift=(dust?.45f:.6f)+noise(k,7)*(.55f+1.85f*energy);
   float spread=.18f*(noise(k,29)-.5f)/speed;
   spray[k%512]={x-vy*spread,y+vx*spread,z,(-back*vx-lateral*vy)/speed,(-back*vy+lateral*vx)/speed,lift,seconds,
     dust?.042f+.06f*energy*noise(k,42):.009f+.018f*noise(k,3)};
 }
}
API void snow_fade(float dt){
 if(rate>0||!amount){
   for(auto& b:fx.blades)if(b.life>0)b.life=amount?max(0.f,b.life-dt*rate/100):0;
   for(auto& p:fx.ink)if(p.power>0)p.power=amount?max(0.f,p.power-dt*rate/150):0;
   if(frame%12==0&&(bladeCursor||inkCursor||nextStain))++changes;
 }
 if(rate>0)for(auto& t:segs)if(t.strength>0)t.strength=max(0.f,t.strength-dt*rate/60.f);
 if(rate>0)for(auto& w:wades)if(w.strength>0)w.strength=max(0.f,w.strength-dt*rate/90.f);
 if(rate>0)for(auto& b:bodies)if(b.strength>0)b.strength=max(0.f,b.strength-dt*rate/75.f);
 if(rate>0)for(auto& c:grid)if(c.clear>0)c.clear=max(0.f,c.clear-dt*rate/90.f);
 if(amount<=0){for(auto& t:segs)t.strength=0;for(auto& p:prints)p.strength=0;for(auto& c:grid){c.track=0;c.clear=0;}for(auto& w:wades)w.strength=0;for(auto& b:bodies)b.strength=0;}
 if(rate>0)for(auto& p:prints)p.strength=max(0.f,p.strength-dt*rate/45.f);
 if(rate>0)for(auto& c:grid)c.track=max(0.f,c.track-dt*rate/60.f);
 if(rate>0)for(auto& s:stains)if(s.amount>0)s.amount=max(0.f,s.amount-dt*rate/150.f);
 if(amount<=0)for(auto& s:stains)s.amount=0;
}
// ---------------------------------------------------------------- snowy trees
// Foliage textures of the vegetation models (RodinaSnow.trees) are tinted towards snow in place:
// the colours of each DXT block move to white, in clumps, by the snow level. The original
// texture data is kept and written back when the snow goes. Only textures found alive in the
// game's TXD dictionaries in the same pass are touched.
namespace {
bool hedgeModel[65536]{};
vector<int> treeModels;
vector<string> treeNames;
bool treesOn=true,treesBroken=false;
float treeTarget=0,grassTarget=0;
// Shared ground dictionary and its LOD. Exact names only: exclude roads,
// fences, cliffs and any unrelated textures from the same dictionaries.
bool snowGrass(const char* name){
 if(!_strnicmp(name,"lod_",4))name+=4;
 for(auto key:{"dr_grass_1","dr_grass_1_bl_3","dr_grass_3","dr_grass_3_d","dr_hv128_bl_3","newgrassbrnles","grass1_a"})
   if(!_stricmp(name,key))return true;
 return false;
}
struct FoundTex {void* rw;void* raster;int width;char name[32];};
// Stages of the last pass, for /rsnow status: model infos, TXDs loaded, textures, name matches,
// D3D textures found, managed DXT/ARGB, tinted; raster offset of the D3D texture.
int treeDiag[8];
// GTA SA 1.0: CTxdStore::ms_pTxdPool (0xC8800C), TxdDef 12 bytes (RwTexDictionary* first),
// CBaseModelInfo::m_nTxdIndex (+0xA). RwTexDictionary: texture list head at +8; RwTexture:
// raster +0, list link +8, name +0x10. RwRaster width +0xC.
int readTreeTextures(const int* models,int n,FoundTex* out,int room){
 auto base=(BYTE*)GetModuleHandleW(nullptr);
 if(uintptr_t(base)!=0x400000)return -1;
 int used=0;
 __try{
   BYTE* pool=*(BYTE**)0xC8800C;if(!pool)return -2;
   BYTE* objects=*(BYTE**)pool;BYTE* flags=*(BYTE**)(pool+4);int size=*(int*)(pool+8);
   if(!objects||!flags||size<=0||size>100000)return -2;
   int visited[512];int nv=0;
   for(int k=0;k<n&&used<room;k++){
     int m=models[k];if(m<=0||m>=20000)continue;
     BYTE* info=((BYTE**)0xA9B0C8)[m];if(!info)continue;
     treeDiag[0]++;
     // The TXD and its parents (txdp): foliage may live in a shared parent dictionary.
     for(int txd=*(int16_t*)(info+0xA),depth=0;txd>=0&&txd<size&&depth<4&&used<room;depth++){
     if(flags[txd]&0x80)break;
     BYTE* entry=objects+txd*12;int parent=*(int16_t*)(entry+6);
     bool dup=false;for(int q=0;q<nv;q++)if(visited[q]==txd){dup=true;break;}
     if(dup)break;
     if(nv<512)visited[nv++]=txd;
     BYTE* dict=*(BYTE**)entry;
     if(!dict){txd=parent;continue;}
     treeDiag[1]++;
     BYTE* head=dict+8;BYTE* link=*(BYTE**)head;
     for(int guard=0;link&&link!=head&&guard<2048&&used<room;guard++){
       BYTE* tex=link-8;FoundTex& f=out[used];
       f.rw=tex;f.raster=*(void**)tex;f.width=f.raster?*(int*)((BYTE*)f.raster+0xC):0;
       memcpy(f.name,tex+0x10,31);f.name[31]=0;
       if(f.raster)used++;
       link=*(BYTE**)link;
     }
     txd=parent;
     }
   }
 }__except(EXCEPTION_EXECUTE_HANDLER){return -3;}
 return used;
}
// The D3D9 raster plugin data follows RwRaster; its first field is the IDirect3DTexture9*.
// The offset is found once: the field whose object has the vtable of a texture we created.
// A d3d9 wrapper of the client (overlay, ENB, the launcher) may give the game's textures another
// vtable than ours: then a field is accepted if it is a live D3D texture of the raster's width.
static bool executable(const void* p){
 MEMORY_BASIC_INFORMATION m{};
 return p&&VirtualQuery(p,&m,sizeof m)&&m.State==MEM_COMMIT&&!(m.Protect&PAGE_GUARD)&&
   (m.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY));
}
static bool readable(const void* p,size_t n){
 MEMORY_BASIC_INFORMATION m{};
 return p&&VirtualQuery(p,&m,sizeof m)&&m.State==MEM_COMMIT&&!(m.Protect&(PAGE_GUARD|PAGE_NOACCESS))&&
   (const BYTE*)p+n<=(const BYTE*)m.BaseAddress+m.RegionSize;
}
static bool isTexture(IDirect3DTexture9* t,int width){
 if(!readable(t,8))return false;
 void** vt=*(void***)t;
 if(!readable(vt,18*sizeof(void*))||!executable(vt[10])||!executable(vt[17]))return false;
 if(t->GetType()!=D3DRTYPE_TEXTURE)return false;
 D3DSURFACE_DESC d{};
 return SUCCEEDED(t->GetLevelDesc(0,&d))&&int(d.Width)==width;
}
static void* gameTexVtbl=nullptr;
IDirect3DTexture9* rasterTexture(void* raster,void* vtbl,int* offset,int width){
 __try{
   if(*offset>0){
     auto t=*(IDirect3DTexture9**)((BYTE*)raster+*offset);
     if(!t)return nullptr;
     void* v=*(void**)t;
     return v==vtbl||v==gameTexVtbl||isTexture(t,width)?t:nullptr;
   }
   for(int o=0x20;o<=0x100;o+=4){
     auto t=*(IDirect3DTexture9**)((BYTE*)raster+o);
     if(t&&readable(t,4)&&*(void**)t==vtbl){*offset=o;return t;}
   }
   for(int o=0x20;o<=0x100;o+=4){
     auto t=*(IDirect3DTexture9**)((BYTE*)raster+o);
     if(t&&isTexture(t,width)){*offset=o;gameTexVtbl=*(void**)t;return t;}
   }
 }__except(EXCEPTION_EXECUTE_HANDLER){}
 return nullptr;
}
struct TreeTex {void* rw=nullptr;IDirect3DTexture9* tex=nullptr;vector<vector<uint8_t>> orig;float applied=0;uint32_t sig=0;bool seen=false,hedge=false;};
vector<TreeTex> treeTex;
void tintRGB(float& r,float& g,float& b,float w,bool hedge=false){
 // Shared tree atlases contain both green foliage and brown or grey wood.
 if(!hedge&&(g<=r+.012f||g<=b+.012f))return;
 {
   // Preserve leaf contrast without carrying the original yellow-green chroma into snow.
   float lum=.65f+.34f*(.3f*r+.59f*g+.11f*b);
   r+=(lum*.86f-r)*w;g+=(lum*.93f-g)*w;b+=(lum-b)*w;
 }
}
uint16_t tint565(uint16_t c,float w,bool hedge=false){
 float r=((c>>11)&31)/31.f,g=((c>>5)&63)/63.f,b=(c&31)/31.f;tintRGB(r,g,b,w,hedge);
 return uint16_t((int(r*31+.5f)<<11)|(int(g*63+.5f)<<5)|int(b*31+.5f));
}
// Snow lies in clumps: a block weight from smooth noise over 8x8 texel cells.
float clump(int bx,int by,float f){return f*(1-(1-f)*.21f*(1-noise(bx>>1,by>>1)));}
void tintBlockDXT1(uint8_t* b,int bx,int by,float f,bool hedge=false){
 uint16_t c0=uint16_t(b[0]|b[1]<<8),c1=uint16_t(b[2]|b[3]<<8);uint32_t idx=b[4]|b[5]<<8|b[6]<<16|uint32_t(b[7])<<24;
 float w=hedge?f:clump(bx,by,f);bool four=c0>c1;
 uint16_t n0=tint565(c0,w,hedge),n1=tint565(c1,w,hedge);
 if(four){
   if(n0<n1){swap(n0,n1);idx^=0x55555555u;}
   else if(n0==n1){if((n0&31)<31)n0++;else n1--; /* Never carry blue into green. */}
 }else if(n0>n1){
   // Three colours and transparent black: keep c0 <= c1, swap indices 0 and 1 only.
   swap(n0,n1);uint32_t m=0;
   for(int t=0;t<16;t++){uint32_t v=(idx>>(2*t))&3;if(v<2)v^=1;m|=v<<(2*t);}
   idx=m;
 }
 b[0]=uint8_t(n0);b[1]=uint8_t(n0>>8);b[2]=uint8_t(n1);b[3]=uint8_t(n1>>8);
 b[4]=uint8_t(idx);b[5]=uint8_t(idx>>8);b[6]=uint8_t(idx>>16);b[7]=uint8_t(idx>>24);
}
void tintBlockColor4(uint8_t* b,int bx,int by,float f,bool hedge=false){
 // DXT3/5 colour block: always four colours.
 uint16_t c0=uint16_t(b[0]|b[1]<<8),c1=uint16_t(b[2]|b[3]<<8);float w=hedge?f:clump(bx,by,f);
 c0=tint565(c0,w,hedge);c1=tint565(c1,w,hedge);b[0]=uint8_t(c0);b[1]=uint8_t(c0>>8);b[2]=uint8_t(c1);b[3]=uint8_t(c1>>8);
}
uint32_t sigOf(const uint8_t* p,size_t n){uint32_t h=2166136261u;for(size_t i=0;i<min<size_t>(n,256);i++){h^=p[i];h*=16777619u;}return h;}
// Writes the original data tinted by f (0 = the original). Captures the original first if needed.
bool tintTexture(TreeTex& t,float f){
 D3DSURFACE_DESC d{};if(FAILED(t.tex->GetLevelDesc(0,&d)))return false;
 int kind=d.Format==D3DFMT_DXT1?1:(d.Format==D3DFMT_DXT3||d.Format==D3DFMT_DXT5)?2:(d.Format==D3DFMT_A8R8G8B8||d.Format==D3DFMT_X8R8G8B8)?3:0;
 if(!kind||d.Pool!=D3DPOOL_MANAGED)return false;
 DWORD levels=t.tex->GetLevelCount();
 auto shape=[&](DWORD l,int& rows,int& bytes){
   D3DSURFACE_DESC q{};t.tex->GetLevelDesc(l,&q);
   if(kind==3){rows=int(q.Height);bytes=int(q.Width)*4;}
   else{rows=max(1,int(q.Height+3)/4);bytes=max(1,int(q.Width+3)/4)*(kind==1?8:16);}
 };
 if(t.orig.empty()){
   for(DWORD l=0;l<levels;l++){
     int rows,bytes;shape(l,rows,bytes);D3DLOCKED_RECT r{};
     if(FAILED(t.tex->LockRect(l,&r,nullptr,D3DLOCK_READONLY))){t.orig.clear();return false;}
     vector<uint8_t> v(size_t(rows)*bytes);
     for(int y=0;y<rows;y++)memcpy(v.data()+size_t(y)*bytes,(uint8_t*)r.pBits+y*r.Pitch,bytes);
     t.tex->UnlockRect(l);t.orig.push_back(std::move(v));
   }
 }
 for(DWORD l=0;l<levels&&l<t.orig.size();l++){
   int rows,bytes;shape(l,rows,bytes);D3DLOCKED_RECT r{};
   if(FAILED(t.tex->LockRect(l,&r,nullptr,0)))return false;
   int scale=1<<l;   // clumps stay in place across mip levels
   for(int y=0;y<rows;y++){
     uint8_t* row=(uint8_t*)r.pBits+y*r.Pitch;
     memcpy(row,t.orig[l].data()+size_t(y)*bytes,bytes);
     if(f<=0)continue;
     if(kind==3){
       for(int x=0;x<bytes/4;x++){
         uint8_t* px=row+x*4;float w=t.hedge?f:clump((x*scale)>>2,(y*scale)>>2,f);
         float rr=px[2]/255.f,gg=px[1]/255.f,bb=px[0]/255.f;tintRGB(rr,gg,bb,w,t.hedge);
         px[2]=uint8_t(rr*255+.5f);px[1]=uint8_t(gg*255+.5f);px[0]=uint8_t(bb*255+.5f);
       }
     }else{
       int size=kind==1?8:16;
       for(int x=0;x<bytes/size;x++){
         if(kind==1)tintBlockDXT1(row+x*size,x*scale,y*scale,f,t.hedge);
         else tintBlockColor4(row+x*size+8,x*scale,y*scale,f,t.hedge);
       }
     }
   }
   if(l==0)t.sig=sigOf((uint8_t*)r.pBits,size_t(bytes));
   t.tex->UnlockRect(l);
 }
 t.applied=f;return true;
}
uint32_t currentSig(TreeTex& t){
 D3DSURFACE_DESC d{};if(FAILED(t.tex->GetLevelDesc(0,&d)))return 0;
 D3DLOCKED_RECT r{};if(FAILED(t.tex->LockRect(0,&r,nullptr,D3DLOCK_READONLY)))return 0;
 int bytes=d.Format==D3DFMT_DXT1?max(1,int(d.Width+3)/4)*8:(d.Format==D3DFMT_DXT3||d.Format==D3DFMT_DXT5)?max(1,int(d.Width+3)/4)*16:int(d.Width)*4;
 uint32_t h=sigOf((uint8_t*)r.pBits,size_t(bytes));t.tex->UnlockRect(0);return h;
}
void* textureVtable=nullptr;
int rasterOffset=0;
int treeCount=0,treeTinted=0;
// target 0..1; budget: textures to (re)write in this call, <0 = all.
void treeUpdate(float foliage,int budget,float grass=0){
 if(treesBroken||treeModels.empty()||!textureVtable)return;
 static FoundTex found[16384];
 memset(treeDiag,0,sizeof treeDiag);
 int n=readTreeTextures(treeModels.data(),int(treeModels.size()),found,16384);
 if(n<0){treesBroken=true;treeTex.clear();treeDiag[7]=n;return;}
 treeDiag[2]=n;
 for(auto& t:treeTex)t.seen=false;
 int count=0,tinted=0;
 for(int i=0;i<n;i++){
   bool ground=snowGrass(found[i].name);
   float target=ground?grass:foliage;
   bool wanted=ground;
   for(auto& name:treeNames)if(!_stricmp(name.c_str(),found[i].name)){wanted=true;break;}
   if(!wanted)continue;
   treeDiag[3]++;
   IDirect3DTexture9* tex=rasterTexture(found[i].raster,textureVtable,&rasterOffset,found[i].width);
   if(!tex)continue;
   D3DSURFACE_DESC d{};if(FAILED(tex->GetLevelDesc(0,&d))||int(d.Width)!=found[i].width)continue;
   treeDiag[4]++;
   if(d.Pool==D3DPOOL_MANAGED&&(d.Format==D3DFMT_DXT1||d.Format==D3DFMT_DXT3||d.Format==D3DFMT_DXT5||d.Format==D3DFMT_A8R8G8B8||d.Format==D3DFMT_X8R8G8B8))treeDiag[5]++;
   else treeDiag[7]=int(d.Pool)*1000+int(d.Format&0xff);
   TreeTex* e=nullptr;
   for(auto& t:treeTex)if(t.rw==found[i].rw&&t.tex==tex){e=&t;break;}
   if(!e){treeTex.push_back({});e=&treeTex.back();e->rw=found[i].rw;e->tex=tex;}
   string name=found[i].name;
   for(char& c:name)if(c>='A'&&c<='Z')c+=32;
   e->hedge=ground||name.find("bush")!=string::npos||name.find("hedge")!=string::npos||
     name.find("leaf")!=string::npos||name.find("leaves")!=string::npos||
     name=="birch_texture_1"||name=="pberk2"||name=="abies"||name=="abies3"||name=="vetvicky";
   e->seen=true;if(!ground)count++;
   // A reloaded texture (streamed out and in again) has its original data back.
   if(!e->orig.empty()&&e->applied>0&&currentSig(*e)!=e->sig){e->orig.clear();e->applied=0;}
   if(abs(e->applied-target)>.001f&&(ground||budget!=0)){
     if(e->orig.empty()&&target<=0){e->applied=0;continue;}
     if(tintTexture(*e,target)&&!ground&&budget>0)budget--;
   }
   if(!ground&&e->applied>0)tinted++;
 }
 treeTex.erase(remove_if(treeTex.begin(),treeTex.end(),[](const TreeTex& t){return !t.seen;}),treeTex.end());
 for(auto& t:treeTex)if(t.applied<=0)t.orig.clear();
 treeCount=count;treeTinted=tinted;treeDiag[6]=tinted;
}
}
API int snow_trees(const char* path){
 treeModels.clear();treeNames.clear();memset(hedgeModel,0,sizeof hedgeModel);treesBroken=false;
 if(!path)return -1;
 ResourceStream f(path,Asset::Trees);if(!f)return -1;
 char line[256];
 while(f.line(line,sizeof line)){
   char* e=line+strlen(line);while(e>line&&(e[-1]=='\n'||e[-1]=='\r'||e[-1]==' '))*--e=0;
   if(line[0]=='m'&&line[1]==' ')treeModels.push_back(atoi(line+2));
   else if(line[0]=='h'&&line[1]==' '){int id=atoi(line+2);if(id>0&&id<65536)hedgeModel[id]=true;}
   else if(line[0]=='t'&&line[1]==' '&&line[2])treeNames.push_back(line+2);
 }
 if(!f.complete()){treeModels.clear();treeNames.clear();return -2;}
 // Resolve land_rodina and LOD_land via their model info, even when the
 // mountain itself references a different TXD with inherited materials.
 treeModels.push_back(10972);treeModels.push_back(10973);
 return int(treeModels.size())-2;
}
API void snow_trees_enable(int on){treesOn=on!=0;}
API int snow_trees_state(int* tinted){if(tinted)*tinted=treeTinted;return treesBroken?-1:treeCount;}
// out[0..7]: see treeDiag; out[8] raster offset; out[9] target level x100; out[10] vtable found.
API void snow_trees_diag(int* out){
 for(int i=0;i<8;i++)out[i]=treeDiag[i];
 out[8]=rasterOffset;out[9]=int(treeTarget*100+.5f);out[10]=textureVtable?1:0;
}
static IDirect3DVertexShader9* vs=nullptr;
static IDirect3DPixelShader9 *ps=nullptr,*mistPS=nullptr;
// Read only the first mip of the native Rodina water jet. No shared TXD edits.
static vector<uint8_t> jetPixels;
static IDirect3DTexture9* jetTex=nullptr;
API int snow_stream(const char* path){
 FILE* f=nullptr;if(!path||fopen_s(&f,path,"rb")||!f)return 0;
 fseek(f,28,SEEK_SET);
 for(int i=0;i<4096;i++){
   DWORD h[29];if(fread(h,1,sizeof h,f)!=sizeof h||h[0]!=21||h[1]<104||h[1]>67108864)break;
   if(!_strnicmp((char*)h+32,"wjet2",6)&&h[25]==D3DFMT_DXT3&&h[26]==0x00800080&&h[28]==16384){
     jetPixels.resize(16384);if(fread(jetPixels.data(),1,16384,f)!=16384)jetPixels.clear();
     break;
   }
   fseek(f,h[1]-104,SEEK_CUR);
 }
 fclose(f);return !jetPixels.empty();
}
static IDirect3DTexture9 *tex=nullptr,*feet=nullptr,*roadTex=nullptr,*lattice=nullptr;
static IDirect3DVertexBuffer9* driftVB=nullptr;
static IDirect3DVertexBuffer9* dynVB=nullptr;
static UINT dynCapacity=0;static unsigned dynUploaded=0;
static UINT driftCapacity=0;
static IDirect3DStateBlock9* saved=nullptr;
static IDirect3DDevice9* current=nullptr;
static unsigned uploadedBuild=0,roadUploaded=0;
// Reset only invalidates default-pool resources. Keep managed terrain and foliage.
static void lostDevice(){
 finishJob();
 if(saved)saved->Release();saved=nullptr;
 if(tex)tex->Release();tex=nullptr;
 if(feet)feet->Release();feet=nullptr;
 if(driftVB)driftVB->Release();driftVB=nullptr;
 if(dynVB)dynVB->Release();dynVB=nullptr;
 driftCapacity=dynCapacity=uploadedBuild=dynUploaded=0;
}
API void snow_release(){
 // Give the trees their own textures back (needs no device: managed textures).
 if(!treeTex.empty())treeUpdate(0,-1);
 grassTarget=0;
 if(vs)vs->Release();if(ps)ps->Release();if(mistPS){mistPS->Release();mistPS=nullptr;}if(tex)tex->Release();if(feet)feet->Release();
 if(jetTex){jetTex->Release();jetTex=nullptr;}
 if(roadTex)roadTex->Release();if(driftVB)driftVB->Release();if(dynVB)dynVB->Release();dynVB=nullptr;dynCapacity=0;dynUploaded=0;if(saved)saved->Release();if(lattice)lattice->Release();
 lattice=nullptr;
 releaseChunks();
 vs=nullptr;ps=nullptr;tex=nullptr;feet=nullptr;roadTex=nullptr;driftVB=nullptr;saved=nullptr;
 driftCapacity=0;current=nullptr;uploadedBuild=0;roadUploaded=0;
}
static int lastDrawCalls=0,lastBuffers=0;
API int snow_stats(int* calls,int* buffers,int* rebuilds){
 if(calls)*calls=lastDrawCalls;if(buffers)*buffers=lastBuffers;if(rebuilds)*rebuilds=int(builds);
 return int(drawnSize/3);
}
static bool fillChunk(IDirect3DDevice9* dev,Chunk& ch){
 if(ch.vb)return true;
 if(!ch.verts||ch.verts>2000000)return false;
 if(FAILED(dev->CreateVertexBuffer(ch.verts*sizeof(V),D3DUSAGE_WRITEONLY,0,D3DPOOL_MANAGED,&ch.vb,nullptr))){ch.vb=nullptr;return false;}
 void* p=nullptr;
 if(FAILED(ch.vb->Lock(0,0,&p,0))){ch.vb->Release();ch.vb=nullptr;return false;}
 for(int k=ch.first;k<ch.first+ch.count;k++)memcpy((V*)p+tiles[k].first,tiles[k].v.data(),tiles[k].v.size()*sizeof(V));
 ch.vb->Unlock();return true;
}
// Chamfer distance to the asphalt edge, in 1/12-texel units. Visual channel only.
static void uploadRoads(D3DLOCKED_RECT lock){
 auto row=[&](int y){return (uint8_t*)lock.pBits+y*lock.Pitch;};
 for(int y=0;y<RW;y++){
   auto dst=row(y);auto src=roadWin+y*RW;
   for(int x=0;x<RW;x++){
     int i=2*x;dst[i]=src[x];
     if(src[x]<162||!x||!y||x==RW-1||y==RW-1){dst[i+1]=0;continue;}
     auto up=row(y-1)+i;
     dst[i+1]=uint8_t(min({255,12+dst[i-1],12+up[1],17+up[-1],17+up[3]}));
   }
 }
 for(int y=RW-2;y>0;y--){
   auto dst=row(y);auto down=row(y+1);
   for(int i=2*RW-3;i>=3;i-=2)if(dst[i])
     dst[i]=uint8_t(min({int(dst[i]),12+dst[i+2],12+down[i],17+down[i-2],17+down[i+2]}));
 }
}
static int renderSnow(IDirect3DDevice9 *dev,bool inScene){
 if(!dev||!frame)return -1;
 D3DMATRIX view{},proj{},unit{};
 if(FAILED(dev->GetTransform(D3DTS_VIEW,&view))||FAILED(dev->GetTransform(D3DTS_PROJECTION,&proj))
    ||fabsf(proj._34)<.5f||fabsf(proj._44)>.01f)return -2;
 IDirect3DSurface9 *depth=nullptr;
 if(FAILED(dev->GetDepthStencilSurface(&depth))||!depth)return -3;
 depth->Release();
 float eye[4]={};
 for(int i=0;i<3;i++)for(int j=0;j<3;j++)eye[i]-=view.m[3][j]*view.m[i][j];
 roadWindow(eye[0],eye[1]);
 if(!textureVtable){
   IDirect3DTexture9* probe=nullptr;
   if(SUCCEEDED(dev->CreateTexture(4,4,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&probe,nullptr))&&probe){textureVtable=*(void**)probe;probe->Release();}
 }
 {
   // Trees whiten with the snow level, in 5% steps; a few textures per pass, including newly streamed hedges.
   static unsigned treeFrame=0;
   float t=treesOn?smooth((amount-.04f)/.76f):0.f;t=roundf(t*20)/20;
   float grass=roundf(20*smooth((amount-.25f)/.60f))/20;
   if(++treeFrame%12==0||grass!=grassTarget||(t!=treeTarget&&treeFrame%5==0)){
     treeTarget=t;grassTarget=grass;treeUpdate(t,6,grass);
   }
 }
 bool wantJob=false;
 if(!asyncBuild){if(stale())build();}
 else{
   if(jobState==2){InterlockedExchange(&jobState,0);publish();}
   wantJob=jobState==0&&(oldestContact||stale())&&clockMs()-lastJobStart>=(oldestContact?24:60);
 }
 billboard=view;buildFlakes();
 if(!drawnSize&&flakes.empty()&&(tiles.empty()||amount==0)){
   if(wantJob&&!startJob())build();
   return 0;
 }
 if(current!=dev){if(current)snow_release();current=dev;}
 if(!saved&&FAILED(dev->CreateStateBlock(D3DSBT_ALL,&saved))){saved=nullptr;return -4;}
 if(FAILED(saved->Capture()))return -4;
 DWORD fogOn=0,fogTable=0,fogVertex=0,fogColor=0;float fogStart=0,fogEnd=0;
 dev->GetRenderState(D3DRS_FOGENABLE,&fogOn);dev->GetRenderState(D3DRS_FOGTABLEMODE,&fogTable);
 dev->GetRenderState(D3DRS_FOGVERTEXMODE,&fogVertex);dev->GetRenderState(D3DRS_FOGCOLOR,&fogColor);
 dev->GetRenderState(D3DRS_FOGSTART,(DWORD*)&fogStart);dev->GetRenderState(D3DRS_FOGEND,(DWORD*)&fogEnd);
 bool gameFog=fogOn&&(fogTable==D3DFOG_LINEAR||fogVertex==D3DFOG_LINEAR)&&isfinite(fogStart)&&isfinite(fogEnd)&&fogEnd>fogStart+1&&fogEnd<100000;
 D3DMATRIX world{};dev->GetTransform(D3DTS_WORLD,&world);
 bool began=!inScene&&SUCCEEDED(dev->BeginScene());
 unit._11=unit._22=unit._33=unit._44=1;
 dev->SetTransform(D3DTS_WORLD,&unit);
 dev->SetVertexShader(nullptr);dev->SetPixelShader(nullptr);
 dev->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);
 dev->SetTexture(0,nullptr);
 dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
 dev->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
 dev->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);
 dev->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);
 dev->SetTextureStageState(1,D3DTSS_COLOROP,D3DTOP_DISABLE);
 auto rs=[&](D3DRENDERSTATETYPE t,DWORD v){dev->SetRenderState(t,v);};
 rs(D3DRS_LIGHTING,0);rs(D3DRS_FOGENABLE,0);rs(D3DRS_CULLMODE,D3DCULL_NONE);
 rs(D3DRS_ZENABLE,D3DZB_TRUE);rs(D3DRS_ZWRITEENABLE,0);rs(D3DRS_ZFUNC,D3DCMP_LESSEQUAL);
 rs(D3DRS_STENCILENABLE,0);rs(D3DRS_SCISSORTESTENABLE,0);rs(D3DRS_ALPHATESTENABLE,0);
 rs(D3DRS_ALPHABLENDENABLE,1);rs(D3DRS_BLENDOP,D3DBLENDOP_ADD);
 rs(D3DRS_SRCBLEND,D3DBLEND_SRCALPHA);rs(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA);
 HRESULT hr=S_OK;
 if(!vs)hr=dev->CreateVertexShader((const DWORD*)snowVS,&vs);
 if(!ps&&SUCCEEDED(hr))hr=dev->CreatePixelShader((const DWORD*)snowPS,&ps);
 if(!mistPS&&SUCCEEDED(hr))hr=dev->CreatePixelShader((const DWORD*)snowMist,&mistPS);
 if(!tex&&SUCCEEDED(hr)){hr=dev->CreateTexture(512,512,1,D3DUSAGE_DYNAMIC,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&tex,nullptr);uploadedBuild=0;}
 if(!feet&&SUCCEEDED(hr)){hr=dev->CreateTexture(S,S,1,D3DUSAGE_DYNAMIC,D3DFMT_A8L8,D3DPOOL_DEFAULT,&feet,nullptr);uploadedBuild=0;uploadedRect={};}
 if(!lattice&&SUCCEEDED(hr)){
   hr=dev->CreateTexture(256,256,1,0,D3DFMT_A8R8G8B8,D3DPOOL_MANAGED,&lattice,nullptr);
   D3DLOCKED_RECT lock{};
   if(SUCCEEDED(hr)&&SUCCEEDED(hr=lattice->LockRect(0,&lock,nullptr,0))){
     unsigned h=0x9e3779b9u;
     for(int j=0;j<256;j++)for(int i=0;i<256;i++){h^=h<<13;h^=h>>17;h^=h<<5;((DWORD*)((char*)lock.pBits+j*lock.Pitch))[i]=h;}
     lattice->UnlockRect(0);
   }
 }
 if(!roadTex&&SUCCEEDED(hr)){hr=dev->CreateTexture(RW,RW,1,0,D3DFMT_A8L8,D3DPOOL_MANAGED,&roadTex,nullptr);roadUploaded=0;}
 double u0=clockMs();
 if(SUCCEEDED(hr)&&roadUploaded!=roadVersion){
   D3DLOCKED_RECT lock{};
   hr=roadTex->LockRect(0,&lock,nullptr,0);
   if(SUCCEEDED(hr)){
     uploadRoads(lock);
     roadTex->UnlockRect(0);roadUploaded=roadVersion;
   }
 }
 // Upload the drift mesh and its textures only after a rebuild.
 if(SUCCEEDED(hr)&&uploadedBuild!=builds&&jobState==0){
   D3DLOCKED_RECT lock{};
   hr=tex->LockRect(0,&lock,nullptr,D3DLOCK_DISCARD);
   if(SUCCEEDED(hr)){
     for(int j=0;j<N;j++)memcpy((char*)lock.pBits+j*lock.Pitch,mask+j*N,N*4);
     tex->UnlockRect(0);
     if(!trackRect.empty()&&SUCCEEDED(hr=feet->LockRect(0,&lock,nullptr,D3DLOCK_DISCARD))){
       for(int j=trackRect.y0;j<trackRect.y1;j++)
         memcpy((char*)lock.pBits+j*lock.Pitch+trackRect.x0*2,
                soles+j*S+trackRect.x0,(trackRect.x1-trackRect.x0)*2);
       hr=feet->UnlockRect(0);
     }
     // Render thread owns this copy while the worker builds the next window.
     if(SUCCEEDED(hr))uploadedRect=trackRect;
   }
   UINT need=UINT(drawnSize);
   if(SUCCEEDED(hr)&&need>driftCapacity){
     if(driftVB)driftVB->Release();
     driftVB=nullptr;
     driftCapacity=max<UINT>(need+need/4,400000);
     hr=dev->CreateVertexBuffer(driftCapacity*sizeof(V),D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&driftVB,nullptr);
     if(FAILED(hr)){driftVB=nullptr;driftCapacity=0;}
   }
   if(SUCCEEDED(hr)&&need){
     void* p=nullptr;
     hr=driftVB->Lock(0,need*sizeof(V),&p,D3DLOCK_DISCARD);
     if(SUCCEEDED(hr)){memcpy(p,mesh.data(),need*sizeof(V));driftVB->Unlock();}
   }
   if(SUCCEEDED(hr))uploadedBuild=builds;
 }
 uploadPeak=max(uploadPeak*.985f,float(clockMs()-u0));
 int drawn=0,calls=0,buffers=0;
 if(SUCCEEDED(hr)){
 if(!jetTex&&!jetPixels.empty()&&SUCCEEDED(dev->CreateTexture(128,128,1,0,D3DFMT_DXT3,D3DPOOL_MANAGED,&jetTex,nullptr))){
   D3DLOCKED_RECT lock{};
   if(SUCCEEDED(jetTex->LockRect(0,&lock,nullptr,0))){
     for(int y=0;y<32;y++)memcpy((char*)lock.pBits+y*lock.Pitch,jetPixels.data()+y*512,512);
     jetTex->UnlockRect(0);
   }else{jetTex->Release();jetTex=nullptr;}
 }
 dev->SetTexture(4,jetTex);
 dev->SetTexture(0,tex);dev->SetTexture(1,feet);dev->SetTexture(2,roadTex);dev->SetTexture(3,lattice);
 for(DWORD s=0;s<5;s++){
   for(auto t:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})dev->SetSamplerState(s,t,D3DTEXF_LINEAR);
   dev->SetSamplerState(s,D3DSAMP_MIPFILTER,D3DTEXF_NONE);
   dev->SetSamplerState(s,D3DSAMP_SRGBTEXTURE,0);
   dev->SetSamplerState(s,D3DSAMP_ADDRESSU,D3DTADDRESS_CLAMP);dev->SetSamplerState(s,D3DSAMP_ADDRESSV,D3DTADDRESS_CLAMP);
 }
 for(auto t:{D3DSAMP_MINFILTER,D3DSAMP_MAGFILTER})dev->SetSamplerState(3,t,D3DTEXF_LINEAR);
 dev->SetSamplerState(3,D3DSAMP_MIPFILTER,D3DTEXF_NONE);dev->SetSamplerState(3,D3DSAMP_SRGBTEXTURE,0);
 dev->SetSamplerState(3,D3DSAMP_ADDRESSU,D3DTADDRESS_WRAP);dev->SetSamplerState(3,D3DSAMP_ADDRESSV,D3DTADDRESS_WRAP);
 dev->SetVertexShader(vs);dev->SetPixelShader(ps);
 dev->SetVertexShaderConstantF(0,&view._11,4);
 dev->SetVertexShaderConstantF(8,&proj._11,4);
 float farPlane=abs(proj._33-proj._34)>1.e-7f?abs(proj._43/(proj._33-proj._34)):1500.f;
 float range=clamp(farPlane,1.f,FAR_RANGE);
 float mountainRange=clamp(farPlane,1.f,MOUNTAIN_RANGE);
 float mountainLimits[4]={mountainRange*.97f,mountainRange};
 dev->SetPixelShaderConstantF(43,mountainLimits,1);
 float trackBounds[4]={float(uploadedRect.x0),float(uploadedRect.y0),float(uploadedRect.x1-1),float(uploadedRect.y1-1)};
 dev->SetPixelShaderConstantF(44,trackBounds,1);
 float cfg[4]={amount,light,min(140.f,range*.8f),range};
 if(gameFog){cfg[2]=fogStart;cfg[3]=fogEnd;}
 float sky[4]={.69f*light,.78f*light,.85f*light,1};
 if(fogColor&0xffffff)for(int i=0;i<3;i++)sky[i]=((fogColor>>(16-i*8))&255)/255.f;
 // Use one cold horizon for the snow and world passes, independent of sunset fog.
 float blizzard=rate>0?smooth((weather-1.55f)/.8f):0;
 const float cold[3]={.545f,.627f,.704f};
 for(int i=0;i<3;i++)sky[i]+=(cold[i]*light-sky[i])*blizzard;
 // At the game far plane the world itself ends: keep the cover to the edge. Fade only at our own limit.
 float limits[4]={farPlane<=FAR_RANGE?range*.97f:range*.9f,range,gameFog?1.f:0.f,builtTrackDistance/step};
 // The mask and footprint textures belong to the last rebuild, not to the current cell.
 float center[4]={float(builtCx),float(builtCy),step,builtPz};
 float roads[4]={roadScale,roadWest,roadNorth,!roadAll.empty()&&roadX0!=INT_MIN?1.f:0.f};
 float window[4]={float(roadX0==INT_MIN?0:roadX0),float(roadY0==INT_MIN?0:roadY0),1.f/RW,1.f/S};
 dev->SetPixelShaderConstantF(4,eye,1);dev->SetPixelShaderConstantF(5,cfg,1);
 dev->SetPixelShaderConstantF(6,sky,1);dev->SetPixelShaderConstantF(7,center,1);
 dev->SetPixelShaderConstantF(9,roads,1);dev->SetPixelShaderConstantF(10,window,1);
 dev->SetPixelShaderConstantF(11,limits,1);
 float winter[4]={rate>0?weather:0,seconds,jetTex?1.f:0.f,light};
 float active[4][4]={};
 for(int i=0;i<4;i++)if(seconds-wheelTime[i]<.22f)memcpy(active[i],liveWheel[i],sizeof active[i]);
 dev->SetPixelShaderConstantF(28,active[0],4);
 dev->SetPixelShaderConstantF(32,wheelZ,1);
 dev->SetPixelShaderConstantF(33,winter,1);
 float pending[6][4]={};int nSteps=0;
 for(unsigned i=0;i<min(4u,freshCount);++i){
   auto& f=freshSteps[i];if(f.serial<=bakedPrint)continue;
   auto& p=f.print;auto& q=pending[nSteps];
   q[0]=p.x;q[1]=p.y;q[2]=p.dx;q[3]=p.dy;
   pending[4][nSteps++]=p.z;
 }
 pending[5][0]=float(nSteps);
 for(auto& t:active)if(t[0]!=t[2]||t[1]!=t[3])pending[5][1]=1;
 dev->SetPixelShaderConstantF(36,pending[0],6);
 float surfacePass[4]={};dev->SetPixelShaderConstantF(42,surfacePass,1);
 {
   // The 16 nearest yellow spots.
   float sc[16][4]={};int used=0;
   pair<float,int> near_[STAINS];int nn=0;
   for(int i=0;i<STAINS;i++)if(stains[i].amount>0){float d=hypotf(stains[i].x-eye[0],stains[i].y-eye[1]);if(d<70)near_[nn++]={d,i};}
   sort(near_,near_+nn);
   for(int k=0;k<nn&&used<16;k++){auto& t=stains[near_[k].second];sc[used][0]=t.x;sc[used][1]=t.y;sc[used][2]=t.z;sc[used][3]=t.amount;used++;}
   dev->SetPixelShaderConstantF(12,&sc[0][0],16);
 }
 rs(D3DRS_COLORWRITEENABLE,7);rs(D3DRS_SRGBWRITEENABLE,0);
 rs(D3DRS_SHADEMODE,D3DSHADE_GOURAUD);
 rs(D3DRS_DEPTHBIAS,0);rs(D3DRS_SLOPESCALEDEPTHBIAS,0);
 rs(D3DRS_CLIPPLANEENABLE,0);
 auto submitUP=[&](const V* points,size_t count){
   for(size_t i=0;i<count&&SUCCEEDED(hr);i+=60000){
    UINT n=UINT(min(size_t(60000),count-i)/3);
    hr=dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,n,points+i,sizeof(V));drawn+=n;calls++;
   }
 };
 auto submitVB=[&](IDirect3DVertexBuffer9* vb,UINT first,UINT count){
   dev->SetStreamSource(0,vb,0,sizeof(V));
   for(UINT i=0;i<count&&SUCCEEDED(hr);i+=60000){
    UINT n=min(60000u,count-i)/3;
    hr=dev->DrawPrimitive(D3DPT_TRIANGLELIST,first+i,n);drawn+=n;calls++;
   }
 };
 if(amount>0){
   // Prefer chunks actually drawn. Bound new managed buffers per frame;
   // keep drawing uncached geometry immediately during a teleport or reset.
   double c0=clockMs();
   Chunk* next=nullptr;float nextD=1e30f;
   for(auto& ch:chunks){
     float d2=boxDist2(ch.x,ch.y,ch.z,ch.hx,ch.hy,ch.hz,eye[0],eye[1],eye[2]);
     float reach=ch.mountain?mountainRange:range;
     if(d2>(reach+300)*(reach+300)){if(ch.vb){ch.vb->Release();ch.vb=nullptr;}continue;}
     if(!ch.vb&&d2<(reach+240)*(reach+240)&&d2<nextD){next=&ch;nextD=d2;}
   }
   double fillMs=0;UINT filled=0,attempts=0;
   auto cacheChunk=[&](Chunk& ch){
     if(ch.vb||attempts>=16||fillMs>=.8||filled>=128*1024)return;
     double start=clockMs();++attempts;
     if(fillChunk(dev,ch))filled+=ch.verts;
     fillMs+=clockMs()-start;
   };
   for(auto& ch:chunks){
     float d2=boxDist2(ch.x,ch.y,ch.z,ch.hx,ch.hy,ch.hz,eye[0],eye[1],eye[2]);
     float reach=ch.mountain?mountainRange:range;
     if(d2>reach*reach)continue;
     float dx=ch.x-eye[0],dy=ch.y-eye[1],dz=ch.z-eye[2],r=ch.r;
     float front=proj._34*(dx*view._13+dy*view._23+dz*view._33);
     if(front< -r)continue;
     float side=dx*view._11+dy*view._21+dz*view._31;
     float up=dx*view._12+dy*view._22+dz*view._32;
     if(abs(side*proj._11)>front+r*(1+abs(proj._11))||abs(up*proj._22)>front+r*(1+abs(proj._22)))continue;
     bool tried=false;
     int run=-1;
     auto flush=[&](int end){
       if(run<0)return;
       if(!tried){tried=true;cacheChunk(ch);}
       if(ch.vb){
         UINT first=tiles[run].first,last=tiles[end-1].first+UINT(tiles[end-1].v.size());
         submitVB(ch.vb,first,last-first);
       }else{
         for(int j=run;j<end;j++)submitUP(tiles[j].v.data(),tiles[j].v.size());
       }
       run=-1;
     };
     for(int k=ch.first;k<ch.first+ch.count;k++){
       auto& t=tiles[k];
       bool exists=(t.lastVisible&&frameNumber-t.lastVisible<=6)||size_t(k)>=present.size()||present[k];
       bool show=exists&&inRange(t,eye[0],eye[1],eye[2],reach)&&showSurface(t,eye[0],eye[1],eye[2]);
       if(show){if(run<0)run=k;}
       else flush(k);
     }
     flush(ch.first+ch.count);
     if(ch.vb)buffers++;
   }
   if(next)cacheChunk(*next);
   chunkPeak=max(chunkPeak*.985f,float(clockMs()-c0));
   // Server objects: one dynamic buffer, refilled when the object set changes.
   if(dynUploaded!=dynVersion&&SUCCEEDED(hr)){
     UINT need=UINT(dynVerts.size());
     if(need>dynCapacity){
       if(dynVB)dynVB->Release();
       dynVB=nullptr;dynCapacity=max<UINT>(need+need/4,30000);
       if(FAILED(dev->CreateVertexBuffer(dynCapacity*sizeof(V),D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,0,D3DPOOL_DEFAULT,&dynVB,nullptr))){dynVB=nullptr;dynCapacity=0;}
     }
     void* p=nullptr;
     if(dynVB&&need&&SUCCEEDED(dynVB->Lock(0,need*sizeof(V),&p,D3DLOCK_DISCARD))){memcpy(p,dynVerts.data(),need*sizeof(V));dynVB->Unlock();}
     dynUploaded=dynVersion;
   }
   if(dynVB&&!dynVerts.empty()&&SUCCEEDED(hr))submitVB(dynVB,0,UINT(dynVerts.size()));
 }
 // Let the nearer rim occlude the bottom at grazing angles.
 rs(D3DRS_ZWRITEENABLE,1);rs(D3DRS_ALPHATESTENABLE,1);
 rs(D3DRS_ALPHAFUNC,D3DCMP_GREATER);rs(D3DRS_ALPHAREF,5);
 if(drawnSize&&SUCCEEDED(hr)){
   auto drawRange=[&](size_t first,size_t count){
     if(!count||FAILED(hr))return;
     if(driftVB&&uploadedBuild==builds)submitVB(driftVB,UINT(first),UINT(count));
     else if(!asyncBuild)submitUP(mesh.data()+first,count);
   };
   drawRange(0,drawnExhaustStart);
   rs(D3DRS_ZWRITEENABLE,0);
   drawRange(drawnExhaustStart,drawnSize-drawnExhaustStart);
 }
 rs(D3DRS_ZWRITEENABLE,0);rs(D3DRS_ALPHATESTENABLE,0);
 if(!flakes.empty()&&SUCCEEDED(hr)){
   float pass[4]={1,0,0,0};
   dev->SetPixelShaderConstantF(42,pass,1);
   submitUP(flakes.data(),flakes.size());
 }
 // Atmospheric extinction in the world depth buffer, before the HUD.
 if(inScene&&amount>0&&SUCCEEDED(hr)){
   D3DVIEWPORT9 vp{};
   if(SUCCEEDED(dev->GetViewport(&vp))){
     dev->SetVertexShader(nullptr);dev->SetPixelShader(nullptr);
     dev->SetTexture(0,nullptr);dev->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
     struct Screen {float x,y,z,w;DWORD color;};
     float left=vp.X-.5f,right=left+vp.Width,top=vp.Y-.5f,bottom=top+vp.Height;
     float storm=rate>0?sat((weather-1)/1.35f):0;
     float project[4]={proj._33,proj._43,proj._34,proj._44};
     dev->SetPixelShaderConstantF(34,project,1);
     for(int layer=0;layer<=(storm>0?10:0);layer++){
       float z=(proj._33+proj._43)/(proj._34+proj._44);
       if(layer){
         if(layer==1)dev->SetPixelShader(mistPS);
         float band[4]={7.f+11*(layer-1),7.f+11*layer,0,0};
         dev->SetPixelShaderConstantF(35,band,1);
         z=0;
       }
       int a=int(layer==0?amount*(8+8*(1-light)+18*blizzard):storm*29);
       if(!a||z<0||z>1)continue;
       // A subtle dark blue wash over the near scene, cooler mist beyond it.
       auto channel=[&](int i,float base,float close){
         float target=layer?255*cold[i]:close;
         return int((base+(target-base)*blizzard)*light);
       };
       DWORD color=D3DCOLOR_ARGB(a,channel(0,170,44),channel(1,200,65),channel(2,229,88));
       Screen v[]={{left,top,z,1,color},{right,top,z,1,color},{left,bottom,z,1,color},{right,bottom,z,1,color}};
       hr=dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,2,v,sizeof(Screen));calls++;
       if(FAILED(hr))break;
     }
   }
 }
 }
 lastDrawCalls=calls;lastBuffers=buffers;
 saved->Apply();dev->SetTransform(D3DTS_WORLD,&world);
 if(began)dev->EndScene();
 // The previous result is uploaded: the worker may overwrite it now.
 if(wantJob&&uploadedBuild==builds&&!startJob())build();
 return FAILED(hr)?-5:drawn;
}
API int snow_draw(IDirect3DDevice9 *dev){return renderSnow(dev,false);}
// Average CPU time per rebuild and per frame (render incl. rebuild), peak rebuild, rebuilds per second.
// Peaks decay by 1.5% per frame: about the worst frame of the last two seconds.
API void snow_timing(float* out){
 out[0]=buildMs;out[1]=renderMs;out[2]=peakBuildMs;out[3]=renderPeak;out[4]=chunkPeak;out[5]=uploadPeak;out[6]=snapPeak;
}

// RenderEffects: last no-argument call before FxManager::Render (0x53E1A0).
// The late 0x53E222 event paints snow over already blended exhaust sprites.
static constexpr DWORD sceneCallRva=0x13E18E;
namespace {
using Effects=void(__cdecl*)();
Effects originalEffects=nullptr;
IDirect3DDevice9* activeDevice=nullptr;
int lastResult=0;
#ifdef RODINA_ASI
IDirect3DDevice9* nativeFrame();
#endif
}
#ifdef RODINA_ASI
void nativeLight();
void nativeHud();
#endif
namespace {
void __cdecl sceneEffects(){
#ifdef RODINA_ASI
 activeDevice=nativeFrame();
#endif
 if(activeDevice){
   double t0=clockMs();lastResult=renderSnow(activeDevice,true);
   float ms=float(clockMs()-t0);renderMs=renderMs*.95f+ms*.05f;renderPeak=max(renderPeak*.985f,ms);
 }
#ifdef RODINA_ASI
 nativeLight();
#endif
 originalEffects();
#ifdef RODINA_ASI
 nativeHud();
#endif
}
}
static int installScene(){

 if(!originalEffects){
   auto base=(BYTE*)GetModuleHandleW(nullptr);
   if(uintptr_t(base)!=0x400000)return -10;
   auto site=base+sceneCallRva;
   if(site[0]!=0xe8)return -10;
   auto target=site+5+*reinterpret_cast<int32_t*>(site+1);
   // Other graphics plugins may already have installed their callback here.
   MEMORY_BASIC_INFORMATION info{};
   if(!VirtualQuery(target,&info,sizeof info)||info.State!=MEM_COMMIT||
      (info.Protect&PAGE_GUARD)||!(info.Protect&(PAGE_EXECUTE|PAGE_EXECUTE_READ|
      PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY))||target==(BYTE*)&sceneEffects)return -11;
   HMODULE self{};
   if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
      reinterpret_cast<LPCWSTR>(&sceneEffects),&self))return -12;
   DWORD old;
   if(!VirtualProtect(site,5,PAGE_EXECUTE_READWRITE,&old))return -13;
   originalEffects=reinterpret_cast<Effects>(target);
   DWORD offset=DWORD(uintptr_t(&sceneEffects)-uintptr_t(site+5));
   memcpy(site+1,&offset,4);
   VirtualProtect(site,5,old,&old);FlushInstructionCache(GetCurrentProcess(),site,5);
 }
 return 0;
}

API int snow_scene(IDirect3DDevice9 *dev){
 if(dev){int rc=installScene();if(rc)return rc;}
 activeDevice=dev;return dev?lastResult:0;
}
#ifdef RODINA_ASI
#include "native.inl"
#endif
