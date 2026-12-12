// Builds assets/RodinaSnow.roads from the game radar (models/img/textures3/radarNN.txd).
// The radar is 12x12 tiles of 512x512 ARGB covering -3000..3000, about 0.98 m per texel.
// Output: 'RSR1', u32 size, f32 west, f32 north, f32 span, then size*size bytes (row 0 = north).
// 255 = asphalt road (no snow), ~100 = sidewalk / yard (thin, trodden snow), 0 = untouched snow.
const fs=require('fs'),path=require('path');
const root=process.argv[2]||'C:/rodina-urm';
const out=process.argv[3]||path.join(__dirname,'../assets/RodinaSnow.roads');
const T=512,G=12,S=T*G;
const rgb=new Uint8Array(S*S*3);
for(let n=0;n<G*G;n++){
  const name='radar'+String(n).padStart(2,'0');
  const b=fs.readFileSync(path.join(root,'models/img/textures3',name+'.txd'));
  const at=b.indexOf(Buffer.from(name+'\0'));
  if(at<0)throw Error('no raster in '+name);
  const p=at+64,w=b.readUInt16LE(p+8),h=b.readUInt16LE(p+10),size=b.readUInt32LE(p+16);
  if(w!==T||h!==T||size!==T*T*4)throw Error(`${name}: unexpected raster ${w}x${h} ${size}`);
  const r=Math.floor(n/G),c=n%G,data=p+20;
  for(let y=0;y<T;y++)for(let x=0;x<T;x++){
    const s=data+(y*T+x)*4,d=((r*T+y)*S+c*T+x)*3;
    rgb[d]=b[s+2];rgb[d+1]=b[s+1];rgb[d+2]=b[s];
  }
}
const cls=new Uint8Array(S*S); // 0 snow, 1 sidewalk, 2 road, 3 rail-red (decided below)
const near=(i,R,G,B,t)=>Math.abs(rgb[i]-R)<=t&&Math.abs(rgb[i+1]-G)<=t&&Math.abs(rgb[i+2]-B)<=t;
for(let i=0;i<S*S;i++){
  const k=i*3;
  if(Math.max(rgb[k],rgb[k+1],rgb[k+2])<=24)cls[i]=2;               // asphalt
  else if(near(k,88,88,88,7))cls[i]=2;                               // highway / bridge deck
  else if(near(k,56,24,24,16))cls[i]=3;                              // tram line or railway
  else if(near(k,168,168,168,9)||near(k,160,164,160,7))cls[i]=1;     // sidewalks, yards, parkings
}
// A red line inside asphalt is a tram line, keep it clear. Elsewhere it is a railway: leave snow.
for(let y=3;y<S-3;y++)for(let x=3;x<S-3;x++){
  const i=y*S+x;if(cls[i]!==3)continue;
  let road=0;for(let j=-3;j<=3;j++)for(let k=-3;k<=3;k++)if(cls[i+j*S+k]===2)road++;
  cls[i]=road>=10?2:0;
}
const raw=new Uint8Array(S*S);
for(let i=0;i<S*S;i++)raw[i]=cls[i]===2?255:cls[i]===1?100:0;
// Close one-texel gaps in the asphalt (lane marks, icons) and soften edges by one texel.
const mask=new Uint8Array(S*S);
for(let y=1;y<S-1;y++)for(let x=1;x<S-1;x++){
  const i=y*S+x;let sum=0,road=0;
  for(let j=-1;j<=1;j++)for(let k=-1;k<=1;k++){const v=raw[i+j*S+k];sum+=v*(j||k?1:4);if(v===255)road++;}
  mask[i]=raw[i]<255&&road>=6?255:Math.round(sum/12);
}
const head=Buffer.alloc(20);head.write('RSR1');head.writeUInt32LE(S,4);
head.writeFloatLE(-3000,8);head.writeFloatLE(3000,12);head.writeFloatLE(6000,16);
fs.writeFileSync(out,Buffer.concat([head,Buffer.from(mask.buffer)]));
let roads=0,walks=0;for(const v of mask){if(v>200)roads++;else if(v>60)walks++;}
console.log(`wrote ${out}: ${S}x${S}, road ${(roads/S/S*100).toFixed(2)}%, sidewalk ${(walks/S/S*100).toFixed(2)}%`);
