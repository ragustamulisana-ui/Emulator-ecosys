#pragma once

namespace myengine::shaders {

// -----------------------------------------------------------------------------
// Pass 1: Sprite Batch Shader (2D quads, batched in 1 draw call)
// -----------------------------------------------------------------------------
inline constexpr const char* kSpriteVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;

uniform mat4 uViewProj;

out vec2 vUv;
out vec4 vColor;

void main() {
    vUv = aUv;
    vColor = aColor;
    gl_Position = uViewProj * vec4(aPos, 0.0, 1.0);
}
)";

inline constexpr const char* kSpriteFrag = R"(#version 300 es
precision mediump float;
in vec2 vUv;
in vec4 vColor;

uniform sampler2D uTex;
out vec4 fragColor;

void main() {
    vec4 tex = texture(uTex, vUv);
    fragColor = tex * vColor;
}
)";

// -----------------------------------------------------------------------------
// Pass 1: Hardware Instanced 3D Mesh Shader (glDrawElementsInstanced)
// Instance buffer layout (20 floats = 80 bytes per instance, uploaded from LuaJIT FFI):
//   loc 3..6: mat4 model matrix (4 x vec4, divisor = 1)
//   loc 7:    vec4 tint color   (divisor = 1)
// -----------------------------------------------------------------------------
inline constexpr const char* kInstancedVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 8) in vec4 aColor;

layout(location = 3) in vec4 iRow0;
layout(location = 4) in vec4 iRow1;
layout(location = 5) in vec4 iRow2;
layout(location = 6) in vec4 iRow3;
layout(location = 7) in vec4 iColor;

uniform mat4 uViewProj;
uniform mat4 uLightViewProj;
uniform vec2 uUvScroll;

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUv;
out vec4 vColor;
out float vViewDist;
out vec4 vLightClipPos;

void main() {
    mat4 model = mat4(iRow0, iRow1, iRow2, iRow3);
    vec4 worldPos = model * vec4(aPos, 1.0);
    vWorldPos = worldPos.xyz;
    vNormal = mat3(model) * aNormal;
    vUv = aUv + uUvScroll;
    vColor = iColor * aColor;
    vec4 clipPos = uViewProj * worldPos;
    vViewDist = clipPos.w;
    vLightClipPos = uLightViewProj * worldPos;
    gl_Position = clipPos;
}
)";

// Skeletal GPU Skinning Vertex Shader (shares kInstancedFrag lighting, shadows, & point lights!)
inline constexpr const char* kSkinnedVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNormal;
layout(location = 2) in vec2 aUv;
layout(location = 8) in vec4 aColor;
layout(location = 9) in vec4 aJoints;
layout(location = 10) in vec4 aWeights;

uniform mat4 uViewProj;
uniform mat4 uLightViewProj;
uniform mat4 uModel;
uniform vec4 uColor;
uniform vec2 uUvScroll;
uniform mat4 uBones[48];

out vec3 vWorldPos;
out vec3 vNormal;
out vec2 vUv;
out vec4 vColor;
out float vViewDist;
out vec4 vLightClipPos;

void main() {
    mat4 skinMat =
        uBones[clamp(int(aJoints.x + 0.5), 0, 47)] * aWeights.x +
        uBones[clamp(int(aJoints.y + 0.5), 0, 47)] * aWeights.y +
        uBones[clamp(int(aJoints.z + 0.5), 0, 47)] * aWeights.z +
        uBones[clamp(int(aJoints.w + 0.5), 0, 47)] * aWeights.w;
    mat4 model = uModel * skinMat;
    vec4 worldPos = model * vec4(aPos, 1.0);
    vWorldPos = worldPos.xyz;
    vNormal = mat3(model) * aNormal;
    vUv = aUv + uUvScroll;
    vColor = uColor * aColor;
    vec4 clipPos = uViewProj * worldPos;
    vViewDist = clipPos.w;
    vLightClipPos = uLightViewProj * worldPos;
    gl_Position = clipPos;
}
)";

inline constexpr const char* kInstancedFrag = R"(#version 300 es
precision mediump float;
in vec3 vWorldPos;
in vec3 vNormal;
in vec2 vUv;
in vec4 vColor;
in float vViewDist;
in vec4 vLightClipPos;

