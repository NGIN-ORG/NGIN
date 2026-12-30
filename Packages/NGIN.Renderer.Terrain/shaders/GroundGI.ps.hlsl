#define GI_RECEIVER
#include "Receiver.hlsli"
#include "TileMotion.ps.hlsl"

ReceiverResult main(Pixel p)
{
    Result sampleValue=GroundColor(p);
    return ExportReceiver(sampleValue.color,sampleValue.motion);
}
