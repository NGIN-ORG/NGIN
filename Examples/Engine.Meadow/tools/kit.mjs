// Rebuild the original starter kit into an empty folder. Never replace an artist's scene.
import { writeFileSync, mkdirSync } from 'node:fs';
import { join } from 'node:path';

const out = process.argv[2];
if (!out) throw Error('node kit.mjs <new directory>');
mkdirSync(out);
const save = (file, lines) => writeFileSync(join(out,file),lines+'\n',{flag:'wx'});
const rounded = n => +n.toFixed(5);
const line = obj => JSON.stringify(obj);
let seed = 631;
function noise() {
    seed = (Math.imul(seed,1664525)+1013904223)>>>0;
    return seed / 4294967296;
}

let vertices=[], indices=[];
function box(x,y,z,w,h,d) {
    const n=vertices.length/5;
    for (let k=0;k<8;++k)
        vertices.push(x+(k&1?w:0),y+(k&2?h:0),z+(k&4?d:0),k&1,(k>>1)&1);
    for (const [a,b,c,e] of [[0,2,3,1],[4,5,7,6],[0,4,6,2],[5,1,3,7],[0,1,5,4],[2,6,7,3]])
        indices.push(n+a,n+b,n+c,n+a,n+c,n+e);
}
function ellipsoid(x,y,z,w,h,d,rings=4,sides=8) {
    const n=vertices.length/5;
    vertices.push(x,y-h,z,.5,0);
    for(let i=1;i<rings;++i) {
        const a=Math.PI*(i/rings-.5);
        for(let j=0;j<sides;++j) {
            const b=2*Math.PI*j/sides;
            vertices.push(x+w*Math.cos(a)*Math.cos(b), y+h*Math.sin(a),z+d*Math.cos(a)*Math.sin(b),j/sides,i/rings);
        }
    }
    const last=vertices.length/5;
    vertices.push(x,y+h,z,.5,1);
    for(let j=0;j<sides;++j) {
        const a=n+1+j,b=n+1+(j+1)%sides;
        indices.push(n,a,b,last,b+(rings-2)*sides,a+(rings-2)*sides);
        for (let i=0;i<rings-2;++i) {
            const c=a+i*sides,d=b+i*sides;
            indices.push(c,c+sides,d,d,c+sides,d+sides);
        }
    }
}
function model(id,name,rgb,roughness=.74,leaf=false) {
    const texture=id+200;
    save(name+'-map.asset.json',line({version:1,kind:'rgba8',id:texture,width:1,height:1,rgba8:[...rgb,255]}));
    const material={template:leaf?'foliage':'standard',roughness,cutoff:leaf?.43:0};
    save(name+'.asset.json',[
        '{','  "version": 1, "kind": "mesh", "id": '+id+', "texture": '+texture+',',
        '  "material": '+line(material)+',','  "vertices": '+line(vertices.map(rounded))+',',
        '  "indices": '+line(indices),'}'].join('\n'));
    vertices=[]; indices=[];
}

box(-.34,0,-.34,.68,5.9,.68);
model(101,'oak',[112,91,66]);
ellipsoid(0,6.1,0,5.2,3.8,5.3);
model(102,'oak-crown',[81,120,54],.68,true);
box(-.14,0,-.14,.28,2.1,.28);
model(103,'hazel',[132,108,80]);
ellipsoid(0,2.2,0,2,2.2,2.2);
model(104,'hazel-crown',[111,141,52],.63,true);
box(-16,-.16,-16,32,.16,32);
model(105,'earth',[122,126,60]);
for (const x of [-4,4]) box(x-2.9,-.09,-13,5.8,.22,26);
model(106,'meadow',[134,156,56],.68,true);
for (const x of [-1.4,1.4]) box(x-.15,.17,-13,.3,.2,26);
model(107,'flowers',[252,194,30],.64,true);
ellipsoid(0,.25,0,.7,.55,.58);
model(108,'stone',[144,135,118]);
for(const y of [.12,.51,.9]) box(0,y,-.057,2.96,.14,.114);
for(const x of [0,1.405,2.81]) box(x,.04,-.089,.15,1.1,.178);
model(109,'gate',[151,101,57],.67);
box(-.107,0,-.107,.214,1.43,.214);
model(110,'pier',[127,92,55]);
box(-2.2,0,-.22,4.4,.43,.44);
model(111,'log',[101,68,42]);
box(-.072,0,-.072,.144,1.77,.144);
box(-.36,1.13,-.1,.72,.44,.2);
model(112,'marker',[214,127,45]);
for (const y of [.4,.9]) box(0,y,-.05,3,.12,.1);
box(2.86,0,-.07,.14,1.2,.14);
model(113,'rail',[133,88,49]);
ellipsoid(0,4,0,4,3.7,4);
model(114,'copse',[52,99,42],.8,true);

