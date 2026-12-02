#include "mesh.h"

float hash(uint n) {
    n = (n ^ (n >> 16)) * 0x7feb352du;
    n = (n ^ (n >> 15)) * 0x846ca68bu;
    return float(n ^ (n >> 16)) * (1.0 / 4294967296.0);
}

const float cellWidth = 12.0;

uint rockSeed(ivec2 cell) {
    return uint(cell.x + ROCK_GRID * cell.y) * 13u;
}

// Jitter one boulder per cell. The material pass uses the same footprint for contact shading.
vec3 rockFootprint(ivec2 cell) {
    uint seed = rockSeed(cell);
    vec2 jitter = vec2(hash(seed + 1u), hash(seed + 2u)) - 0.5;
    vec2 xz = (vec2(cell) + 0.5 - 0.5 * float(ROCK_GRID) + jitter * 0.92) * cellWidth;
    float size = hash(seed + 3u);
    return vec3(xz, 0.35 + 2.7 * size * size);
}
