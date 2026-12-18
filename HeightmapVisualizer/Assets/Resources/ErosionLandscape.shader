Shader "Custom/ErosionLandscape"
{
    Properties
    {
        _Amplitude ("Height amplitude", Float) = 1
        _TextureScale ("Texture scale", Float) = 0.075
        _RockSlope ("Rock slope", Range(0,1)) = 0.38
        _SnowLine ("Snow line", Range(0,1)) = 0.82
        _DrainageStrength ("Drainage strength", Range(0,1)) = 0.7
        _CrestStrength ("Crest strength", Range(0,1)) = 0.16
        _UseRidgeMap ("Use ridge map", Float) = 1
    }

    SubShader
    {
        Tags { "RenderType"="Opaque" "Queue"="Geometry" "RenderPipeline"="UniversalPipeline" }
        Pass
        {
            Name "ErosionLandscape"
            Tags { "LightMode"="UniversalForwardOnly" }
            ZWrite On
            Cull Back

            HLSLPROGRAM
            #pragma vertex vert
            #pragma fragment frag
            #pragma target 3.0
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Core.hlsl"
            #include "Packages/com.unity.render-pipelines.universal/ShaderLibrary/Lighting.hlsl"

            CBUFFER_START(UnityPerMaterial)
                float _Amplitude;
                float _TextureScale;
                float _RockSlope;
                float _SnowLine;
                float _DrainageStrength;
                float _CrestStrength;
                float _UseRidgeMap;
            CBUFFER_END

            struct Attributes
            {
                float4 positionOS : POSITION;
                float3 normalOS : NORMAL;
                float2 ridgeUV : TEXCOORD1;
            };

            struct Varyings
            {
                float4 positionCS : SV_POSITION;
                float3 positionWS : TEXCOORD0;
                float3 normalWS : TEXCOORD1;
                float ridge : TEXCOORD2;
            };

            float hash21(float2 p)
            {
                return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
            }

            float valueNoise(float2 p)
            {
                float2 cell = floor(p);
                float2 fraction = frac(p);
                fraction = fraction * fraction * (3.0 - 2.0 * fraction);
                float a = hash21(cell);
                float b = hash21(cell + float2(1.0, 0.0));
                float c = hash21(cell + float2(0.0, 1.0));
                float d = hash21(cell + float2(1.0, 1.0));
                return lerp(lerp(a, b, fraction.x), lerp(c, d, fraction.x), fraction.y);
            }

            float terrainNoise(float2 p)
            {
                return 0.55 * valueNoise(p) + 0.3 * valueNoise(p * 2.17)
                    + 0.15 * valueNoise(p * 4.31);
            }

            Varyings vert(Attributes input)
            {
                Varyings output;
                output.positionWS = TransformObjectToWorld(input.positionOS.xyz);
                output.positionCS = TransformWorldToHClip(output.positionWS);
                output.normalWS = TransformObjectToWorldNormal(input.normalOS);
                output.ridge = input.ridgeUV.x;
                return output;
            }

            half4 frag(Varyings input) : SV_Target
            {
                float3 normalWS = normalize(input.normalWS);
                float altitude = input.positionWS.y / max(_Amplitude, 0.0001);
                float slope = 1.0 - saturate(normalWS.y);
                float noise = terrainNoise(input.positionWS.xz * _TextureScale);
                float grain = noise - 0.5;

                float grassMask = 1.0 - smoothstep(0.25, 0.58, slope + altitude * 0.18 + grain * 0.12);
                float rockMask = smoothstep(_RockSlope - 0.18, _RockSlope + 0.18,
                    slope + altitude * 0.17 + grain * 0.14);
                float snowMask = smoothstep(_SnowLine - 0.08, _SnowLine + 0.08,
                    altitude + grain * 0.06);

                float3 grass = lerp(float3(0.095, 0.19, 0.075), float3(0.20, 0.27, 0.10), noise);
                float3 soil = lerp(float3(0.25, 0.19, 0.12), float3(0.39, 0.31, 0.21), noise);
                float3 rock = lerp(float3(0.28, 0.30, 0.31), float3(0.53, 0.51, 0.46), noise);
                float3 color = lerp(soil, grass, grassMask);
                color = lerp(color, rock, rockMask);
                color = lerp(color, float3(0.82, 0.85, 0.83), snowMask);

                float ridge = input.ridge * saturate(_UseRidgeMap);
                float crease = pow(1.0 - smoothstep(-0.88, -0.42, ridge), 2.0)
                    * saturate(_UseRidgeMap) * saturate(_DrainageStrength);
                float crest = smoothstep(0.5, 0.9, ridge)
                    * saturate(_UseRidgeMap) * saturate(_CrestStrength);
                color = lerp(color, float3(0.66, 0.61, 0.48), crease * (1.0 - snowMask));
                color += crest * float3(0.28, 0.27, 0.23);
                color *= 0.88 + noise * 0.24;

                Light sun = GetMainLight();
                float diffuse = saturate(dot(normalWS, sun.direction));
                float3 lighting = SampleSH(normalWS) + sun.color * (0.25 + 0.75 * diffuse);
                return half4(saturate(color * lighting), 1.0);
            }
            ENDHLSL
        }
    }
    FallBack "Universal Render Pipeline/Lit"
}
