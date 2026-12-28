// Offline conversion of the two M5.1 float-wind exports. This deliberately
// accepts only the tightly specified static meshes and raw PNGs from trial.mjs.
import { readFileSync, writeFileSync, renameSync, rmSync } from 'node:fs';
import { join } from 'node:path';
import { crc32, inflateSync } from 'node:zlib';
import { createHash, randomUUID } from 'node:crypto';

function requireValid(value, message) {
    if (!value) throw Error(message);
}

function pixels(png) {
    requireValid(png.toString('hex', 0, 8) === '89504e470d0a1a0a', 'expected PNG');
    const parts = [];
    let header = false, end = false;
    for (let i = 8; i < png.length;) {
        const size = png.readUInt32BE(i), tag = png.toString('ascii', i+4, i+8);
        const part = png.subarray(i+8, i+8+size);
        requireValid(!end && crc32(png.subarray(i+4, i+8+size)) === png.readUInt32BE(i+8+size), 'PNG checksum');
        if (tag === 'IHDR') {
            requireValid(i === 8 && part.toString('hex') === '00000200000002000806000000', 'expected RGBA8 512²');
            header = true;
        } else if (tag === 'IDAT') parts.push(part);
        else if (tag === 'IEND') {
            const padding = png.subarray(i+12);
            requireValid(size === 0 && padding.length < 4 && padding.every(b => b === 0), 'PNG tail');
            end = true;
            break;
        }
        else throw Error('unsupported PNG chunk ' + tag);
        i += size + 12;
    }
    const result = Buffer.alloc(512*2048);
    const raw = inflateSync(Buffer.concat(parts), { maxOutputLength: 512*2049 });
    requireValid(header && end && raw.length === 512*2049, 'PNG dimensions');
    for (let y=0; y<512; ++y) {
        requireValid(raw[y*2049] === 0, 'use the unfiltered M5.1 data texture');
        raw.copy(result, y*2048, y*2049+1, (y+1)*2049);
    }
    return result;
}

