Texture2D<float4> SpriteSheet : register(t0, space2);
SamplerState SpriteSampler : register(s0, space2);

struct Input
{
    float2 texCoord : TEXCOORD0;
    float4 color : TEXCOORD1;
};

float4 main(Input input) : SV_Target0
{
    return SpriteSheet.Sample(SpriteSampler, input.texCoord) * input.color;
}
