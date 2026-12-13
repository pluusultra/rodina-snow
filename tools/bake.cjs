const fs=require('fs'),path=require('path');
const root=process.argv[2]||'C:/rodina-urm',file=path.join(__dirname,'../assets/RodinaSnow.bin');
const dirs=['maps','sopki','mapping','misc','gamemods','event','gta_sa','samp','ints'];
let files=new Map(),cache=new Map(),chunks=new Map(),stats={},mats={},miss=new Set(),seen=new Set(),count=0;
for(let d of dirs){let p=root+'/models/img/'+d;for(let n of fs.readdirSync(p))if(/\.dff$/i.test(n)&&!files.has(n.toLowerCase()))files.set(n.toLowerCase(),p+'/'+n)}
function parse(name){
 let b=fs.readFileSync(files.get(name)),u=i=>b.readUInt32LE(i),s=i=>b.readUInt16LE(i),v=i=>b.readFloatLE(i);
 function children(p,t){let out=[];if(!Number.isFinite(p)||p+12>b.length)return out;for(let i=p+12,end=Math.min(b.length,i+u(p+4));i+12<=end;i+=12+u(i+4)){if(u(i)==t)out.push(i)}return out}
 let one=(p,t)=>children(p,t)[0],list=one(0,26),frames=one(one(0,14),1)+16,geoms=children(list,15),out=[];
 for(let a of children(0,20)){
 let h=one(a,1)+12,frame=frames+u(h)*56,g=geoms[u(h+4)];if(g==null)continue;
 let i=one(g,1)+12,flags=u(i),nt=u(i+4),nv=u(i+8),uv=(flags>>16)&255;if(!uv)uv=flags&128?2:flags&4?1:0;
 let faces=i+16+nv*((flags&8?4:0)+uv*8),pos=faces+8*nt+24;
 if(pos+nv*12>i+u(i-8))throw Error(name);
 let tex=children(one(g,8),7).map(m=>{let t=one(m,6);if(!t)return '';let p=one(t,2);return b.toString('latin1',p+12,p+12+u(p+4)).split('\0')[0].toLowerCase()});
 let pts=[];for(let j=0;j<nv;j++){let p=pos+12*j,x=v(p),y=v(p+4),z=v(p+8);pts.push([0,4,8].map(k=>v(frame+k)*x+v(frame+k+12)*y+v(frame+k+24)*z+v(frame+k+36)))}
 // Some DFFs store material zero on every legacy face. Prefer the actual
 // RenderWare triangle list when all splits and vertex indices are complete.
 let mesh=one(one(g,3),1294),splits=[];
 if(mesh!=null&&u(mesh+12)===0&&u(mesh+20)===nt*3){
   let p=mesh+24,end=mesh+12+u(mesh+4);
   for(let j=0;j<u(mesh+16)&&p+8<=end;j++){
     let count=u(p),mat=u(p+4);p+=8;
     if(count%3||mat>=tex.length||p+count*4>end)break;
     for(let k=0;k<count;k+=3,p+=12){
       let a=pts[u(p)],b=pts[u(p+4)],c=pts[u(p+8)];
       if(a&&b&&c)splits.push([a,b,c,tex[mat]]);
     }
   }
 }
 if(splits.length===nt){for(let face of splits)out.push(face);continue}
 for(let j=0;j<nt;j++){let p=faces+j*8;out.push([pts[s(p+2)],pts[s(p)],pts[s(p+6)],tex[s(p+4)]||''])}
 }return out
}
// Occluders: every roughly horizontal triangle of the map (bridges, tunnel vaults, canopies, roofs).
let occ=new Float32Array(1<<24),occN=0,occDown=new Uint8Array(1<<21);
function occlude(a,b,c,down){
 if(occN+9>occ.length){let n=new Float32Array(occ.length*2);n.set(occ);occ=n}
 if(occN/9>=occDown.length){let n=new Uint8Array(occDown.length*2);n.set(occDown);occDown=n}
 occDown[occN/9]=down?1:0;
 occ.set(a,occN);occ.set(b,occN+3);occ.set(c,occN+6);occN+=9;
}
let modelId,parentId,origin,lods=0,roofs=0;let here=[],picks=0;
function add(a,b,c,kind,mat,name,group){
 let x=b[0]-a[0],y=b[1]-a[1],z=b[2]-a[2],u=c[0]-a[0],v=c[1]-a[1],w=c[2]-a[2],nx=y*w-z*v,ny=z*u-x*w,nz=x*v-y*u,l=Math.sqrt(nx*nx+ny*ny+nz*nz);
 // Kind 254 marks natural mountain surfaces, including their lower-detail meshes.
 const mountain=kind===255 && /^(?:lod_?)?(?:rod_)?(?:gora(?:rz)?[_0-9]|sopka[_0-9]|mountain[_0-9])/.test(name)
     && /grass|gras|trav|cliff|rock|soil|ground|earth|gazon|land|grnt|dirt/.test(mat);
 if(mountain)kind=254;
 if(!(nz>(mountain?Math.cos(85*Math.PI/180):.34)*l&&nz>.0001)||!Number.isFinite(a[2]))return;
 // Preserve narrow curb caps separately from the much larger pavement using the same texture.
 if(/bord|curb|kerb|porebr|por[e]?br|bordur/.test(mat)&&nz>.94*l){
   const span=Math.max(Math.hypot(x,y),Math.hypot(u,v),Math.hypot(u-x,v-y));
   if(span>.35&&nz/span<.48)kind=200;
 }
 let dx=-1611.4-a[0],dy=-450.57-a[1],h=(dx*v-dy*u)/nz,k=(dy*x-dx*y)/nz;
 if(h>=0&&k>=0&&h+k<=1)here.push([name,mat,kind,a[2]+h*z+k*w]);
  let key=seen.size;
 let tile=chunks.get(key);if(!tile){tile=[];tile.id=modelId;tile.parent=parentId;tile.origin=origin;if(parentId)lods++;chunks.set(key,tile)}
 let shade=Math.round(128+100*(-nx*.53+ny*.52+nz*.23)/l);
 let packed=(kind<<16)|(shade<<8)|Math.round(255*nz/l);
 tile.push(...a,packed,...b,packed,...c,packed);count++;
 stats[group]=(stats[group]||0)+1;mats[mat]=(mats[mat]||0)+nz/2;
}
for(let match of fs.readFileSync(root+'/rodina/gta.dat','latin1').matchAll(/^IPL\s+([^\r\n]+\.ipl)/gmi)){
 let f=match[1].replaceAll('\\','/'),group=path.basename(f,'.IPL');if(/VEG\/|int_mods|misc\/|pdd\.ipl/i.test(f))continue;
 let terrain=/\/MAP\/|sopki|coast|ryazan|edovo|koryakino|new_ltk/i.test(f);
 if(!fs.existsSync(root+'/'+f))continue;
 let inside=false,instances=[],parents=new Map();
 for(let line of fs.readFileSync(root+'/'+f,'latin1').split(/\r?\n/)){
 line=line.trim();if(line=='inst')inside=true;if(line=='end')inside=false;
 if(!inside||!/^\d/.test(line))continue;
 instances.push(line.split(',').map(x=>x.trim()));
 }
 for(let a of instances){
   let lod=instances[Number(a[10])];
   if(lod&&lod!==a&&+a[0]>0&&+a[0]<65536&&Math.hypot(+lod[3]-a[3],+lod[4]-a[4],+lod[5]-a[5])<50)parents.set(lod,+a[0]);
 }
 for(let ar of instances){
 let name=ar[1].toLowerCase()+'.dff';
 // An animated wheel and its proxy enclose empty air between the rims.
 if(/^(lod)?(park_wheel|easter_ferris|ferris)/.test(name))continue;
 parentId=parents.get(ar)||0;
 if(ar.length<11||(+ar[2]&255)||(!parentId&&/^lod|_lod|^l[o0]d/.test(name))||/stolb|_wire|_tree|sign_|_lamp|^fonar/.test(name))continue;
 if(!files.has(name)){miss.add(name);continue}
 let [tx,ty,tz,qx,qy,qz,qw]=ar.slice(3,10).map(Number);if(tz< -100||tz>1100||!isFinite(qw))continue;
 let id=[name,tx,ty,tz,qz].join();if(seen.has(id))continue;seen.add(id);modelId=Number(ar[0]);origin=[tx,ty,tz];if(!Number.isInteger(modelId)||modelId<=0)continue;
 function transform([x,y,z]){let a=2*(qz*y-qy*z),b=2*(qx*z-qz*x),c=2*(qy*x-qx*y);return [tx+x+qw*a+qz*b-qy*c,ty+y+qw*b+qx*c-qz*a,tz+z+qw*c+qy*a-qx*b]}
 if(!cache.has(name)){if(cache.size>40)cache.clear();try{cache.set(name,parse(name))}catch(e){if(!parentId)throw e;console.warn("Invalid LOD",name,e.message);miss.add(name);continue}}
 if(!parentId&&!/^lod|_lod|^l[o0]d/.test(name))for(let [a,b,c,m] of cache.get(name)){
   if(/leaf|leav|foliage|bush|branch|flower|alpha|shadow|_tree|light|vetvick|vetki/.test(m))continue;
   let A=transform(a),B=transform(b),C=transform(c);
   let x=B[0]-A[0],y=B[1]-A[1],z=B[2]-A[2],u=C[0]-A[0],v=C[1]-A[1],w=C[2]-A[2],nz=x*v-y*u,l=Math.hypot(y*w-z*v,z*u-x*w,nz);
   if(!(Math.abs(nz)>.25*l)||Math.abs(nz)<.02)continue;      // walls do not shelter the ground
   occlude(A,B,C,nz<0);
 }
 for(let [a,b,c,m] of cache.get(name)){
 if(/water|glass|window|shadow|railtrack|railway|^rail|^sky|bush|leaf|leav|foliage|fence|branch|bark|flower|(?<!t_)grate|light|alpha|zabor|_tree/.test(m))continue;
 let road=!/dirt|grass|trava|gazon|soil|ground|mud/.test(m)&&/asph|asf|road|wolv_dr|tarmac|highway|dorog|pavement|paving|sidewalk|tro[t?]|track|gravel|brusch|bruschat|stairs|steps|rail/.test(m);
 let grass=/gras|land|^les$|ground|sand|mud|soil|rock|stone|cliff|dirt|trava|field|earth|gazon|grnt|trav|sneg|graw|pesc|pesok|parkway/.test(m);
 let roof=/roof|krish|krysh|krisha|cherepic|shifer|krovlya|krovla/.test(m);
 let tread=/(^|_)(marb(le)?|mramor|stair(s)?|steps?|stupen)(_|$)/.test(m);
 if(roof)roofs++;
 if(!parentId&&!roof&&!tread&&!terrain&&!road&&!grass&&!/roof|krish|krysh|concr|beton|plita|tile|brick|bord|pave|pltk|plitk|cement/.test(m))continue;
 add(transform(a),transform(b),transform(c),roof?140:tread?145:road?65:grass?255:(terrain||parentId)?205:120,m,name,group)
 }
 }}
