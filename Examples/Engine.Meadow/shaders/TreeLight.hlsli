// Receiver class travels in the normal target's UNORM8 alpha. Leave
// .5 for low plants, .8 for architecture and 1 for ordinary surfaces.
static const float CrownReceiver=.625;
static const float BarkReceiver=.9375;

bool IsCrown(float tag)
{
    return abs(tag-CrownReceiver)<.04;
}

float IndirectShare(float tag)
{
    return IsCrown(tag) ? .68 : abs(tag-BarkReceiver)<.04 ? .77 : 1;
}
