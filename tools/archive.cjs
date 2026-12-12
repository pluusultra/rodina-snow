const fs = require('node:fs');
const assert = require('node:assert/strict');
const z = require('node:zlib');
const blockSize = 1024 * 1024;
const footer = Buffer.from('RSZ1');
const options = {params: {
    [z.constants.ZSTD_c_compressionLevel]: 12,
    [z.constants.ZSTD_c_checksumFlag]: 1
}};

exports.prepare = function (assets) {
    const frames = [], entries = [];
    let bytes = 0;
    for (const data of assets) {
        const start = bytes, sizes = [];
        for (let i=0; i<data.length; i+=blockSize) {
            const src = data.subarray(i,i+blockSize);
            const frame = z.zstdCompressSync(src, options);
            assert(frame[4] & 4, 'missing Zstd frame checksum');
            assert(z.zstdDecompressSync(frame).equals(src));
            sizes.push(frame.length);
            frames.push(frame);
            bytes += frame.length;
        }
        entries.push({start, sizes, raw:data.length});
        console.log('Zstd verified:',data.length,'->',bytes-start,'bytes');
    }
    const payload = Buffer.concat([...frames,footer]);
    assert(payload.length < 0x7fffffff);
    let layout = 'constexpr size_t blockSize = '+blockSize+';\n';
    entries.forEach(({sizes},i) => {
        layout += 'constexpr size_t sizes'+i+'[] = {'+sizes.join(',')+'};\n';
    });
    layout += 'constexpr Entry directory[] = {\n';
    entries.forEach(({start,raw},i) => {
        layout += '    {'+(start-payload.length)+','+raw+',sizes'+i+'},\n';
    });
    fs.writeFileSync('build/layout.h',layout+'};\n');
    fs.writeFileSync('build/resources.rsz',payload);
};