console.log({lods,roofs},stats,'triangles',count,'tiles',chunks.size,'miss',miss.size,[...miss].slice(0,8),'at player',here);
console.log(Object.entries(mats).sort((a,b)=>b[1]-a[1]).slice(0,18).map(x=>x[0]));
// Sky exposure per snow vertex: share of the 5x5 m around it that is open to the sky. Over a
// neighbour column an occluder counts only if it is higher than the local slope could explain.
{
 const B=256,M=3,G=B+2*M,t0=Date.now();
 let blocks=new Map(),key=(i,j)=>i*100000+j;
 for(let t=0;t<occN;t+=9){
   let lx=Math.min(occ[t],occ[t+3],occ[t+6]),hx=Math.max(occ[t],occ[t+3],occ[t+6]),ly=Math.min(occ[t+1],occ[t+4],occ[t+7]),hy=Math.max(occ[t+1],occ[t+4],occ[t+7]);
   for(let i=Math.floor((lx-M)/B);i<=Math.floor((hx+M)/B);i++)for(let j=Math.floor((ly-M)/B);j<=Math.floor((hy+M)/B);j++){
     let k=key(i,j),l=blocks.get(k);if(!l)blocks.set(k,l=[]);l.push(t);
   }
 }
 let verts=new Map();     // block -> [tile, index]
 for(let t of chunks.values())for(let i=0;i<t.length;i+=4){
   let bi=Math.floor(t[i]/B),bj=Math.floor(t[i+1]/B),k=key(bi,bj),l=verts.get(k);if(!l){verts.set(k,l=[]);l.bi=bi;l.bj=bj}l.push(t,i);
 }
 let count=new Uint32Array(G*G+1),zs,sheltered=0,total=0;
 for(let [k,vl] of verts){
   let bi=vl.bi,bj=vl.bj;
   let ox=bi*B-M,oy=bj*B-M,tl=blocks.get(k)||[];
   // two passes: count samples per 1 m column, then fill
   for(let pass=0;pass<2;pass++){
     if(pass==0)count.fill(0);else{for(let i=1;i<=G*G;i++)count[i]+=count[i-1];zs=new Float32Array(count[G*G]);var dn=new Uint8Array(count[G*G]),fill=count.slice(0,G*G)}
     for(let t of tl){
       let ax=occ[t],ay=occ[t+1],az=occ[t+2],bx=occ[t+3]-ax,by=occ[t+4]-ay,bz=occ[t+5]-az,cx=occ[t+6]-ax,cy=occ[t+7]-ay,cz=occ[t+8]-az,det=bx*cy-by*cx;
       let x0=Math.max(0,Math.ceil(Math.min(ax,ax+bx,ax+cx)-ox-.5)),x1=Math.min(G-1,Math.floor(Math.max(ax,ax+bx,ax+cx)-ox-.5));
       let y0=Math.max(0,Math.ceil(Math.min(ay,ay+by,ay+cy)-oy-.5)),y1=Math.min(G-1,Math.floor(Math.max(ay,ay+by,ay+cy)-oy-.5));
       for(let y=y0;y<=y1;y++)for(let x=x0;x<=x1;x++){
         let u=ox+x+.5-ax,v=oy+y+.5-ay,s=(u*cy-v*cx)/det,r=(v*bx-u*by)/det;
         if(s<0||r<0||s+r>1)continue;
         if(pass==0)count[y*G+x+1]++;else{dn[fill[y*G+x]]=occDown[t/9];zs[fill[y*G+x]++]=az+s*bz+r*cz;}
       }
     }
   }
   for(let n=0;n<vl.length;n+=2){
     let t=vl[n],i=vl[n+1],vx=t[i]-ox-.5,vy=t[i+1]-oy-.5,vz=t[i+2],cxi=Math.round(vx),cyi=Math.round(vy),hit=0,all=0;
     for(let dy=-2;dy<=2;dy++)for(let dx=-2;dx<=2;dx++){
       let x=cxi+dx,y=cyi+dy;if(x<0||y<0||x>=G||y>=G)continue;all++;
       let d=Math.hypot(x-vx,y-vy),lo=vz+.6+1.5*Math.max(0,d-.5),hi=vz+60;
       // Next to the point only a downward face (a vault, a deck underside) is a cover: the rising
       // side of a rock or a hill is not.
       for(let q=count[y*G+x];q<count[y*G+x+1];q++)if(zs[q]>lo&&zs[q]<hi&&(dn[q]||!(dx||dy))){hit+=dx||dy?1:2;break}
     }
     let f=hit/(all+1),e=1-Math.min(1,Math.max(0,(f-.2)/.55));e=e*e*(3-2*e);
     if(e<.99)sheltered++;total++;
     t[i+3]=(t[i+3]&0xffffff)+Math.round(255*e)*16777216;
   }
 }
 console.log('exposure',{occluders:occN/9,sheltered,total,seconds:(Date.now()-t0)/1000});
}
let fd=fs.openSync(file,'w'),header=Buffer.alloc(8);header.write('RS06');header.writeUInt32LE(chunks.size,4);fs.writeSync(fd,header);
for(let t of chunks.values()){let b=Buffer.alloc(24+t.length*4);b.writeUInt32LE(t.length/12);b.writeUInt32LE(t.id,4);b.writeUInt32LE(t.parent,8);t.origin.forEach((x,i)=>b.writeFloatLE(x,12+4*i));t.forEach((x,i)=>i%4==3?b.writeUInt32LE(x,24+4*i):b.writeFloatLE(x,24+4*i));fs.writeSync(fd,b)}fs.closeSync(fd)

