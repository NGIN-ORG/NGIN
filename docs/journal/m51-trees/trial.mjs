// Static interchange trial. Run in an isolated folder with the pinned packages.
import { writeFileSync } from 'node:fs';
import { deflateSync, crc32 } from 'node:zlib';
import { createHash } from 'node:crypto';
import { ThreeJSTreeGen } from 'threejs-tree-gen';
import { MeshStandardMaterial, Group, Float32BufferAttribute } from 'three';
import { GLTFExporter } from 'three/addons/exporters/GLTFExporter.js';

// GLTFExporter needs browser APIs for binary blobs and texture serialization.
// Support only the unscaled RGBA8 data textures used by these two recipes.
function u32(n) {
    const bytes = Buffer.alloc(4);
    bytes.writeUInt32BE(n);
    return bytes;
}
function chunk(type, bytes) {
    const payload = Buffer.concat([Buffer.from(type), bytes]);
    return Buffer.concat([u32(bytes.length), payload, u32(crc32(payload))]);
}
globalThis.FileReader = class {
    async readAsArrayBuffer(blob) {
        this.result = await blob.arrayBuffer();
        this.onloadend();
    }
};
globalThis.ImageData = class {
    constructor(data, width, height) { Object.assign(this, { data, width, height }); }
};
globalThis.OffscreenCanvas = class {
    getContext() { return this; }
    drawImage(image, x, y) { this.putImageData(image, x, y); }
    get data() { return this.bytes; }
    getImageData() { return new ImageData(this.bytes, this.width, this.height); }
    putImageData(image, x, y) {
        if (x || y || this.width !== image.width || this.height !== image.height ||
            image.data.length !== 4 * this.width * this.height) throw Error('unexpected texture');
        this.bytes = Buffer.from(image.data);
    }
    async convertToBlob({type}) {
        if (type !== 'image/png') throw Error(type);
        const header = Buffer.concat([u32(this.width), u32(this.height), Buffer.from([8,6,0,0,0])]);
        const stride = 4 * this.width;
        const rows = Buffer.alloc((stride + 1) * this.height);
        for (let y = 0; y < this.height; ++y)
            this.bytes.copy(rows, 1 + (stride + 1) * y, stride * y, stride * (y + 1));
        return new Blob([Buffer.from('89504e470d0a1a0a', 'hex'), chunk('IHDR', header),
            chunk('IDAT', deflateSync(rows)), chunk('IEND', Buffer.alloc(0))], {type});
    }
};

for (const [name, species, height, seed] of [
    ['oak', 'English Oak', 10, 334], ['hazel', 'Common Hazel', 4, 117]
]) {
    const tree = new ThreeJSTreeGen({species, seed, height});
    if (tree.recipe.species !== species) throw Error('species fallback');
    const scene = new Group();
    const meshes = [];
    for (const part of [...tree.children]) {
        const {map, normalMap, roughnessMap, side, alphaTest, vertexColors} = part.material;
        if ([map, normalMap, roughnessMap].some(m => !m.isDataTexture || m.flipY))
            throw Error('unexpected sampler');
        // Use the green channel for roughness. Metallic factor zero disables blue.
        part.material = new MeshStandardMaterial({name: name + '-' + part.name, map,
            normalMap, roughnessMap, metalnessMap: roughnessMap, metalness: 0,
            side, alphaTest, vertexColors});
        part.userData = {};
        const g = part.geometry;
        if (process.argv.includes('--float-wind') && g.attributes.wind) {
            const w = g.attributes.wind;
            if (!(w.array instanceof Uint8Array) || !w.normalized) throw Error('unexpected wind');
            g.setAttribute('wind', new Float32BufferAttribute(Float32Array.from(w.array, n => n / 255), 4));
        }
        meshes.push({part: part.name, triangles: g.index.count / 3, vertices: g.attributes.position.count,
            attributes: Object.keys(g.attributes), alphaTest});
        scene.add(part);
    }
    const bytes = Buffer.from(await new GLTFExporter().parseAsync(scene, {binary:true}));
    const gltf = JSON.parse(bytes.toString('utf8', 20, 20 + bytes.readUInt32LE(12)));
    const exported = gltf.meshes.map(m => Object.keys(m.primitives[0].attributes));
    writeFileSync(name + '.glb', bytes);
    console.log(JSON.stringify({species, height, seed, stats:tree.stats, meshes, exported,
        bytes:bytes.length, sha256:createHash('sha256').update(bytes).digest('hex')}));
}
