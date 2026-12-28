// Run from the repository root with the GLB folder created by the M5.1 float control.
import assert from 'node:assert/strict';
import { readFileSync, mkdtempSync, writeFileSync, copyFileSync, readdirSync, rmSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const dir = mkdtempSync(join(tmpdir(),'alder-cook-'));
const input = process.argv[2];
function run(script,...args) {
    return spawnSync(process.execPath, [join(root,'tools',script+'.mjs'), ...args], {encoding:'utf8'});
}
try {
    const kit = join(dir,'kit');
    assert.equal(run('kit',kit).status,0);
    for(const f of readdirSync(kit))
        assert.deepEqual(JSON.parse(readFileSync(join(kit,f))),JSON.parse(readFileSync(join(root,'content/kit',f))));
    const output = join(dir,'trees.bin');
    const original = readFileSync(join(root,'content/trees.bin'));
    for(let i=0;i<2;++i) {
        const result = run('cook-trees',input,output);
        assert.equal(result.status,0,result.stderr);
        assert.ok(readFileSync(output).equals(original));
    }
    copyFileSync(join(input,'oak.glb'),join(dir,'oak.glb'));
    assert.notEqual(run('cook-trees',dir,output).status,0);
    writeFileSync(join(dir,'hazel.glb'), Buffer.from('glTF'));
    assert.notEqual(run('cook-trees',dir,output).status,0);
    assert.ok(readFileSync(output).equals(original));
    console.log('Original kit and repeat cooks matched. Missing and truncated inputs preserved the last good cook.');
} finally {
    rmSync(dir,{recursive:true,force:true});
}
