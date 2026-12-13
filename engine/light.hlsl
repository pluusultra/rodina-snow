// Night lighting for RodinaSnow ASI. Direct3D 9, shader model 3.
// The game depth buffer is an INTZ texture. Everything is in D3D view space.
// screen: W, H, 1/W, 1/H
// proj:   _11, _22, _31, _32
// lin:    _33, _43, _34, unused
float4 screen : register(c0);
float4 proj : register(c1);
float4 lin : register(c2);
// look: power, gain scale, unscale, black floor. c4: shadow steps, reach, fade start, least gain to march
float4 worldUp : register(c6);
float4 bankZ : register(c14); // snow heights relative to lamps at .5, 1, 2 and 4 m
float4 tune : register(c4);
float4 look : register(c3);
// c5: frame size / texture size (the game depth buffer can be larger than the frame)
float4 texScale : register(c5);
// One light per draw, c8..c12:
// pos.xyz range | dir.xyz kind | right.xyz shadow | up.xyz cosOuter | color.rgb intensity
// kind 0 low beam, 1 high beam, 2 lamp spot, 3 small point lamp
float4 light[6] : register(c8); // c13.x: half distance between twin headlights
sampler2D depthTex : register(s0);
sampler2D colorTex : register(s1);
sampler2D gainTex : register(s2);

float viewZ(float d){ return lin.y/(d*lin.z-lin.x); }
float3 viewAt(float2 uv,float d){
    float z=viewZ(d);
    float2 ndc=float2(uv.x*2-1,1-uv.y*2);
    return float3(z*(ndc.x*lin.z-proj.z)/proj.x,z*(ndc.y*lin.z-proj.w)/proj.y,z);
}
float2 toUV(float3 p){
    float w=p.z*lin.z;
    float2 ndc=float2((p.x*proj.x+p.z*proj.z)/w,(p.y*proj.y+p.z*proj.w)/w);
    return float2(ndc.x*.5+.5,.5-ndc.y*.5);
}
float depthAt(float2 uv){ return tex2Dlod(depthTex,float4(uv*texScale.xy,0,0)).r; }

// Headlight intensity in the frame of the lamp. v is the unit vector from the
// lamp to the lit point. The low beam has a sharp upper edge that rises to the
// right, the high beam adds a narrow bright centre.
float beam(float3 v,float3 dir,float3 right,float3 up,float kind){
    float f=dot(v,dir);
    if(f<.03)return 0;
    float h=dot(v,right)/f,z=dot(v,up)/f;
    // Aim once relative to the vehicle. Soft spill reaches nearby body panels.
    float cut=-.009+min(.034,.18*saturate(h-.04));
    float zh=z+.026;
    float low=(1-smoothstep(cut-.017,cut+.020,z))*exp(-h*h*2.1)
             *(.35*exp(-zh*zh*28)+.94*exp(-zh*zh*520-h*h*8));
    low+=.21*exp(-h*h*4-z*z*55);
    float zc=z+.002;
    float high=.48*exp(-h*h*17-zc*zc*380)+.23*exp(-h*h*5-zc*zc*58);
    return (low*(1-.35*kind)+kind*high)*smoothstep(.03,.2,f);
}

