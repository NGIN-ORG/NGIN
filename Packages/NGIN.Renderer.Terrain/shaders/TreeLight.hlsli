// Receiver class travels in the normal target's UNORM8 alpha. Leave
// .5 for low plants, .8 for architecture and 1 for ordinary surfaces.
static const float CrownReceiver=.625;
static const float BarkReceiver=.9375;
static const float3 LeafTint=float3(.82,1,.49);

// Stratify the two hemispheres even at one ray per update. At half
// transmission, consecutive samples alternate sides. No extra paths.
bool ThroughLeaf(uint index,float transmission)
{
    return (reversebits(index)>>8)*(1.0/16777216.0)<transmission;
}

bool IsCrown(float tag)
{
    return abs(tag-CrownReceiver)<.04;
}

float IndirectShare(float tag)
{
    return IsCrown(tag) ? .68 : abs(tag-BarkReceiver)<.04 ? .77 : 1;
}
