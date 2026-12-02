#version 450
#extension GL_GOOGLE_include_directive : require
#include "filter.h"
#include "normals.glsl"

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 color;
layout(binding = 0) uniform sampler2D albedoBuffer;
layout(binding = 1) uniform sampler2D normalBuffer;
layout(binding = 2) uniform sampler2D depthBuffer;
layout(binding = 3) uniform sampler2D shadowMap;
layout(std140, binding = 4) uniform Frame {
    mat4 inverseViewProjection;
    mat4 lightViewProjection;
    vec4 sun;
    float depthPerMeter;
    int filterMode;
    int showVisibility;
    int encodeSrgb;
} frame;

vec3 displayColor(vec3 hdr) {
    vec3 linear = hdr / (1.0 + hdr);
    if (frame.encodeSrgb == 0) return linear;
    return mix(12.92 * linear, 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055,
               greaterThan(linear, vec3(0.0031308)));
}

// Project a one-texel displacement onto the receiver triangle along the sunlight ray.
vec2 receiverSlope(vec3 face, float faceLight, ivec2 size) {
    mat3 rows = transpose(mat3(frame.lightViewProjection));
    vec2 normalXY = vec2(dot(face, rows[0]) / dot(rows[0], rows[0]),
                         dot(face, rows[1]) / dot(rows[1], rows[1]));
    return -2.0 * frame.depthPerMeter * normalXY / (vec2(size) * max(faceLight, 0.01));
}

float compareDepth(ivec2 tap, vec3 receiver, vec2 slope, ivec2 size) {
    if (any(lessThan(tap, ivec2(0))) || any(greaterThanEqual(tap, size))) return 1.0;
    float planeDepth = receiver.z + dot(slope, vec2(tap) + 0.5 - receiver.xy);
    return step(texelFetch(shadowMap, tap, 0).r, planeDepth);
}

float varianceVisibility(vec3 receiver, ivec2 size) {
    // Interpolate the moments before applying the one-sided Chebyshev bound.
    vec2 p = receiver.xy - 0.5;
    ivec2 base = ivec2(floor(p));
    vec2 w = fract(p);
    ivec2 lo = clamp(base, ivec2(0), size - 1);
    ivec2 hi = clamp(base + 1, ivec2(0), size - 1);
    vec2 m = mix(mix(texelFetch(shadowMap, lo, 0).rg,
                     texelFetch(shadowMap, ivec2(hi.x, lo.y), 0).rg, w.x),
                 mix(texelFetch(shadowMap, ivec2(lo.x, hi.y), 0).rg,
                     texelFetch(shadowMap, hi, 0).rg, w.x), w.y);
    float delta = (1.0 - receiver.z) - m.x;
    if (delta <= 0.0) return 1.0;
    float variance = max(m.y - m.x * m.x, 1e-7);
    float bound = variance / (variance + delta * delta);
    return clamp((bound - 0.2) / 0.8, 0.0, 1.0);
}

float visibility(vec3 receiver, vec3 face, ivec2 size) {
    if (frame.filterMode == SHADOW_OFF || receiver.z < 0.0 || receiver.z > 1.0 ||
        any(lessThan(receiver.xy, vec2(0))) || any(greaterThanEqual(receiver.xy, vec2(size))))
        return 1.0;
    float faceLight = dot(face, frame.sun.xyz);
    if (faceLight <= 0.0) return 0.0;
    // In reversed Z, increasing depth moves the receiver towards the sun.
    receiver.z += frame.depthPerMeter * mix(0.065, 0.012, faceLight);
    if (frame.filterMode == SHADOW_VSM) return varianceVisibility(receiver, size);
    vec2 slope = receiverSlope(face, faceLight, size);
    ivec2 center = ivec2(receiver.xy);
    if (frame.filterMode == SHADOW_HARD) return compareDepth(center, receiver, slope, size);
    // A subtexel-centered tent gives the entering/leaving samples zero weight at cell boundaries.
    float lit = 0.0, totalWeight = 0.0;
    for (int y = -2; y <= 2; ++y) {
        for (int x = -2; x <= 2; ++x) {
            ivec2 tap = center + ivec2(x, y);
            vec2 tent = max(vec2(2.5) - abs(vec2(tap) + 0.5 - receiver.xy), vec2(0));
            float weight = tent.x * tent.y;
            lit += weight * compareDepth(tap, receiver, slope, size);
            totalWeight += weight;
        }
    }
    return lit / totalWeight;
}

void main() {
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = texelFetch(depthBuffer, pixel, 0).r;
    vec4 h = frame.inverseViewProjection * vec4(uv * 2.0 - 1.0, depth, 1);
    vec3 world = h.xyz / h.w;
    vec3 light = (frame.lightViewProjection * vec4(world, 1)).xyz; // orthographic, w = 1
    ivec2 size = textureSize(shadowMap, 0);
    vec3 receiver = vec3((light.xy * 0.5 + 0.5) * vec2(size), light.z);

    if (depth == 1.0) {
        vec4 nearPoint = frame.inverseViewProjection * vec4(uv * 2.0 - 1.0, 0, 1);
        float height = max(normalize(world - nearPoint.xyz / nearPoint.w).y, 0.0);
        vec3 sky = mix(vec3(0.66, 0.87, 1.12), vec3(0.22, 0.42, 0.78), height);
        color = vec4(frame.showVisibility != 0 ? vec3(1) : displayColor(sky), 1);
        return;
    }
    vec4 material = texelFetch(albedoBuffer, pixel, 0);
    vec4 normals = texelFetch(normalBuffer, pixel, 0);
    vec3 n = unpackNormal(normals.rg);
    float nl = max(dot(n, frame.sun.xyz), 0.0);
    float lit = visibility(receiver, unpackNormal(normals.ba), size);
    vec3 skylight = vec3(0.30, 0.37, 0.48) * (0.6 + 0.4 * n.y) * material.a;
    vec3 sunlight = vec3(1.0, 0.86, 0.69) * frame.sun.w * nl;
    color = vec4(frame.showVisibility != 0 ? vec3(lit) :
                 displayColor(material.rgb * (skylight + lit * sunlight)), 1);
}