uniform sampler2D uTex;
uniform sampler2D uShadowMap;
uniform vec3 uLightDir;
uniform vec3 uFogColor;
uniform vec2 uFogRange;   // (start, end); disabled when end <= start
uniform float uAlphaCutout;
uniform int uShadowsEnabled;
uniform int uReceiveShadow;
uniform vec2 uShadowTexel;
uniform vec3 uShadowParams; // (bias, strength, texel_size)
uniform vec3 uSunColor;
uniform vec3 uAmbientColor;
uniform vec3 uEmissiveColor;

uniform int  uPointLightCount;
uniform vec4 uPointLightPos[8];   // xyz, w = radius
uniform vec4 uPointLightColor[8]; // rgb, w = intensity

out vec4 fragColor;

float calcShadow(vec4 lightClip, float ndl) {
    vec3 proj = lightClip.xyz / max(lightClip.w, 0.0001);
    proj = proj * 0.5 + 0.5;
    if (proj.x < 0.002 || proj.x > 0.998 || proj.y < 0.002 || proj.y > 0.998 || proj.z > 1.0) {
        return 1.0;
    }
    float baseBias = (uShadowParams.x > 0.0) ? uShadowParams.x : 0.0025;
    float bias = max(baseBias * 1.5 * (1.0 - ndl), baseBias * 0.48);
    float refZ = proj.z - bias;
    float s = 0.0;
    s += (refZ <= texture(uShadowMap, proj.xy + vec2(-uShadowTexel.x, -uShadowTexel.y)).r) ? 1.0 : 0.0;
    s += (refZ <= texture(uShadowMap, proj.xy + vec2( uShadowTexel.x, -uShadowTexel.y)).r) ? 1.0 : 0.0;
    s += (refZ <= texture(uShadowMap, proj.xy + vec2(-uShadowTexel.x,  uShadowTexel.y)).r) ? 1.0 : 0.0;
    s += (refZ <= texture(uShadowMap, proj.xy + vec2( uShadowTexel.x,  uShadowTexel.y)).r) ? 1.0 : 0.0;
    return s * 0.25;
}

void main() {
    vec4 albedo = texture(uTex, vUv) * vColor;
    if (uAlphaCutout > 0.0 && albedo.a < uAlphaCutout) {
        discard;
    }
    vec3 n = normalize(vNormal);
    float ndl = max(dot(n, normalize(uLightDir)), 0.0);
    float shadow = (uShadowsEnabled == 1 && uReceiveShadow == 1 && ndl > 0.001)
        ? calcShadow(vLightClipPos, ndl)
        : 1.0;
    float strength = clamp(uShadowParams.y, 0.0, 0.95);
    vec3 lit = uAmbientColor + (uSunColor * 0.70 * ndl) * mix(1.0 - strength, 1.0, shadow);

    for (int i = 0; i < 8; ++i) {
        if (i >= uPointLightCount) break;
        vec3 toL = uPointLightPos[i].xyz - vWorldPos;
        float r = max(uPointLightPos[i].w, 0.001);
        float d2 = dot(toL, toL);
        if (d2 < r * r) {
            float d = sqrt(max(d2, 0.0001));
            float att = clamp(1.0 - d / r, 0.0, 1.0);
            att = att * att * uPointLightColor[i].w;
            float pNdl = max(dot(n, toL / d), 0.25);
            lit += uPointLightColor[i].rgb * (att * pNdl);
        }
    }

    vec3 rgb = albedo.rgb * lit + uEmissiveColor;
    if (uFogRange.y > uFogRange.x) {
        float f = clamp((vViewDist - uFogRange.x) / (uFogRange.y - uFogRange.x), 0.0, 1.0);
        rgb = mix(rgb, uFogColor, f);
    }
    fragColor = vec4(rgb, albedo.a);
}
)";

// -----------------------------------------------------------------------------
// Pass 0: Lightweight Directional Sun Shadow Depth Pass
// -----------------------------------------------------------------------------
inline constexpr const char* kShadowVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUv;
layout(location = 3) in vec4 iRow0;
layout(location = 4) in vec4 iRow1;
layout(location = 5) in vec4 iRow2;
layout(location = 6) in vec4 iRow3;

uniform mat4 uLightViewProj;
out vec2 vUv;

void main() {
    mat4 model = mat4(iRow0, iRow1, iRow2, iRow3);
    vUv = aUv;
    gl_Position = uLightViewProj * (model * vec4(aPos, 1.0));
}
)";