// Sample equal segments with interleaved phases. Test height in world space
// so a different receiver triangle cannot flip the whole shadow on or off.
float shadow(float3 p,float3 n,float3 lamp,float noise){
    // Sample across the lens. The rays converge at the contact point and
    // spread at distant receivers. Screen-stable noise avoids temporal shimmer.
    if(tune.z>0)lamp+=light[2].xyz*((noise-.5)*.24);
    float3 to=lamp-p;
    float len=max(length(to),.001);
    float3 dir=to/len;
    float stride=min(len,tune.y)/tune.x;
    float lit=1;
    float ground=smoothstep(.25,.75,dot(n,worldUp.xyz));
    float3 axis=lerp(n,worldUp.xyz,ground);
    [loop] for(int k=0;k<32;k++){
        if(k>=tune.x)break;
        // Vary the phase along the ray to break up repeated sampling bands.
        float phase=tune.z>0 ? frac(noise+k*.618034) : noise;
        float t=.025+(k+phase)*stride;
        if(t>=len-.08)break;
        float3 s=p+dir*t;
        if(s.z<=.01)break;
        float2 uv=toUV(s);
        if(any(uv<0)||any(uv>1))break;
        uv=(floor(uv*screen.xy)+.5)*screen.zw;
        float3 hit=viewAt(uv,depthAt(uv));
        float diff=s.z-hit.z;
        float thick=.32+t*.38;
        float height=dot(hit-p,axis);
        float occ=smoothstep(.012,.035+.002*s.z,diff)*(1-smoothstep(thick*.75,thick,diff));
        occ*=smoothstep(.045,.115,height)*(1-smoothstep(.86,.99,t/len));
        // Fade by actual blocker distance, not the sample that first saw it.
        if(tune.z>0){
            // The depth buffer can see the emitting car instead of the ray.
            // Reject hits behind the lens plane and outside the horizontal ray.
            float3 fromLamp=hit-lamp;
            float front=dot(fromLamp,light[1].xyz);
            float along=dot(hit-p,dir);
            float3 error=hit-p-dir*along;
            float lateral=abs(dot(error,light[2].xyz));
            occ*=smoothstep(.22,.48,front);
            occ*=1-smoothstep(.10+.006*t,.30+.018*t,lateral);
            occ*=1-smoothstep(tune.z,tune.y,along);
            occ*=1-smoothstep(.89,.995,along/len);
        }
        lit=min(lit,1-occ);
        if(lit<.01)break;
    }
    return lit;
}

float3 normalAt(float2 uv,float3 p){
    // Integer taps align depth samples with reconstructed positions.
    float2 dx=float2(screen.z*3,0),dy=float2(0,screen.w*3);
    float3 r=viewAt(uv+dx,depthAt(uv+dx)),l=viewAt(uv-dx,depthAt(uv-dx));
    float3 u=viewAt(uv-dy,depthAt(uv-dy)),d=viewAt(uv+dy,depthAt(uv+dy));
    float3 ex=abs(r.z+l.z-2*p.z)<.012*p.z ? r-l : abs(r.z-p.z)<abs(p.z-l.z)?r-p:p-l;
    float3 ey=abs(d.z+u.z-2*p.z)<.012*p.z ? d-u : abs(d.z-p.z)<abs(p.z-u.z)?d-p:p-u;
    float3 n=normalize(cross(ey,ex));
    n=dot(n,p)>0?-n:n;
    // A flat road and the first visible drift texels differ by about 52 mm.
    // At grazing angles a derivative across this step can point sideways.
    // Detect a small, one-sided height jump with level support. Continuous
    // slopes have opposite signed heights and cancel in the second difference.
    if(light[1].w>1.5){
        float4 h=float4(dot(r-p,worldUp.xyz),dot(l-p,worldUp.xyz),
                        dot(u-p,worldUp.xyz),dot(d-p,worldUp.xyz));
        float2 bend=abs(h.xz+h.yw);
        float2 peak=max(abs(h.xz),abs(h.yw));
        float2 level=min(abs(h.xz),abs(h.yw));
        float support=1-smoothstep(.009,.022,min(level.x,level.y));
        float seam=smoothstep(.018,.042,max(bend.x,bend.y))*
                   (1-smoothstep(.075,.105,max(peak.x,peak.y)))*support;
        n=lerp(n,worldUp.xyz,seam);
    }
    return n;
}

struct Screen { float4 pos:POSITION; };
Screen screenVS(float3 pos:POSITION){ Screen o; o.pos=float4(pos.xy,.5,1); return o; }

