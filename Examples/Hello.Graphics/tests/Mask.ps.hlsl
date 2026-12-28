void main(float4 position : SV_Position)
{
    clip(position.x - 4.0);
}