inline constexpr const char* kShadowSkinnedVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec3 aPos;
layout(location = 2) in vec2 aUv;
layout(location = 9) in vec4 aJoints;
layout(location = 10) in vec4 aWeights;

uniform mat4 uLightViewProj;
uniform mat4 uModel;
uniform mat4 uBones[48];
out vec2 vUv;

void main() {
    mat4 skinMat =
        uBones[clamp(int(aJoints.x + 0.5), 0, 47)] * aWeights.x +
        uBones[clamp(int(aJoints.y + 0.5), 0, 47)] * aWeights.y +
        uBones[clamp(int(aJoints.z + 0.5), 0, 47)] * aWeights.z +
        uBones[clamp(int(aJoints.w + 0.5), 0, 47)] * aWeights.w;
    vUv = aUv;
    gl_Position = uLightViewProj * (uModel * skinMat * vec4(aPos, 1.0));
}
)";

inline constexpr const char* kShadowFrag = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTex;
uniform float uAlphaCutout;
out vec4 fragColor;

void main() {
    if (uAlphaCutout > 0.0 && texture(uTex, vUv).a < uAlphaCutout) {
        discard;
    }
    fragColor = vec4(1.0);
}
)";

// -----------------------------------------------------------------------------
// Pass 1 Background: 3-Stop Sky Gradient + 3D Sun Disc
// -----------------------------------------------------------------------------
inline constexpr const char* kSkyVert = R"(#version 300 es
precision highp float;
uniform mat4 uInvViewProj;
uniform vec3 uCameraPos;

out float vY;
out vec3 vRayDir;

void main() {
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0,
                    (gl_VertexID == 2) ? 3.0 : -1.0);
    vY = pos.y * 0.5 + 0.5;
    vec4 worldFar = uInvViewProj * vec4(pos, 1.0, 1.0);
    vec3 worldPt = worldFar.xyz / max(abs(worldFar.w), 0.0001);
    vRayDir = worldPt - uCameraPos;
    gl_Position = vec4(pos, 0.9999, 1.0);
}
)";

inline constexpr const char* kSkyFrag = R"(#version 300 es
precision mediump float;
in float vY;
in vec3 vRayDir;

uniform vec3 uSkyTop;
uniform vec3 uSkyHorizon;
uniform vec3 uSkyBottom;
uniform int  uSunDiscEnabled;
uniform vec3 uSunDiscDir;
uniform vec3 uSunDiscColor;
uniform vec2 uSunDiscParams; // (cos_inner, halo_intensity)

out vec4 fragColor;

void main() {
    vec3 dir = normalize(vRayDir);
    float yFactor = (uSunDiscEnabled == 1) ? clamp(dir.y * 0.5 + 0.45, 0.0, 1.0) : vY;
    vec3 col = (yFactor >= 0.45)
        ? mix(uSkyHorizon, uSkyTop, clamp((yFactor - 0.45) / 0.55, 0.0, 1.0))
        : mix(uSkyBottom, uSkyHorizon, clamp(yFactor / 0.45, 0.0, 1.0));
    if (uSunDiscEnabled == 1) {
        float cosTheta = dot(dir, normalize(uSunDiscDir));
        float cosInner = uSunDiscParams.x;
        float cosOuter = cosInner - 0.004;
        float disc = smoothstep(cosOuter, cosInner, cosTheta);
        float halo = pow(max(cosTheta, 0.0001), 14.0) * uSunDiscParams.y;
        col += uSunDiscColor * (disc * 1.4 + halo);
    }
    fragColor = vec4(col, 1.0);
}
)";

// -----------------------------------------------------------------------------
// 3D Camera-Facing Billboard Shader
// -----------------------------------------------------------------------------
inline constexpr const char* kBillboardVert = R"(#version 300 es
precision highp float;
layout(location = 0) in vec2 aCorner;
layout(location = 1) in vec2 aUv;

uniform mat4 uViewProj;
uniform vec3 uCenter;
uniform vec3 uCamRight;
uniform vec3 uCamUp;
uniform vec2 uSize;

out vec2 vUv;

void main() {
    vUv = aUv;
    vec3 worldPos = uCenter + uCamRight * (aCorner.x * uSize.x) + uCamUp * (aCorner.y * uSize.y);
    gl_Position = uViewProj * vec4(worldPos, 1.0);
}
)";

