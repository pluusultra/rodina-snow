// Night lighting on a real Direct3D 9 device: INTZ depth, headlight, lamp,
// screen-space shadow of thin posts, light shaft over the sky.
#include "snow.cpp"
#include "native.inl"
#include <cassert>
#include <cstdio>
struct P3 {float x,y,z;};
static D3DMATRIX lookAt(P3 eye,P3 at){
    auto sub=[](P3 a,P3 b){return P3{a.x-b.x,a.y-b.y,a.z-b.z};};
    auto nrm=[](P3 a){float l=sqrtf(a.x*a.x+a.y*a.y+a.z*a.z);return P3{a.x/l,a.y/l,a.z/l};};
    auto crs=[](P3 a,P3 b){return P3{a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};};
    auto dt=[](P3 a,P3 b){return a.x*b.x+a.y*b.y+a.z*b.z;};
    P3 z=nrm(sub(at,eye)),x=nrm(crs(P3{0,0,1},z)),y=crs(z,x);
    D3DMATRIX m{};
    m._11=x.x;m._12=y.x;m._13=z.x;m._21=x.y;m._22=y.y;m._23=z.y;m._31=x.z;m._32=y.z;m._33=z.z;
    m._41=-dt(x,eye);m._42=-dt(y,eye);m._43=-dt(z,eye);m._44=1;return m;
}
struct CV {float x,y,z;DWORD c;};
static void box(vector<CV>& v,float x0,float y0,float z0,float x1,float y1,float z1,DWORD c){
    float X[2]={x0,x1},Y[2]={y0,y1},Z[2]={z0,z1};
    int f[6][4]={{0,2,6,4},{1,5,7,3},{0,4,5,1},{2,3,7,6},{0,1,3,2},{4,6,7,5}};
    for(auto& q:f){int id[6]={q[0],q[1],q[2],q[0],q[2],q[3]};for(int i:id)v.push_back({X[i&1],Y[(i>>1)&1],Z[(i>>2)&1],c});}
}
int main(int argc,char** argv){
    setvbuf(stdout,nullptr,_IONBF,0);
    bool bench=argc>1;
    auto d3=Direct3DCreate9(D3D_SDK_VERSION);if(!d3){puts("SKIP light D3D9");return 0;}
    const int W=bench?1920:640,H=bench?1080:400;
    HWND h=CreateWindowA("STATIC","LightTest",WS_POPUP,0,0,W,H,NULL,NULL,GetModuleHandle(NULL),NULL);
    D3DPRESENT_PARAMETERS pp{};pp.Windowed=TRUE;pp.hDeviceWindow=h;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;
    pp.BackBufferWidth=W;pp.BackBufferHeight=H;pp.BackBufferFormat=D3DFMT_X8R8G8B8;
    pp.EnableAutoDepthStencil=TRUE;pp.AutoDepthStencilFormat=D3DFMT_D24S8;
    IDirect3DDevice9* dev=nullptr;
    if(FAILED(d3->CreateDevice(0,D3DDEVTYPE_HAL,h,D3DCREATE_HARDWARE_VERTEXPROCESSING,&pp,&dev))){puts("SKIP light device");return 0;}
    D3DMATRIX view=lookAt({0,-4,3},{0,14,0}),proj{};
    float n=.1f,f=400,cot=1/tanf(.5f);
    proj._11=cot*H/W;proj._22=cot;proj._33=f/(f-n);proj._34=1;proj._43=-n*f/(f-n);
    auto pixel=[&](P3 p,int& x,int& y){
        float vx=p.x*view._11+p.y*view._21+p.z*view._31+view._41,vy=p.x*view._12+p.y*view._22+p.z*view._32+view._42,vz=p.x*view._13+p.y*view._23+p.z*view._33+view._43;
        x=int((vx*proj._11/vz*.5f+.5f)*W);y=int((.5f-vy*proj._22/vz*.5f)*H);
    };
    IDirect3DSurface9* rt=nullptr;dev->GetRenderTarget(0,&rt);
    assert(glow::attach(dev));
    glow::playFrames=1000;
    assert(!glow::prepare(dev,rt));                  // first frame: game depth still bound
    assert(glow::depthState!=glow::DepthNoIntz&&glow::depthSurf);
    glow::bindDepth(dev);                             // what Present does
    IDirect3DSurface9* bound=nullptr;dev->GetDepthStencilSurface(&bound);assert(bound==glow::depthSurf);bound->Release();
    // The game binding its own depth again gets the INTZ surface.
    dev->SetDepthStencilSurface(glow::mainDepth);dev->GetDepthStencilSurface(&bound);assert(bound==glow::depthSurf);bound->Release();
    vector<CV> scene;
    DWORD ground=0xff303030;
    scene.push_back({-30,-6,0,ground});scene.push_back({30,-6,0,ground});scene.push_back({30,80,0,ground});
    scene.push_back({-30,-6,0,ground});scene.push_back({30,80,0,ground});scene.push_back({-30,80,0,ground});
    for(int i=-3;i<=3;i++)box(scene,i*.6f-.05f,7.95f,0,i*.6f+.05f,8.05f,.5f,0xff404040);
    auto render=[&](bool lights){
        dev->BeginScene();
        dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER|D3DCLEAR_STENCIL,0xff000000,1,0);
        D3DMATRIX unit{};unit._11=unit._22=unit._33=unit._44=1;
        dev->SetTransform(D3DTS_WORLD,&unit);dev->SetTransform(D3DTS_VIEW,&view);dev->SetTransform(D3DTS_PROJECTION,&proj);
        dev->SetRenderState(D3DRS_LIGHTING,FALSE);dev->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        dev->SetRenderState(D3DRS_ZENABLE,TRUE);dev->SetRenderState(D3DRS_ZWRITEENABLE,TRUE);
        dev->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);dev->SetTexture(0,nullptr);
        dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);dev->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(scene.size()/3),scene.data(),sizeof(CV));
        if(lights){
            double t0=clockMs();glow::draw(dev);printf("light pass CPU %.3f ms\n",clockMs()-t0);
            DWORD z=0;dev->GetRenderState(D3DRS_ZENABLE,&z);assert(z==TRUE);
            dev->GetDepthStencilSurface(&bound);assert(bound==glow::depthSurf);bound->Release();
        }
        dev->EndScene();
    };
    glow::view=view;glow::proj=proj;glow::nightNow=1;glow::cfg.shafts=true;glow::cfg.fog=2;
    glow::Light head{};head.p={0,0,.7f};head.dir={0,1,0};head.right={1,0,0};head.up={0,0,1};head.color={1,1,1};
    head.kind=0;head.range=62;head.intensity=12;head.shadow=true;head.shaft=true;
    glow::Light lamp{};lamp.p={9,22,6};lamp.dir={0,0,-1};lamp.right={1,0,0};lamp.up={0,1,0};lamp.color={1,.8f,.5f};
    lamp.kind=2;lamp.range=18;lamp.intensity=13;lamp.cosOuter=.42f;lamp.shaft=true;
    glow::list={head,lamp};
    rate=1;glow::cacheFlakeLights();
    assert(flakeCode(9,22,4)>=128 && flakeCode(9,22,7)==0);
    assert(flakeCode(0,5,.7f)>1 && flakeCode(0,5,.7f)<128 && flakeCode(0,-1,.7f)==0);
    glow::list={head,lamp,head,lamp,lamp};glow::cacheFlakeLights();
    assert(flakeCount==4);
    double start=clockMs();unsigned checksum=0;
    for(int j=0;j<500;j++)for(int i=0;i<2000;i++)checksum+=flakeCode((i%31)-15.f,(i%37)-9.f,(i%17)*.6f+j*.001f);
    printf("Flake light CPU %.4f ms / 2000 flakes, 4 lights, checksum %u\n",(clockMs()-start)/500,checksum);
    assert(checksum>0);
    rate=0;glow::cacheFlakeLights();assert(flakeCount==0);
    glow::list={head,lamp};
    render(false);
    auto read=[&](){
        IDirect3DSurface9* cpu=nullptr;
        dev->CreateOffscreenPlainSurface(W,H,D3DFMT_X8R8G8B8,D3DPOOL_SYSTEMMEM,&cpu,nullptr);
        assert(SUCCEEDED(dev->GetRenderTargetData(rt,cpu)));
        vector<DWORD> px(W*H);D3DLOCKED_RECT l{};cpu->LockRect(&l,nullptr,D3DLOCK_READONLY);
        for(int y=0;y<H;y++)memcpy(&px[y*W],(BYTE*)l.pBits+y*l.Pitch,W*4);
        cpu->UnlockRect();cpu->Release();return px;
    };
    auto before=read();
    render(true);
    auto after=read();
    auto green=[&](const vector<DWORD>& v,P3 p){int x,y;pixel(p,x,y);assert(x>=0&&x<W&&y>=0&&y<H);return int((v[y*W+x]>>8)&255);};
    int plain=green(before,{1.3f,10.5f,0});
    int lit=green(after,{1.3f,10.5f,0}),shade=green(after,{0,10.5f,0}),gap=green(after,{.3f,10.5f,0});
    int nearLit=green(after,{0,3,0}),distant=green(after,{0,75,0}),pool=green(after,{9,22,0}),aside=green(after,{-14,30,0});
    printf("ground %d | lit %d | post shadow %d, gap %d | near %d | 75 m %d | lamp pool %d | aside %d\n",plain,lit,shade,gap,nearLit,distant,pool,aside);
    assert(plain==0x30);
    assert(lit>plain*2);                 // headlight brightens the ground in the beam
    assert(nearLit>plain);
    assert(shade<lit*.7f&&gap>shade);    // the post shadows the ground behind it
    assert(pool>plain*2);                // street lamp pool
    assert(aside<pool);
    // The shaft adds light in the air between the camera and the ground.
    glow::cfg.shafts=false;render(true);auto flat=read();glow::cfg.shafts=true;
    int air=0,airMax=0;
    for(float z:{1.f,2.f,3.f,4.f}){int x,y;pixel({9,22,z},x,y);int a=int((after[y*W+x]>>8)&255)-int((flat[y*W+x]>>8)&255);air+=a>0;airMax=max(airMax,a);}
    int hx,hy;pixel({0,20,.4f},hx,hy);int beamAir=int((after[hy*W+hx]>>8)&255)-int((flat[hy*W+hx]>>8)&255);
    printf("shaft adds up to %d in %d of 4 samples, headlight beam in air %d\n",airMax,air,beamAir);
    assert(air>=3&&airMax>=3);
    // Measure alternating bright/dark pixels in the lamp core over the sky.
    int ripple=0;
    for(float z:{5.5f,5.25f,5.f,4.75f,4.5f}){
        int x,y;pixel({9,22,z},x,y);
        auto shaftGreen=[&](int i){return int((after[i]>>8)&255)-int((flat[i]>>8)&255);};
        for(int i=y*W+x-3;i<=y*W+x+3;i++)
            ripple=max(ripple,abs(shaftGreen(i-1)-2*shaftGreen(i)+shaftGreen(i+1)));
    }
    printf("Lamp shaft ripple %d/255\n",ripple);
    assert(ripple<=4);
    assert(glow::poleFill(1290,{.039f,-.049f,3.897f},0));
    for(float x:{-2.99f,2.98f})assert(!glow::poleFill(1290,{x,.01f,5.32f},4));
    assert(!glow::poleFill(1291,{0,0,3.9f},0));
    // Cross both sides of the cone, including the old pyramid boundary.
    int edgeJump=0;
    for(float z:{4.8f,4.4f,4.f,3.6f}){
        int x,y;pixel({9,22,z},x,y);
        auto greenGain=[&](int i){return int((after[i]>>8)&255)-int((flat[i]>>8)&255);};
        for(int i=y*W+x-W/12;i<y*W+x+W/12;i++)
            edgeJump=max(edgeJump,abs(greenGain(i)-greenGain(i+1)));
    }
    printf("Lamp edge step %d/255\n",edgeJump);
    assert(edgeJump<=6);
    if(!bench){
        // Look horizontally just above the road. No part of this ray can
        // reach the upper cone, so a short shaft leaves a dark gap here.
        scene.resize(6);
        auto contactView=view;
        view=lookAt({0,-4,.25f},{0,22,.25f});glow::view=view;
        auto tall=lamp;tall.p={0,22,11.344f};tall.range=24;
        glow::list={tall};
        glow::cfg.shafts=false;render(true);auto noShaft=read();
        glow::cfg.shafts=true;render(true);auto withShaft=read();
        int contact=green(withShaft,{0,22,.25f})-green(noShaft,{0,22,.25f});
        printf("1290 shaft at 25 cm above road: +%d/255\n",contact);
        assert(contact>=3);
        view=contactView;glow::view=view;
        // Twin headlights on a pale surface, with a panel above lamp height.
        for(auto& v:scene)v.c=0xff909090;
        box(scene,1,7,0,3,7.1f,1.6f,0xff404040);
        auto pair=head;pair.twin=.7f;pair.intensity=6;pair.shadow=false;
        glow::list={pair};render(true);auto low=read();
        pair.kind=1;pair.range=110;glow::list={pair};render(true);auto high=read();
        int panel=green(low,{1.6f,7,1.1f});
        int nearLow=green(low,{0,12,0}),nearHigh=green(high,{0,12,0});
        int farLow=green(low,{0,48,0}),farHigh=green(high,{0,48,0});
        printf("Snow low/high near %d/%d far %d/%d | panel %d\n",nearLow,nearHigh,farLow,farHigh,panel);
        assert(panel>68 && nearLow>144 && nearLow<230 && nearHigh<230 && farHigh>farLow+5);
        // Inject a high bank in the local height field without a visible occluder.
        depthReady=true;amount=1;sampleX=sampleY=0;
        for(int i=0;i<PRESSURE_SIZE;i++)published[(PRESSURE_SIZE/2+5)*PRESSURE_SIZE+i]={0,1.25f};
        render(true);auto blocked=read();
        int behind=green(blocked,{0,12,0});
        printf("Snow bank at 1 m: open %d blocked %d\n",nearHigh,behind);
        assert(behind<165 && behind>=144);
        depthReady=false;amount=0;
        // Road sign on two narrow legs between the headlights and the snow.
        scene.resize(6);
        box(scene,-.58f,8,.22f,.58f,8.08f,.85f,0xff424242);
        for(float x:{-.48f,.48f})box(scene,x-.04f,8,0,x+.04f,8.08f,.22f,0xff404040);
        pair.kind=0;pair.range=62;pair.shadow=true;pair.shaft=false;
        glow::list={pair};render(true);auto sign=read();
        for(float y:{10.f,12.f,14.f,18.f,24.f}){
            printf("Sign y=%.0f: ",y);
            for(int i=-8;i<=8;i++)printf("%d ",green(sign,{i*.25f,y,0}));
            puts("");
        }
        int core=green(sign,{0,14,0}),penumbra=green(sign,{1,14,0}),outside=green(sign,{2,14,0});
        assert(core+10<penumbra && penumbra+6<outside);
        // A shallow ridge along a snow cell boundary under an oblique lamp.
        scene.resize(6);
        auto street=lamp;street.p={4,5,4};street.shadow=true;street.shaft=false;
        glow::list={street};render(true);auto flat=read();
        for(int i=-1;i<=0;i++){
            DWORD ground=scene.front().c;
            float x=i*.08f,z=i==0?.014f:0,z1=.014f-z;
            CV a{x,2,z,ground},b{x+.08f,2,z1,ground},c{x,10,z,ground},d{x+.08f,10,z1,ground};
            scene.insert(scene.end(),{a,b,c,b,d,c});
        }
        render(true);auto ridge=read();
        int seam=0;
        for(int i=0;i<40;i++)for(int j=-4;j<=4;j++){
            P3 p={j*.025f,3+i*.12f,0};
            seam=max(seam,abs(green(flat,p)-green(ridge,p)));
        }
        printf("Lamp ridge contrast %d/255\n",seam);
        assert(seam<=2);
        // Packed road writes scene depth, drift starts 52 mm above it. Compare
        // the footprint of that depth step against a continuous lit plane.
        scene.resize(6);
        auto roadView=view;
        street.p={-3,4,5};glow::list={street};
        auto plane=scene;
        for(float angle:{-.65f,0.f,.65f,2.5f,3.14f,3.8f}){
            view=glow::view=lookAt({7*sinf(angle),5-7*cosf(angle),2.1f},{0,5,0});
            render(true);auto base=read();
            for(int i=-5;i<5;i++){
                float x=i*.8f,y=5+.8f*floorf(i*.5f);
                DWORD color=scene.front().c;
                CV a{x,y,.052f,color},b{x+.8f,y,.052f,color},c{x,12,.052f,color},d{x+.8f,12,.052f,color};
                scene.insert(scene.end(),{a,b,c,b,d,c});
            }
            render(true);auto stepped=read();
            int loss=0;
            for(int y=H/2-35;y<H/2+35;y++)for(int x=W/2-100;x<W/2+100;x++){
                int k=y*W+x;
                loss=max(loss,int(base[k]>>8&255)-int(stepped[k]>>8&255));
            }
            printf("Packed snow angle %.2f peak dark line %d/255\n",angle,loss);
            assert(loss<=5);
            scene=plane;
        }
        view=glow::view=roadView;
        glow::list={pair};
        // Compare a clear road to the same road behind a visible bonnet and roof.
        // Only the camera moves. Ignore pixels covered by the car itself.
        scene.resize(6);
        auto savedView=view;
        int worst=0,samples=0;
        for(float angle:{-.92f,-.4f,0.f,.4f,.92f}){
            view=glow::view=lookAt({7*sinf(angle),-2-7*cosf(angle),3.8f},{0,4,0});
            render(true);auto clear=read();
            box(scene,-1,-4.5f,.16f,1,.16f,1.12f,0xff303030);
            box(scene,-.91f,-3.9f,1.12f,.91f,-1.25f,1.92f,0xff303030);
            render(false);auto base=read();
            render(true);auto car=read();
            for(int j=2;j<32;j++)for(int i=-10;i<=10;i++){
                P3 pos={i*.2f,j*.35f,0};
                int x,y;pixel(pos,x,y);
                if(x<5||x>=W-5||y<5||y>=H-5)continue;
                bool visible=true;
                for(int dy=-4;dy<=4;dy+=4)for(int dx=-4;dx<=4;dx+=4)
                    if((base[(y+dy)*W+x+dx]&255)!=144)visible=false;
                if(!visible)continue;
                worst=max(worst,green(clear,pos)-green(car,pos));samples++;
            }
            scene.resize(6);
        }
        view=glow::view=savedView;
        printf("Camera sweep: %d samples, worst false shadow %d/255\n",samples,worst);
        assert(samples>1000 && worst<=3);
        assert(glow::lampFade(360,1000,true)==0 && glow::lampFade(140,1000,true)==1);
        assert(glow::lampFade(80,0,true)==0 && abs(glow::lampFade(80,325,true)-.5f)<.001f);
        for(int i=0;i<100;i++)
            glow::lamps.push_back({{0,10.f+i*9,6},{1,.8f,.5f},18,13,true,clockMs()-1000});
        glow::gather({0,0,3},nullptr);
        int shafts=0;float farthest=0,previous=14;
        for(auto& l:glow::list){
            assert(l.intensity<=previous+.001f);previous=l.intensity;
            farthest=max(farthest,l.dist);shafts+=l.shaft;
        }
        printf("Lamp row: %zu pools, %d shafts, last %.1f m intensity %.3f\n",glow::list.size(),shafts,farthest,previous);
        assert(farthest>575 && farthest<601 && previous<1 && glow::list.size()<=96 && shafts==48);
        glow::gather({0,0,3},nullptr,45);
        assert(glow::list.back().dist>750 && glow::list.back().dist<781);
        assert(glow::lampScore({300,0,0},300,45)==300);
        printf("Fast driving: last lamp %.1f m\n",glow::list.back().dist);
        glow::lamps.clear();
        for(int i=0;i<32;i++)for(float x:{-3.f,3.f})
            glow::lamps.push_back({{x,15.f+i*30,11.34f},{1,.8f,.5f},24,13,true,clockMs()-1000});
        glow::gather({0,0,3},nullptr,45);
        float lastShaft=0;
        for(auto& l:glow::list)if(l.shaft)lastShaft=max(lastShaft,l.dist);
        printf("Paired lamp road: last shaft %.1f m\n",lastShaft);
        assert(lastShaft>650 && lastShaft<780);
        glow::lamps.clear();
        FILE* bmp=nullptr;fopen_s(&bmp,"sign.bmp","wb");
        if(bmp){
            BITMAPFILEHEADER fh={0x4d42,DWORD(54+4*W*H),0,0,54};
            BITMAPINFOHEADER ih={40,W,-H,1,32,BI_RGB};
            fwrite(&fh,sizeof(fh),1,bmp);fwrite(&ih,sizeof(ih),1,bmp);
            fwrite(sign.data(),4,sign.size(),bmp);fclose(bmp);
        }
    }
    if(bench){
        // Typical night street: two headlights with shadows, 20 lamps (3 with
        // shadows), 10 shafts. GPU time of the whole light pass.
        vector<glow::Light> all={head};all[0].twin=.7f;
        for(int i=0;i<20;i++){auto l=lamp;l.p={(i%2?-9.f:9.f),6.f+i*7.f,6};l.shadow=i<2;l.shaft=i<10;all.push_back(l);}
        glow::list=all;
        IDirect3DQuery9 *q0=nullptr,*q1=nullptr,*freq=nullptr,*dis=nullptr;
        dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP,&q0);dev->CreateQuery(D3DQUERYTYPE_TIMESTAMP,&q1);
        dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPFREQ,&freq);dev->CreateQuery(D3DQUERYTYPE_TIMESTAMPDISJOINT,&dis);
        for(int pass=0;pass<3;pass++){
            glow::cfg.shadows=pass!=1;glow::cfg.shafts=pass!=2;
            if(pass==1)for(auto& l:glow::list)l.shadow=false;
            if(pass==2){glow::list=all;}
            double total=0;int n=0;
            for(int it=0;it<40&&q0;it++){
                dev->BeginScene();
                dev->Clear(0,nullptr,D3DCLEAR_TARGET|D3DCLEAR_ZBUFFER,0xff000000,1,0);
                dev->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE);
                dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(scene.size()/3),scene.data(),sizeof(CV));
                dis->Issue(D3DISSUE_BEGIN);q0->Issue(D3DISSUE_END);
                if(pass==2)glow::cfg.shafts=false;
                glow::draw(dev);
                q1->Issue(D3DISSUE_END);dis->Issue(D3DISSUE_END);freq->Issue(D3DISSUE_END);
                dev->EndScene();dev->Present(nullptr,nullptr,nullptr,nullptr);
                UINT64 a=0,b=0,fq=0;BOOL dj=TRUE;
                while(q1->GetData(&b,8,D3DGETDATA_FLUSH)==S_FALSE);
                q0->GetData(&a,8,0);freq->GetData(&fq,8,0);dis->GetData(&dj,4,0);
                if(it>=5&&!dj&&fq){total+=double(b-a)/fq*1000;n++;}
            }
            const char* names[]={"all","no shadows","no shafts"};
            if(n)printf("GPU 1920x1080 %s: %.3f ms (%zu lights)\n",names[pass],total/n,glow::list.size());
        }
        if(q0)q0->Release();if(q1)q1->Release();if(freq)freq->Release();if(dis)dis->Release();
        glow::cfg.shadows=glow::cfg.shafts=true;
    }
    if(!bench){
    FILE* fp=nullptr;fopen_s(&fp,"light.ppm","wb");
    if(fp){fprintf(fp,"P6 %d %d 255\n",W,H);for(DWORD c:after){BYTE b[3]={BYTE(c>>16),BYTE(c>>8),BYTE(c)};fwrite(b,1,3,fp);}fclose(fp);}
    }
    {
    // Reset path: resources go, the game depth returns.
    glow::lost();dev->GetDepthStencilSurface(&bound);assert(bound!=nullptr&&!glow::depthSurf);bound->Release();
    rt->Release();glow::releaseAll();dev->Release();d3->Release();DestroyWindow(h);
    puts("PASS light");
    }
}
