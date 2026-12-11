#version 450
#extension GL_GOOGLE_include_directive : require
#include "scene.glsl"

layout(set = 0, binding = 1) uniform sampler2DArray albedoMaps;
layout(set = 0, binding = 2) uniform sampler2DArray detailMaps; // roughness, height
layout(set = 0, binding = 3) uniform samplerCube sky;
layout(location = 0) in vec3 world;
layout(location = 1) flat in int isWater;
layout(location = 0) out vec4 outColor;
const float PI = 3.14159265;
// Preserve the variation in the scans while giving dry grass and rock distinct island hues.
const vec3 tint[4] = vec3[](vec3(2.4, 2.15, 1.65), vec3(0.62, 2.65, 1.35),
                            vec3(0.82, 0.96, 1.14), vec3(1.45, 1.48, 1.54));

void surface(out vec3 albedo, out float roughness, out vec3 normal) {
    vec2 uv = heightUV(world.xz);
    float left  = textureLodOffset(heightMap, uv, 0.0, ivec2(-1, 0)).r;
    float right = textureLodOffset(heightMap, uv, 0.0, ivec2( 1, 0)).r;
    float back  = textureLodOffset(heightMap, uv, 0.0, ivec2(0, -1)).r;
    float front = textureLodOffset(heightMap, uv, 0.0, ivec2(0,  1)).r;
    vec2 slope = vec2(right - left, front - back) * ((TERRAIN_HEIGHT_SIZE - 1) / (2.0 * TERRAIN_WIDTH));

    vec3 bands = smoothstep(vec3(1.0, 7.5, 15.0), vec3(3.0, 12.5, 19.0), vec3(world.y));
    vec4 weights = vec4(1.0 - bands.x, bands.x - bands.y, bands.y - bands.z, bands.z);
    vec2 tile = world.xz / scene.material.x;
    float texel = 1.0 / float(textureSize(detailMaps, 0).x);
    float texelMeters = scene.material.x * texel;
    albedo = vec3(0.0);
    roughness = 0.0;
    for (int i = 0; i < 4; ++i) {
        vec3 coord = vec3(tile, i);
        albedo += weights[i] * clamp(texture(albedoMaps, coord).rgb * tint[i], 0.0, 1.0);
        vec2 detail = texture(detailMaps, coord).rg;
        roughness += weights[i] * detail.r;
        vec2 next = vec2(texture(detailMaps, coord + vec3(texel, 0, 0)).g,
                         texture(detailMaps, coord + vec3(0, texel, 0)).g);
        slope += weights[i] * (next - detail.g) * scene.material.y / texelMeters;
    }
    normal = normalize(vec3(-slope.x, 1.0, -slope.y));
}

// Cook-Torrance for a dielectric with GGX, Smith visibility and Schlick Fresnel.
vec3 illuminate(vec3 color, float roughness, vec3 n) {
    vec3 l = scene.sun.xyz;
    vec3 v = normalize(scene.eye.xyz - world);
    vec3 h = normalize(l + v);
    float nl = max(dot(n, l), 0.0), nv = max(dot(n, v), 0.0001);
    float nh = max(dot(n, h), 0.0), vh = max(dot(v, h), 0.0);
    float a = max(roughness * roughness, 0.0064), a2 = a * a;
    float denom = nh * nh * (a2 - 1.0) + 1.0;
    float distribution = a2 / (PI * denom * denom);
    float visibility = 0.5 / max(nl * sqrt(nv * nv * (1.0 - a2) + a2) +
                                 nv * sqrt(nl * nl * (1.0 - a2) + a2), 0.0001);
    float fresnel = 0.04 + 0.96 * pow(1.0 - vh, 5.0);
    return color * scene.material.z + ((1.0 - fresnel) * color / PI +
           vec3(distribution * visibility * fresnel)) * nl * scene.sun.w * scene.sunColor.rgb;
}

void main() {
    vec3 albedo, normal;
    float roughness;
    if (isWater == 1) {
        float depth = -textureLod(heightMap, heightUV(world.xz), 0.0).r;
        albedo = mix(vec3(0.08, 0.39, 0.32), vec3(0.016, 0.19, 0.25), smoothstep(0.0, 3.5, depth));
        vec2 waves = vec2(cos(dot(world.xz, vec2(0.75, 0.33))), cos(dot(world.xz, vec2(-0.45, 0.91))));
        float ripple = 0.035 * (1.0 - smoothstep(40.0, 230.0, distance(world, scene.eye.xyz)));
        normal = normalize(vec3(waves.x * ripple, 1.0, waves.y * ripple));
        roughness = 0.23;
    } else {
        surface(albedo, roughness, normal);
    }
    vec3 lit = illuminate(albedo, roughness, normal);
    vec3 ray = normalize(world - scene.eye.xyz);
    if (isWater == 1) {
        float fresnel = 0.02 + 0.45 * pow(1.0 - clamp(dot(normal, -ray), 0.0, 1.0), 5.0);
        lit = mix(lit, textureLod(sky, reflect(ray, normal), 0.0).rgb, fresnel);
    }
    float haze = smoothstep(160.0, 1200.0, distance(world, scene.eye.xyz));
    if (haze > 0.0)
        lit = mix(lit, textureLod(sky, ray, 0.0).rgb, haze);
    outColor = vec4(lit, 1.0);
}
