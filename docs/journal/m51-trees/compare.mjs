// Compare vertex payloads independent of index order. Coordinates are mesh-local.
import { readFileSync } from 'node:fs';
function decode(name) {
    const file = readFileSync(name+'.glb');
    const end = 20 + file.readUInt32LE(12);
    const gltf = JSON.parse(file.toString('utf8', 20, end));
    const data = file.subarray(end + 8);
    function accessor(i) {
        const a = gltf.accessors[i], v = gltf.bufferViews[a.bufferView];
        const start = (v.byteOffset || 0) + (a.byteOffset || 0);
        const width = {VEC3:3,VEC4:4,SCALAR:1}[a.type];
        const {componentType: type, normalized} = a;
        const bytes = {5121:1,5123:2,5126:4}[type];
        if (!width || !bytes || a.sparse) throw Error('unsupported attribute');
        const stride = v.byteStride || width * bytes;
        return {type, normalized, count:a.count, value(k) {
            const off = start + stride * k;
            const result = [];
            for (let j = off; j < off + width * bytes; j += bytes) {
                if (type === 5126) result.push(data.readFloatLE(j));
                else result.push(data.readUIntLE(j, bytes)/(normalized ? 2**(bytes*8)-1 : 1));
            }
            return result;
        }};
    }
    const p = gltf.meshes.flatMap(m => m.primitives).find(p => '_WIND' in p.attributes);
    const pos = accessor(p.attributes.POSITION);
    const wind = accessor(p.attributes._WIND);
    const mat = gltf.materials[p.material];
    console.log(name, pos.count, wind.type, wind.normalized, mat.alphaMode, mat.alphaCutoff);
    if (wind.count !== pos.count || (wind.type !== 5126 && !wind.normalized)) throw Error('invalid wind');
    return {pos, wind};
}
for (const name of ['oak', 'hazel']) {
    const source = decode(name), result = decode(name + '-back');
    // Match exact positions and skip ambiguous duplicate points.
    const positions = new Map();
    for(let i = 0; i < source.pos.count; ++i) {
        const key = source.pos.value(i).join();
        positions.set(key, positions.has(key) ? null : i);
    }
    let compared = 0, changed = 0;
    const maxError = [0,0,0,0];
    for(let i = 0; i < result.pos.count; ++i) {
        const j = positions.get(result.pos.value(i).join());
        if (j == null) continue;
        positions.delete(result.pos.value(i).join());
        ++compared;
        const before = source.wind.value(j), after = result.wind.value(i);
        if (after.some((x,k) => Math.round(x*255) !== Math.round(before[k]*255))) ++changed;
        after.forEach((x,k) => maxError[k] = Math.max(maxError[k], Math.abs(x-before[k])));
    }
    if (compared !== source.pos.count || compared !== result.pos.count) throw Error('unmatched positions');
    console.log({compared,changed,maxError});
}
