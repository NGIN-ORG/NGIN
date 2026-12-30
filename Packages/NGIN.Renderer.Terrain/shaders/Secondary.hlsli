// A sample of the irradiance *after* the first diffuse hit. Store neither
// the first hit's reflectance nor its direct light. Both are evaluated anew.
struct Secondary
{
    float3 pos;
    uint key;
    float3 normal;
    uint age;
    float3 incoming;
    uint idle;
};

uint SecondaryKey(float3 pos,float3 n)
{
    int3 cell=(int3)floor(pos*2);
    uint3 axis=(uint3)round(n*2+2);
    uint bin=axis.x+5*axis.y+25*axis.z;
    return MixBits(asuint(cell.x)*73856093u ^ asuint(cell.y)*19349663u ^
                   asuint(cell.z)*83492791u ^ (bin<<24)) | 0x80000000u;
}

bool Compatible(Secondary old,uint key,float3 pos,float3 n)
{
    float3 d=old.pos-pos;
    return old.key==key && dot(old.normal,n)>.96 && dot(d,d)<.25 &&
           abs(dot(d,n))<.035 && abs(dot(d,old.normal))<.035;
}
