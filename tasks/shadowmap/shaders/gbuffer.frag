#version 450
#extension GL_GOOGLE_include_directive : require
#include "rocks.glsl"
#include "normals.glsl"
layout(location = 0) in vec3 world;
layout(location = 1) in vec3 normal;
layout(location = 2) flat in int rock;
layout(location = 0) out vec4 albedo;
layout(location = 1) out vec4 packedNormal;

float groundOcclusion(vec2 p) {
    ivec2 cell = ivec2(floor(p / cellWidth + 0.5 * float(ROCK_GRID)));
    float ao = 1.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 neighbor = cell + ivec2(x, y);
            if (any(lessThan(neighbor, ivec2(0))) || any(greaterThanEqual(neighbor, ivec2(ROCK_GRID)))) continue;
            vec3 footprint = rockFootprint(neighbor);
            float r = length((p - footprint.xy) / vec2(1.25, 0.9)) / footprint.z;
            ao = min(ao, mix(0.30, 1.0, smoothstep(0.75, 1.75, r)));
        }
    }
    return ao;
}

float soilNoise(vec2 p) {
    ivec2 i = ivec2(floor(p));
    uint seed = uint(i.x) * 2798796415u + uint(i.y) * 1597334677u;
    vec2 f = smoothstep(vec2(0), vec2(1), fract(p));
    return mix(mix(hash(seed), hash(seed + 2798796415u), f.x),
               mix(hash(seed + 1597334677u), hash(seed + 2798796415u + 1597334677u), f.x), f.y);
}

void main() {
    vec3 n = normalize(normal);
    float grain = soilNoise(world.xz * 1.9);
    float variation = 0.65 * soilNoise(world.xz * 0.12) + 0.35 * grain;
    vec3 face = normalize(cross(dFdx(world), dFdy(world)));
    face = faceforward(face, -n, face);
    if (rock == 1) {
        n = normalize(n * 0.35 + face);
        albedo = vec4(mix(vec3(0.13, 0.135, 0.14), vec3(0.28, 0.26, 0.22), variation), 1);
    } else {
        vec3 grass = mix(vec3(0.075, 0.14, 0.042), vec3(0.29, 0.245, 0.085), variation);
        float bare = smoothstep(0.30, 0.72, 1.0 - n.y + world.y * 0.008);
        albedo = vec4(mix(grass, vec3(0.27, 0.245, 0.21), bare), groundOcclusion(world.xz));
    }
    packedNormal = vec4(packNormal(n), packNormal(face));
}
