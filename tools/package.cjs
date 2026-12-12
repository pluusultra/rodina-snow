const fs = require('node:fs');
const path = require('node:path');
const assert = require('node:assert/strict');
process.chdir(path.join(__dirname, '..'));
const parts = ['bin', 'roads', 'trees'].map(ext => 'assets/RodinaSnow.' + ext);
const [map, roads, trees] = parts.map(file => fs.readFileSync(file));
assert.equal(map.toString('ascii', 0, 4), 'RS06');
assert.equal(roads.toString('ascii', 0, 4), 'RSR1');
assert.equal(roads.length, 20 + roads.readUInt32LE(4) ** 2);
assert.match(trees.toString(), /^m \d+/m);
if (process.argv[2] === 'prepare') {
    require('./archive.cjs').prepare([map,roads,trees]);
    let header = '';
    for (const [name, file] of Object.entries({
        license:'third_party/zstd/LICENSE', bridge:'game/bridge.lua', controller:'game/controller.lua', legacy:'plugin/compat/legacy-1.6.lua'
    })) {
        const data = fs.readFileSync(file);
        header += 'constexpr unsigned char ' + name + '[] = {\n';
        for(let i=0; i<data.length; i+=32) header += data.subarray(i,i+32).join(',') + ',\n';
        header += '0};\n';
    }
    fs.writeFileSync('build/scripts.h',header);
} else {
    const pe = fs.readFileSync('build/plugin.dll');
    assert.equal(pe.readUInt16LE(pe.readUInt32LE(60)+4), 0x14c);
    const payload=fs.readFileSync('build/resources.rsz');
    const tmp = 'build/packed.asi';
    fs.writeFileSync(tmp,pe);
    fs.appendFileSync(tmp,payload);
    const packed = fs.readFileSync(tmp);
    let pos = 0;
    for (const data of [pe,payload]) {
        assert(packed.subarray(pos,pos+data.length).equals(data));
        pos += data.length;
    }
    fs.mkdirSync('dist',{recursive:true});
    fs.renameSync(tmp,'dist/RodinaSnow.asi');
    console.log('PASS x86 bundle: dist/RodinaSnow.asi',pos,'bytes');
}

