const fs=require('fs'),path=require('path');
const root=process.argv[2]||'C:/rodina-urm',file=path.join(__dirname,'../assets/RodinaSnow.bin');
const dirs=['maps','sopki','mapping','misc','gamemods','event','gta_sa','samp','ints'];
let files=new Map(),cache=new Map(),chunks=new Map(),stats={},mats={},miss=new Set(),seen=new Set(),count=0;
for(let d of dirs){let p=root+'/models/img/'+d;for(let n of fs.readdirSync(p))if(/\.dff$/i.test(n)&&!files.has(n.toLowerCase()))files.set(n.toLowerCase(),p+'/'+n)}
function parse(name){
 let b=fs.readFileSync(files.get(name)),u=i=>b.readUInt32LE(i);
 function children(p,t){let out=[];if(!Number.isFinite(p)||p+12>b.length)return out;for(let i=p+12,end=Math.min(b.length,i+u(p+4));i+12<=end;i+=12+u(i+4)){if(u(i)==t)out.push(i)}return out}
 let one=(p,t)=>children(p,t)[0],list=one(0,26),geoms=children(list,15),out=[];
 for(let a of children(0,20)){
 let h=one(a,1)+12,g=geoms[u(h+4)];if(g==null)continue;
 let tex=children(one(g,8),7).map(m=>{let t=one(m,6);if(!t)return '';let p=one(t,2);return b.toString('latin1',p+12,p+12+u(p+4)).split('\0')[0].toLowerCase()});
 // Bin Mesh splits may reference more materials than the legacy face table.
 out.push(...tex);
 }return out
}
// Tree list for snowy foliage: the models placed by the vegetation IPLs and the names of their
// foliage textures (bark, stumps, stones and grass are left as they are).
// Output: assets\RodinaSnow.trees, lines "m <model id>" and "t <texture name>".
let ide=new Map();
for(let m of fs.readFileSync(root+'/rodina/gta.dat','latin1').matchAll(/^IDE\s+([^\r\n]+\.ide)/gmi)){
 let f=root+'/'+m[1].replaceAll('\\','/');if(!fs.existsSync(f))continue;let sec='';
 for(let l of fs.readFileSync(f,'latin1').split(/\r?\n/)){
   l=l.trim();if(/^[a-z]+$/i.test(l)){sec=l.toLowerCase();continue}
   if(sec!='objs'&&sec!='tobj')continue;
   let a=l.split(',').map(x=>x.trim());if(/^\d+$/.test(a[0]))ide.set(+a[0],a[1].toLowerCase());
 }
}
// autosch_fence_1 includes a hedge and a masonry wall.
let models=new Set([14900]),textures=new Set();
// Include streamed mapping and server models even without an entry in VEG.
const foliage=/tree|pine|elka|berez|birch|bush|hvoya|krona|kust|vetk|vetv|leaves|leaf|fir_|oak|abies|palm|sosna|derev|listva|spruce|maple|pberk|lod_der|mugopine/;
for(let [id,name] of ide)if(id<20000&&foliage.test(name))models.add(id);
for(let m of fs.readFileSync(root+'/rodina/gta.dat','latin1').matchAll(/^IPL\s+([^\r\n]+\.ipl)/gmi)){
 let f=m[1].replaceAll('\\','/');if(!/VEG\//i.test(f)||!fs.existsSync(root+'/'+f))continue;
 let inside=false;
 for(let l of fs.readFileSync(root+'/'+f,'latin1').split(/\r?\n/)){
   l=l.trim();if(l=='inst')inside=true;if(l=='end')inside=false;
   if(inside&&/^\d/.test(l))models.add(+l.split(',')[0]);
 }
}
let out=[];
for(let id of models){
 let name=ide.get(id);if(!name)continue;
 let t;try{t=parse(name+'.dff')}catch(e){continue}
 let leaf=false;
 for(let m of t){if(!m||/treebase|treegrid|_base|stub|derevdom|toys|treehouse|bench|money|spine|icbelka|tuning|bark|stump|stone|brick|zemla|tomato|grass|dirt|kora|stvol|trunk|wood|wall_|concr|metal|fence|roof|road|pavem|sand|plank|asph|_pot|pot_|shadow/.test(m))continue;if(!foliage.test(m)&&!/^(sopk_forest_[bd]|tree_lodpaper_der[12]|spikeybushfull|genbush|bushwall)$/.test(m))continue;textures.add(m);leaf=true}
 if(leaf)out.push('m '+id);
}
for(let x of textures)out.push('t '+x);
fs.writeFileSync(path.join(__dirname,'../assets/RodinaSnow.trees'),out.join('\n')+'\n');
console.log(out.filter(x=>x[0]=='m').length,'tree models',[...textures].join(' '));