// Adds the gain of one light into the accumulation target. Scissored to the light.
float4 litPS(float2 vpos:VPOS):COLOR{
    float2 uv=(vpos+.5)*screen.zw;
    float d=tex2Dlod(depthTex,float4(uv*texScale.xy,0,0)).r;
    clip(.999995-d);
    float3 p=viewAt(uv,d);
    float3 to=light[0].xyz-p;
    float dist2=dot(to,to),r2=light[0].w*light[0].w;
    clip(r2-dist2);
    float3 n=normalAt(uv,p);
    // Small depth steps on almost horizontal receivers should not show
    // individual snow triangles in the streetlight's diffuse term.
    if(light[1].w>1.5){
        float up=dot(n,worldUp.xyz);
        n=normalize(lerp(n,worldUp.xyz,.90*smoothstep(.87,.99,up)));
    }
    float dist=sqrt(dist2);
    float3 l=to/dist;
    float ndl=dot(n,l),kind=light[1].w,k;
    float share=1;
    float3 side=light[2].xyz*light[5].x;
    if(kind<1.5){
        float b;
        [branch] if(light[5].x>0){
            float a=beam(normalize(-to-side),light[1].xyz,light[2].xyz,light[3].xyz,kind);
            float other=beam(normalize(-to+side),light[1].xyz,light[2].xyz,light[3].xyz,kind);
            b=a+other;
            share=a/max(b,.00001);
        }else b=beam(-l,light[1].xyz,light[2].xyz,light[3].xyz,kind);
        // The high beam fades slower with distance and lights grazing ground better.
        k=b*(.64+.36*smoothstep(-.12,.62,ndl))/(1+dist*(.13-.066*kind));
        k/=1+.36*k*light[4].w;
        // Snow close to the source can be hidden from the camera.
        float forward=max(.01,dot(-to,light[1].xyz));
        float4 span=float4(.5,1,2,4);
        float4 rise=bankZ-span*(dot(-to,worldUp.xyz)/forward);
        float4 block=smoothstep(.015,.19,rise)*smoothstep(span,span+.55,forward);
        k*=1-.97*max(max(block.x,block.y),max(block.z,block.w));
    }else if(kind<2.5){
        float axis=dot(-l,light[1].xyz);
        k=(.18+.82*smoothstep(light[3].w,light[3].w+.3,axis))*saturate(ndl*.9+.25)/(1+dist2*.1);
    }else{
        k=saturate(ndl*1.1+.1)/(1+dist2*.45);
    }
    float edge=saturate(1-dist2/r2);
    k*=edge*edge*light[4].w;
    clip(k-.004);
    [branch] if(light[2].w>.5&&k>tune.w){
        float noise=frac(52.9829189*frac(dot(vpos,float2(.06711056,.00583715))));
        // Each headlamp casts its own silhouette. Only the unblocked fraction
        // of the combined beam reaches the surface.
        float visibility=shadow(p,n,light[0].xyz+side,noise);
        [branch] if(light[5].x>0){
            float other=shadow(p,n,light[0].xyz-side,frac(noise+.5));
            visibility=lerp(other,visibility,share);
        }
        // A little bounced light fills fully occluded headlight shadows.
        if(kind<1.5)visibility=lerp(.085,1,visibility);
        k*=lerp(1,visibility,light[5].y*smoothstep(tune.w,tune.w*2,k));
    }
    return float4(k*light[4].rgb*look.y,1);
}

// Gain is stored scaled by look.y (1 for float targets, 1/8 for 8-bit ones).
// look.x: power, look.z: unscale, look.w: black floor
float4 composePS(float2 vpos:VPOS):COLOR{
    float2 uv=(vpos+.5)*screen.zw;
    // Depth-aware blur of the gain (compact 9-tap kernel): smooths the
    // jittered shadow march without bleeding light across depth edges.
    float z0=viewZ(depthAt(uv));
    float3 gain=tex2Dlod(gainTex,float4(uv*texScale.xy,0,0)).rgb;
    gain*=2;
    float wsum=2;
    const float2 o[8]={float2(1.5,1.5),float2(-1.5,1.5),float2(1.5,-1.5),float2(-1.5,-1.5),
                       float2(3.5,0),float2(-3.5,0),float2(0,3.5),float2(0,-3.5)};
    [unroll] for(int i=0;i<8;i++){
        float2 q=uv+o[i]*screen.zw*clamp(screen.x/4000,.32,.55); // radius scales with the frame
        float w=saturate(1-abs(viewZ(depthAt(q))-z0)/(.02*z0+.04));
        gain+=tex2Dlod(gainTex,float4(q*texScale.xy,0,0)).rgb*w;wsum+=w;
    }
    gain*=look.z/wsum;
    clip(dot(gain,1)-.003);
    float3 color=tex2Dlod(colorTex,float4(uv*texScale.xy,0,0)).rgb;
    float lum=dot(color,float3(.3,.59,.11));
    gain*=look.x*saturate(1.25-lum*1.2);
    // Compress added light within the remaining highlight range.
    float3 add=(color+look.w)*gain;
    float3 room=max(1-color,.001);
    return float4(color+add*room/(room+add),1);
}

