#include "snow.cpp"
#include "native.inl"
#include <cassert>
#include <cstdio>
int main(){setvbuf(stdout,nullptr,_IONBF,0);
 {
   // Check actual render order in the supported game image, without running it.
   FILE* exe=nullptr;
   assert(!fopen_s(&exe,(string(getenv("GAME_ROOT"))+"/gta_sa.exe").c_str(),"rb"));
   IMAGE_DOS_HEADER dos{};IMAGE_NT_HEADERS32 nt{};
   assert(fread(&dos,sizeof dos,1,exe)==1&&dos.e_magic==IMAGE_DOS_SIGNATURE);
   assert(!fseek(exe,dos.e_lfanew,SEEK_SET)&&fread(&nt,sizeof nt,1,exe)==1);
   assert(nt.Signature==IMAGE_NT_SIGNATURE&&nt.OptionalHeader.ImageBase==0x400000);
   IMAGE_SECTION_HEADER code{};
   assert(fread(&code,sizeof code,1,exe)==1);
   constexpr DWORD fxCall=0x13E1A0;
   static_assert(sceneCallRva+5<=fxCall,"Snow must precede FX");
   assert(sceneCallRva>=code.VirtualAddress&&fxCall+5<=code.VirtualAddress+code.SizeOfRawData);
   auto target=[&](DWORD rva){
     assert(!fseek(exe,code.PointerToRawData+rva-code.VirtualAddress,SEEK_SET));
     int32_t rel;
     assert(fgetc(exe)==0xE8&&fread(&rel,sizeof rel,1,exe)==1);
     return nt.OptionalHeader.ImageBase+rva+5+rel;
   };
   assert(target(sceneCallRva)==0x6FAEC0&&target(fxCall)==0x49E650);
   fclose(exe);
   puts("PASS client render order: snow before FX particles");
 }
 {
   vector<unsigned char> pixels(RW*RW*2);
   D3DLOCKED_RECT l{RW*2,pixels.data()};
   for(int y=30;y<90;y++)for(int x=20;x<32;x++)roadWin[y*RW+x]=255;
   uploadRoads(l);
   assert(pixels[2*(50*RW+20)+1]==12&&pixels[2*(50*RW+25)+1]==72);
   memset(roadWin,0,sizeof roadWin);
 }
 assert(depthScale==2&&driftDistance==140&&trackDistance==30);
 snow_track_distance(0);assert(trackDistance==10);
 snow_track_distance(100);assert(trackDistance==36);
 snow_track_distance(30);
 snow_distance(200);assert(driftDistance==140);snow_distance(116);
 assert(snow_stream((string(getenv("GAME_ROOT"))+"/rodina/effectsPC.txd").c_str())==1);
 assert(snow_trees("../assets/RodinaSnow.trees")>0);
 for(int id:{10796,5024,2653,14900,7079,12328,12567})assert(find(treeModels.begin(),treeModels.end(),id)!=treeModels.end());
 assert(find(treeNames.begin(),treeNames.end(),"autosch_bridge_wall_2")==treeNames.end());
 {
   alignas(4) BYTE car[0x700]{},frames[4][0x80]{};
   int nodes[]={7,5,4,2};float offsets[8]{};
   assert(!snow_axles(unsigned(car),offsets));
   for(int i=0;i<4;i++){
     ((BYTE**)(car+0x648))[nodes[i]]=frames[i];
     float* pos=(float*)(frames[i]+0x40);
     pos[0]=i<2?-.88f:.88f;pos[1]=i%2?1.52f:-1.29f;
   }
   assert(snow_axles(unsigned(car),offsets)&&offsets[0]==-.88f&&offsets[3]==1.52f&&offsets[5]==-1.29f&&offsets[6]==.88f);
   puts("PASS wheel node offsets and fallback");
 }
 for(auto n:{"autosch_land_bush_1","pberk2","abies","vetvicky","birch_texture_1","fence_bush_tm_1","prop_vill_al_hedge","nvm_hedge","cot2_bush_1"})assert(find(treeNames.begin(),treeNames.end(),n)!=treeNames.end());
 for(auto n:{"pberk","picea_abies1","bzelka1"})assert(find(treeNames.begin(),treeNames.end(),n)==treeNames.end());
 asyncBuild=false;easeSeconds=0;
 {
   // Server object from its collision: a 20x20 m grass floor, a roof slab over x 0..12.
   snow_reset();
   DynModel m;m.model=9999;m.ok=true;m.size=20;
   auto quad=[&](float x0,float y0,float x1,float y1,float z,bool up,uint8_t sf){
     float q[4][3]={{x0,y0,z},{x1,y0,z},{x1,y1,z},{x0,y1,z}};int o[2][3]={{0,1,2},{0,2,3}};
     for(auto& tt:o){for(int k=0;k<3;k++){int c=up?tt[k]:tt[2-k];for(int a=0;a<3;a++)m.tri.push_back(q[c][a]);}m.surf.push_back(sf);}
   };
   quad(-10,-10,10,10,0,true,9);quad(0,-12,12,12,4,false,8);quad(0,-12,12,12,4.2f,true,8);
   dynModels.push_back(m);
   DynObj o{9999,{1,0,0,0,1,0,0,0,1,100,100,50}};
   auto wheel=o;wheel.model=17415;rebuildDyn({wheel});assert(dynVerts.empty());
   auto road=o;road.model=serverRoad;road.m[9]+=35;
   auto roadModel=m;roadModel.model=serverRoad;dynModels.push_back(roadModel);
   dynSeen={o};updateServerObjects(false);dynSeen={o};updateServerObjects(false);
   size_t regular=dynVerts.size();assert(regular);
   dynSeen={road};updateServerObjects(true);assert(dynVerts.size()==2*regular);
   dynSeen.clear();updateServerObjects(true);assert(dynVerts.size()==regular);
   puts("PASS first scan 5923 and removal preserve regular mapping");
   rebuildDyn({o});
   int open=0,shut=0,roof=0;
   for(auto& v:dynVerts){
     int a=int(v.color>>24);
     if(v.z>53)roof+=a>200;
     else if(v.x<95)open+=a>200;
     else if(v.x>109)shut+=a<40;
   }
   printf("Server object: %zu tris, open floor %d, floor under roof bare %d, roof top %d\n",dynVerts.size()/3,open,shut,roof);
   assert(dynVerts.size()==12&&open>=3&&shut>=2&&roof>=4);
   snow_mode(1,0);for(int i=0;i<3;i++)snow_tick(96,100,51,.016f,1);
   build();
   const Cell* c=surf(int(round(94/step)),int(round(100/step)));
   assert(c&&abs(c->z-50)<.01f&&c->cover>.9f);
   bool drift=false;for(auto& v:mesh)if(abs(v.x-94)<.5f&&abs(v.y-100)<.5f&&v.z>50.1f)drift=true;
   assert(drift);
   snow_depth(2.5f);build();float hi=0;for(auto& v:mesh)if(v.x<99)hi=max(hi,v.z-50);snow_depth(1);build();float lo=0;for(auto& v:mesh)if(v.x<99)lo=max(lo,v.z-50);
   printf("Drift on the object %.2f m, depth 250%%: %.2f m\n",lo,hi);assert(hi>lo*1.8f);
   snow_stain(94,100,50,.3f);snow_stain(94.1f,100,50,.3f);assert(stains[0].amount>.59f&&stains[1].amount==0);
   dynVerts.clear();++dynVersion;dynModels.clear();
 }
 snow_reset();snow_mode(0,1);
 {
   snow_mode(1,0);snow_tick(0,0,1,.016f,1);
   float xy[2];while(snow_query(xy,0))snow_sample(xy[0],xy[1],0,1,0,0);
   build();
   int mid=R*N+R;
   auto original=surface[mid];surface[mid]={};closePinholes();
   assert(surface[mid].hit&&abs(surface[mid].z)<.001f);
   surface[mid]=original;
   for(int j=-2;j<=2;j++)for(int i=1;i<=3;i++)groundZ[mid+j*N+i]=.21f;
   assert(!broken(mid,mid+1)&&!broken(mid,mid+N+1));
   groundZ[mid+2]=.42f;assert(broken(mid,mid+1));
   build();
   puts("PASS isolated curb, missing ground sample and stair rejection");
   alignas(4) BYTE ped[0x7C4]{},car[0xA18]{};
   ped[0x46C]=1;
   winter::walk(ped,{0,0,1},true,.016f);
   winter::walk(ped,{0,.5f,1},true,.016f);
   assert(nextPrint==1);
   winter::footEvents=true;
   winter::walk(ped,{0,1.4f,1},true,.016f);
   assert(nextPrint==1);
   assert(winter::plant({.11f,1.5f,.09f},{.11f,1.67f,.04f},{0,1.4f,1},{0,1,0}));
   assert(nextPrint==2&&abs(prints[1].y-1.565f)<.001f&&prints[1].dy>.99f);
   winter::walk(ped,{9,9,1},true,.016f);
   assert(nextPrint==2&&abs(prints[1].y-1.565f)<.001f);
   winter::footEvents=false;
   winter::Matrix m{};m.r.x=m.f.y=m.u.z=1;m.p.z=.5f;
   winter::field<unsigned short>(car,0x22)=400;
   float box[]={-1,-2,-.5f,1,2,1};
   winter::drive(car,m,nullptr,.016f,box);m.p.y=.25f;
   winter::drive(car,m,nullptr,.016f,box);assert(nextSeg==4);
   m.p.y=30;winter::drive(car,m,nullptr,.016f,box);assert(nextSeg==4);
   m.p.y=0;
   winter::field<BYTE*>(car,0x460)=ped;
   auto& v=winter::field<winter::Vec>(car,0x44);
   winter::field<float>(car,0x8C)=1500;v={0,.3f,.02f};
   for(auto& q:published)q={0,0};
   sampleX=sampleY=0;depthReady=true;
   winter::drive(car,m,ped,.016f,box);
   m.p.y=.24f;winter::drive(car,m,ped,.016f,box);assert(v.y==.3f);
   for(auto& q:published)q={0,.8f};
   for(int i=0;i<30;i++){m.p.y+=.24f;winter::drive(car,m,ped,.016f,box);}
   printf("Drift speed 15 -> %.2f m/s\n",v.y*50);
   assert(v.y<.265f&&v.z==.02f);
   float prev=v.y;winter::physics=false;winter::drive(car,m,ped,.016f,box);
   assert(v.y==prev);winter::physics=true;
   winter::trails.erase(ped);
   winter::walk(ped,{0,0,1},true,.016f);winter::walk(ped,{0,.16f,1},true,.016f);
   // The furrow ends at the feet; the cut ahead lives only in the live slot.
   assert(nextWade&&abs(wades[(nextWade-1)%WADES].y1-.16f)<1e-4f);
   assert(wades[WADES].strength>0&&wades[WADES].y1>.95f);
   winter::pause();assert(winter::trails.empty()&&wades[WADES].strength==0);
   puts("PASS native footsteps, four wheel tracks and teleport rejection");
 }
 snow_reset();snow_mode(0,1);
 for(int i=0;i<600;i++)snow_tick(0,0,1,.1f,1);
 assert(fabs(amount-.5f)<.001f);
 float p[2];int count=0;
 while(snow_query(p,0)){
  snow_sample(p[0],p[1],0,1,p[0]<-2,p[0]>2);count++;
 }
 assert(count>2700);build();auto mid=mesh.size();
 assert(mid>0&&at(-5,0).cover==0&&at(5,0).cover<at(0,0).cover);
 trackCell(0,0,1,1);++changes;assert(at(0,0).track==1);snow_fade(36);assert(at(0,0).track>.39f&&at(0,0).track<.41f);snow_fade(25);assert(at(0,0).track==0);
 snow_mode(1,0);build();assert(mesh.size()>0 && maxDepth>.25f);printf("Peak drift %.2fm\n",maxDepth);
 auto heightAt=[](float x,float y){
   for(auto v:mesh)if(abs(v.x-x)<.001f&&abs(v.y-y)<.001f)return v.z;
   return -100.f;
 };
 float original=heightAt(0,0);assert(original>.06f);
 assert(snow_step(0,0,0,1,0)==1);
 build();
 float pressed=heightAt(0,0);
 printf("Surface before %.3f after %.3f m\n",original,pressed);
 assert(pressed>.05f&&pressed<original-.02f&&original-pressed<.146f);
 snow_tick(3,2,1,.016f,1);build();assert(abs(heightAt(0,0)-pressed)<.001f);
 snow_tick(0,0,1,.016f,1);
 assert(snow_step(.4f,.4f,0,0,1));build();
 assert(heightAt(.4f,.4f)>.05f&&heightAt(.4f,.4f)<(verts[R*N+R+1].z+verts[(R+1)*N+R].z)*.5f-.02f);
 assert(!snow_step(0,0,2,1,0)&&!snow_step(-4,0,0,1,0));
 build();assert(soles[S*S/2+S/2]);
 assert(!trackRect.empty()&&trackRect.x1-trackRect.x0<64&&trackRect.y1-trackRect.y0<64);
 snow_fade(60);assert(prints[0].strength==1);
 snow_mode(1,1);snow_fade(46);build();assert(trackRect.empty()&&!soles[S*S/2+S/2]);assert(abs(heightAt(0,0)-original)<.001f);
 snow_mode(1,-1);for(int i=0;i<760;i++)snow_tick(0,0,1,.1f,1);
 build();assert(amount==0&&mesh.empty());
 snow_tick(100,100,3,.1f,1);assert(snow_query(p,0)&&fabs(p[0]-100)<1);
 {
  int size=snow_roads("../assets/RodinaSnow.roads");assert(size==6144);
  float road=snow_road(-267.09f,975.1f),open=snow_road(8.3f,1113.8f);
  printf("Radar road %.2f open %.2f keep %.2f / %.2f\n",road,open,roadKeep(-267.09f,975.1f),roadKeep(8.3f,1113.8f));
  assert(road>.95f&&open<.05f&&roadKeep(-267.09f,975.1f)<.46f&&roadKeep(8.3f,1113.8f)>.99f);
  // A plough bank beside the asphalt, none on the asphalt itself.
  int bx=int(round(-267.09f/step)),by=int(round(975.1f/step));float best=0;
  for(int dj=-12;dj<=12;dj++)for(int di=-12;di<=12;di++)best=max(best,bermAt(bx+di,by+dj));
  printf("Road bank: on asphalt %.2f, best nearby %.2f\n",bermAt(bx,by),best);
  assert(bermAt(bx,by)==0&&best>.4f);
  snow_roads(nullptr);
 }
 puts("PASS accumulation, roof, road, track, recovery, melt, streaming");
 snow_reset();snow_tick(0,0,1,.016f,1);snow_mode(1,0);
 while(snow_query(p,0))snow_sample(p[0],p[1],0,1,0,0);
 build();
 {
   // Two long frames and a mesh publication in between the tyre samples.
   snow_wheel(0);snow_track(-8,3,0,-1,3,0,.15f);
   assert(liveWheel[0][0]==-8&&liveWheel[0][2]==-1);
   job=liveJob();
   snow_track(-1,3,0,8,3,0,.15f);
   publish();
   assert(liveWheel[0][0]==-1&&liveWheel[0][2]==8);
   build();
   for(int i=-160;i<=160;i++)assert((soles[(S/2+60)*S+S/2+i]&255)>225);
   assert(trackRect.x0<S/2-160&&trackRect.x1>S/2+161);
   for(int j=0;j<S*S;j++)if(soles[j])
     assert(j%S>=trackRect.x0&&j%S<trackRect.x1&&j/S>=trackRect.y0&&j/S<trackRect.y1);
   unsigned end=nextSeg;
   snow_track(8,3,0,40,3,0,.15f);assert(nextSeg==end);
   snow_wheel(-1);
   puts("PASS continuous 16 m tyre path across two frames and teleport rejection");
 }
 float left=heightAt(-.8f,0),right=heightAt(.8f,0),middle=heightAt(0,0);
 for(int j=-20;j<=20;j++)for(int i:{-1,1})snow_track(.8f*i,j*.08f,0,.8f*i,j*.08f,0,.16f);
 build();
 printf("Tire depth L %.3f R %.3f centre %.3f m\n",left-heightAt(-.8f,0),right-heightAt(.8f,0),middle-heightAt(0,0));
 assert(left-heightAt(-.8f,0)>.03f&&right-heightAt(.8f,0)>.03f&&abs(heightAt(0,0)-middle)<.001f);
 for(int j=-25;j<=25;j++)assert(heightAt(.8f,j*.05f)>.05f);
 snow_mode(1,1);snow_fade(61);snow_mode(1,0);build();assert(abs(heightAt(.8f,0)-right)<.001f);
 {
  // Shallow pack responds on the very first build.
  float before=heightAt(4,.8f),sideBefore=(heightAt(4,.8f)+heightAt(4.8f,.8f))*.5f,depthBefore=relief[(1+R)*N+5+R];
  for(int k=-8;k<8;k++)snow_wade(4,k*.3f,4,(k+1)*.3f,0,(k+8)*.3f);
  build();
  float fresh=heightAt(4,.8f);
  for(int i=0;i<4;i++)snow_tick(0,0,1,.1f,1);
  build();assert(fresh<before&&abs(fresh-heightAt(4,.8f))<.001f);
  float after=heightAt(4,.8f),side=heightAt(4.4f,.8f);
  printf("Furrow drift %.3f: centre %.3f -> %.3f, bank %.3f -> %.3f\n",depthBefore,before,after,sideBefore,side);
  assert(before-after>depthBefore*.45f);
  assert(footBank(.7f)==0&&footCut(.7f)<.4f);
  assert(footBank(1.f)>.2f&&footCut(1.f)>.9f);
  assert(side<=sideBefore+.001f);
  {
   // A chain of short wades rasterises like the pieces drawn on their own,
   // with every texel drawn once: no holes at bends, same depth on straights.
   vector<Wade> keep(wades,wades+WADES+1);
   vector<uint16_t> built(ploughs,ploughs+S*S);
   vector<uint16_t> linked(S*S),loose(S*S);
   auto chain=[&](float jitter,vector<uint16_t>& out){
     for(int n=0;n<=WADES;n++)wades[n]={};
     float x=3.2f,y=-1.2f,a=0,s=0;
     for(int k=0;k<60;k++){
       float nx=x+.045f*cosf(a),ny=y+.045f*sinf(a);
       wades[k]={x+jitter,y,nx,ny,0,s,1,0};
       s+=.045f;x=nx;y=ny;if(k>=20)a+=.075f;
     }
     furrows();memcpy(out.data(),ploughs,S*S*2);
   };
   chain(0,linked);chain(1e-4f,loose);
   int texels=0,holes=0,deeper=0;
   for(int i=0;i<S*S;i++){
     int l=linked[i]&255,o=loose[i]&255;
     texels+=o>0;holes+=o>40&&l==0;deeper+=l>o+2;
   }
   printf("Wade chain: %d furrow texels, %d holes, %d deeper\n",texels,holes,deeper);
   assert(texels>1000&&holes==0&&deeper==0);
   memcpy(wades,keep.data(),keep.size()*sizeof(Wade));
   memcpy(ploughs,built.data(),S*S*2);
  }
  // Feed a uniform waist-high surface through the real subdivision code.
  int a=(R+1)*N+R+5;
  for(int k:{a,a+1,a-1,a+N}){relief[k]=1.2f;verts[k].z=1.252f;}
  mesh.clear();
  stampTriangle(mesh,a,a+1,a+N,S/2+80,S/2+16,1,16);
  stampTriangle(mesh,a,a-1,a+N,S/2+80,S/2+16,-1,16);
  assert(heightAt(4,.8f)>.05f&&heightAt(4,.8f)<.25f);
  assert(heightAt(4.45f,.8f)>1.3f&&heightAt(3.55f,.8f)>1.3f);
  puts("PASS immediate waist-high furrow and bilateral banks");
  snow_mode(1,1);snow_fade(91);snow_mode(1,0);build();assert(abs(heightAt(4,.8f)-before)<.001f);
 }
 {
  // Car body over a deep drift at x=-4: the snow is cut down to the underside, not around it.
  float dims[6]={-1,-2,-.5f,1,2,1};
  float xf[12]={-4,0,.42f, 1,0,0, 0,1,0, 0,0,1};   // fallback underside: box bottom + 20 cm = .12 m
  float before=heightAt(-4,0),outside=heightAt(-6.4f,0);
  printf("Body test drift top %.3f\n",before);
  assert(before>.2f);
  assert(snow_body(0,dims,xf,0)==2);
  build();
  float after=heightAt(-4,0);
  printf("Body cut %.3f -> %.3f, outside %.3f -> %.3f\n",before,after,outside,heightAt(-6.4f,0));
  assert(after<.13f&&after>.11f&&abs(heightAt(-6.4f,0)-outside)<.001f);
  // The bumper pushes a bank of snow ahead (y > 2), a lower one along the side (x < -5).
  int front=ploughs[int(texV(2.12f))*S+int(texU(-4))]>>8,side=ploughs[int(texV(0))*S+int(texU(-5.12f))]>>8;
  printf("Body bank front %d side %d\n",front,side);
  assert(front>150&&side>60&&side<front);
  // Snow under a raised body stays.
  float high[12]={-4,0,2.f, 1,0,0, 0,1,0, 0,0,1};
  snow_reset();snow_tick(0,0,1,.016f,1);snow_mode(1,0);
  while(snow_query(p,0))snow_sample(p[0],p[1],0,1,0,0);
  build();before=heightAt(-4,0);
  snow_body(0,dims,high,0);build();assert(abs(heightAt(-4,0)-before)<.001f);
  // Fresh snow fills the cut again.
  snow_body(0,dims,xf,0);build();assert(heightAt(-4,0)<.13f);
  snow_mode(1,1);snow_fade(76);snow_mode(1,0);build();assert(abs(heightAt(-4,0)-before)<.001f);
  // A train sweeps the track bed: drift down to the ground, flat cover cleared in the mask.
  float train[6]={-1.4f,-8,-.6f,1.4f,8,3.2f};
  float loco[12]={8,0,.6f, 1,0,0, 0,1,0, 0,0,1};
  unsigned red0=(mask[R*N+R+10]>>16)&255;
  assert(snow_body(0,train,loco,1)==2);
  assert(at(10,0).clear==1&&at(12,0).clear==0);
  build();
  unsigned red1=(mask[R*N+R+10]>>16)&255;
  printf("Rail bed: top %.3f, cover mask %u -> %u\n",heightAt(8,0),red0,red1);
  assert(heightAt(8,0)<.06f&&red1<red0*.3f);
  snow_mode(1,1);snow_fade(91);snow_mode(1,0);build();assert(at(10,0).clear==0);
 }
 {
  snow_reset();snow_tick(0,0,1,.016f,1);snow_mode(1,0);
  while(snow_query(p,0))snow_sample(p[0],p[1],0,1,0,0);
  build();float deep=snow_depth_at(0,0,0);assert(deep>.1f);
  snow_blade(0,0,.07f,1,0,0,1.64f,.6f,1);build();
  assert(snow_depth_at(0,0,0)<.04f&&snow_depth_at(0,0,4)==0);
  assert(shove[S*S/2+S/2+37]>shove[S*S/2+S/2-37]);
  float untouched=snow_depth_at(0,2,0);
  snow_blade(0,2,2,1,0,0,1.64f,0,1);build();
  assert(abs(snow_depth_at(0,2,0)-untouched)<.001f);
  float spot=snow_depth_at(0,-2,0);
  snow_ink(0,2,0);snow_stain(0,-2,0,1);build();
  assert(snow_depth_at(0,2,0)<untouched-.01f&&pigment[(S/2-40)*S+S/2]>200);
  assert(untouched-snow_depth_at(0,2,0)<.04f);
  float loss=spot-snow_depth_at(0,-2,0);
  printf("Thin layer %.3f m, melt %.3f m\n",spot,loss);
  assert(spot>0&&abs(loss-min(.235f,.87f*spot))<.001f);
  assert(untouched>.28f);
  snow_stain(0,2,0,1);build();
  assert(abs(untouched-snow_depth_at(0,2,0)-.235f)<.001f);
  snow_mode(1,1);snow_fade(155);build();assert(!hasInk&&!hasBlade);
  snow_weather(.35f);buildFlakes();size_t few=flakes.size();
  snow_weather(2.4f);buildFlakes();assert(flakes.size()>few*2);
  {
    float savedRate=rate;rate=0;
    winter::Matrix pose{};pose.r={1,0,0};pose.f={0,1,0};pose.u={0,0,1};pose.p={0,0,1};
    winter::Jet stream{};
    winter::poseJet(stream,pose,{.3f,0,.92f},{-.3f,0,.92f});
    assert(!stream.posed && stream.outlet.y>=.30f);
    winter::poseJet(stream,pose,{.06f,.37f,1.01f},{-.06f,.35f,.99f});
    assert(stream.posed && abs(stream.outlet.y-.425f)<1e-5f);
    winter::poseJet(stream,pose,{.06f,.20f,1},{-.06f,.20f,1});
    auto origin=pose.at(stream.outlet.x,stream.outlet.y,stream.outlet.z);
    assert(abs(origin.y-.425f)<1e-5f && abs(origin.z-.965f)<1e-5f);
    for(auto p:winter::makePen())if(p.z>=0){
      assert(p.y>=1.45f);
      float coords[]={origin.x,origin.y,origin.z,p.x,p.y,.2f};
      snow_jet(coords);buildFlakes();
      assert(flakes.size()>=192);
      auto first=flakes.end()-192;
      for(int i=0;i<=4;i++){
        auto a=first+6*i;
        assert(abs(a->x-.0065f-.004f*i/32)<1e-5f);
        assert(abs(a->y-origin.y-.8f*i/32)<1e-5f && abs(a->z-origin.z+.04f*i/32)<1e-5f);
      }
      for(auto v=first;v!=flakes.end();++v)assert(v->y>=origin.y-1e-5f);
      auto a=flakes.end()-2;
      assert(abs((a[0].x+a[1].x)*.5f-p.x)<1e-5f && abs((a[0].y+a[1].y)*.5f-p.y)<1e-5f);
    }
    snow_jet(nullptr);rate=savedRate;
    puts("PASS fixed jet origin and tangent for every letter");
  }
  float x0=wrapNear(3+windTravel,0,34);
  for(int i=0;i<300;i++){
    snow_tick(.01f*i,0,1,.016f,1);
    float x1=wrapNear(3+windTravel,px,34);
    float dx=wrapNear(x1-x0,0,34);assert(dx>0&&dx<.055f);x0=x1;
  }
  snow_tick(0,0,1,.016f,1);
  printf("PASS blade, directed bank, depth, ink, melt, weather\n");
 }
 {
  // Stairs (18 cm rise, 30 cm tread) at x 10..20 and a smooth 27 degree ramp at x -20..-10:
  // no drift triangle may bridge a stair riser, the ramp keeps its drift.
  snow_reset();snow_tick(0,0,1,.016f,1);snow_mode(1,0);
  auto ground=[](float x){
    if(x>=10&&x<=20)return floorf((x-10)/.3f)*.18f;
    if(x>=-20&&x<=-10)return (x+20)*.5f;
    return 0.f;
  };
  while(snow_query(p,0)){
    float up=p[0]>=-20&&p[0]<=-10?.894f:1.f;
    snow_sample(p[0],p[1],ground(p[0]),up,0,0);
  }
  build();
  int stairs=0,bridged=0,ramp=0;
  for(size_t i=0;i+2<mesh.size();i+=3){
    float lo=min({mesh[i].x,mesh[i+1].x,mesh[i+2].x}),hi=max({mesh[i].x,mesh[i+1].x,mesh[i+2].x});
    float span=max({mesh[i].z,mesh[i+1].z,mesh[i+2].z})-min({mesh[i].z,mesh[i+1].z,mesh[i+2].z});
    if(lo>=10.5f&&hi<=19.5f){stairs++;if(span>.13f)bridged++;}
    if(lo>=-19&&hi<=-11)ramp++;
  }
  printf("Stairs triangles %d (bridging %d), ramp triangles %d\n",stairs,bridged,ramp);
  assert(bridged==0&&ramp>100);
 }
 {
  // New ray results ease in: a cell 10 cm higher rises over several rebuilds, not at once.
  snow_reset();snow_tick(0,0,1,.016f,1);snow_mode(1,0);
  while(snow_query(p,0))snow_sample(p[0],p[1],0,1,0,0);
  easeSeconds=.45f;build();float a=heightAt(0,0);
  snow_sample(0,0,.1f,1,0,0);snow_tick(0,0,1,.1f,1);build();float b=heightAt(0,0);
  printf("Ease: %.3f -> %.3f after 0.1 s\n",a,b);
  assert(b>a+.005f&&b<a+.08f&&stillEasing);
  for(int i=0;i<40;i++){snow_tick(0,0,1,.1f,1);build();}
  float c=heightAt(0,0);easeSeconds=0;build();
  assert(!stillEasing||abs(c-heightAt(0,0))<.003f);assert(abs(c-heightAt(0,0))<.003f);
  // Bus stop: a small roof keeps a thin layer under it, a large roof shelters its middle.
  auto red=[](int x,int y){return int((mask[(y+R)*N+x+R]>>16)&255);};
  snow_reset();snow_tick(0,0,1,.016f,1);snow_mode(1,0);
  while(snow_query(p,0)){
    bool stop=abs(p[0]-4)<1.3f&&abs(p[1])<.5f,hall=abs(p[0]+8)<4.5f&&abs(p[1])<4.5f;
    snow_sample(p[0],p[1],0,1,stop||hall,0);
  }
  build();
  printf("Shelter mask: bus stop %d, hall middle %d, hall edge %d, open %d\n",red(5,0),red(-10,0),red(-10,5),red(0,8));
  assert(red(5,0)>120&&red(-10,0)<10&&red(0,8)==255);
  // The stop floor known only to the rays gets a visible thin drift layer.
  assert((verts[R*N+R+5].color>>24)>100);
 }
 {
  // Two stair treads of one model: the upper edge must not be pushed out over the lower tread.
  DWORD flat=D3DCOLOR_ARGB(255,65,150,255);
  Tile t{};
  t.v={{0,0,1,flat},{2,0,1,flat},{2,1,1,flat},{0,0,1,flat},{2,1,1,flat},{0,1,1,flat},
       {0,1,.8f,flat},{2,1,.8f,flat},{2,2,.8f,flat},{0,1,.8f,flat},{2,2,.8f,flat},{0,2,.8f,flat}};
  widen(t);
  float upper=-1,lower=-1;
  for(auto& v:t.v)(v.z>.9f?upper:lower)=max(v.z>.9f?upper:lower,v.y);
  printf("Tread edges after widen: upper %.3f lower %.3f\n",upper,lower);
  assert(upper<1.06f&&lower>2.1f);
 }
 {
  // Background build: same mesh as the synchronous one, published after finishJob.
  build();size_t sync=mesh.size();unsigned b=builds;
  ++changes;assert(startJob());finishJob();
  printf("Worker build %zu vs sync %zu verts, %.2f ms\n",drawnSize,sync,buildMs);
  assert(builds==b+1&&drawnSize==sync);
 }
 {
  // Snowy foliage: DXT1 blocks keep their mode, transparent texels stay transparent, colours brighten.
  auto mode=[](const uint8_t* b){return (b[0]|b[1]<<8)>(b[2]|b[3]<<8);};
  uint8_t three[8]={0xe0,0x07,0x00,0x21,0xe4,0x1b,0xe4,0xff};   // c0 < c1: 3 colours + transparent (index 3)
  uint8_t four[8]={0x00,0x21,0xe0,0x07,0x1b,0xe4,0x1b,0xe4};
  uint8_t a3[8],a4[8];memcpy(a3,three,8);memcpy(a4,four,8);
  for(int k=0;k<40;k++){tintBlockDXT1(a3,k,0,1);tintBlockDXT1(a4,k,0,1);
    assert(!mode(a3)&&mode(a4));
    uint32_t i0=three[4]|three[5]<<8|three[6]<<16|uint32_t(three[7])<<24,i1=a3[4]|a3[5]<<8|a3[6]<<16|uint32_t(a3[7])<<24;
    for(int t=0;t<16;t++)assert((((i0>>(2*t))&3)==3)==(((i1>>(2*t))&3)==3));
    memcpy(a3,three,8);memcpy(a4,four,8);}
  float woodR=.4f,woodG=.25f,woodB=.1f;tintRGB(woodR,woodG,woodB,1);
  assert(woodR==.4f&&woodG==.25f&&woodB==.1f);
  float r=.1f,g=.35f,b=.1f;tintRGB(r,g,b,1);assert(r>.6f&&g>.6f&&b>.6f);
  for(int k=0;k<40;k++){
    uint8_t hedge[8]={0xe0,0xff,0xe0,0x07,0,0,0,0};
    tintBlockDXT1(hedge,k,0,1,true);
    for(int j:{0,2}){
      int c=hedge[j]+256*hedge[j+1];
      assert((c&31)*2>((c>>5)&63)&&((c>>5)&63)>2*(c>>11));
    }
  }
  for(int c=1;c<=65535;c++){
    uint8_t block[8]={uint8_t(c),uint8_t(c>>8),uint8_t(c-1),uint8_t((c-1)>>8)};
    tintBlockDXT1(block,0,0,1,true);
    assert(mode(block)&&(block[0]&31)>=19&&(block[2]&31)>=19);
  }
  puts("PASS tree tint blocks and cold hedge highlights");
 }
 // Roof 48 m in front of the player: no ray samples at this distance.
 {
   snow_reset();snow_mode(1,0);snow_tick(0,0,21,.016f,1);
   Tile roof{};roof.id=70;roof.r=100;roof.hx=roof.hy=80;resident[70]=1;
   DWORD c=D3DCOLOR_ARGB(255,140,150,255);
   roof.v={{-60,-20,20.042f,c},{60,-20,20.042f,c},{60,20,20.042f,c},
           {-60,-20,20.042f,c},{60,20,20.042f,c},{-60,20,20.042f,c}};
   tiles.push_back(roof);regroup();cacheX=1000000;build();
   int k=R*N+R+60;assert(good[k]&&surface[k].baked&&relief[k]>.035f);
   float z=verts[k].z;
   snow_tick(48,0,21,.016f,1);snow_sample(48,0,20,1,0,1);build();
   assert(abs(verts[R*N+R].z-z)<.005f);
   puts("PASS roof at 48 m before and after ray");
   tiles.clear();resident[70]=0;snow_reset();snow_mode(1,0);snow_tick(0,0,1,.016f,1);
 }
 Tile grass{};grass.id=20;grass.r=200;grass.hx=grass.hy=100;resident[20]=1;
 DWORD green=D3DCOLOR_ARGB(255,255,150,255);
 grass.v={{-100,-100,.042f,green},{100,-100,.042f,green},{100,100,.042f,green},
          {-100,-100,.042f,green},{100,100,.042f,green},{-100,100,.042f,green}};
 tiles.push_back(grass);regroup();cacheX=1000000;build();
 {
   snow_track(26.5f,0,0,27.5f,0,0,.16f);
   snow_step(27,2,0,1,0);
   snow_wade(26.5f,4,27.5f,4,0,0);
   snow_track(32,0,0,33,0,0,.16f);
   float dims[]={-1,-2,-.5f,1,2,1},xf[]={27,8,.42f,1,0,0,0,1,0,0,0,1};
   snow_body(0,dims,xf,0);
   auto at27=[](int y){return (S/2+y*20)*S+S/2+540;};
   auto check=[&](int metres,bool detailed,bool showDistant){
     snow_track_distance(float(metres));build();
     assert(builtTrackDistance==metres);
     assert(bool(soles[at27(0)]&255)==detailed);
     assert(bool(soles[at27(2)]>>8)==detailed);
     assert(bool(ploughs[at27(4)]&255)==detailed);
     assert((ceilings[at27(8)]!=65535)==detailed);
     assert(bool(soles[at27(0)+110]&255)==showDistant);
   };
   check(30,true,false);check(25,false,false);check(36,true,true);check(30,true,false);
   puts("PASS track distance 25/30/36 m: feet, furrows, tyres and vehicle body");
 }
 snow_distance(140);build();float extended=heightAt(96,0);
 assert(extended>.06f);
 snow_distance(60);build();assert(relief[R*N+R+120]==0);
 snow_distance(116);build();
 printf("Drift at 96m, extended range %.3f m\n",extended);
 float farBank=heightAt(60,0);assert(farBank>.09f);
 snow_tick(58,0,1,.016f,1);build();float nearBank=heightAt(60,0);
 printf("Drift at 60m %.4f vs 2m %.4f\n",farBank,nearBank);assert(abs(farBank-nearBank)<.001f);
 // Tyre tracks on ground the rays have not sampled yet (baked map only) show in the next build.
 assert(!known(at(70,0),70,0));
 snow_track(55,0,0,57,0,0,.16f);build();
 printf("Track on baked ground %d\n",soles[int(texV(0))*S+int(texU(56))]&255);
 assert((soles[int(texV(0))*S+int(texU(56))]&255)>100);
 tiles.clear();snow_reset();snow_tick(0,0,1,.016f,1);snow_mode(1,0);
 while(snow_query(p,0))snow_sample(p[0],p[1],0,1,0,0);
 auto d=Direct3DCreate9(D3D_SDK_VERSION);if(!d){puts("SKIP D3D9");return 0;}
 HWND h=CreateWindowA("STATIC","SnowTest",WS_POPUP,0,0,400,300,NULL,NULL,GetModuleHandle(NULL),NULL);
 D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=h;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
 pp.EnableAutoDepthStencil=TRUE;pp.AutoDepthStencilFormat=D3DFMT_D24S8;
 IDirect3DDevice9* dev=nullptr;
 for(auto t:{D3DDEVTYPE_HAL,D3DDEVTYPE_NULLREF}){
 if(SUCCEEDED(d->CreateDevice(0,t,h,D3DCREATE_SOFTWARE_VERTEXPROCESSING,&pp,&dev))){
 D3DMATRIX proj{};proj._11=proj._22=proj._33=proj._34=1;proj._43=-.1f;dev->SetTransform(D3DTS_PROJECTION,&proj);
  D3DMATRIX view{};view._11=view._22=view._44=1;view._33=-1;view._43=6;
 dev->SetTransform(D3DTS_VIEW,&view);
 dev->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);
 dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0);
 int n=snow_draw(dev);DWORD z=0;dev->GetRenderState(D3DRS_ZWRITEENABLE,&z);
 printf("D3D9 type %d result %d state %lu\n",t,n,z);assert(n>0&&z==1);
  if(t==D3DDEVTYPE_HAL){
 auto readCenter=[&](){
 IDirect3DSurface9 *rt=nullptr,*cpu=nullptr;
 assert(SUCCEEDED(dev->GetRenderTarget(0,&rt)));D3DSURFACE_DESC desc{};rt->GetDesc(&desc);
 assert(SUCCEEDED(dev->CreateOffscreenPlainSurface(desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,&cpu,nullptr)));
 assert(SUCCEEDED(dev->GetRenderTargetData(rt,cpu)));D3DLOCKED_RECT lock{};
 assert(SUCCEEDED(cpu->LockRect(&lock,nullptr,D3DLOCK_READONLY)));
 DWORD color=((DWORD*)((BYTE*)lock.pBits+desc.Height/2*lock.Pitch))[desc.Width/2]&0xffffff;
 cpu->UnlockRect();cpu->Release();rt->Release();return color;
 };
 {
  // Tint a real managed DXT1 texture and give its data back.
  IDirect3DTexture9* tx=nullptr;assert(SUCCEEDED(dev->CreateTexture(16,16,0,0,D3DFMT_DXT1,D3DPOOL_MANAGED,&tx,nullptr)));
  D3DLOCKED_RECT lr{};DWORD lv=tx->GetLevelCount();
  for(DWORD l=0;l<lv;l++){tx->LockRect(l,&lr,nullptr,0);memset(lr.pBits,0x5a,lr.Pitch*max(1u,(16u>>l)/4));tx->UnlockRect(l);}
  TreeTex t;t.tex=tx;t.hedge=true;assert(tintTexture(t,.9f)&&t.orig.size()==lv);
  tx->LockRect(0,&lr,nullptr,D3DLOCK_READONLY);bool changed=memcmp(lr.pBits,t.orig[0].data(),t.orig[0].size())!=0;tx->UnlockRect(0);
  assert(changed&&currentSig(t)==t.sig);
  assert(tintTexture(t,0));
  tx->LockRect(0,&lr,nullptr,D3DLOCK_READONLY);bool back=!memcmp(lr.pBits,t.orig[0].data(),t.orig[0].size());tx->UnlockRect(0);
  assert(back);tx->Release();puts("PASS tree texture tint and restore");
 }
 {
   assert(snowGrass("dr_grass_1")&&snowGrass("LOD_dr_grass_1")&&!snowGrass("mnt1_road_1")&&!snowGrass("arh25pfncb"));
   IDirect3DTexture9* tx=nullptr;
   assert(SUCCEEDED(dev->CreateTexture(16,16,0,0,D3DFMT_DXT3,D3DPOOL_MANAGED,&tx,nullptr)));
   D3DLOCKED_RECT lr{};
   for(UINT l=0;l<tx->GetLevelCount();++l){
     assert(SUCCEEDED(tx->LockRect(l,&lr,nullptr,0)));
     memset(lr.pBits,0x37,lr.Pitch*max(1u,(16u>>l)/4));tx->UnlockRect(l);
   }
   TreeTex ground;ground.tex=tx;ground.hedge=true;
   assert(tintTexture(ground,1));
   for(int pass=0;pass<2;++pass){
     if(pass)assert(tintTexture(ground,0));
     for(UINT l=0;l<tx->GetLevelCount();++l){
       assert(SUCCEEDED(tx->LockRect(l,&lr,nullptr,D3DLOCK_READONLY)));
       auto data=(BYTE*)lr.pBits;
       assert(!memcmp(data,ground.orig[l].data(),8));
       assert((memcmp(data+8,ground.orig[l].data()+8,8)==0)==(pass==1));
       tx->UnlockRect(l);
     }
   }
   tx->Release();puts("PASS grass DXT3 alpha, mips and restore");
 }
 DWORD lit=readCenter();
 {
   // A particle 2 cm above the road, below the drift surface.
   auto probe=[&](float rearY,float obstacle){
     fx.exhaust[0]={0,rearY,0,0,1,1};build();
     assert(drawnExhaustStart>0&&drawnExhaustStart<drawnSize);
     dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1-.1f/obstacle,0);
     assert(snow_draw(dev)>0);
     if(obstacle==6)assert(readCenter()==lit);
     IDirect3DStateBlock9* state=nullptr;
     assert(SUCCEEDED(dev->CreateStateBlock(D3DSBT_ALL,&state)));
     dev->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
     dev->SetRenderState(D3DRS_LIGHTING,0);
     dev->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
     dev->SetRenderState(D3DRS_ZENABLE,TRUE);
     struct Point {float x,y,z,w;DWORD color;};
     float z=1-.1f/5.98f;
     Point particle[]={{0,0,z,1,0xffff00ff},{800,0,z,1,0xffff00ff},{0,600,z,1,0xffff00ff}};
     assert(SUCCEEDED(dev->BeginScene()));
     assert(SUCCEEDED(dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,1,particle,sizeof(Point))));
     assert(SUCCEEDED(dev->EndScene()));
     state->Apply();state->Release();
     return readCenter()==0xff00ff;
   };
   assert(probe(1,6)&&!probe(1,5)&&!probe(-2,6));
   fx.exhaust[0]={};build();
   assert(drawnExhaustStart==drawnSize);
   puts("PASS exhaust above snow, occluded by body and outside rear zone");
 }
 {
   dev->SetRenderState(D3DRS_FOGCOLOR,0xffffbb55);
   snow_mode(1,1);snow_weather(2.35f);
   view._43=160;dev->SetTransform(D3DTS_VIEW,&view);
   auto fogPixel=[&](float distance){
     dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1-.1f/distance,0);
     assert(SUCCEEDED(dev->BeginScene()));
     assert(renderSnow(dev,true)>=0);
     assert(SUCCEEDED(dev->EndScene()));
     return int(readCenter()&255);
   };
   int nearB=fogPixel(4),midB=fogPixel(50),farB=fogPixel(120);
   printf("Blizzard blue at 4/50/120 m: %d %d %d\n",nearB,midB,farB);
   assert(nearB<midB&&midB<farB);
   DWORD fogRGB=readCenter();
   printf("Blizzard against warm game fog: %06lx\n",fogRGB);
   assert((fogRGB>>16)<((fogRGB>>8)&255)&&((fogRGB>>8)&255)<farB);
   dev->SetRenderState(D3DRS_FOGCOLOR,0);
   view._43=6;dev->SetTransform(D3DTS_VIEW,&view);
   snow_mode(1,0);snow_weather(1);
 }
 assert(playerStep(0,0,0,1,0));
 assert(nextPrint>bakedPrint);
 dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0);
 assert(snow_draw(dev)>0);
 DWORD instant=readCenter();
 printf("Immediate footprint %06lx vs clean %06lx\n",instant,lit);
 assert(instant&&instant<lit&&nextPrint>bakedPrint);
 build();assert(nextPrint==bakedPrint);
 dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0);
 assert(SUCCEEDED(dev->BeginScene()));
 assert(renderSnow(dev,true)>0);
 assert(SUCCEEDED(dev->EndScene()));
 DWORD printColor=readCenter();
 printf("foot %06lx vs fresh %06lx\n",printColor,lit);assert(printColor&&printColor<lit);
 assert(SUCCEEDED(dev->BeginScene()));
 D3DRECT chat{195,145,205,155};
 dev->Clear(1,&chat,D3DCLEAR_TARGET,0xffabcdef,1,0);
 dev->EndScene();assert(readCenter()==0xabcdef);
 dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,.1f,0);
 snow_draw(dev);DWORD blocked=readCenter();
 printf("snow RGB %06lx occluded RGB %06lx\n",lit,blocked);
  if(!lit||blocked)return 7;
 // A fine pen stroke on a thin, otherwise invisible drift mesh.
 snow_mode(.34f,0);snow_ink(0,0,0);build();
 dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0);
 assert(snow_draw(dev)>0);
 DWORD inkPixel=readCenter();
 printf("Yellow stroke on flat snow %06lx\n",inkPixel);
 assert((inkPixel>>16)>(inkPixel&255)+20);
 // Isolate one flat road triangle at 200 m, with an unloaded parent and loaded LOD.
 snow_reset();snow_tick(0,0,0,.016f,1);snow_mode(1,0);
 Tile road{};road.id=42;road.parent=41;road.r=80;
 DWORD roadColor=D3DCOLOR_ARGB(255,65,150,255);
 road.v={{-50,-50,0,roadColor},{50,-50,0,roadColor},{0,50,0,roadColor}};
 tiles.push_back(road);regroup();resident[42]=1;
 view._43=200;dev->SetTransform(D3DTS_VIEW,&view);
 auto roadPixel=[&](DWORD bg){
   dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,bg,1,0);
   snow_draw(dev);return readCenter();
 };
 DWORD dark=roadPixel(0xff000000),bright=roadPixel(0xffffffff);
 printf("200m road over black %06lx white %06lx\n",dark,bright);
 assert((dark&255)>90&&(bright&255)-(dark&255)<6&&(bright&255)<195);
 // A nearer, off-camera chunk must not displace the visible road.
 // The visible road must still cover the green background on this first frame.
 Tile offscreen=road;offscreen.id=43;offscreen.parent=0;offscreen.x=180;offscreen.z=200;
 tiles.push_back(offscreen);regroup();
 DWORD firstRoad=roadPixel(0xff00ff00);
 assert(chunks.front().vb);
 // Force fillChunk to decline allocation and exercise the direct draw path.
 releaseChunks();
 UINT roadVerts=chunks.front().verts;chunks.front().verts=0;
 DWORD direct=roadPixel(0xff00ff00);
 assert(!chunks.front().vb);
 chunks.front().verts=roadVerts;
 DWORD cached=roadPixel(0xff00ff00);
 assert(chunks.front().vb&&firstRoad==direct&&direct==cached&&direct!=0x00ff00);
 puts("PASS first visible frame matches cached terrain over green");
 tiles.resize(1);regroup();assert(roadPixel(0xff000000)==dark);
 auto terrainBuffer=chunks.front().vb;assert(terrainBuffer);
 lostDevice();assert(chunks.front().vb==terrainBuffer);
 assert(SUCCEEDED(dev->Reset(&pp)));
 dev->SetTransform(D3DTS_PROJECTION,&proj);dev->SetTransform(D3DTS_VIEW,&view);
 DWORD resumed=roadPixel(0xff000000);
 assert(resumed==dark&&chunks.front().vb==terrainBuffer);
 puts("PASS D3D9 Reset first frame matches original terrain");
 resident[41]=1;assert(!roadPixel(0xff000000));resident[41]=0;
 view._43=1600;dev->SetTransform(D3DTS_VIEW,&view);assert(!roadPixel(0xff000000));
 // Slanted ground at large world coordinates, depth written by the fixed pipeline.
 Tile saved=tiles[0];D3DMATRIX top=view;
 auto &field=tiles[0];field.x=2700;field.y=3200;field.z=0;
 V turf[3]={{2650,3150,0,0xff00ff00},{2750,3150,0,0xff00ff00},{2700,3250,0,0xff00ff00}};
 for(int k=0;k<3;k++){field.v[k]=turf[k];field.v[k].z=.042f;field.v[k].color=green;}
 field.hx=field.hy=60;field.hz=1;regroup();
 view._22=.6f;view._23=.8f;view._32=.8f;view._33=-.6f;
 view._41=-2700;view._42=-3200*.6f;
 dev->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);dev->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
 dev->SetRenderState(D3DRS_LIGHTING,0);dev->SetRenderState(D3DRS_ZENABLE,1);
 int leaks=0;
 for(int k=0;k<32;k++){
   view._43=100.f+5*k-3200*.8f;
   dev->SetTransform(D3DTS_VIEW,&view);
   dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0);
   assert(SUCCEEDED(dev->BeginScene()));
   assert(SUCCEEDED(dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,1,turf,sizeof(V))));
   dev->EndScene();assert(readCenter()==0x00ff00);
   assert(snow_draw(dev)>0);DWORD rgb=readCenter();
   if((rgb&255)<75||((rgb>>8)&255)>220)leaks++;
 }
 printf("Grass depth leaks %d / 32\n",leaks);assert(leaks==0);
 for(auto& v:field.v)v.color=D3DCOLOR_ARGB(0,205,150,255);
 regroup();
 assert(roadPixel(0xff00ff00)==roadPixel(0xff000000));
 puts("PASS opaque terrain at zero sky exposure");
 tiles[0]=saved;regroup();view=top;
 view._43=24;dev->SetTransform(D3DTS_VIEW,&view);
 for(auto &v:tiles[0].v){v.color=D3DCOLOR_ARGB(255,140,150,255);v.z=5;}
 tiles[0].z=5;regroup();
 DWORD roofLit=roadPixel(0xff000000);assert(roofLit);
 while(snow_query(p,0))snow_sample(p[0],p[1],0,1,1,0);build();
 DWORD roofShelter=roadPixel(0xff000000);
 printf("Roof above empty / sheltered ground %06lx / %06lx\n",roofLit,roofShelter);
 assert(roofLit==roofShelter);
 int loaded=snow_load("../assets/RodinaSnow.bin");assert(loaded>1000000);
 for(auto& t:tiles)assert(!wheelRide(t.id));
 {
   auto it=find_if(tiles.begin(),tiles.end(),[](const Tile& t){return t.id==14180;});
   assert(it!=tiles.end()&&it->partner>=0&&it->mountain);
   const Tile& a=*it;const Tile& b=tiles[a.partner];
   assert(b.id==14181&&b.mountain);
   resident[a.id]=resident[b.id]=1;
   auto detail=[&](float d){return showSurface(a,a.ox+d,a.oy,a.oz);};
   assert(detail(250));
   for(int i=0;i<120;i++)assert(detail(i%2?311:289));
   assert(!detail(330));
   for(int i=0;i<120;i++)assert(!detail(i%2?311:289));
   D3DMATRIX old=view;
   view={};view._11=view._22=view._44=1;view._33=-1;view._43=340;
   vector<V> base[2]={a.v,b.v};
   for(auto& layer:base)for(auto& v:layer){v.z-=.042f;v.color=0xff00ff00;}
   int samples=0,leaks=0;
   snow_reset();snow_mode(1,0);snow_tick(-1519.1978f,274.9747f,173.0602f,.016f,1);
   for(int k=0;k<48;k++){
     ++frameNumber;
     int farMesh=(k/6)%2;auto& active=farMesh?b:a;
     markVisible(active.id,active.ox,active.oy,active.oz);
     float travel=(k%24)*3.f;
     view._41=1519.1978f+travel*.96715f;view._42=-274.9747f-travel*.25417f;
     dev->SetTransform(D3DTS_VIEW,&view);
     dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0);
     dev->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);dev->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);
     assert(SUCCEEDED(dev->BeginScene()));
     assert(SUCCEEDED(dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(base[farMesh].size()/3),base[farMesh].data(),sizeof(V))));
     dev->EndScene();
     if(readCenter()!=0x00ff00)continue;
     samples++;snow_draw(dev);if(readCenter()==0x00ff00)leaks++;
   }
   printf("Gora 06 camera sweep: %d samples, %d green flashes\n",samples,leaks);
   assert(samples>=42&&leaks==0);
   resident[a.id]=resident[b.id]=0;frameNumber+=7;
   view=old;dev->SetTransform(D3DTS_VIEW,&view);
 }
 {
   // The steep grass face under the car used to be absent from the detailed mesh.
   float hit[6*16]={};
   int n=snow_probe(-2006.3424f,653.0472f,142.4128f,hit,16);
   bool detail=false,lod=false;
   for(int i=0;i<n;i++){
     detail|=hit[6*i]==14182&&abs(hit[6*i+4]-138.666f)<.05f;
     lod|=hit[6*i]==14183&&abs(hit[6*i+4]-139.733f)<.05f;
   }
   assert(detail&&lod);
   auto it=find_if(tiles.begin(),tiles.end(),[](const Tile& t){return t.id==14182;});
   assert(it!=tiles.end()&&it->mountain&&it->partner>=0);
   const Tile& a=*it;const Tile& b=tiles[a.partner];
   assert(b.id==14183&&b.mountain);
   assert(inRange(b,b.x+b.hx+1900,b.y,b.z)&&!inRange(b,b.x+b.hx+2001,b.y,b.z));
   assert(!inRange(b,b.x+b.hx+1600,b.y,b.z,1500));
   resident[a.id]=resident[b.id]=1;
   auto shown=[&](const Tile& t,float distance){return showSurface(t,a.ox+distance,a.oy,a.oz);};
   assert(shown(a,100)&&!shown(b,100)&&shown(b,450)&&!shown(a,450));
   markVisible(b.id,b.ox,b.oy,b.oz);
   assert(!shown(a,100)&&shown(b,100));
   ++frameNumber;markVisible(a.id,a.ox,a.oy,a.oz);
   assert(shown(a,450)&&!shown(b,450));
   resident[a.id]=resident[b.id]=0;
   for(int i=0;i<600;++i){
     ++frameNumber;
     bool nearView=(i/30)%2==0;
     auto& active=nearView?a:b;
     if(i%5==0)markVisible(active.id,active.ox,active.oy,active.oz);
     assert(shown(a,300)==nearView&&shown(b,300)!=nearView);
   }
   frameNumber+=7;
   assert(!shown(a,300)&&!shown(b,300));
   puts("PASS 600 flight frames with intermittent visibility and delayed streaming");
   printf("Mountain 14182/14183: steep face, LOD switch and range OK\n");
 }
 {
   snow_reset();snow_mode(1,0);snow_depth(2);memset(resident,1,sizeof resident);
   snow_tick(770,1544,12.84f,.016f,1);build();
   auto atXY=[](float x,float y){return (int(roundf(y/step))-cy+R)*N+int(roundf(x/step))-cx+R;};
   int platform=atXY(820,1544);
   printf("Station approach at 50m: %.3f\n",groundZ[platform]);
   assert(surface[platform].baked&&abs(groundZ[platform]-11.846f)<.01f);
   float top=verts[platform].z;
   snow_tick(819.9531f,1544.1925f,12.8447f,.016f,1);snow_sample(820,1544,11.846f,1,0,1);build();
   assert(abs(verts[atXY(820,1544)].z-top)<.01f);
   for(auto point:{pair<float,float>{622.3974f,795.2592f},{610.8682f,1494.9714f},{494.9153f,1488.3381f},{486.3754f,1516.4668f}}){
     snow_tick(point.first,point.second,12.2f,.016f,1);build();
     int count=0;float slope=0,lip=0;
     for(int j=-10;j<=10;j++)for(int i=-10;i<=10;i++){
       int k=(R+j)*N+R+i;if(!good[k]||!surface[k].baked)continue;
       count++;
       for(int b:{k-1,k+1,k-N,k+N})if(good[b]){
         if(groundZ[k]-groundZ[b]>.65f)lip=max(lip,relief[k]);
         if(abs(groundZ[k]-groundZ[b])<.25f)slope=max(slope,abs(relief[k]-relief[b]));
       }
     }
     printf("Site %.1f %.1f samples %d lip %.3f gradient %.3f\n",point.first,point.second,count,lip,slope);
     assert(count>100&&lip<.36f&&slope<.55f);
     int k=R*N+R;assert(good[k]);float before=verts[k].z;
     snow_sample(cx*step,cy*step,groundZ[k]+1.3f,1,0,3);build();
     assert(abs(verts[k].z-before)<.01f);
   }
 }
 // Auto school: keep the same ground across alternating collision and streaming samples.
 {
   snow_reset();snow_mode(1,0);snow_depth(2);easeSeconds=.45f;
   memset(resident,1,sizeof resident);
   auto tick=[](){snow_tick(483.7072f,1511.3044f,12,.1f,1);};
   tick();build();
   struct Probe{int k,x,y;float floor,z;DWORD alpha;};
   vector<Probe> probes;
   for(int j=-5;j<=5;j++)for(int i=-5;i<=5;i++){
     int k=(R+j)*N+R+i;
     if(good[k]&&surface[k].baked&&surface[k].cover>.46f)
       probes.push_back({k,cx+i,cy+j,groundZ[k],verts[k].z,verts[k].color>>24});
   }
   float peak=0;int lost=0;
   for(int t=0;t<16;t++){
     tick();
     for(auto p:probes){
       int phase=(t+p.x+p.y)%4;
       snow_sample(p.x*step,p.y*step,p.floor+(phase==2?1.2f:phase==1?.16f:0),
         phase==3?0:1,0,phase==1?2:phase==2?3:1);
     }
     resident[11208]=streamVisible(modelGrace[11208],t%4!=2);
     build();
     for(auto p:probes){
       if(!good[p.k]||!surface[p.k].baked||(verts[p.k].color>>24)<p.alpha)lost++;
       peak=max(peak,abs(p.z-verts[p.k].z));
     }
   }
   printf("Auto school: %zu probes x 16, lost %d, peak change %.5f m\n",probes.size(),lost,peak);
   easeSeconds=0;resident[11208]=1;
   if(probes.size()<20||lost||peak>.005f)return 41;
   unsigned char grace=0;
   assert(!streamVisible(grace,false)&&streamVisible(grace,true));
   assert(streamVisible(grace,false)&&streamVisible(grace,false)&&!streamVisible(grace,false));
 }
 // Auto school: jumping or standing on crates must not swap the ground and the
 // bridge 15316 above it, neither in the map layers nor through roof rays.
 {
   alignas(4) BYTE ped[0x7C4]{};winter::footing={};
   auto at=[&](bool standing,float z){ped[0x46C]=standing;return winter::steadyZ(ped,nullptr,{483.7072f,1511.3044f,z});};
   assert(at(true,12)==12&&at(false,13.4f)==12&&at(false,11.6f)==11.6f&&at(true,12.5f)==12.5f&&at(false,60)==60);
   winter::footing={};
   int changed=0,samples=0,stacks=0;float peak=0;
   for(auto point:{pair<float,float>{483.7072f,1511.3044f},{486.3754f,1516.4668f}}){
     snow_reset();snow_mode(1,0);snow_depth(2);memset(resident,1,sizeof resident);
     snow_tick(point.first,point.second,12.18f,.016f,1);build();
     vector<float> floor(groundZ,groundZ+N*N);
     // First rays from the ground, then the reference picture.
     for(int j=-20;j<=20;j++)for(int i=-20;i<=20;i++)snow_sample((cx+i)*step,(cy+j)*step,floor[(R+j)*N+R+i],1,0,1);
     build();
     vector<float> top(N*N);vector<char> shown(N*N);
     for(int k=0;k<N*N;k++){top[k]=verts[k].z;shown[k]=good[k]&&(verts[k].color>>24)>0;}
     int t=0;
     for(float z:{13.2f,14.1f,12.6f,15.5f,13.2f,12.18f,16.8f,13.f}){
       snow_tick(point.first,point.second,z,0,1);
       // Rays from the new height: where the map has a deck over the ground,
       // over the deck or dropped under it to the ground.
       for(int j=-20;j<=20;j++)for(int i=-20;i<=20;i++){
         int k=(R+j)*N+R+i;if(!shown[k])continue;
         auto& low=lower[(cy+j-cacheY+P)*W+cx+i-cacheX+P];
         bool deck=low.model&&floor[k]-low.z>=.32f,roof=deck&&(t+i+j)%2;samples++;stacks+=deck;
         snow_sample((cx+i)*step,(cy+j)*step,roof?low.z:floor[k],1,roof,1);
       }
       build();t++;
       for(int j=-20;j<=20;j++)for(int i=-20;i<=20;i++){
         int k=(R+j)*N+R+i;if(shown[k])peak=max(peak,abs(top[k]-verts[k].z));
         if(shown[k]!=(good[k]&&(verts[k].color>>24)>0)||(shown[k]&&abs(top[k]-verts[k].z)>.01f)){
           changed++;
         }
       }
     }
   }
   printf("Auto school bridge: player 12.2..16.8 m, %d ray samples (%d over a deck), cells changed %d, peak %.4f m\n",samples,stacks,changed,peak);
   if(changed)return 43;
 }
 // Drive into the actual auto-school lawn using published mesh samples.
 {
   auto runCar=[](bool physics,bool driver){
     snow_reset();snow_mode(1,0);snow_depth(2);memset(resident,1,sizeof resident);
     winter::physics=physics;winter::trails.clear();
     alignas(4) BYTE car[0xA18]{},ped[0x7C4]{};
     winter::field<unsigned short>(car,0x22)=400;
     winter::field<BYTE*>(car,0x460)=driver?ped:nullptr;
     auto& v=winter::field<winter::Vec>(car,0x44);v={0,.3f,0};
     winter::field<float>(car,0x8C)=1500;
     winter::Matrix m{};m.r.x=m.f.y=m.u.z=1;m.p={484,1511.3f,11.65f};
     float box[]={-1,-2,-.5f,1,2,1},peak=0,cut=0;
     for(int i=0;i<=30;i++){
       snow_tick(m.p.x,m.p.y,m.p.z,.016f,1);
       if(i%3==0)build();
       float before=snow_depth_at(m.p.x,m.p.y+2.45f,11.15f);
       float under=snow_depth_at(m.p.x,m.p.y+1.75f,11.15f);
       winter::drive(car,m,ped,.016f,box);
       peak=max(peak,winter::resistance.depth);
       if(i==1){
         build();cut=under-snow_depth_at(m.p.x,m.p.y+1.75f,11.15f);
         assert(abs(before-snow_depth_at(m.p.x,m.p.y+2.45f,11.15f))<.05f);
       }
       m.p.y+=v.y*50*.016f;
     }
     printf("Auto school physics %d driver %d speed %.3f peak %.3f hood cut %.3f\n",physics,driver,v.y*50,peak,cut);
     assert(cut>.25f&&peak>.5f&&winter::resistance.lead<=.06f);
     float speed=v.y*50;v={};
     winter::drive(car,m,ped,.016f,box);
     for(int k=0;k<PREVIEW;k++)assert(bodies[BODIES+k].strength==0);
     winter::trails.clear();winter::physics=true;
     return speed;
   };
   float off=runCar(false,true),passenger=runCar(true,false),on=runCar(true,true);
   if(abs(off-15.f)>.001f||abs(passenger-15.f)>.001f||on>=9)return 42;
 }
 // Street lamp over a diagonal vehicle at the reported map position.
 {
   snow_reset();snow_mode(1,0);snow_depth(2);memset(resident,1,sizeof resident);
   float x=178.8392f,y=202.3922f,a=142.5652f*.017453293f;
   snow_tick(x,y,11.64f,.016f,1);build();
   float floorZ=groundZ[R*N+R];
   float dims[6]={-1,-2.3f,-.5f,1,2.3f,1};
   float xf[12]={x,y,floorZ+.42f,cosf(a),sinf(a),0,-sinf(a),cosf(a),0,0,0,1};
   int body=snow_body(0,dims,xf,0);build();
   int count=0;float gap=0;
   for(auto v:mesh){
     if(abs(v.x-x)>5||abs(v.y-y)>5)continue;
     int u=int(roundf(v.x*20))-cx*16+R*16,w=int(roundf(v.y*20))-cy*16+R*16;
     int q=w/16*N+u/16;
     auto fine=[](int k){return refine[k]||bodyRefine[k];};
     auto check=[&](int prev,int next,float t){
       if(fine(q)==fine(q-prev)||!good[q]||!good[q+next])return;
       gap=max(gap,abs(v.z-(verts[q].z*(1-t)+verts[q+next].z*t)));count++;
     };
     if(!(u%16)&&w%16)check(1,N,w%16/16.f);
     if(!(w%16)&&u%16)check(N,1,u%16/16.f);
   }
   printf("Lamp seam 178.8392 202.3922: ground %.3f body %d samples %d gap %.6f m\n",floorZ,body,count,gap);
   assert(body>0&&count>100&&gap<.001f);
 }
 // Arz yards: actual RS06 triangles under the two reported locations.
 {
   snow_reset();snow_mode(1,0);snow_depth(2);
   snow_tick(201.797f,1126.0505f,12,.016f,1);
   memset(resident,1,sizeof resident);build();
   int center=R*N+R;
   printf("Yard surface field %.2f height %.3f cover %.2f\n",surface[center].field,groundZ[center],surface[center].cover);
   if(!good[center]||surface[center].field<.99f)return 31;
   view._41=-201.797f;view._42=-1126.0505f;view._43=19;dev->SetTransform(D3DTS_VIEW,&view);
   DWORD lawn=roadPixel(0xff00ff00),black=roadPixel(0xff000000);
   printf("Yard grass over green %06lx vs black %06lx\n",lawn,black);
   if(lawn!=black||!(black&255))return 32;
   snow_tick(144.8459f,1079.3994f,13.2551f,.016f,1);build();
   auto atWorld=[](int x,int y){return (y-cy+R)*N+x-cx+R;};
   auto sampleTop=[&](float x,float y){
     int i=int(floorf(x/step)),j=int(floorf(y/step)),a=atWorld(i,j);
     float u=x/step-i,v=y/step-j;
     int b=a+1,c=a+N,d=c+1;
     if(u+v>1){a=d;swap(b,c);u=1-u;v=1-v;}
     if(!usable(a,b,c))return -100.f;
     return verts[a].z*(1-u-v)+verts[b].z*u+verts[c].z*v;
   };
   float lowest=100,highest=-100;int missed=0;
   for(int k=0;k<=200;k++){
     float f=k/200.f;
     float z=sampleTop(139.70f+9.69f*f,1080.16f-1.995f*f);
     if(z<11.16f)missed++;
     lowest=min(lowest,z);highest=max(highest,z);
   }
   printf("Diagonal curb: %d misses / 201, top %.3f..%.3f\n",missed,lowest,highest);
   if(missed)return 33;
   auto checkEdge=[&](float px,float py,float x,float y,float X,float Y,float top){
     snow_tick(px,py,12.3f,.016f,1);build();
     float low=100;
     for(int i=0;i<=200;i++)low=min(low,sampleTop(x+(X-x)*i/200,y+(Y-y)*i/200));
     printf("Edge %.2f %.2f minimum %.3f expected %.3f\n",px,py,low,top);
     if(low<top)exit(34);
   };
   checkEdge(130.5162f,1139.8365f,133.4f,1131.07f,136.04f,1143.89f,11.153f);
   checkEdge(-33.2403f,1036.0289f,-38.342f,1033.806f,-38.686f,1035.853f,11.237f);
   checkEdge(-110.9294f,947.723f,-110.74f,947.09f,-113.99f,948.3f,11.35f);
   snow_tick(8.9527f,1072.3584f,10.7836f,.016f,1);build();
   assert(surface[center].field>.99f);
   view._41=-8.9527f;view._42=-1072.3584f;view._43=19;dev->SetTransform(D3DTS_VIEW,&view);
   DWORD grassPixel=roadPixel(0xff00ff00);
   assert((grassPixel&255)&&grassPixel==roadPixel(0xff000000));
   snow_tick(144.8459f,1079.3994f,13.2551f,.016f,1);build();
   vector<pair<pair<int,int>,float>> fixed;
   for(int j=-5;j<=5;j++)for(int i=-8;i<=8;i++){
     int k=center+i+j*N;if(!good[k]||!surface[k].baked)continue;
     int x=cx+i,y=cy+j;
     fixed.push_back({{x,y},verts[k].z});
     snow_sample(x*step,y*step,groundZ[k],1,0,1);
   }
   snow_tick(155,1080,12,.1f,1);build();
   float movement=0;
   for(auto& pt:fixed){
     int k=atWorld(pt.first.first,pt.first.second);
     movement=max(movement,abs(verts[k].z-pt.second));
   }
   printf("Walking: %zu fixed cells, max vertical change %.5f m\n",fixed.size(),movement);
   if(fixed.size()<130||movement>.005f)return 34;
   memset(resident,0,sizeof resident);
 }
 snow_reset();snow_tick(-1611.4f,-450.57f,53,.016f,1);snow_mode(1,0);
 view._41=1611.4f;view._42=450.57f;view._43=130;
 dev->SetTransform(D3DTS_VIEW,&view);
 dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0);
 static unsigned ids[30000];int num=0;
 auto flags=snow_models(-1611.4f,-450.57f,130,ids,&num);assert(num>0);
 assert(snow_draw(dev)==0&&readCenter()==0);
 for(int i=0;i<num;i++)flags[ids[i]]=1;
 printf("Nearby models %d\n",num);
 int world=snow_draw(dev);auto centerColor=readCenter();
 printf("World triangles %d, submitted %d, at location %06lx\n",loaded,world,centerColor);
 if(world<=0||!centerColor)return 8;
 IDirect3DSurface9 *rt=nullptr,*cpu=nullptr;
 dev->GetRenderTarget(0,&rt);D3DSURFACE_DESC desc{};rt->GetDesc(&desc);
 dev->CreateOffscreenPlainSurface(desc.Width,desc.Height,desc.Format,D3DPOOL_SYSTEMMEM,&cpu,nullptr);
 dev->GetRenderTargetData(rt,cpu);D3DLOCKED_RECT lock{};
 cpu->LockRect(&lock,nullptr,D3DLOCK_READONLY);
 int litFar=0,farN=0;FILE* fp=nullptr;fopen_s(&fp,"test.rgb","wb");
 printf("resolution %u %u\n",desc.Width,desc.Height);
 for(UINT j=0;j<desc.Height;j++)for(UINT i=0;i<desc.Width;i++){
 DWORD rgb=((DWORD*)((BYTE*)lock.pBits+j*lock.Pitch))[i];
 if(abs(int(i)-int(desc.Width/2))>int(desc.Width*.2f)){farN++;litFar+=!!(rgb&0xffffff);}
 if(fp)fwrite(&rgb,1,3,fp);
 }
 if(fp)fclose(fp);printf("Distant pixels %d / %d\n",litFar,farN);
 cpu->UnlockRect();cpu->Release();rt->Release();if(litFar<farN*.85)return 9;
 }
 snow_release();dev->Release();break;
 }}
 if(!dev)puts("SKIP D3D9 device unavailable");
 DestroyWindow(h);d->Release();
}
