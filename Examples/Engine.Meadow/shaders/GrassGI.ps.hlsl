#define GI_RECEIVER
#include "Receiver.hlsli"
#include "FieldMotion.ps.hlsl"

ReceiverResult main(GrassPixel p)
{
    FieldResult sampleValue=GrassColor(p);
    return ExportReceiver(sampleValue.color,sampleValue.motion);
}
