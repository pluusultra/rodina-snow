'use strict';
// Offline survey only. Run from the ASI directory with node tools/lamps.cjs C:/rodina-urm
const fs = require('node:fs');
const path = require('node:path');
const root = process.argv[2] || 'C:/rodina-urm';
const models = new Set(['lamppost1','lamppost2','lamppost3','streetlamp1',
    'res1_pole_2','stolb_cube1','arz_stfon1','rdltkprkpre']);
const offsets = new Map();
for (const dir of ['maps','sopki','mapping','misc','gamemods','event','gta_sa','samp','ints']) {
    for (const model of models) {
        const file = path.join(root,'models/img',dir,model+'.dff');
        if (offsets.has(model) || !fs.existsSync(file)) continue;
        const b = fs.readFileSync(file);
        const u = i => b.readUInt32LE(i), f = i => b.readFloatLE(i);
        const lights = [];
        function visit(start, end) {
            for (let i=start; i+12<=end;) {
                const type=u(i), p=i+12, next=p+u(i+4);
                if (next>end) throw Error(file+' invalid chunk');
                if ([16,26,15,3].includes(type)) visit(p,next);
                if (type===0x0253f2f8) {
                    let j=p+4;
                    for (let k=0;k<u(p);k++) {
                        if (j+20>next || j+20+u(j+16)>next) throw Error(file+' invalid effect');
                        // Use the visible bulbs, excluding the central fill on lamppost2.
                        if (u(j+12)===0 && u(j+16)>=40 && f(j+32)>0) {
                            lights.push({local:[f(j),f(j+4),f(j+8)],rgb:[...b.subarray(j+20,j+23)]});
                        }
                        j+=20+u(j+16);
                    }
                }
                i=next;
            }
        }
        if (u(0)!==16) throw Error(file);
        visit(0,12+u(4));
        if (!lights.length) throw Error('No visible lamps in '+file);
        offsets.set(model,lights);
    }
}
const lamps = new Map(), counts={};
const dat=fs.readFileSync(path.join(root,'rodina/gta.dat'),'latin1');
for (const [,ipl] of dat.matchAll(/^IPL[ \t]+([^\r\n]+?\.ipl)/gmi)) {
    const file=path.join(root,ipl.replaceAll('\\','/'));
    if (!fs.existsSync(file)) { console.warn('Missing',ipl); continue; }
    let inside=false;
    for (const line of fs.readFileSync(file,'latin1').split(/\r?\n/)) {
        const a=line.trim().split(',').map(s=>s.trim().toLowerCase());
        if (a[0]==='inst'||a[0]==='end') inside=a[0]==='inst';
        const model=a[1];
        if (!inside || a.length<11 || (+a[2]&255) || !offsets.has(model)) continue;
        const [tx,ty,tz,qx,qy,qz,qw]=a.slice(3,10).map(Number);
        if (Math.abs(Math.hypot(qx,qy,qz,qw)-1)>.001) throw Error(line);
        for (const {local:[x,y,z],rgb} of offsets.get(model)) {
            // Same inverse quaternion convention as bake.cjs.
            const r=2*(qz*y-qy*z), s=2*(qx*z-qz*x), t=2*(qy*x-qx*y);
            const pos=[tx+x+qw*r+qz*s-qy*t, ty+y+qw*s-qz*r+qx*t, tz+z+qw*t+qy*r-qx*s]
                .map(v=>Number(v.toFixed(4)));
            if (!pos.every(Number.isFinite)) throw Error(line);
            if (lamps.has(pos.join())) continue;
            lamps.set(pos.join(),{model,id:+a[0],ipl,origin:[tx,ty,tz],pos,rgb});
            counts[model]=(counts[model]||0)+1;
        }
    }
}
const output=path.join(__dirname,'../build');
fs.mkdirSync(output,{recursive:true});
fs.writeFileSync(path.join(output,'lamps.json'),JSON.stringify([...lamps.values()],null,2));
console.log(lamps.size,counts);
