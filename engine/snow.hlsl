// Stratified, screen-stable depth samples. Fixed-function z testing integrates
// extinction up to the visible surface without requiring a readable depth texture.
float4 fogProjection : register(c34);
float4 fogBand : register(c35);
float4 mist(float2 pixelPos:VPOS,float4 color:COLOR0,out float depth:DEPTH):COLOR0{
 float jitter=frac(52.9829189*frac(dot(pixelPos,float2(.06711056,.00583715))));
 float d=lerp(fogBand.x,fogBand.y,jitter);
 depth=saturate((fogProjection.x*d+fogProjection.y)/(fogProjection.z*d+fogProjection.w));
 return color;
}
float4x4 camera : register(c0);
float4x4 projection : register(c8);
float4 eye : register(c4);
float4 setup : register(c5);   // amount, light, fog start, fog end
sampler2D streamMap : register(s4);
sampler2D wearMap : register(s0);
sampler2D steps : register(s1);
sampler2D roadMap : register(s2);
sampler2D lattice : register(s3); // 256x256 random values per channel, wrap, bilinear
float4 center : register(c7);
float4 sky : register(c6);     // game fog colour
float4 roads : register(c9);   // texels per metre, west, north, enabled
float4 window : register(c10); // window origin, inverse road size, inverse track size
float4 range : register(c11);  // fade start, fade end, fog enabled, track range in cells
float4 stain[16] : register(c12); // yellow spots: x, y, z, amount 0..1
float4 tyreNow[4] : register(c28);
float4 tyreHeight : register(c32);
float4 winter : register(c33); // wind, time, stream texture, daylight
float4 freshStep[4] : register(c36);
float4 stepZ : register(c40);
float4 mountainLimits : register(c43);
float4 particles : register(c42);
float4 stepCount : register(c41);
float4 trackBounds : register(c44); // valid texel centres after DISCARD
struct OUT {float4 p:POSITION;float3 w:TEXCOORD0;float4 m:TEXCOORD1;float d:TEXCOORD2;};
OUT vertex(float4 p:POSITION,float4 attr:COLOR0){
 OUT o;
 float4 local=mul(p,camera);
 o.p=mul(local,projection);
 // Keep the ground above depth quantisation noise without moving its silhouette.
 if(attr.r>.02 && (attr.r<.4 || attr.r>.59))
   o.p.z-=max(o.p.w,0)*(lerp(.00000012,.00000042,smoothstep(35,150,o.p.w))+.0000004*smoothstep(250,800,o.p.w));
 // Roofs and masonry only. Limit the bias by distance to avoid lifting far terrain.
 if(attr.r>.45 && attr.r<.57)o.p.z-=min(0.00000024*o.p.w,0.000028);

 o.w=p.xyz;
 o.m=attr;
 o.d=o.p.w;
 return o;
}
float hash(float2 p){
 float3 q=frac(p.xyx*float3(.1031,.1030,.0973));
 q+=dot(q,q.yzx+33.33);
 return frac((q.x+q.y)*q.z);
}
// Value noise with smoothstep interpolation, read from the lattice texture:
// same shape as the procedural version at a fraction of the cost.
float4 noise4(float2 p){
 float2 i=floor(p),u=frac(p);u=u*u*(3-2*u);
 return tex2Dlod(lattice,float4((i+u+.5)/256,0,0));
}
float4 pixel(float3 w:TEXCOORD0,float4 m:TEXCOORD1,float vd:TEXCOORD2):COLOR0{
 if(particles.x>.5){
   float code=round(m.r*255);
   if(code==1){
     float2 uv=float2(m.g,frac(m.b*3-winter.y*2.8));
     float4 jet=tex2Dlod(streamMap,float4(uv,0,0));
     float edge=1-smoothstep(.18,.5,abs(m.g-.5));
     return float4(float3(1,.81,.19)*(.93+.07*jet.r),m.a*edge*lerp(.85,.55+.45*jet.a,winter.z));
   }
   float2 q=m.gb*2-1;
   float warm=step(128,code);
   float lit=saturate((code-2-126*warm)/125);
   float3 tint=lerp(float3(.96,.98,1),float3(1,.87,.61),warm);
   float3 color=lerp(float3(.89,.94,1)*(.42+.58*winter.w),tint,lit);
   return float4(color,saturate(m.a*(1+.65*lit))*(1-smoothstep(.12,1,dot(q,q))));
 }
 bool drift=m.r>.89 && m.r<.92;
 float ink=drift?1-m.b:0;
 if(drift)m.b=1;
 float dist=length(eye.xyz-w);
 bool mountain=abs(m.r-254.0/255.0)<.0019;
 float2 fade=mountain?mountainLimits.xy:range.xy;
 clip(fade.y-dist);
 float2 p=float2(w.x*.82+w.y*.57,w.y*.82-w.x*.57);
 // Distance only widens soft edges; the pattern itself is the same at every distance, so no
 // ring of changing detail follows the player.
 float nearFade=1-smoothstep(3,14,dist);
 float detail=1-smoothstep(12,110,dist);
 float big=noise4(p*.095).r;
 float ridge=noise4(p*float2(.35,1.1)+big*1.8).g;
 float fine=noise4(p*float2(1.4,5.6)+ridge).b;
 float speck=noise4(p*2.3+big).a;           // isotropic ~45 cm clumps of the first snow
 // Fine grain: smooth 8 cm noise close to the camera only. No per-centimetre hash: it shimmers
 // into pixels a few metres away.
 float grain=.5;
 if(nearFade>0)grain=lerp(.5,noise4(p*12.5+ridge*3).r,nearFade);
 float level=setup.x;
 float rock=mountain?1:smoothstep(.32,.78,m.b);
 // Radar classes: asphalt keeps a flat, packed, slightly grey layer; yards are trodden.
 float2 rt=float2((w.x-roads.y)*roads.x-window.x,(roads.z-w.y)*roads.x-window.y)*window.z;
 float rv=0,patch=.5,slush=0;
 if(roads.w>0&&all(rt>0)&&all(rt<1)){
   float4 surface=tex2Dlod(roadMap,float4(rt,0,0));
   rv=surface.r;
   float verge=(surface.a*21.25-.5)/roads.x;
   // Broken patches of wet aggregate in the driven area, powder at the verge.
   if(rv>.1){
     patch=big*.36+noise4(p*.43+ridge*.26).a*.38+speck*.18+grain*.08;
     slush=smoothstep(.26,.76,patch+.12*(fine-.5))*smoothstep(.65,.98,rv)
           *smoothstep(.1,2.6,verge+.65*(ridge-.5))*(.45+.55*detail);
   }
 }
 float asphalt=smoothstep(.55,.9,rv);
 float walk=smoothstep(.14,.4,rv)*(1-asphalt);
 float road=max(asphalt,1-smoothstep(.26,.6,m.r));
 float wear=1,sameFloor=0,mark=0,trail=0,inside=0;
 float2 delta=w.xy/center.z-center.xy;
 if(max(abs(delta.x),abs(delta.y))<176){
   float3 cell=tex2Dlod(wearMap,float4((delta+176.5)/512,0,0)).rgb;
   float floorZ=center.w+(cell.g*255-128)*.125;
   sameFloor=1-smoothstep(.75,1.35,abs(w.z-floorZ));
   wear=lerp(1,cell.r,sameFloor);
   wear=lerp(wear,1,smoothstep(160,175,length(delta)));
   // Footprints and tyre tracks: sharp near the player, a soft trail further away.
   inside=1-smoothstep(range.w*.74,range.w,max(abs(delta.x),abs(delta.y)));
   float2 texel=delta*16+.5/window.w;
   [branch] if(inside>0 && all(texel>=trackBounds.xy) && all(texel<=trackBounds.zw)){
     float4 sole=tex2Dlod(steps,float4((delta*16+.5)*window.w+.5,0,0));
     mark=max(sole.a,sole.r*.75)*inside;
   }
   trail=cell.b;
 }
 // Snowfall builds up like the real thing: a fine powder all over first (grass and soil, then
 // slopes; asphalt stays wet longest), the specks join into a white sheet by about 55% on open
 // ground; after that the depth grows (drift mesh). Large-scale variation is mild (wind).
 float field=speck*.42+(grain-.5)*.34+fine*.22+big*.18+ridge*.10;
 float s=level-.22*(1-rock)-.17*asphalt-.05*walk;
 // Far away a high cover is closed: no green specks through the snow at the horizon.
 s+=.25*smoothstep(90,450,dist)*smoothstep(.55,.9,level);
 float soft=lerp(.13,.26,1-detail);
 float cover=smoothstep(field-soft,field+soft,s*1.7)*smoothstep(0,.04,level);
 // A translucent dusting settles between clumps before they merge.
 float powder=smoothstep(.012,.24,level)*(.16+.22*speck)*rock*(1-.65*asphalt);
 cover=max(cover,powder);
 float thin=lerp(.26,1,smoothstep(.01,.5,s));
 float packed=lerp(1,.94-.38*slush,asphalt)*(1-.12*walk*fine);
 float alpha=wear*cover*thin*m.a*packed*lerp(.78,1,rock);
 // Grass and terrain use kinds 255 and 205. Keep full winter cover opaque at eaves.
 bool turf=(m.r>.98 || abs(m.r-.804)<.006 || abs(m.r-.784)<.006) && rock>.65;
 if(m.r>.98 && rock>.65)alpha=max(alpha,.91*cover*thin);
 if(drift)alpha=max(alpha,smoothstep(.04,.56,m.a)*smoothstep(.10,.45,level));
 // Same sole shape as footprints(), until the next mesh upload.
 if(dist<24 && stepCount.x>0){
   [loop]for(int j=0;j<stepCount.x;j++){
     float4 fp=freshStep[j];
     float2 v=(w.xy-fp.xy)*20;
     float l=dot(v,fp.zw), b=dot(v,float2(fp.w,-fp.z));
     float toe=length(float2((l-1.15)/2.35,b/1.68));
     float heel=length(float2((l+2.1)/1.42,b/1.45));
     mark=max(mark,smoothstep(0,1,(1.45-min(toe,heel))*1.35)*step(abs(w.z-stepZ[j]),1.6));
   }
 }
 [branch] if(dist<24 && stepCount.y>0){
   [unroll]for(int n=0;n<4;n++){
     float2 a=tyreNow[n].xy,d=tyreNow[n].zw-a;
     float2 q=w.xy-a;
     float2 delta=q-d*saturate(dot(q,d)/max(dot(d,d),.0001));
     mark=max(mark,(1-smoothstep(.055,.135,length(delta)))*step(abs(w.z-tyreHeight[n]),1.3)*step(.0001,dot(d,d)));
   }
 }
 float shade=(m.g-.59)*.44+(big-.5)*.07+(ridge-.5)*.05+(fine-.5)*.032+(grain-.5)*.061*nearFade*(1-.6*asphalt);
 float3 snow=float3(.595,.622,.645)+shade*float3(1.05,1,.93);
 snow+=smoothstep(.9,1,grain)*nearFade*.02*(1-asphalt);
 snow=min(snow,.73)*setup.y*lerp(1,.92+.04*ridge,road);
 snow*=lerp(1,.96-.14*slush,asphalt)*(1-.05*walk);
 snow*=1-mark*.19*max(sameFloor,drift?1:0);
 // Cold shadows, warm highlights and muddy slush on driven urban surfaces.
 float traffic=saturate(max(mark,trail*sameFloor));
 alpha*=1-.19*traffic*road;
 if(turf)alpha=max(alpha,smoothstep(.65,.95,level));
 // Overlapping widened pavement edges must not blend a second time at full cover.
 if(abs(m.r-.255)<.005 && rock>.9 && m.a>.97)
   alpha=lerp(alpha,wear,smoothstep(.78,.98,level));
 float dirty=saturate(road*(.055+.22*slush)+traffic*(.13+.18*road));
 snow*=lerp(float3(.80,.91,1.05),float3(1.035,1.018,1),setup.y);
 snow=lerp(snow,snow*float3(.67,.58,.49),dirty);
 float3 look=normalize(eye.xyz-w+float3(0,0,.0001));
 float flash=smoothstep(.91,.998,grain)*pow(saturate(dot(look,normalize(float3(big-.45,fine-.5,.6)))),14);
 snow+=flash*.32*nearFade*(1-dirty)*setup.y;
 snow=lerp(snow,snow*float3(1.12,.81,.14),ink);
 snow*=1-trail*.10*sameFloor*(1-inside*.85);
 // Yellow spots: a ragged blob around each, strongest in the middle.
 [branch] if(dist<70 && stain[0].w>0){
   float pee=0;
   [loop] for(int i=0;i<16;i++){
     if(stain[i].w<=0)break;
     float4 st=stain[i];
     float2 d=w.xy-st.xy;
     float r=.10+.32*sqrt(st.w)+(fine-.5)*.08+(speck-.5)*.06;
     float k=1-smoothstep(r*.45,r,length(d));
     k*=step(abs(w.z-st.z),1.6)*saturate(st.w*2.5);
     pee=max(pee,k*(.55+.45*saturate(1-length(d)/r)));
   }
   snow=lerp(snow,snow*float3(1.0,.82,.33),pee*.9);
 }
 // Cool down snow highlights only above the heavy snowfall preset.
 snow*=lerp(float3(1,1,1),float3(.90,.948,.99),smoothstep(1.55,2.35,winter.x));
 // Same linear fog as the game world, so the far edge blends into the horizon.
 float fog=range.z>0?saturate((vd-setup.z)/max(1,setup.w-setup.z)):smoothstep(setup.z,setup.w,dist)*.09;
 fog=max(fog,smoothstep(12,105,dist)*saturate(winter.x-1.1)*.85);
 return float4(lerp(snow,sky.rgb,fog),alpha*(1-smoothstep(fade.x,fade.y,dist)));
}
