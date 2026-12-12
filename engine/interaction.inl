// Built from the same snapshot as the surface. Never sample a mesh being written.
static void localEffects(){
 if(hasInk){memset(pigment,0,sizeof pigment);memset(meltDepth,0,sizeof meltDepth);}
 if(hasBlade)memset(shove,0,sizeof shove);
 hasInk=hasBlade=false;
 auto dab=[](float x,float y,float z,float r,float power,float mm){
   if(power<=0)return;
   auto c=surf(int(roundf(x/step)),int(roundf(y/step)));
   if(!c||abs(c->z-z)>.85f||c->cover<=0)return;
   float u=texU(x),v=texV(y),rad=r*20;
   if(u<rad||v<rad||u>=S-rad||v>=S-rad)return;
   markRefine(u-rad-1,v-rad-1,u+rad+1,v+rad+1);
   // On a packed flat road all four drift alphas may be zero. Keep the
   // affected triangles alive; only painted pixels pass the alpha test.
   int k=(int(v)-S/2+16*R)/16*N+(int(u)-S/2+16*R)/16;
   for(int j=-1;j<=2;j++)for(int i=-1;i<=2;i++){
     int q=k+j*N+i;
     if(good[q]&&!(verts[q].color>>24))verts[q].color|=1u<<24;
   }
   hasInk=true;
   for(int j=int(v-rad);j<=v+rad;j++)for(int i=int(u-rad);i<=u+rad;i++){
     float d=((i-u)*(i-u)+(j-v)*(j-v))/(rad*rad);
     float strength=power*smooth(1-d);
     auto& k=pigment[j*S+i];k=max(k,uint8_t(255*strength));
     auto& depth=meltDepth[j*S+i];depth=max(depth,uint8_t(mm*strength));
   }
 };
 for(auto& p:effects->ink)if(p.power>0)dab(p.x,p.y,p.z,.052f,p.power,37);
 for(auto& p:effects->heat)if(p.amount>0)dab(p.x,p.y,p.z,.1f+.31f*sqrtf(p.amount),p.amount,235);
 // A swept blade leaves a rounded cut. Banks grow on both sides, weighted by yaw.
 for(auto& b:effects->blades){
   if(b.life<=0)continue;
   float u=texU(b.x),v=texV(b.y);
   float w=20*(abs(b.rx)*b.half+.68f),h=20*(abs(b.ry)*b.half+.68f);
   if(u+w<0||u-w>=S||v+h<0||v-h>=S)continue;
   hasBlade=true;markRefine(u-w,v-h,u+w,v+h);
   for(int j=max(0,int(v-h));j<=min(S-1,int(v+h));j+=1){
     for(int i=max(0,int(u-w));i<=min(S-1,int(u+w));i++){
       if((abs(i-S/2)>152||abs(j-S/2)>152)&&((i|j)&1))continue;
       float x=(i-u)*.05f,y=(j-v)*.05f;
       float along=x*b.rx+y*b.ry,d=y*b.rx-x*b.ry,side=abs(along)-b.half;
       if(abs(d)>.62f||side>.64f)continue;
       int k=((j-S/2+R*16+8)/16)*N+((i-S/2+R*16+8)/16);
       float z=b.z+along*b.rz;
       if(!good[k]||abs(z-groundZ[k])>1.6f||surface[k].cover<=0)continue;
       float depth=relief[k],top=groundZ[k]+.052f+depth;
       if(depth<.012f||z>top+.10f)continue;
       float edge=max(0.f,side+.12f),r=sqrtf(edge*edge+d*d);
       float touch=smooth((.29f-r)/.14f)*b.life;
       int id=j*S+i;
       if(touch>0&&z<top){
         float floor=max(z,groundZ[k]+.056f);
         auto q=uint16_t(clamp((top-(top-floor)*touch-pz+30)*100,0.f,65534.f));
         ceilings[id]=min(ceilings[id],q);ceilUsed=true;shove[id]=0;
       }else if(ceilings[id]==65535){
         float bank=smooth(side/.2f)*smooth((.64f-side)/.42f)*smooth((.34f-abs(d))/.28f);
         float push=smooth((d-.24f)/.14f)*smooth((.62f-d)/.25f)*smooth(-side/.14f);
         float mass=b.power*b.life*sat(depth/.23f)*(bank*(1+(along>0?b.bias:-b.bias))*.12f+push*.17f);
         shove[id]=short(min(520,int(shove[id])+int(1000*mass)));
       }
     }
   }
 }
 // Published 20 cm collision samples around the player, including existing furrows.
 for(int j=0;j<PRESSURE_SIZE;j++)for(int i=0;i<PRESSURE_SIZE;i++){
   int x=(i-PRESSURE_SIZE/2)*4,y=(j-PRESSURE_SIZE/2)*4;
   int k=((y+R*16+8)/16)*N+(x+R*16+8)/16;
   int t=(y+S/2)*S+x+S/2;
   auto& o=sampling[j*PRESSURE_SIZE+i];o={groundZ[k],0};
   if(!good[k]||surface[k].roof)continue;
   float h=relief[k];
   float path=(ploughs[t]&255)/255.f;
   h+=(ploughs[t]>>8)/255.f*(1-path)*footBank(h)-max(path*footCut(h),(soles[t]&255)/255.f*min(.235f,h*.91f));
   if(hasBlade)h+=shove[t]*.001f;
   if(hasInk)h-=min(meltDepth[t]*.001f,h*.87f);
   o.depth=max(0.f,min(h,ceilingAt(x+S/2,y+S/2)-o.floor-.052f));
 }
}
