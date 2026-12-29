#ifndef NGIN_SURFACE_PATCH
#define NGIN_SURFACE_PATCH

uint MixBits(uint h)
{
    h ^= h>>16;
    h *= 0x7feb352du;
    h ^= h>>15;
    h *= 0x846ca68bu;
    return h^(h>>16);
}

uint PatchKey(int3 cell,float3 n,float size,bool crown)
{
    // Center a bin on zero. Small normal map changes around a principal
    // axis should not alternate between four unrelated surface histories.
    uint3 axis=(uint3)clamp(round(n*1.8)+2,0,4);
    uint bin=axis.x+5*axis.y+25*axis.z+(crown?128:0);
    uint hash=MixBits(asuint(cell.x)*73856093u ^ asuint(cell.y)*19349663u ^
                      asuint(cell.z)*83492791u ^ (bin<<24) ^ asuint(size));
    return hash|0x80000000u;
}

// Work in units of patch spacing. A receiver must be near the
// sample's tangent plane as well as compatible in orientation.
float SurfacePlaneError(float3 delta,float3 receiver,float3 sampleNormal)
{
    return max(abs(dot(delta,receiver)),.65*abs(dot(delta,sampleNormal)));
}

float SurfacePatchWeight(float error,float cosine)
{
    return saturate(1-error*3.1)*saturate((cosine-.61)*2.57);
}

#endif