// Light shafts. Each light draws only the far faces of its box, the pixel
// shader marches the part of the view ray that lies inside the box and in
// front of the scene, so walls hide the shaft.
// c10 origin.xyz length | c11 dir.xyz cosOuter | c12 right.xyz kind | c13 up.xyz radius | c14 color.rgb density
float4 shaft[5] : register(c10);
struct Box { float4 pos:POSITION; float3 view:TEXCOORD0; };
Box shaftVS(float3 pos:POSITION){
    Box o;
    o.pos=float4(pos.x*proj.x+pos.z*proj.z,pos.y*proj.y+pos.z*proj.w,pos.z*lin.x+lin.y,pos.z*lin.z);
    o.view=pos;
    return o;
}
float4 shaftPS(float3 view:TEXCOORD0,float2 vpos:VPOS):COLOR{
    float2 uv=(vpos+.5)*screen.zw;
    float3 rd=normalize(view);
    float3 o=-shaft[0].xyz;
    float3 ax=shaft[2].xyz,ay=shaft[1].xyz,az=shaft[3].xyz;
    float3 lo=float3(dot(o,ax),dot(o,ay),dot(o,az)),ld=float3(dot(rd,ax),dot(rd,ay),dot(rd,az));
    float r=shaft[3].w,len=shaft[0].w;
    float3 inv=1/(abs(ld)<1e-5?1e-5:ld);
    float3 t0=(float3(-r,0,-r)-lo)*inv,t1=(float3(r,len,r)-lo)*inv;
    float3 tn=min(t0,t1),tf=max(t0,t1);
    float enter=max(max(max(tn.x,tn.y),tn.z),0),leave=min(min(tf.x,tf.y),tf.z);
    float d=tex2Dlod(depthTex,float4(uv*texScale.xy,0,0)).r;
    if(d<.999995)leave=min(leave,length(viewAt(uv,d)));
    clip(leave-enter-.01);
    float offset=frac(52.9829189*frac(dot(vpos,float2(.06711056,.00583715))));
    int samples=8;
    [branch] if(shaft[2].w>=1.5){
        // Clip the lamp interval to y >= cosOuter * length(s). The box
        // already excludes the negative cone. Work near the lamp to keep
        // the quadratic accurate even for distant, narrow cone tips.
        float closest=-dot(lo,ld);
        float3 p=lo+ld*closest;
        float cos2=shaft[1].w*shaft[1].w;
        float a=ld.y*ld.y-cos2,b=p.y*ld.y,c=p.y*p.y-cos2*dot(p,p);
        float disc=b*b-a*c;
        clip(disc);
        // Stable roots of a*t*t + 2*b*t + c = 0, including grazing rays.
        float q=-b-(b>=0?1:-1)*sqrt(max(0,disc));
        float tA=q/(abs(a)<1e-7?(a<0?-1e-7:1e-7):a);
        float tB=c/(abs(q)<1e-10?1e-10:q);
        float nearT=closest+min(tA,tB),farT=closest+max(tA,tB);
        if(a<0 || ld.y>0)enter=max(enter,a<0?nearT:farT);
        if(a<0 || ld.y<0)leave=min(leave,a<0?farT:nearT);
        clip(leave-enter-.001);
        offset=.5;
        samples=16;
    }
    float step=(leave-enter)/samples;
    float sum=0;
    [loop] for(int k=0;k<samples;k++){
        float3 s=lo+ld*(enter+step*(k+offset));
        float dist=max(length(s),.05);
        float3 v=s/dist;
        float c;
        if(shaft[2].w<1.5)c=beam(float3(v.x,v.y,v.z),float3(0,1,0),float3(1,0,0),float3(0,0,1),shaft[2].w)/(1+dist*.25);
        else {
            float scatter=smoothstep(shaft[1].w,1.0,v.y);
            float bottom=1-smoothstep(.85*len,len,s.y);
            c=scatter*bottom/(1+dist*dist*.12);
        }
        float phase=.55+1.1*pow(saturate(dot(v,-ld)),3);
        sum+=c*phase;
    }
    return float4(shaft[4].rgb*(sum*step*shaft[4].w),1);
}