inline constexpr const char* kBillboardFrag = R"(#version 300 es
precision mediump float;
in vec2 vUv;

uniform sampler2D uTex;
uniform vec4 uColor;
out vec4 fragColor;

void main() {
    vec4 tex = texture(uTex, vUv) * uColor;
    if (tex.a < 0.01) discard;
    fragColor = tex;
}
)";

// -----------------------------------------------------------------------------
// Pass 3: Screen Pass — Fullscreen Triangle (no VBO needed!)
// -----------------------------------------------------------------------------
inline constexpr const char* kScreenVert = R"(#version 300 es
precision mediump float;
out vec2 vUv;

void main() {
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0,
                    (gl_VertexID == 2) ? 3.0 : -1.0);
    vUv = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)";

// Lightweight AMD CAS-inspired sharpening + 1/4 res additive glow + vignette/exposure/saturation + optional Color LUT
inline constexpr const char* kScreenFrag = R"(#version 300 es
precision mediump float;
in vec2 vUv;

uniform sampler2D uMainTex;
uniform sampler2D uLightTex;
uniform sampler2D uLutTex;
uniform vec2 uTexelSize;      // 1.0 / internalResolution
uniform float uCasSharpness;  // 0.0 .. 1.0
uniform float uGlowStrength;  // 0.0 .. 2.0
uniform float uBloomThreshold;
uniform float uVignette;
uniform float uExposure;
uniform float uSaturation;
uniform int uUseLut;          // 0 or 1

out vec4 fragColor;

vec3 applyCasLight(sampler2D tex, vec2 uv, vec2 ts, float sharp) {
    vec3 c = texture(tex, uv).rgb;
    if (sharp <= 0.001) return c;
    vec3 n = texture(tex, uv + vec2(0.0, -ts.y)).rgb;
    vec3 s = texture(tex, uv + vec2(0.0,  ts.y)).rgb;
    vec3 w = texture(tex, uv + vec2(-ts.x, 0.0)).rgb;
    vec3 e = texture(tex, uv + vec2( ts.x, 0.0)).rgb;
    vec3 mn = min(c, min(min(n, s), min(w, e)));
    vec3 mx = max(c, max(max(n, s), max(w, e)));
    vec3 amp = clamp(min(mn, 1.0 - mx) / max(mx, vec3(0.0001)), 0.0, 1.0);
    float w_k = -mix(0.0, 0.22, sharp);
    vec3 weight = amp * w_k;
    return clamp((c + (n + s + w + e) * weight) / (1.0 + 4.0 * weight), 0.0, 1.0);
}

vec3 sampleLut2D(vec3 color, sampler2D lut) {
    float blue = clamp(color.b, 0.0, 1.0) * 15.0;
    float q0 = floor(blue);
    float q1 = min(15.0, q0 + 1.0);
    vec2 uv0 = vec2((q0 * 16.0 + color.r * 15.0 + 0.5) / 256.0, (color.g * 15.0 + 0.5) / 16.0);
    vec2 uv1 = vec2((q1 * 16.0 + color.r * 15.0 + 0.5) / 256.0, (color.g * 15.0 + 0.5) / 16.0);
    return mix(texture(lut, uv0).rgb, texture(lut, uv1).rgb, fract(blue));
}

void main() {
    vec3 base = applyCasLight(uMainTex, vUv, uTexelSize, uCasSharpness);
    vec3 rawGlow = texture(uLightTex, vUv).rgb;
    vec3 glow = max(rawGlow - vec3(uBloomThreshold), vec3(0.0)) * uGlowStrength;
    vec3 col = clamp((base + glow) * uExposure, 0.0, 1.0);
    float luma = dot(col, vec3(0.299, 0.587, 0.114));
    col = clamp(mix(vec3(luma), col, uSaturation), 0.0, 1.0);
    if (uVignette > 0.001) {
        vec2 d = vUv - vec2(0.5);
        col *= clamp(1.0 - dot(d, d) * uVignette * 2.2, 0.15, 1.0);
    }
    if (uUseLut == 1) {
        col = sampleLut2D(col, uLutTex);
    }
    fragColor = vec4(col, 1.0);
}
)";

}  // namespace myengine::shaders