function tree(folder, name, firstId) {
    const file = readFileSync(join(folder, name+'.glb'));
    requireValid(file.toString('ascii',0,4) === 'glTF' && file.readUInt32LE(4) === 2 &&
        file.readUInt32LE(8) === file.length && file.toString('ascii',16,20) === 'JSON', 'bad GLB header');
    const end = 20 + file.readUInt32LE(12);
    const g = JSON.parse(file.toString('utf8',20,end));
    const data = file.subarray(end+8);
    requireValid(file.readUInt32LE(end) === data.length && file.readUInt32LE(end+4) === 0x004e4942 &&
        !g.extensionsUsed?.length && !g.extensionsRequired?.length && !g.skins && !g.animations &&
        g.buffers.length === 1 && !g.buffers[0].uri && g.meshes.length === 2 &&
        g.nodes.every(n => !n.matrix && !n.translation && !n.scale && !n.rotation),
        'unsupported transform, extension, external buffer or rig');
    function view(index) {
        const v = g.bufferViews[index], start = v.byteOffset ?? 0;
        requireValid(v.buffer === 0 && Number.isSafeInteger(start) && start >= 0 &&
            Number.isSafeInteger(v.byteLength) && v.byteLength > 0 && start + v.byteLength <= data.length, 'bad buffer view');
        return data.subarray(start, start+v.byteLength);
    }
    function map(slot) {
        const image = g.images[g.textures[slot.index].source];
        requireValid(!slot.texCoord && image.mimeType === 'image/png' && !image.uri, 'expected embedded UV0 texture');
        return pixels(view(image.bufferView));
    }
    function array(index, type, count) {
        const a = g.accessors[index], slice = view(a.bufferView);
        const dim = {VEC2:2, VEC3:3, VEC4:4, SCALAR:1}[type];
        const indices = type === 'SCALAR';
        const bytes = a.componentType === 5123 ? 2 : 4;
        const stride = g.bufferViews[a.bufferView].byteStride ?? dim*bytes;
        requireValid(stride === dim*bytes && !a.sparse && !a.byteOffset && !a.normalized && a.type === type &&
            (indices ? [5123,5125].includes(a.componentType) : a.componentType === 5126) &&
            a.count === count && count*dim*bytes === slice.length, 'unexpected accessor including wind format');
        return i => indices ? slice.readUIntLE(i*bytes, bytes) : slice.readFloatLE(i*4);
    }
    const parts = [];
    for (const leaf of [0,1]) {
        const label = name + (leaf ? '-leaf' : '-bark');
        const mesh = g.meshes.find(m => m.primitives.length === 1 && g.materials[m.primitives[0].material].name === label);
        requireValid(mesh, 'missing stable part '+label);
        const p = mesh.primitives[0], attr = p.attributes, mat = g.materials[p.material];
        const nv = g.accessors[attr.POSITION].count, ni = g.accessors[p.indices].count;
        requireValid((p.mode ?? 4) === 4 && !p.targets && nv > 0 && nv <= 500000 && ni > 0 &&
            ni <= 1500000 && ni%3 === 0 && mat.doubleSided && (!leaf ||
            (mat.alphaMode === 'MASK' && Math.abs(mat.alphaCutoff-0.43) < 1e-5)), 'unexpected topology or alpha mode');
        const xyz = array(attr.POSITION,'VEC3',nv), normal = array(attr.NORMAL,'VEC3',nv);
        const uv = array(attr.TEXCOORD_0,'VEC2',nv), color = array(attr.COLOR_0,'VEC3',nv);
        const wind = leaf && array(attr._WIND,'VEC4',nv);
        const index = array(p.indices,'SCALAR',ni);
        const out = Buffer.alloc(12+20*nv+4*ni);
        out.writeUInt32LE(firstId + leaf,0);
        out.writeUInt32LE(nv,4);
        out.writeUInt32LE(ni,8);
        const quantize = (x, scale, lo, hi) => {
            const n = Math.round(x*scale);
            requireValid(Number.isFinite(x) && n >= lo && n <= hi, 'invalid or unrepresentable vertex');
            return n;
        };
        for (let i=0, at=12; i<nv; ++i, at+=20) {
            for (let c=0; c<3; ++c) {
                out.writeInt16LE(quantize(xyz(3*i+c),2048,-32768,32767),at+2*c);
                out.writeInt8(quantize(normal(3*i+c),127,-127,127),at+10+c);
                out[at+13+c] = quantize(color(3*i+c),128,0,255);
            }
            for (let c=0; c<2; ++c) out.writeInt16LE(quantize(uv(2*i+c),1024,-32768,32767),at+6+2*c);
            if (leaf) for (let c=0; c<4; ++c) {
                const x = wind(4*i+c);
                const b = quantize(x,255,0,255);
                requireValid(Math.fround(b/255) === x, 'wind precision lost during interchange');
                out[at+16+c] = b;
            }
        }
        for (let i=0; i<ni; ++i) {
            const k = index(i);
            requireValid(k<nv, 'index outside vertex buffer');
            out.writeUInt32LE(k,12+20*nv+4*i);
        }
        parts.push(out, map(mat.pbrMetallicRoughness.baseColorTexture), map(mat.normalTexture));
        console.log(label, nv, 'vertices', ni/3, 'triangles');
    }
    console.log(name, 'omitted young bark, joint metadata and roughness map. Uses material roughness.');
    return parts;
}

const [folder, output] = process.argv.slice(2);
requireValid(folder && output, 'node cook-trees.mjs <float-glb-directory> <trees.bin>');
const buffer = Buffer.concat([Buffer.from('ALDER001'), ...tree(folder, 'oak', 101), ...tree(folder, 'hazel', 103)]);
const temp = output + '.' + randomUUID();
try {
    writeFileSync(temp,buffer,{flag:'wx'});
    renameSync(temp,output);
} finally {
    rmSync(temp,{force:true});
}
console.log(buffer.length,'bytes, SHA-256',createHash('sha256').update(buffer).digest('hex'));