const objects=[];
function place(id,name,mesh,x,z,scale=1,yaw=0,parent=0,y=0) {
    const c=scale*Math.cos(yaw),s=scale*Math.sin(yaw);
    const local=[c,0,s,x,0,scale,0,y,-s,0,c,z].map(rounded);
    objects.push({id,name,mesh,local,...(parent && {parent})});
}
// IDs 1, 4 and 5 are the hinge, jump obstacle and destination.
place(1,'Latch gate',109,-1.48,6);
place(2,'West hinge',110,-1.62,6);
place(3,'Latch post',110,1.62,6);
place(4,'Fallen alder',111,0,0);
place(5,'Survey · 06',112,0,-10);
place(6,'Earth',105,0,0);
place(7,'Sweet vernal grass',106,0,0);
place(8,'Buttercups and daisies',107,0,0);
function ground(x,z) {
    return 0.19*Math.sin(x*.48)*Math.cos(z*.39)+
           Math.max(0,Math.abs(x)-3)*(.12+.09*Math.sin(z*.28+x*.13))+
           Math.max(0,Math.abs(z)-13)*.11;
}
for(let j=0;j<5;++j) for (const sign of [1,-1]) {
    const x=sign*(1.62+j*3), y=ground(x,6);
    place((sign>0 ? 10 : 20)+j,(sign>0 ? 'East' : 'West')+' rail '+(j+1),
          113,x,6,1,sign>0 ? 0 : Math.PI,0,y);
    // Both rail ends meet their posts on sloping terrain.
    objects.at(-1).local[4]=rounded((ground(x+sign*3,6)-y)/3);
}
const oaks=[[-4.2,9,1.1],[6.8,2,.92],[-6,-2,.94],[-3.4,-9,1.13],[4.4,-13,.88],
    [-10,14,.91],[9.2,13,.83],[-12.6,4,.86],[-13,-5,1.12],[-10,-14,1.27],
    [12,-7,1.11],[14,2,.91],[11,-16,1.18],[-4,-20,1.05],[2,-22,1.13],[-15,-19,1]];
const hazels=[[-2.2,4.7],[-2.7,-2.8],[3.6,-4.2],[-7,1],[3.8,7.2],[-7.3,12],
    [7,-8.6],[7,10.4],[2.5,-12.1],[-5.9,-6.8],[-9,-9],[-8,-15],[11,-3.5],[10,5.2],
    [-10,7.4],[-3.4,14],[1.5,-16],[-13,11.4],[14,10.1]];
function grove(rows,base,id,title) {
    rows.forEach(([x,z,scale],i)=>{
        place(base+i*2,title+' '+(i+1),id,x,z,scale??(.48+noise()*.42),noise()*6.28,0,ground(x,z)-.06);
        place(base+i*2+1,'Leaves',id+1,0,0,1,0,base+i*2);
    });
}
grove(oaks,100,101,'Oak');
grove(hazels,200,103,'Hazel');
for(let i=0;i<45;++i) {
    const x=(i%2?-1:1)*(.88+noise()**2*9), z=noise()*28-14;
    place(300+i,'Flint '+(i+1),108,x,z,.07+noise()**3*Math.min(1.3,Math.abs(x)*.25),noise()*6.28,0,ground(x,z)-.035);
}
place(400,'Distant woodland',114,0,0);
const camera=[
    [0,0,1.58,13,0,-.055,1.04],[140,-.36,1.45,7.7,.1,.02,1.02],
    [260,-2.15,1.52,10.6,-1.05,.48,1.1],[420,2.4,1.15,9.7,.54,.04,1.05],
    [560,1.3,1.48,2.4,-.17,-.16,1.04],[740,0,1.59,-7,0,0,1.04]
].map(([tick,x,y,z,yaw,pitch,fov])=>({tick,x,y,z,yaw,pitch,fov}));
save('alder.scene.json',[
    '{','  "version": 1, "name": "Alder Reach",',
    '  "landscape": {"wind": 1, "strokes": [], "camera": [',
    camera.map(k=>'    '+line(k)).join(',\n'),'  ]},','  "objects": [',
    objects.map(o=>'    '+line(o)).join(',\n'),'  ]','}'].join('\n'));
