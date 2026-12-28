#define GI_RECEIVER
#include "Receiver.hlsli"
#define main StoneColor
#include "Meadow.ps.hlsl"
#undef main

ReceiverResult main(Pixel p)
{
    float4 value=StoneColor(p);
    return ExportReceiver(value,0);
}
