float Hash(float2 p)
{
    float3 q=frac(p.xyx*float3(.1031,.103,.0973));
    q+=dot(q,q.yzx+33.33);
    return frac((q.x+q.y)*q.z);
}
float Noise(float2 p)
{
    float2 f=frac(p),a=floor(p);
    f=f*f*(3-2*f);
    return lerp(lerp(Hash(a),Hash(a+float2(1,0)),f.x),
                lerp(Hash(a+float2(0,1)),Hash(a+1),f.x),f.y);
}
float Detail(float2 p)
{
    float total=0;
    [unroll]for(int i=0;i<5;i++)
    {
        total+=Noise(p)*exp2(-1.-float(i));
        p=mul(float2x2(1.7,-1.23,1.23,1.7),p)+7.3;
    }
    return total;
}
float IntersectBox(float3 o,float3 d,float3 center,float3 halfSize,out float3 n)
{
    float3 r=1./(d+1e-8),b=(center-o)*r,h=halfSize*abs(r);
    float3 lo=b-h,hi=b+h;
    float t=max(max(lo.x,lo.y),lo.z);
    n=-sign(d)*step(lo.yzx,lo.xyz)*step(lo.zxy,lo.xyz);
    return t>0 && t<min(min(hi.x,hi.y),hi.z)?t:1e4;
}
// Axis starts at the weld and points up the barrel. Each section is closed.
float Cylinder(float3 p,float3 d,float radius,float from,float to,out float3 n)
{
    float a=dot(d.xz,d.xz)+1e-9,b=dot(p.xz,d.xz),c=dot(p.xz,p.xz)-radius*radius;
    float disc=b*b-a*c,t=(-b-sqrt(max(0,disc)))/a;
    float y=p.y+t*d.y;
    n=float3(p.x+d.x*t,0,p.z+d.z*t)/radius;
    if(disc>=0&&t>0&&y>=from&&y<to)return t;
    t=((d.y>0?from:to)-p.y)/(d.y+1e-8);
    n=float3(0,-sign(d.y),0);
    float2 hit=p.xz+t*d.xz;
    return t>0&&dot(hit,hit)<radius*radius?t:1e4;
}
float3 Workshop(float3 o,float3 d,float time,float power,bool weld,out float t)
{
    float pulse=power*(.86+.17*sin(time*51)+.09*sin(time*97));
    float3 wallColor=float3(.021,.036,.056);
    t=min(19,min((sign(d.x)*6-o.x)/(d.x+1e-8),(sign(d.z)*6-o.z)/(d.z+1e-8)));
    float3 p=o+t*d;
    float2 st=float2(abs(p.x)>5.99?p.z:p.x,p.y);
    float2 grid=abs(frac(st*float2(.56,.39))-.5);
    float stripe=smoothstep(.04,.13,frac(st.x*4.5))*smoothstep(.96,.75,frac(st.x*4.5));
    float3 c=wallColor*(.5+.45*stripe)*(.11+.89*smoothstep(.009,.028,.5-max(grid.x,grid.y)));
    c*=.14+1.6*max(0,p.y*.24)*Noise(st*1.6);
    float2 fixture=abs(float2(frac(st.x*.25)-.5,p.y-2.95));
    c+=float3(.09,.34,.61)*exp(-fixture.y*3.1-fixture.x*5)*.8;
    c+=float3(.36,.82,1.44)*smoothstep(.29,.26,fixture.x)*smoothstep(.044,.018,fixture.y);
    float3 n;
    float bench=IntersectBox(o,d,float3(0,-.165,0),float3(5,.165,2.4),n);
    if(bench<t)
    {
        t=bench;
        p=o+t*d;
        float wear=Detail(p.xz*1.6);
        float scratches=Noise(p.xz*float2(4,440)+p.x*.9);
        float scale=.4+.72*wear+.22*scratches+.09*Noise(p.xz*220);
        float r=length(p.xz);
        float groove=abs(frac(p.z*.64)-.5);
        float3 metal=float3(.077,.095,.135)*scale;
        float3 refl=reflect(normalize(d),n);
        float cold=pow(saturate(dot(refl,normalize(float3(-.25,.25,-1)))),23);
        c=metal*(.24+cold*.95)*smoothstep(.002,.006,groove);
        float2 bolt=frac(p.xz*float2(1.25,.64)+.5)-.5;
        float rim=length(bolt*float2(1,1.95));
        c*=.15+.85*smoothstep(.024,.031,rim);
        c+=.12*smoothstep(.04,.032,rim)*smoothstep(.03,.033,rim);
        float seam=abs(p.z+.016*sin(p.x*48));
        if(weld && p.x<0)
        {
            float bead=smoothstep(.062,.025,seam);
            c=lerp(c,c*1.55+.01+.009*cos(p.x*140),bead);
            c+=pulse*float3(3,.19,.01)*bead*exp(p.x*3);
        }
        float3 fire=float3(1,.24,.046);
        c+=pulse*fire*(.11/(.034+r*r)+.9*exp(-abs(p.x+.3*p.z)*5-p.z*.7)*smoothstep(-.05,.32,p.z))*scale;
        c*=.8+.2*Noise(58*p.xz);
        c+=pulse*float3(.74,1.27,1.28)*exp(-r*r*98)+pulse*float3(15,9,4)*exp(-r*r*625);
        if(n.y==0)c*=.22;
    }
    if(!weld)return c;
    float3 axis=normalize(float3(-.69,.98,-.19));
    float3 across=normalize(cross(axis,float3(0,0,1)));
    float3x3 basis=float3x3(across,axis,cross(across,axis));
    float3 local=mul(basis,o-float3(0,.068,0)),dir=mul(basis,d);
    int segment=-1;
    float3 normal=0;
    const float radii[7]={.021,.096,.117,.144,.174,.198,.238};
    const float starts[8]={0,.135,.34,.54,.67,.91,1.31,4.7};
    [unroll]for(int i=0;i<7;i++)
    {
        float hit=Cylinder(local,dir,radii[i],starts[i],starts[i+1],n);
        if(hit<t){t=hit;segment=i;normal=n;}
    }
    if(segment>=0)
    {
        float3 q=local+t*dir;
        float z=q.y;
        n=mul(normal,basis);
        float ridge=smoothstep(.63,.91,sin(z*(segment==6?82:147)));
        float lines=(segment==5||segment==2||segment==6)?ridge:0;
        float angle=atan2(q.z,q.x);
        float scuff=Noise(float2(angle*3,z*104))+.17*Hash(q.xy*321);
        float3 metal=segment<4?float3(.48,.21,.093):float3(.095,.12,.16);
        float3 r=reflect(normalize(d),n);
        float lobe=pow(saturate(dot(r,normalize(float3(0,.32,1)))),9);
        float edge=pow(1-saturate(dot(n,-normalize(d))),3);
        float lamp=pow(saturate(dot(r,normalize(float3(-.3,.96,.04)))),8);
        c=metal*(.087+scuff*.16+.17*n.y)+(.18*lobe+lamp*.24+edge*.17)*float3(.4,.72,1);
        c+=float3(1,.26,.045)*pulse*(.041+max(0,-normal.y)*.4)/(.065+z*z);
        c*=1-.76*lines;
        if(segment>=4)c*=.38+.55*smoothstep(.04,.44,abs(normal.z));
        if(segment==0)c+=float3(2,.27,.05)*pulse;
    }
    return max(0,c);
}
